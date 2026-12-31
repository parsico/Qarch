#include "core/link_parser.h"
#include "util/json.h"
#include "util/persian_obfs.h"
#include "util/str_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int lp_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Percent decode preserving '+' (critical for base64 keys/passwords/WireGuard params). */
static char *pct_decode(const char *s, size_t len) {
    if (!s) return q_strdup("");
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t oi = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '%' && i + 2 < len) {
            int hi = lp_hex(s[i + 1]);
            int lo = lp_hex(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out[oi++] = (char)((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        out[oi++] = s[i];
    }
    out[oi] = '\0';
    return out;
}

typedef struct QueryKV {
    char *key;
    char *val;
} QueryKV;

typedef struct QueryList {
    QueryKV *items;
    int count;
    int cap;
} QueryList;

static void ql_free(QueryList *ql) {
    if (!ql) return;
    for (int i = 0; i < ql->count; i++) {
        free(ql->items[i].key);
        free(ql->items[i].val);
    }
    free(ql->items);
    ql->items = NULL;
    ql->count = 0;
    ql->cap = 0;
}

static void ql_parse(QueryList *ql, const char *q) {
    memset(ql, 0, sizeof(*ql));
    if (!q || !*q) return;
    if (*q == '?') q++;
    const char *cur = q;
    while (*cur) {
        const char *amp = strchr(cur, '&');
        size_t seg_len = amp ? (size_t)(amp - cur) : strlen(cur);
        if (seg_len > 0) {
            const char *eq = memchr(cur, '=', seg_len);
            size_t klen = eq ? (size_t)(eq - cur) : seg_len;
            char *k = pct_decode(cur, klen);
            char *v = eq ? pct_decode(eq + 1, seg_len - klen - 1) : q_strdup("");
            if (ql->count >= ql->cap) {
                int nc = ql->cap ? ql->cap * 2 : 16;
                QueryKV *ni = (QueryKV *)realloc(ql->items, (size_t)nc * sizeof(QueryKV));
                if (ni) {
                    ql->items = ni;
                    ql->cap = nc;
                }
            }
            if (ql->count < ql->cap && k && v) {
                ql->items[ql->count].key = k;
                ql->items[ql->count].val = v;
                ql->count++;
            } else {
                free(k);
                free(v);
            }
        }
        if (!amp) break;
        cur = amp + 1;
    }
}

static const char *ql_get(const QueryList *ql, const char *key) {
    if (!ql || !key) return NULL;
    for (int i = 0; i < ql->count; i++) {
        if (q_strieq(ql->items[i].key, key)) return ql->items[i].val;
    }
    return NULL;
}

static const char *ql_get2(const QueryList *ql, const char *k1, const char *k2) {
    const char *v = ql_get(ql, k1);
    return (v && v[0]) ? v : ql_get(ql, k2);
}

static bool parse_truthy(const char *v) {
    if (!v) return false;
    return q_strieq(v, "1") || q_strieq(v, "true") || q_strieq(v, "yes");
}

static bool parse_host_port(const char *hp, char *host_out, size_t host_cap, int *port_out, int default_port) {
    if (!hp || !*hp) return false;
    const char *trim = hp;
    size_t len = strlen(trim);
    while (len > 0 && trim[len - 1] == '/') len--;
    if (len == 0) return false;

    if (trim[0] == '[') {
        const char *rb = memchr(trim, ']', len);
        if (!rb) return false;
        size_t hlen = (size_t)(rb - (trim + 1));
        if (hlen == 0 || hlen >= host_cap) return false;
        memcpy(host_out, trim + 1, hlen);
        host_out[hlen] = '\0';
        const char *rest = rb + 1;
        size_t rlen = len - (size_t)(rest - trim);
        if (rlen > 1 && rest[0] == ':') {
            int p = atoi(rest + 1);
            if (p <= 0 || p > 65535) return false;
            *port_out = p;
        } else if (default_port > 0) {
            *port_out = default_port;
        } else {
            return false;
        }
        return true;
    }

    const char *colon = NULL;
    for (size_t i = len; i > 0; i--) {
        if (trim[i - 1] == ':') {
            colon = trim + (i - 1);
            break;
        }
    }
    if (colon) {
        size_t hlen = (size_t)(colon - trim);
        if (hlen == 0 || hlen >= host_cap) return false;
        memcpy(host_out, trim, hlen);
        host_out[hlen] = '\0';
        int p = atoi(colon + 1);
        if (p <= 0 || p > 65535) {
            if (default_port > 0) *port_out = default_port;
            else return false;
        } else {
            *port_out = p;
        }
        return true;
    }

    if (default_port > 0 && len < host_cap) {
        memcpy(host_out, trim, len);
        host_out[len] = '\0';
        *port_out = default_port;
        return true;
    }
    return false;
}

static int parse_bandwidth_mbps(const char *s) {
    if (!s || !*s) return 0;
    double val = atof(s);
    if (val <= 0.0) return 0;
    if (q_contains_ci(s, "gbps")) val *= 1000.0;
    return (int)(val + 0.5);
}

static void normalize_ws_early_data_path(QTransportConfig *tr) {
    if (!tr || !tr->path[0]) return;
    const char *ed_tag = strstr(tr->path, "?ed=");
    if (!ed_tag) ed_tag = strstr(tr->path, "&ed=");
    if (!ed_tag) return;
    int ed = atoi(ed_tag + 4);
    if (ed > 0 && tr->max_early_data <= 0) {
        tr->max_early_data = ed;
    }
    if (tr->max_early_data > 0 && !tr->early_data_header_name[0]) {
        q_strlcpy(tr->early_data_header_name, "Sec-WebSocket-Protocol", sizeof(tr->early_data_header_name));
    }
    /* Trim ?ed=... tail (preserve other query params if any) */
    size_t prefix_len = (size_t)(ed_tag - tr->path);
    const char *amp = strchr(ed_tag + 4, '&');
    if (ed_tag[0] == '?') {
        if (amp) {
            memmove(tr->path + prefix_len + 1, amp + 1, strlen(amp + 1) + 1);
        } else {
            tr->path[prefix_len] = '\0';
        }
    } else if (amp) {
        memmove(tr->path + prefix_len, amp, strlen(amp) + 1);
    } else {
        tr->path[prefix_len] = '\0';
    }
    if (!tr->path[0]) q_strlcpy(tr->path, "/", sizeof(tr->path));
}

static void apply_common_tls_and_transport(QProfile *p, const QueryList *ql, bool default_tls) {
    const char *sec = ql_get2(ql, "security", "tls");
    if (sec && q_strieq(sec, "reality")) {
        p->tls.enabled = true;
        p->tls.reality_enabled = true;
    } else if (sec && q_strieq(sec, "tls")) {
        p->tls.enabled = true;
    } else if (sec && q_strieq(sec, "none")) {
        p->tls.enabled = false;
    } else if (default_tls) {
        p->tls.enabled = true;
    }

    const char *sni = ql_get2(ql, "sni", "serverName");
    if (!sni || !sni[0]) sni = ql_get(ql, "peer");
    if (sni && sni[0]) q_strlcpy(p->tls.server_name, sni, sizeof(p->tls.server_name));

    const char *alpn = ql_get(ql, "alpn");
    if (alpn && alpn[0]) q_strlcpy(p->tls.alpn, alpn, sizeof(p->tls.alpn));

    const char *fp = ql_get(ql, "fp");
    if (fp && fp[0]) {
        p->tls.utls_enabled = true;
        q_strlcpy(p->tls.utls_fingerprint, fp, sizeof(p->tls.utls_fingerprint));
    }

    const char *pbk = ql_get(ql, "pbk");
    if (pbk && pbk[0]) {
        p->tls.enabled = true;
        p->tls.reality_enabled = true;
        q_strlcpy(p->tls.reality_public_key, pbk, sizeof(p->tls.reality_public_key));
    }
    const char *sid = ql_get(ql, "sid");
    if (sid && sid[0]) q_strlcpy(p->tls.reality_short_id, sid, sizeof(p->tls.reality_short_id));

    const char *spx = ql_get2(ql, "spx", "spiderX");
    if (spx && spx[0]) q_strlcpy(p->spider_x, spx, sizeof(p->spider_x));

    const char *pqv = ql_get2(ql, "pqv", "mldsa65Verify");
    if (pqv && pqv[0]) {
        p->tls.enabled = true;
        p->tls.reality_enabled = true;
        free(p->reality_pqv);
        p->reality_pqv = q_strdup(pqv);
        if (p->reality_pqv) q_trim_inplace(p->reality_pqv);
    }

    if (p->tls.reality_enabled && !p->tls.utls_fingerprint[0]) {
        p->tls.utls_enabled = true;
        q_strlcpy(p->tls.utls_fingerprint, "chrome", sizeof(p->tls.utls_fingerprint));
    }

    const char *insec = ql_get2(ql, "allowInsecure", "insecure");
    if (!insec || !insec[0]) insec = ql_get(ql, "allow_insecure");
    if (parse_truthy(insec)) p->tls.insecure = true;

    if (parse_truthy(ql_get(ql, "disable_sni"))) p->tls.disable_sni = true;

    const char *net = ql_get(ql, "type");
    if (!net || !net[0]) net = ql_get(ql, "net");
    if (net && net[0]) {
        if (q_strieq(net, "h2")) q_strlcpy(p->transport.type, "http", sizeof(p->transport.type));
        else if (q_strieq(net, "raw") || q_strieq(net, "none")) q_strlcpy(p->transport.type, "tcp", sizeof(p->transport.type));
        else if (q_strieq(net, "splithttp")) q_strlcpy(p->transport.type, "xhttp", sizeof(p->transport.type));
        else if (q_strieq(net, "websocket")) q_strlcpy(p->transport.type, "ws", sizeof(p->transport.type));
        else if (q_strieq(net, "mkcp")) q_strlcpy(p->transport.type, "kcp", sizeof(p->transport.type));
        else q_strlcpy(p->transport.type, net, sizeof(p->transport.type));
    }

    const char *thost = ql_get(ql, "host");
    if (thost && thost[0]) q_strlcpy(p->transport.host, thost, sizeof(p->transport.host));

    const char *tpath = ql_get(ql, "path");
    if (tpath && tpath[0]) q_strlcpy(p->transport.path, tpath, sizeof(p->transport.path));

    const char *svc = ql_get2(ql, "serviceName", "service_name");
    if (svc && svc[0]) q_strlcpy(p->transport.service_name, svc, sizeof(p->transport.service_name));

    const char *auth = ql_get(ql, "authority");
    if (auth && auth[0]) q_strlcpy(p->authority, auth, sizeof(p->authority));

    const char *mode = ql_get(ql, "mode");
    if (mode && mode[0]) q_strlcpy(p->transport_mode, mode, sizeof(p->transport_mode));

    const char *extra = ql_get(ql, "extra");
    if (extra && extra[0]) {
        free(p->xhttp_extra);
        p->xhttp_extra = q_strdup(extra);
    }

    const char *ed = ql_get2(ql, "ed", "max_early_data");
    if (ed && ed[0]) p->transport.max_early_data = atoi(ed);

    const char *eh = ql_get2(ql, "eh", "early_data_header_name");
    if (eh && eh[0]) q_strlcpy(p->transport.early_data_header_name, eh, sizeof(p->transport.early_data_header_name));

    normalize_ws_early_data_path(&p->transport);
}

static bool split_uri_parts(
    const char *uri,
    char **scheme_out,
    char **userinfo_out,
    char **hostport_out,
    char **query_out,
    char **frag_out)
{
    *scheme_out = NULL;
    *userinfo_out = NULL;
    *hostport_out = NULL;
    *query_out = NULL;
    *frag_out = NULL;

    const char *sep = strstr(uri, "://");
    if (!sep || sep == uri) return false;
    *scheme_out = q_strndup(uri, (size_t)(sep - uri));

    const char *rest = sep + 3;
    const char *hash = strchr(rest, '#');
    size_t main_len = hash ? (size_t)(hash - rest) : strlen(rest);
    if (hash && hash[1]) {
        *frag_out = pct_decode(hash + 1, strlen(hash + 1));
    }

    const char *qmark = memchr(rest, '?', main_len);
    size_t auth_len = qmark ? (size_t)(qmark - rest) : main_len;
    if (qmark) {
        size_t qlen = main_len - auth_len - 1;
        *query_out = q_strndup(qmark + 1, qlen);
    }

    const char *slash = memchr(rest, '/', auth_len);
    size_t hp_end = slash ? (size_t)(slash - rest) : auth_len;
    const char *at = NULL;
    for (size_t i = hp_end; i > 0; i--) {
        if (rest[i - 1] == '@') {
            at = rest + (i - 1);
            break;
        }
    }

    if (at) {
        *userinfo_out = pct_decode(rest, (size_t)(at - rest));
        *hostport_out = q_strndup(at + 1, hp_end - (size_t)(at + 1 - rest));
    } else {
        *userinfo_out = q_strdup("");
        *hostport_out = q_strndup(rest, hp_end);
    }

    return *scheme_out && *userinfo_out && *hostport_out;
}

static void assign_fallback_name(QProfile *p) {
    if (!p->name[0]) {
        if (p->server[0] && p->port > 0) {
            snprintf(p->name, sizeof(p->name), "%s %s:%d", qproto_short(p->proto), p->server, p->port);
        } else if (p->server[0]) {
            snprintf(p->name, sizeof(p->name), "%s %s", qproto_short(p->proto), p->server);
        } else {
            snprintf(p->name, sizeof(p->name), "%s Profile", qproto_short(p->proto));
        }
    }
}

static bool parse_vmess_json(const char *raw_b64, QProfile *p, char *out_err, size_t err_cap) {
    uint8_t *dec = NULL;
    size_t dlen = 0;
    if (!q_base64_decode(raw_b64, strlen(raw_b64), &dec, &dlen)) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid VMess base64 payload");
        return false;
    }
    QJsonVal *root = qj_parse((const char *)dec, dlen);
    free(dec);
    if (!root || root->type != QJSON_OBJECT) {
        qj_free(root);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid VMess JSON payload");
        return false;
    }

    p->proto = QPROTO_VMESS;
    q_strlcpy(p->name, qj_obj_get_str(root, "ps", ""), sizeof(p->name));
    q_strlcpy(p->server, qj_obj_get_str(root, "add", ""), sizeof(p->server));
    const QJsonVal *pv = qj_obj_get(root, "port");
    if (pv) {
        if (pv->type == QJSON_INT) p->port = (int)pv->u.integer;
        else if (pv->type == QJSON_STRING) p->port = atoi(pv->u.string);
        else if (pv->type == QJSON_DOUBLE) p->port = (int)pv->u.number;
    }
    q_strlcpy(p->uuid, qj_obj_get_str(root, "id", ""), sizeof(p->uuid));
    const QJsonVal *av = qj_obj_get(root, "aid");
    if (av) {
        if (av->type == QJSON_INT) p->alter_id = (int)av->u.integer;
        else if (av->type == QJSON_STRING) p->alter_id = atoi(av->u.string);
    }
    const char *scy = qj_obj_get_str(root, "scy", "");
    q_strlcpy(p->security, scy[0] ? scy : "auto", sizeof(p->security));

    const char *net = qj_obj_get_str(root, "net", "tcp");
    if (q_strieq(net, "h2")) q_strlcpy(p->transport.type, "http", sizeof(p->transport.type));
    else q_strlcpy(p->transport.type, net, sizeof(p->transport.type));

    q_strlcpy(p->transport.host, qj_obj_get_str(root, "host", ""), sizeof(p->transport.host));
    const char *path = qj_obj_get_str(root, "path", "");
    if (q_strieq(p->transport.type, "grpc")) {
        q_strlcpy(p->transport.service_name, path, sizeof(p->transport.service_name));
    } else {
        q_strlcpy(p->transport.path, path, sizeof(p->transport.path));
    }
    normalize_ws_early_data_path(&p->transport);

    const char *tls = qj_obj_get_str(root, "tls", "");
    if (q_strieq(tls, "tls") || q_strieq(tls, "1") || q_strieq(tls, "true")) {
        p->tls.enabled = true;
    }
    const char *sni = qj_obj_get_str(root, "sni", "");
    if (sni[0]) q_strlcpy(p->tls.server_name, sni, sizeof(p->tls.server_name));
    else if (p->transport.host[0] && p->tls.enabled) q_strlcpy(p->tls.server_name, p->transport.host, sizeof(p->tls.server_name));

    const char *fp = qj_obj_get_str(root, "fp", "");
    if (fp[0]) {
        p->tls.utls_enabled = true;
        q_strlcpy(p->tls.utls_fingerprint, fp, sizeof(p->tls.utls_fingerprint));
    }
    const char *alpn = qj_obj_get_str(root, "alpn", "");
    if (alpn[0]) q_strlcpy(p->tls.alpn, alpn, sizeof(p->tls.alpn));
    const QJsonVal *insec = qj_obj_get(root, "allowInsecure");
    if (insec) {
        if (insec->type == QJSON_BOOL) p->tls.insecure = insec->u.boolean;
        else if (insec->type == QJSON_INT) p->tls.insecure = insec->u.integer != 0;
        else if (insec->type == QJSON_STRING) p->tls.insecure = parse_truthy(insec->u.string);
    }

    qj_free(root);
    if (!p->server[0] || p->port <= 0 || !p->uuid[0]) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Incomplete VMess JSON fields");
        return false;
    }
    assign_fallback_name(p);
    return true;
}

static bool parse_ss_uri(const char *uri, QProfile *p, char *out_err, size_t err_cap) {
    const char *rest = uri + 5;
    const char *hash = strchr(rest, '#');
    size_t main_len = hash ? (size_t)(hash - rest) : strlen(rest);
    if (hash && hash[1]) {
        char *nm = pct_decode(hash + 1, strlen(hash + 1));
        if (nm) { q_strlcpy(p->name, nm, sizeof(p->name)); free(nm); }
    }

    const char *qmark = memchr(rest, '?', main_len);
    size_t auth_len = qmark ? (size_t)(qmark - rest) : main_len;

    if (qmark) {
        QueryList ql;
        char *qs = q_strndup(qmark + 1, main_len - auth_len - 1);
        ql_parse(&ql, qs);
        free(qs);
        const char *plug = ql_get(&ql, "plugin");
        if (plug && plug[0]) {
            const char *semi = strchr(plug, ';');
            if (semi) {
                char *pname = q_strndup(plug, (size_t)(semi - plug));
                if (pname) {
                    if (q_strieq(pname, "simple-obfs")) q_strlcpy(p->plugin, "obfs-local", sizeof(p->plugin));
                    else q_strlcpy(p->plugin, pname, sizeof(p->plugin));
                    free(pname);
                }
                q_strlcpy(p->plugin_opts, semi + 1, sizeof(p->plugin_opts));
            } else {
                q_strlcpy(p->plugin, plug, sizeof(p->plugin));
            }
        }
        ql_free(&ql);
    }

    const char *slash = memchr(rest, '/', auth_len);
    size_t hp_end = slash ? (size_t)(slash - rest) : auth_len;
    const char *at = memchr(rest, '@', hp_end);

    p->proto = QPROTO_SS;
    if (at) {
        char *ui = q_strndup(rest, (size_t)(at - rest));
        char *hp = q_strndup(at + 1, hp_end - (size_t)(at + 1 - rest));
        if (!ui || !hp || !parse_host_port(hp, p->server, sizeof(p->server), &p->port, 0)) {
            free(ui);
            free(hp);
            if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid Shadowsocks server:port");
            return false;
        }
        free(hp);

        if (strchr(ui, ':')) {
            char *dec_ui = pct_decode(ui, strlen(ui));
            const char *colon = dec_ui ? strchr(dec_ui, ':') : NULL;
            if (colon) {
                char *m = q_strndup(dec_ui, (size_t)(colon - dec_ui));
                if (m) { q_strlcpy(p->method, m, sizeof(p->method)); free(m); }
                q_strlcpy(p->password, colon + 1, sizeof(p->password));
            }
            free(dec_ui);
        } else {
            uint8_t *dec = NULL;
            size_t dlen = 0;
            if (q_base64_decode(ui, strlen(ui), &dec, &dlen)) {
                char *tmp = q_strndup((const char *)dec, dlen);
                const char *colon = tmp ? strchr(tmp, ':') : NULL;
                if (colon) {
                    char *m = q_strndup(tmp, (size_t)(colon - tmp));
                    if (m) { q_strlcpy(p->method, m, sizeof(p->method)); free(m); }
                    q_strlcpy(p->password, colon + 1, sizeof(p->password));
                }
                free(tmp);
                free(dec);
            }
        }
        free(ui);
    } else {
        char *b64 = q_strndup(rest, hp_end);
        uint8_t *dec = NULL;
        size_t dlen = 0;
        if (!b64 || !q_base64_decode(b64, strlen(b64), &dec, &dlen)) {
            free(b64);
            if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid legacy Shadowsocks base64");
            return false;
        }
        free(b64);
        char *full = q_strndup((const char *)dec, dlen);
        free(dec);
        const char *dat = full ? strrchr(full, '@') : NULL;
        const char *colon = full ? strchr(full, ':') : NULL;
        if (!dat || !colon || colon > dat ||
            !parse_host_port(dat + 1, p->server, sizeof(p->server), &p->port, 0)) {
            free(full);
            if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid legacy Shadowsocks payload");
            return false;
        }
        char *m = q_strndup(full, (size_t)(colon - full));
        char *pw = q_strndup(colon + 1, (size_t)(dat - (colon + 1)));
        if (m) { q_strlcpy(p->method, m, sizeof(p->method)); free(m); }
        if (pw) { q_strlcpy(p->password, pw, sizeof(p->password)); free(pw); }
        free(full);
    }

    if (!p->method[0] || !p->server[0] || p->port <= 0) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Incomplete Shadowsocks URI");
        return false;
    }
    assign_fallback_name(p);
    return true;
}

static int first_port_from_mport(const char *mport) {
    if (!mport || !*mport) return 443;
    int p = atoi(mport);
    return (p > 0 && p <= 65535) ? p : 443;
}

bool qlink_parse_single(const char *uri_in, QProfile *out, char *out_err, size_t err_cap) {
    if (!uri_in || !out) return false;
    qprofile_init(out);

    char *uri = q_strdup(uri_in);
    if (!uri) return false;
    q_trim_inplace(uri);
    if (!uri[0]) {
        free(uri);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Empty URI");
        return false;
    }

    /* Check for Persian Obfuscation (SMS anti-censorship) */
    if (qpersian_is_obfuscated(uri)) {
        char dec[8192] = "";
        char dec_err[128] = "";
        if (qpersian_obfs_decode(uri, dec, sizeof(dec), dec_err, sizeof(dec_err))) {
            free(uri);
            uri = q_strdup(dec);
            if (!uri) return false;
            q_trim_inplace(uri);
        } else if (out_err && err_cap) {
            snprintf(out_err, err_cap, "Persian obfuscated decode failed: %s", dec_err);
        }
    }

    /* Check for qarch:// deep-link */
    if (q_starts_with_ci(uri, "qarch://")) {
        char ddata[8192] = "";
        if (qarch_parse_deep_link(uri, ddata, sizeof(ddata))) {
            free(uri);
            uri = q_strdup(ddata);
            if (!uri) return false;
            q_trim_inplace(uri);
            if (qpersian_is_obfuscated(uri)) {
                char dec[8192] = "";
                if (qpersian_obfs_decode(uri, dec, sizeof(dec), NULL, 0)) {
                    free(uri);
                    uri = q_strdup(dec);
                    if (!uri) return false;
                    q_trim_inplace(uri);
                }
            }
        }
    }

    if (q_starts_with_ci(uri, "vmess://")) {
        const char *after = uri + 8;
        if (!strchr(after, '@')) {
            char *raw = q_strdup(after);
            char *hash = raw ? strchr(raw, '#') : NULL;
            if (hash) {
                char *nm = pct_decode(hash + 1, strlen(hash + 1));
                if (nm) { q_strlcpy(out->name, nm, sizeof(out->name)); free(nm); }
                *hash = '\0';
            }
            bool ok = parse_vmess_json(raw ? raw : "", out, out_err, err_cap);
            free(raw);
            free(uri);
            return ok;
        }
    }

    if (q_starts_with_ci(uri, "ss://")) {
        bool ok = parse_ss_uri(uri, out, out_err, err_cap);
        free(uri);
        return ok;
    }

    char *scheme = NULL, *ui = NULL, *hp = NULL, *q = NULL, *frag = NULL;
    if (!split_uri_parts(uri, &scheme, &ui, &hp, &q, &frag)) {
        free(scheme); free(ui); free(hp); free(q); free(frag); free(uri);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Malformed proxy URI");
        return false;
    }

    QueryList ql;
    ql_parse(&ql, q);
    if (frag && frag[0]) q_strlcpy(out->name, frag, sizeof(out->name));

    bool ok = false;
    if (q_strieq(scheme, "vless")) {
        out->proto = QPROTO_VLESS;
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, 443)) {
            q_strlcpy(out->uuid, ui, sizeof(out->uuid));
            const char *enc = ql_get(&ql, "encryption");
            if (enc && enc[0] && !q_strieq(enc, "none")) {
                free(out->vless_encryption);
                out->vless_encryption = q_strdup(enc);
                if (out->vless_encryption) q_trim_inplace(out->vless_encryption);
            }
            const char *flow = ql_get(&ql, "flow");
            if (flow && flow[0]) q_strlcpy(out->flow, flow, sizeof(out->flow));
            const char *pe = ql_get2(&ql, "packetEncoding", "packet_encoding");
            if (pe && pe[0]) q_strlcpy(out->packet_encoding, pe, sizeof(out->packet_encoding));
            apply_common_tls_and_transport(out, &ql, false);
            ok = out->uuid[0] != '\0';
        }
    } else if (q_strieq(scheme, "vmess")) {
        out->proto = QPROTO_VMESS;
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, 443)) {
            q_strlcpy(out->uuid, ui, sizeof(out->uuid));
            const char *enc = ql_get(&ql, "encryption");
            q_strlcpy(out->security, (enc && enc[0]) ? enc : "auto", sizeof(out->security));
            const char *aid = ql_get2(&ql, "alterId", "aid");
            if (aid && aid[0]) out->alter_id = atoi(aid);
            apply_common_tls_and_transport(out, &ql, false);
            ok = out->uuid[0] != '\0';
        }
    } else if (q_strieq(scheme, "trojan")) {
        out->proto = QPROTO_TROJAN;
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, 443)) {
            q_strlcpy(out->password, ui, sizeof(out->password));
            apply_common_tls_and_transport(out, &ql, true);
            ok = out->password[0] != '\0';
        }
    } else if (q_strieq(scheme, "hy2") || q_strieq(scheme, "hysteria2")) {
        out->proto = QPROTO_HYSTERIA2;
        const char *mport = ql_get(&ql, "mport");
        int def_p = first_port_from_mport(mport);
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, def_p)) {
            q_strlcpy(out->password, ui[0] ? ui : (ql_get(&ql, "auth") ? ql_get(&ql, "auth") : ""), sizeof(out->password));
            if (mport && mport[0]) q_strlcpy(out->server_ports, mport, sizeof(out->server_ports));
            const char *obfs = ql_get(&ql, "obfs");
            if (obfs && obfs[0] && !q_strieq(obfs, "none")) q_strlcpy(out->obfs_type, obfs, sizeof(out->obfs_type));
            const char *opw = ql_get2(&ql, "obfs-password", "obfs_password");
            if (opw && opw[0]) q_strlcpy(out->obfs_password, opw, sizeof(out->obfs_password));
            const char *up = ql_get2(&ql, "upmbps", "up");
            const char *dn = ql_get2(&ql, "downmbps", "down");
            if (up && up[0]) out->up_mbps = parse_bandwidth_mbps(up);
            if (dn && dn[0]) out->down_mbps = parse_bandwidth_mbps(dn);
            apply_common_tls_and_transport(out, &ql, true);
            ok = true;
        }
    } else if (q_strieq(scheme, "hysteria")) {
        out->proto = QPROTO_HYSTERIA;
        const char *mport = ql_get(&ql, "mport");
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, first_port_from_mport(mport))) {
            const char *auth = ql_get(&ql, "auth");
            q_strlcpy(out->auth_str, (auth && auth[0]) ? auth : ui, sizeof(out->auth_str));
            if (mport && mport[0]) q_strlcpy(out->server_ports, mport, sizeof(out->server_ports));
            const char *pr = ql_get(&ql, "protocol");
            q_strlcpy(out->hy_protocol, (pr && pr[0]) ? pr : "udp", sizeof(out->hy_protocol));
            const char *obfs = ql_get(&ql, "obfs");
            const char *obfsp = ql_get2(&ql, "obfsParam", "obfs_password");
            if (obfs && obfs[0] && !q_strieq(obfs, "none")) q_strlcpy(out->obfs_type, obfs, sizeof(out->obfs_type));
            if (obfsp && obfsp[0]) q_strlcpy(out->obfs_password, obfsp, sizeof(out->obfs_password));
            const char *up = ql_get2(&ql, "upmbps", "up");
            const char *dn = ql_get2(&ql, "downmbps", "down");
            if (up && up[0]) out->up_mbps = parse_bandwidth_mbps(up);
            if (dn && dn[0]) out->down_mbps = parse_bandwidth_mbps(dn);
            apply_common_tls_and_transport(out, &ql, true);
            ok = true;
        }
    } else if (q_strieq(scheme, "tuic")) {
        out->proto = QPROTO_TUIC;
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, 443)) {
            const char *colon = strchr(ui, ':');
            if (colon) {
                char *u = q_strndup(ui, (size_t)(colon - ui));
                if (u) { q_strlcpy(out->uuid, u, sizeof(out->uuid)); free(u); }
                q_strlcpy(out->password, colon + 1, sizeof(out->password));
            } else {
                q_strlcpy(out->uuid, ui, sizeof(out->uuid));
            }
            const char *cc = ql_get(&ql, "congestion_control");
            q_strlcpy(out->congestion_control, (cc && cc[0]) ? cc : "bbr", sizeof(out->congestion_control));
            const char *urm = ql_get(&ql, "udp_relay_mode");
            q_strlcpy(out->udp_relay_mode, (urm && urm[0]) ? urm : "native", sizeof(out->udp_relay_mode));
            if (parse_truthy(ql_get2(&ql, "zero_rtt_handshake", "zero_rtt"))) out->zero_rtt = true;
            apply_common_tls_and_transport(out, &ql, true);
            if (!out->tls.alpn[0]) q_strlcpy(out->tls.alpn, "h3", sizeof(out->tls.alpn));
            ok = out->uuid[0] != '\0';
        }
    } else if (q_strieq(scheme, "socks") || q_strieq(scheme, "socks5") || q_strieq(scheme, "socks4")) {
        out->proto = QPROTO_SOCKS;
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, 1080)) {
            if (ui[0]) {
                const char *colon = strchr(ui, ':');
                if (colon) {
                    char *u = q_strndup(ui, (size_t)(colon - ui));
                    if (u) { q_strlcpy(out->username, u, sizeof(out->username)); free(u); }
                    q_strlcpy(out->password, colon + 1, sizeof(out->password));
                } else {
                    uint8_t *dec = NULL; size_t dlen = 0;
                    if (q_base64_decode(ui, strlen(ui), &dec, &dlen)) {
                        char *tmp = q_strndup((const char *)dec, dlen);
                        const char *dc = tmp ? strchr(tmp, ':') : NULL;
                        if (dc) {
                            char *u = q_strndup(tmp, (size_t)(dc - tmp));
                            if (u) { q_strlcpy(out->username, u, sizeof(out->username)); free(u); }
                            q_strlcpy(out->password, dc + 1, sizeof(out->password));
                        }
                        free(tmp);
                        free(dec);
                    }
                }
            }
            ok = true;
        }
    } else if (q_strieq(scheme, "http") || q_strieq(scheme, "https")) {
        out->proto = QPROTO_HTTP;
        bool tls_def = q_strieq(scheme, "https");
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, tls_def ? 443 : 8080)) {
            if (ui[0]) {
                const char *colon = strchr(ui, ':');
                if (colon) {
                    char *u = q_strndup(ui, (size_t)(colon - ui));
                    if (u) { q_strlcpy(out->username, u, sizeof(out->username)); free(u); }
                    q_strlcpy(out->password, colon + 1, sizeof(out->password));
                } else {
                    q_strlcpy(out->username, ui, sizeof(out->username));
                }
            }
            apply_common_tls_and_transport(out, &ql, tls_def);
            ok = true;
        }
    } else if (q_strieq(scheme, "anytls")) {
        out->proto = QPROTO_ANYTLS;
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, 443)) {
            q_strlcpy(out->password, ui, sizeof(out->password));
            const char *ci = ql_get(&ql, "idle_session_check_interval");
            const char *it = ql_get(&ql, "idle_session_timeout");
            const char *ms = ql_get(&ql, "min_idle_session");
            if (ci && ci[0]) q_strlcpy(out->idle_session_check_interval, ci, sizeof(out->idle_session_check_interval));
            if (it && it[0]) q_strlcpy(out->idle_session_timeout, it, sizeof(out->idle_session_timeout));
            if (ms && ms[0]) out->min_idle_session = atoi(ms);
            apply_common_tls_and_transport(out, &ql, true);
            ok = out->password[0] != '\0';
        }
    } else if (q_strieq(scheme, "wg") || q_strieq(scheme, "wireguard")) {
        out->proto = QPROTO_WIREGUARD;
        if (parse_host_port(hp, out->server, sizeof(out->server), &out->port, 51820)) {
            const char *priv = ui[0] ? ui : ql_get2(&ql, "privatekey", "private_key");
            if (priv && priv[0]) q_strlcpy(out->wg_private_key, priv, sizeof(out->wg_private_key));
            const char *pub = ql_get2(&ql, "publickey", "public_key");
            if (!pub || !pub[0]) pub = ql_get2(&ql, "pbk", "pk");
            if (pub && pub[0]) q_strlcpy(out->wg_peer_public_key, pub, sizeof(out->wg_peer_public_key));
            const char *psk = ql_get2(&ql, "presharedkey", "preshared_key");
            if (!psk || !psk[0]) psk = ql_get(&ql, "psk");
            if (psk && psk[0]) q_strlcpy(out->wg_preshared_key, psk, sizeof(out->wg_preshared_key));
            const char *addr = ql_get2(&ql, "address", "local_address");
            if (!addr || !addr[0]) addr = ql_get(&ql, "ip");
            q_strlcpy(out->wg_local_address, (addr && addr[0]) ? addr : "10.0.0.2/32", sizeof(out->wg_local_address));
            const char *res = ql_get(&ql, "reserved");
            if (res && res[0]) q_strlcpy(out->wg_reserved, res, sizeof(out->wg_reserved));
            const char *mtu = ql_get(&ql, "mtu");
            out->wg_mtu = (mtu && mtu[0]) ? atoi(mtu) : 1408;
            const char *ka = ql_get2(&ql, "keepalive", "persistent_keepalive");
            if (ka && ka[0]) out->wg_keepalive = atoi(ka);
            ok = out->wg_private_key[0] && out->wg_peer_public_key[0];
        }
    } else {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Unsupported scheme: %s", scheme);
    }

    if (ok) {
        assign_fallback_name(out);
    } else if (out_err && err_cap && !out_err[0]) {
        snprintf(out_err, err_cap, "Failed to parse %s link", scheme ? scheme : "proxy");
    }

    ql_free(&ql);
    free(scheme);
    free(ui);
    free(hp);
    free(q);
    free(frag);
    free(uri);
    return ok;
}

static bool append_profile_item(QProfile **arr, int *cnt, int *cap, const QProfile *src, const char *group_id) {
    if (*cnt >= *cap) {
        int nc = *cap ? (*cap * 2) : 16;
        QProfile *na = (QProfile *)realloc(*arr, (size_t)nc * sizeof(QProfile));
        if (!na) return false;
        *arr = na;
        *cap = nc;
    }
    QProfile *dst = &(*arr)[*cnt];
    qprofile_init(dst);
    if (!qprofile_copy(dst, src)) {
        qprofile_free(dst);
        return false;
    }
    q_gen_uuid(dst->id, sizeof(dst->id));
    if (group_id && group_id[0]) q_strlcpy(dst->group_id, group_id, sizeof(dst->group_id));
    (*cnt)++;
    return true;
}

static int parse_wireguard_ini(const char *text, const char *group_id, QProfile **arr, int *cnt, int *cap) {
    QProfile cur;
    qprofile_init(&cur);
    cur.proto = QPROTO_WIREGUARD;
    cur.wg_mtu = 1408;
    bool in_iface = false, in_peer = false;
    int added = 0;

    char *copy = q_strdup(text);
    if (!copy) return 0;
    char *line = copy;
    while (line && *line) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) {
            *nl = '\0';
            nl++;
            while (*nl == '\r' || *nl == '\n') nl++;
        }
        q_trim_inplace(line);
        if (line[0] == '#' || line[0] == ';') {
            if (!cur.name[0] && line[1]) {
                char *nm = q_trim_inplace(line + 1);
                if (nm[0]) q_strlcpy(cur.name, nm, sizeof(cur.name));
            }
        } else if (q_strieq(line, "[Interface]")) {
            if (in_peer && cur.server[0] && cur.wg_private_key[0] && cur.wg_peer_public_key[0]) {
                assign_fallback_name(&cur);
                if (append_profile_item(arr, cnt, cap, &cur, group_id)) added++;
                qprofile_free(&cur);
                qprofile_init(&cur);
                cur.proto = QPROTO_WIREGUARD;
                cur.wg_mtu = 1408;
            }
            in_iface = true;
            in_peer = false;
        } else if (q_strieq(line, "[Peer]")) {
            in_iface = false;
            in_peer = true;
        } else {
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = '\0';
                char *k = q_trim_inplace(line);
                char *v = q_trim_inplace(eq + 1);
                if (in_iface) {
                    if (q_strieq(k, "PrivateKey")) q_strlcpy(cur.wg_private_key, v, sizeof(cur.wg_private_key));
                    else if (q_strieq(k, "Address")) q_strlcpy(cur.wg_local_address, v, sizeof(cur.wg_local_address));
                    else if (q_strieq(k, "MTU")) cur.wg_mtu = atoi(v);
                } else if (in_peer) {
                    if (q_strieq(k, "PublicKey")) q_strlcpy(cur.wg_peer_public_key, v, sizeof(cur.wg_peer_public_key));
                    else if (q_strieq(k, "PresharedKey")) q_strlcpy(cur.wg_preshared_key, v, sizeof(cur.wg_preshared_key));
                    else if (q_strieq(k, "Endpoint")) parse_host_port(v, cur.server, sizeof(cur.server), &cur.port, 51820);
                    else if (q_strieq(k, "PersistentKeepalive")) cur.wg_keepalive = atoi(v);
                    else if (q_strieq(k, "Reserved")) q_strlcpy(cur.wg_reserved, v, sizeof(cur.wg_reserved));
                }
            }
        }
        line = nl;
    }

    if (cur.server[0] && cur.wg_private_key[0] && cur.wg_peer_public_key[0]) {
        assign_fallback_name(&cur);
        if (append_profile_item(arr, cnt, cap, &cur, group_id)) added++;
    }
    qprofile_free(&cur);
    free(copy);
    return added;
}

static void extract_singbox_tls_transport(const QJsonVal *obj, QProfile *p) {
    const QJsonVal *tls = qj_obj_get(obj, "tls");
    if (tls && tls->type == QJSON_OBJECT) {
        p->tls.enabled = qj_obj_get_bool(tls, "enabled", false);
        q_strlcpy(p->tls.server_name, qj_obj_get_str(tls, "server_name", ""), sizeof(p->tls.server_name));
        p->tls.insecure = qj_obj_get_bool(tls, "insecure", false);
        p->tls.disable_sni = qj_obj_get_bool(tls, "disable_sni", false);
        const QJsonVal *alpn = qj_obj_get(tls, "alpn");
        if (alpn && alpn->type == QJSON_ARRAY) {
            QBuf ab; qbuf_init(&ab);
            for (size_t i = 0; i < alpn->u.arr.count; i++) {
                if (i > 0) qbuf_append_byte(&ab, ',');
                qbuf_append_cstr(&ab, qj_as_str(alpn->u.arr.items[i], ""));
            }
            char *s = qbuf_detach(&ab, NULL);
            if (s) { q_strlcpy(p->tls.alpn, s, sizeof(p->tls.alpn)); free(s); }
        }
        const QJsonVal *utls = qj_obj_get(tls, "utls");
        if (utls && utls->type == QJSON_OBJECT) {
            p->tls.utls_enabled = qj_obj_get_bool(utls, "enabled", false);
            q_strlcpy(p->tls.utls_fingerprint, qj_obj_get_str(utls, "fingerprint", ""), sizeof(p->tls.utls_fingerprint));
        }
        const QJsonVal *rl = qj_obj_get(tls, "reality");
        if (rl && rl->type == QJSON_OBJECT) {
            p->tls.reality_enabled = qj_obj_get_bool(rl, "enabled", false);
            q_strlcpy(p->tls.reality_public_key, qj_obj_get_str(rl, "public_key", ""), sizeof(p->tls.reality_public_key));
            q_strlcpy(p->tls.reality_short_id, qj_obj_get_str(rl, "short_id", ""), sizeof(p->tls.reality_short_id));
        }
    }

    const QJsonVal *tr = qj_obj_get(obj, "transport");
    if (tr && tr->type == QJSON_OBJECT) {
        q_strlcpy(p->transport.type, qj_obj_get_str(tr, "type", ""), sizeof(p->transport.type));
        q_strlcpy(p->transport.path, qj_obj_get_str(tr, "path", ""), sizeof(p->transport.path));
        q_strlcpy(p->transport.service_name, qj_obj_get_str(tr, "service_name", ""), sizeof(p->transport.service_name));
        p->transport.max_early_data = (int)qj_obj_get_int(tr, "max_early_data", 0);
        q_strlcpy(p->transport.early_data_header_name, qj_obj_get_str(tr, "early_data_header_name", ""), sizeof(p->transport.early_data_header_name));
        const QJsonVal *hdr = qj_obj_get(tr, "headers");
        if (hdr && hdr->type == QJSON_OBJECT) {
            q_strlcpy(p->transport.host, qj_obj_get_str(hdr, "Host", ""), sizeof(p->transport.host));
        }
        if (!p->transport.host[0]) {
            const QJsonVal *h = qj_obj_get(tr, "host");
            if (h && h->type == QJSON_STRING) q_strlcpy(p->transport.host, h->u.string, sizeof(p->transport.host));
            else if (h && h->type == QJSON_ARRAY && h->u.arr.count > 0) {
                q_strlcpy(p->transport.host, qj_as_str(h->u.arr.items[0], ""), sizeof(p->transport.host));
            }
        }
    }
}

static bool convert_singbox_item(const QJsonVal *item, bool is_endpoint, QProfile *p) {
    if (!item || item->type != QJSON_OBJECT) return false;
    const char *type = qj_obj_get_str(item, "type", "");
    if (!type[0]) return false;

    if (!is_endpoint && (q_strieq(type, "direct") || q_strieq(type, "block") || q_strieq(type, "dns") ||
        q_strieq(type, "selector") || q_strieq(type, "urltest"))) {
        return false;
    }

    qprofile_init(p);
    q_strlcpy(p->name, qj_obj_get_str(item, "tag", ""), sizeof(p->name));

    if (q_strieq(type, "wireguard")) {
        p->proto = QPROTO_WIREGUARD;
        q_strlcpy(p->wg_private_key, qj_obj_get_str(item, "private_key", ""), sizeof(p->wg_private_key));
        p->wg_mtu = (int)qj_obj_get_int(item, "mtu", 1408);
        const QJsonVal *addr = qj_obj_get(item, is_endpoint ? "address" : "local_address");
        if (addr && addr->type == QJSON_ARRAY) {
            QBuf ab; qbuf_init(&ab);
            for (size_t i = 0; i < addr->u.arr.count; i++) {
                if (i > 0) qbuf_append_byte(&ab, ',');
                qbuf_append_cstr(&ab, qj_as_str(addr->u.arr.items[i], ""));
            }
            char *s = qbuf_detach(&ab, NULL);
            if (s) { q_strlcpy(p->wg_local_address, s, sizeof(p->wg_local_address)); free(s); }
        }
        const QJsonVal *peers = qj_obj_get(item, "peers");
        const QJsonVal *peer = (peers && peers->type == QJSON_ARRAY && peers->u.arr.count > 0) ? peers->u.arr.items[0] : item;
        q_strlcpy(p->server, qj_obj_get_str(peer, is_endpoint ? "address" : "server", ""), sizeof(p->server));
        p->port = (int)qj_obj_get_int(peer, is_endpoint ? "port" : "server_port", 51820);
        q_strlcpy(p->wg_peer_public_key, qj_obj_get_str(peer, "public_key", ""), sizeof(p->wg_peer_public_key));
        q_strlcpy(p->wg_preshared_key, qj_obj_get_str(peer, "pre_shared_key", ""), sizeof(p->wg_preshared_key));
        p->wg_keepalive = (int)qj_obj_get_int(peer, "persistent_keepalive_interval", 0);
        const QJsonVal *res = qj_obj_get(peer, "reserved");
        if (res && res->type == QJSON_ARRAY && res->u.arr.count == 3) {
            snprintf(p->wg_reserved, sizeof(p->wg_reserved), "%lld,%lld,%lld",
                (long long)qj_as_int(res->u.arr.items[0], 0),
                (long long)qj_as_int(res->u.arr.items[1], 0),
                (long long)qj_as_int(res->u.arr.items[2], 0));
        }
        assign_fallback_name(p);
        return p->server[0] && p->wg_private_key[0] && p->wg_peer_public_key[0];
    }

    q_strlcpy(p->server, qj_obj_get_str(item, "server", ""), sizeof(p->server));
    p->port = (int)qj_obj_get_int(item, "server_port", 0);
    extract_singbox_tls_transport(item, p);

    if (q_strieq(type, "vless")) {
        p->proto = QPROTO_VLESS;
        q_strlcpy(p->uuid, qj_obj_get_str(item, "uuid", ""), sizeof(p->uuid));
        q_strlcpy(p->flow, qj_obj_get_str(item, "flow", ""), sizeof(p->flow));
        q_strlcpy(p->packet_encoding, qj_obj_get_str(item, "packet_encoding", ""), sizeof(p->packet_encoding));
    } else if (q_strieq(type, "vmess")) {
        p->proto = QPROTO_VMESS;
        q_strlcpy(p->uuid, qj_obj_get_str(item, "uuid", ""), sizeof(p->uuid));
        q_strlcpy(p->security, qj_obj_get_str(item, "security", "auto"), sizeof(p->security));
        p->alter_id = (int)qj_obj_get_int(item, "alter_id", 0);
    } else if (q_strieq(type, "trojan")) {
        p->proto = QPROTO_TROJAN;
        q_strlcpy(p->password, qj_obj_get_str(item, "password", ""), sizeof(p->password));
    } else if (q_strieq(type, "shadowsocks")) {
        p->proto = QPROTO_SS;
        q_strlcpy(p->method, qj_obj_get_str(item, "method", ""), sizeof(p->method));
        q_strlcpy(p->password, qj_obj_get_str(item, "password", ""), sizeof(p->password));
        q_strlcpy(p->plugin, qj_obj_get_str(item, "plugin", ""), sizeof(p->plugin));
        q_strlcpy(p->plugin_opts, qj_obj_get_str(item, "plugin_opts", ""), sizeof(p->plugin_opts));
    } else if (q_strieq(type, "hysteria2")) {
        p->proto = QPROTO_HYSTERIA2;
        q_strlcpy(p->password, qj_obj_get_str(item, "password", ""), sizeof(p->password));
        p->up_mbps = (int)qj_obj_get_int(item, "up_mbps", 0);
        p->down_mbps = (int)qj_obj_get_int(item, "down_mbps", 0);
        const QJsonVal *obfs = qj_obj_get(item, "obfs");
        if (obfs && obfs->type == QJSON_OBJECT) {
            q_strlcpy(p->obfs_type, qj_obj_get_str(obfs, "type", ""), sizeof(p->obfs_type));
            q_strlcpy(p->obfs_password, qj_obj_get_str(obfs, "password", ""), sizeof(p->obfs_password));
        }
    } else if (q_strieq(type, "tuic")) {
        p->proto = QPROTO_TUIC;
        q_strlcpy(p->uuid, qj_obj_get_str(item, "uuid", ""), sizeof(p->uuid));
        q_strlcpy(p->password, qj_obj_get_str(item, "password", ""), sizeof(p->password));
        q_strlcpy(p->congestion_control, qj_obj_get_str(item, "congestion_control", "bbr"), sizeof(p->congestion_control));
        q_strlcpy(p->udp_relay_mode, qj_obj_get_str(item, "udp_relay_mode", "native"), sizeof(p->udp_relay_mode));
        p->zero_rtt = qj_obj_get_bool(item, "zero_rtt_handshake", false);
    } else if (q_strieq(type, "socks")) {
        p->proto = QPROTO_SOCKS;
        q_strlcpy(p->username, qj_obj_get_str(item, "username", ""), sizeof(p->username));
        q_strlcpy(p->password, qj_obj_get_str(item, "password", ""), sizeof(p->password));
    } else if (q_strieq(type, "http")) {
        p->proto = QPROTO_HTTP;
        q_strlcpy(p->username, qj_obj_get_str(item, "username", ""), sizeof(p->username));
        q_strlcpy(p->password, qj_obj_get_str(item, "password", ""), sizeof(p->password));
    } else if (q_strieq(type, "anytls")) {
        p->proto = QPROTO_ANYTLS;
        q_strlcpy(p->password, qj_obj_get_str(item, "password", ""), sizeof(p->password));
        q_strlcpy(p->idle_session_check_interval, qj_obj_get_str(item, "idle_session_check_interval", ""), sizeof(p->idle_session_check_interval));
        q_strlcpy(p->idle_session_timeout, qj_obj_get_str(item, "idle_session_timeout", ""), sizeof(p->idle_session_timeout));
        p->min_idle_session = (int)qj_obj_get_int(item, "min_idle_session", 0);
    } else {
        p->proto = QPROTO_CUSTOM;
        p->custom_json = qj_stringify(item, true);
    }

    assign_fallback_name(p);
    return true;
}

static void extract_xray_stream_settings(const QJsonVal *st, QProfile *p) {
    if (!st || st->type != QJSON_OBJECT) return;
    const char *net = qj_obj_get_str(st, "network", "");
    if (!net[0]) net = qj_obj_get_str(st, "method", "");
    if (net[0]) {
        if (q_strieq(net, "raw") || q_strieq(net, "tcp")) q_strlcpy(p->transport.type, "tcp", sizeof(p->transport.type));
        else if (q_strieq(net, "splithttp")) q_strlcpy(p->transport.type, "xhttp", sizeof(p->transport.type));
        else if (q_strieq(net, "websocket")) q_strlcpy(p->transport.type, "ws", sizeof(p->transport.type));
        else if (q_strieq(net, "mkcp")) q_strlcpy(p->transport.type, "kcp", sizeof(p->transport.type));
        else q_strlcpy(p->transport.type, net, sizeof(p->transport.type));
    }

    const char *sec = qj_obj_get_str(st, "security", "");
    if (q_strieq(sec, "reality")) {
        p->tls.enabled = true;
        p->tls.reality_enabled = true;
        const QJsonVal *rl = qj_obj_get(st, "realitySettings");
        if (rl && rl->type == QJSON_OBJECT) {
            q_strlcpy(p->tls.server_name, qj_obj_get_str(rl, "serverName", ""), sizeof(p->tls.server_name));
            const char *fp = qj_obj_get_str(rl, "fingerprint", "");
            if (fp[0]) { p->tls.utls_enabled = true; q_strlcpy(p->tls.utls_fingerprint, fp, sizeof(p->tls.utls_fingerprint)); }
            const char *pw = qj_obj_get_str(rl, "password", "");
            if (!pw[0]) pw = qj_obj_get_str(rl, "publicKey", "");
            q_strlcpy(p->tls.reality_public_key, pw, sizeof(p->tls.reality_public_key));
            q_strlcpy(p->tls.reality_short_id, qj_obj_get_str(rl, "shortId", ""), sizeof(p->tls.reality_short_id));
            q_strlcpy(p->spider_x, qj_obj_get_str(rl, "spiderX", ""), sizeof(p->spider_x));
            const char *pqv = qj_obj_get_str(rl, "mldsa65Verify", "");
            if (pqv[0]) { free(p->reality_pqv); p->reality_pqv = q_strdup(pqv); }
        }
    } else if (q_strieq(sec, "tls")) {
        p->tls.enabled = true;
        const QJsonVal *tls = qj_obj_get(st, "tlsSettings");
        if (tls && tls->type == QJSON_OBJECT) {
            q_strlcpy(p->tls.server_name, qj_obj_get_str(tls, "serverName", ""), sizeof(p->tls.server_name));
            p->tls.insecure = qj_obj_get_bool(tls, "allowInsecure", false);
            const char *fp = qj_obj_get_str(tls, "fingerprint", "");
            if (fp[0]) { p->tls.utls_enabled = true; q_strlcpy(p->tls.utls_fingerprint, fp, sizeof(p->tls.utls_fingerprint)); }
            const QJsonVal *alpn = qj_obj_get(tls, "alpn");
            if (alpn && alpn->type == QJSON_ARRAY) {
                QBuf ab; qbuf_init(&ab);
                for (size_t i = 0; i < alpn->u.arr.count; i++) {
                    if (i > 0) qbuf_append_byte(&ab, ',');
                    qbuf_append_cstr(&ab, qj_as_str(alpn->u.arr.items[i], ""));
                }
                char *s = qbuf_detach(&ab, NULL);
                if (s) { q_strlcpy(p->tls.alpn, s, sizeof(p->tls.alpn)); free(s); }
            }
        }
    }

    const QJsonVal *ws = qj_obj_get(st, "wsSettings");
    if (ws && ws->type == QJSON_OBJECT) {
        q_strlcpy(p->transport.path, qj_obj_get_str(ws, "path", ""), sizeof(p->transport.path));
        q_strlcpy(p->transport.host, qj_obj_get_str(ws, "host", ""), sizeof(p->transport.host));
        if (!p->transport.host[0]) {
            const QJsonVal *hdr = qj_obj_get(ws, "headers");
            if (hdr && hdr->type == QJSON_OBJECT) {
                q_strlcpy(p->transport.host, qj_obj_get_str(hdr, "Host", qj_obj_get_str(hdr, "host", "")), sizeof(p->transport.host));
            }
        }
        normalize_ws_early_data_path(&p->transport);
    }

    const QJsonVal *hu = qj_obj_get(st, "httpupgradeSettings");
    if (hu && hu->type == QJSON_OBJECT) {
        q_strlcpy(p->transport.path, qj_obj_get_str(hu, "path", ""), sizeof(p->transport.path));
        q_strlcpy(p->transport.host, qj_obj_get_str(hu, "host", ""), sizeof(p->transport.host));
        normalize_ws_early_data_path(&p->transport);
    }

    const QJsonVal *gr = qj_obj_get(st, "grpcSettings");
    if (gr && gr->type == QJSON_OBJECT) {
        q_strlcpy(p->transport.service_name, qj_obj_get_str(gr, "serviceName", ""), sizeof(p->transport.service_name));
        q_strlcpy(p->authority, qj_obj_get_str(gr, "authority", ""), sizeof(p->authority));
        if (qj_obj_get_bool(gr, "multiMode", false)) q_strlcpy(p->transport_mode, "multi", sizeof(p->transport_mode));
    }

    const QJsonVal *xh = qj_obj_get(st, "xhttpSettings");
    if (!xh || xh->type != QJSON_OBJECT) xh = qj_obj_get(st, "splithttpSettings");
    if (xh && xh->type == QJSON_OBJECT) {
        q_strlcpy(p->transport.host, qj_obj_get_str(xh, "host", ""), sizeof(p->transport.host));
        q_strlcpy(p->transport.path, qj_obj_get_str(xh, "path", ""), sizeof(p->transport.path));
        q_strlcpy(p->transport_mode, qj_obj_get_str(xh, "mode", ""), sizeof(p->transport_mode));
        const QJsonVal *ex = qj_obj_get(xh, "extra");
        if (ex && ex->type == QJSON_OBJECT) {
            free(p->xhttp_extra);
            p->xhttp_extra = qj_stringify(ex, false);
        }
    }
}

static bool convert_xray_item(const QJsonVal *item, QProfile *p) {
    if (!item || item->type != QJSON_OBJECT) return false;
    const char *proto = qj_obj_get_str(item, "protocol", "");
    if (!proto[0]) return false;
    if (q_strieq(proto, "freedom") || q_strieq(proto, "blackhole") || q_strieq(proto, "dns")) return false;

    const QJsonVal *settings = qj_obj_get(item, "settings");
    if (!settings || settings->type != QJSON_OBJECT) return false;

    qprofile_init(p);
    q_strlcpy(p->name, qj_obj_get_str(item, "tag", ""), sizeof(p->name));

    if (q_strieq(proto, "vless")) {
        p->proto = QPROTO_VLESS;
        const QJsonVal *vnext = qj_obj_get(settings, "vnext");
        if (vnext && vnext->type == QJSON_ARRAY && vnext->u.arr.count > 0) {
            const QJsonVal *srv = vnext->u.arr.items[0];
            q_strlcpy(p->server, qj_obj_get_str(srv, "address", ""), sizeof(p->server));
            p->port = (int)qj_obj_get_int(srv, "port", 443);
            const QJsonVal *users = qj_obj_get(srv, "users");
            if (users && users->type == QJSON_ARRAY && users->u.arr.count > 0) {
                const QJsonVal *u0 = users->u.arr.items[0];
                q_strlcpy(p->uuid, qj_obj_get_str(u0, "id", ""), sizeof(p->uuid));
                q_strlcpy(p->flow, qj_obj_get_str(u0, "flow", ""), sizeof(p->flow));
                const char *enc = qj_obj_get_str(u0, "encryption", "");
                if (enc[0] && !q_strieq(enc, "none")) p->vless_encryption = q_strdup(enc);
            }
        } else {
            q_strlcpy(p->server, qj_obj_get_str(settings, "address", ""), sizeof(p->server));
            p->port = (int)qj_obj_get_int(settings, "port", 443);
            q_strlcpy(p->uuid, qj_obj_get_str(settings, "id", ""), sizeof(p->uuid));
            q_strlcpy(p->flow, qj_obj_get_str(settings, "flow", ""), sizeof(p->flow));
            const char *enc = qj_obj_get_str(settings, "encryption", "");
            if (enc[0] && !q_strieq(enc, "none")) p->vless_encryption = q_strdup(enc);
        }
    } else if (q_strieq(proto, "vmess")) {
        p->proto = QPROTO_VMESS;
        const QJsonVal *vnext = qj_obj_get(settings, "vnext");
        if (vnext && vnext->type == QJSON_ARRAY && vnext->u.arr.count > 0) {
            const QJsonVal *srv = vnext->u.arr.items[0];
            q_strlcpy(p->server, qj_obj_get_str(srv, "address", ""), sizeof(p->server));
            p->port = (int)qj_obj_get_int(srv, "port", 443);
            const QJsonVal *users = qj_obj_get(srv, "users");
            if (users && users->type == QJSON_ARRAY && users->u.arr.count > 0) {
                const QJsonVal *u0 = users->u.arr.items[0];
                q_strlcpy(p->uuid, qj_obj_get_str(u0, "id", ""), sizeof(p->uuid));
                p->alter_id = (int)qj_obj_get_int(u0, "alterId", 0);
                q_strlcpy(p->security, qj_obj_get_str(u0, "security", "auto"), sizeof(p->security));
            }
        } else {
            q_strlcpy(p->server, qj_obj_get_str(settings, "address", ""), sizeof(p->server));
            p->port = (int)qj_obj_get_int(settings, "port", 443);
            q_strlcpy(p->uuid, qj_obj_get_str(settings, "id", ""), sizeof(p->uuid));
        }
    } else if (q_strieq(proto, "trojan")) {
        p->proto = QPROTO_TROJAN;
        const QJsonVal *srvs = qj_obj_get(settings, "servers");
        const QJsonVal *s0 = (srvs && srvs->type == QJSON_ARRAY && srvs->u.arr.count > 0) ? srvs->u.arr.items[0] : settings;
        q_strlcpy(p->server, qj_obj_get_str(s0, "address", ""), sizeof(p->server));
        p->port = (int)qj_obj_get_int(s0, "port", 443);
        q_strlcpy(p->password, qj_obj_get_str(s0, "password", ""), sizeof(p->password));
    } else if (q_strieq(proto, "shadowsocks")) {
        p->proto = QPROTO_SS;
        const QJsonVal *srvs = qj_obj_get(settings, "servers");
        const QJsonVal *s0 = (srvs && srvs->type == QJSON_ARRAY && srvs->u.arr.count > 0) ? srvs->u.arr.items[0] : settings;
        q_strlcpy(p->server, qj_obj_get_str(s0, "address", ""), sizeof(p->server));
        p->port = (int)qj_obj_get_int(s0, "port", 8388);
        q_strlcpy(p->method, qj_obj_get_str(s0, "method", qj_obj_get_str(s0, "cipher", "")), sizeof(p->method));
        q_strlcpy(p->password, qj_obj_get_str(s0, "password", ""), sizeof(p->password));
    } else if (q_strieq(proto, "socks") || q_strieq(proto, "http")) {
        p->proto = q_strieq(proto, "http") ? QPROTO_HTTP : QPROTO_SOCKS;
        const QJsonVal *srvs = qj_obj_get(settings, "servers");
        const QJsonVal *s0 = (srvs && srvs->type == QJSON_ARRAY && srvs->u.arr.count > 0) ? srvs->u.arr.items[0] : settings;
        q_strlcpy(p->server, qj_obj_get_str(s0, "address", ""), sizeof(p->server));
        p->port = (int)qj_obj_get_int(s0, "port", q_strieq(proto, "http") ? 8080 : 1080);
        const QJsonVal *users = qj_obj_get(s0, "users");
        if (users && users->type == QJSON_ARRAY && users->u.arr.count > 0) {
            q_strlcpy(p->username, qj_obj_get_str(users->u.arr.items[0], "user", ""), sizeof(p->username));
            q_strlcpy(p->password, qj_obj_get_str(users->u.arr.items[0], "pass", ""), sizeof(p->password));
        }
    } else {
        qprofile_free(p);
        return false;
    }

    extract_xray_stream_settings(qj_obj_get(item, "streamSettings"), p);
    if (!p->server[0] || p->port <= 0) {
        qprofile_free(p);
        return false;
    }
    assign_fallback_name(p);
    return true;
}

static bool convert_sip008_item(const QJsonVal *item, QProfile *p) {
    if (!item || item->type != QJSON_OBJECT) return false;
    const char *srv = qj_obj_get_str(item, "server", "");
    int port = (int)qj_obj_get_int(item, "server_port", 0);
    const char *method = qj_obj_get_str(item, "method", "");
    if (!srv[0] || port <= 0 || !method[0]) return false;

    qprofile_init(p);
    p->proto = QPROTO_SS;
    q_strlcpy(p->name, qj_obj_get_str(item, "remarks", ""), sizeof(p->name));
    q_strlcpy(p->server, srv, sizeof(p->server));
    p->port = port;
    q_strlcpy(p->method, method, sizeof(p->method));
    q_strlcpy(p->password, qj_obj_get_str(item, "password", ""), sizeof(p->password));
    const char *plug = qj_obj_get_str(item, "plugin", "");
    if (plug[0]) {
        if (q_strieq(plug, "simple-obfs")) q_strlcpy(p->plugin, "obfs-local", sizeof(p->plugin));
        else q_strlcpy(p->plugin, plug, sizeof(p->plugin));
    }
    q_strlcpy(p->plugin_opts, qj_obj_get_str(item, "plugin_opts", ""), sizeof(p->plugin_opts));
    assign_fallback_name(p);
    return true;
}

/* ---- Clash / Mihomo YAML Parser (Block & Flow Styles) ---- */

static void yaml_unquote_inplace(char *s) {
    if (!s) return;
    q_trim_inplace(s);
    size_t len = strlen(s);
    if (len >= 2 && ((s[0] == '"' && s[len - 1] == '"') || (s[0] == '\'' && s[len - 1] == '\''))) {
        char q = s[0];
        memmove(s, s + 1, len - 2);
        s[len - 2] = '\0';
        if (q == '"') {
            /* minimal escape handling for \" and \\ */
            char *r = s, *w = s;
            while (*r) {
                if (r[0] == '\\' && r[1]) r++;
                *w++ = *r++;
            }
            *w = '\0';
        }
    }
}

static void yaml_strip_inline_comment(char *s) {
    bool in_sq = false, in_dq = false;
    for (char *p = s; *p; p++) {
        if (*p == '\'' && !in_dq) in_sq = !in_sq;
        else if (*p == '"' && !in_sq && (p == s || p[-1] != '\\')) in_dq = !in_dq;
        else if (*p == '#' && !in_sq && !in_dq && (p == s || isspace((unsigned char)p[-1]))) {
            *p = '\0';
            break;
        }
    }
}

static bool has_clash_proxies_yaml(const char *text) {
    if (!text) return false;
    const char *p = text;
    while (*p) {
        const char *eol = strpbrk(p, "\r\n");
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        const char *s = p;
        size_t slen = len;
        while (slen > 0 && (*s == ' ' || *s == '\t')) { s++; slen--; }
        if (slen >= 8 && q_starts_with_ci(s, "proxies:")) {
            const char *after = s + 8;
            size_t alen = slen - 8;
            while (alen > 0 && (*after == ' ' || *after == '\t')) { after++; alen--; }
            if (alen == 0 || *after == '#') return true;
        }
        if (!eol) break;
        p = eol + 1;
        while (*p == '\r' || *p == '\n') p++;
    }
    return false;
}

static void apply_clash_kv(QProfile *p, bool *has_type, const char *section, const char *key, const char *val_in) {
    if (!key || !key[0]) return;
    char *v = q_strdup(val_in ? val_in : "");
    if (!v) return;
    yaml_unquote_inplace(v);

    if (section && section[0]) {
        if (q_strieq(section, "reality-opts")) {
            if (q_strieq(key, "public-key")) {
                p->tls.enabled = true;
                p->tls.reality_enabled = true;
                q_strlcpy(p->tls.reality_public_key, v, sizeof(p->tls.reality_public_key));
            } else if (q_strieq(key, "short-id")) {
                q_strlcpy(p->tls.reality_short_id, v, sizeof(p->tls.reality_short_id));
            } else if (q_strieq(key, "mldsa65-verify") || q_strieq(key, "pqv")) {
                p->tls.enabled = true;
                p->tls.reality_enabled = true;
                free(p->reality_pqv);
                p->reality_pqv = v[0] ? q_strdup(v) : NULL;
            }
        } else if (q_strieq(section, "ws-opts")) {
            if (q_strieq(key, "path")) {
                q_strlcpy(p->transport.path, v, sizeof(p->transport.path));
                normalize_ws_early_data_path(&p->transport);
            } else if (q_strieq(key, "max-early-data")) {
                p->transport.max_early_data = atoi(v);
            } else if (q_strieq(key, "early-data-header-name")) {
                q_strlcpy(p->transport.early_data_header_name, v, sizeof(p->transport.early_data_header_name));
            }
        } else if (q_strieq(section, "headers") || q_strieq(section, "ws-headers")) {
            if (q_strieq(key, "host") && v[0]) {
                q_strlcpy(p->transport.host, v, sizeof(p->transport.host));
            }
        } else if (q_strieq(section, "grpc-opts")) {
            if (q_strieq(key, "grpc-service-name")) {
                q_strlcpy(p->transport.service_name, v, sizeof(p->transport.service_name));
            }
        } else if (q_strieq(section, "h2-opts")) {
            if (q_strieq(key, "path")) q_strlcpy(p->transport.path, v, sizeof(p->transport.path));
            else if (q_strieq(key, "host")) q_strlcpy(p->transport.host, v, sizeof(p->transport.host));
        } else if (q_strieq(section, "xhttp-opts")) {
            if (q_strieq(key, "path")) q_strlcpy(p->transport.path, v, sizeof(p->transport.path));
            else if (q_strieq(key, "host")) q_strlcpy(p->transport.host, v, sizeof(p->transport.host));
            else if (q_strieq(key, "mode")) q_strlcpy(p->transport_mode, v, sizeof(p->transport_mode));
        } else if (q_strieq(section, "plugin-opts")) {
            if (q_strieq(key, "mode") || q_strieq(key, "host")) {
                size_t cur = strlen(p->plugin_opts);
                if (cur + 1 < sizeof(p->plugin_opts)) {
                    snprintf(p->plugin_opts + cur, sizeof(p->plugin_opts) - cur, "%s%s=%s",
                             cur > 0 ? ";" : "", q_strieq(key, "mode") ? "obfs" : "obfs-host", v);
                }
            }
        }
        free(v);
        return;
    }

    if (q_strieq(key, "type")) {
        *has_type = true;
        if (q_strieq(v, "ss") || q_strieq(v, "shadowsocks")) p->proto = QPROTO_SS;
        else if (q_strieq(v, "vmess")) p->proto = QPROTO_VMESS;
        else if (q_strieq(v, "vless")) p->proto = QPROTO_VLESS;
        else if (q_strieq(v, "trojan")) { p->proto = QPROTO_TROJAN; p->tls.enabled = true; }
        else if (q_strieq(v, "hysteria2") || q_strieq(v, "hy2")) { p->proto = QPROTO_HYSTERIA2; p->tls.enabled = true; }
        else if (q_strieq(v, "hysteria")) { p->proto = QPROTO_HYSTERIA; p->tls.enabled = true; }
        else if (q_strieq(v, "tuic")) { p->proto = QPROTO_TUIC; p->tls.enabled = true; }
        else if (q_strieq(v, "socks5") || q_strieq(v, "socks")) p->proto = QPROTO_SOCKS;
        else if (q_strieq(v, "http") || q_strieq(v, "https")) { p->proto = QPROTO_HTTP; if (q_strieq(v, "https")) p->tls.enabled = true; }
        else if (q_strieq(v, "wireguard")) p->proto = QPROTO_WIREGUARD;
        else if (q_strieq(v, "anytls")) { p->proto = QPROTO_ANYTLS; p->tls.enabled = true; }
        else *has_type = false;
    } else if (q_strieq(key, "name")) {
        q_strlcpy(p->name, v, sizeof(p->name));
    } else if (q_strieq(key, "server")) {
        q_strlcpy(p->server, v, sizeof(p->server));
    } else if (q_strieq(key, "port")) {
        p->port = atoi(v);
    } else if (q_strieq(key, "uuid")) {
        q_strlcpy(p->uuid, v, sizeof(p->uuid));
    } else if (q_strieq(key, "password")) {
        q_strlcpy(p->password, v, sizeof(p->password));
    } else if (q_strieq(key, "username")) {
        q_strlcpy(p->username, v, sizeof(p->username));
    } else if (q_strieq(key, "cipher")) {
        if (p->proto == QPROTO_VMESS) q_strlcpy(p->security, v[0] ? v : "auto", sizeof(p->security));
        else q_strlcpy(p->method, v, sizeof(p->method));
    } else if (q_strieq(key, "method")) {
        q_strlcpy(p->method, v, sizeof(p->method));
    } else if (q_strieq(key, "encryption")) {
        if (p->proto == QPROTO_VLESS && v[0] && !q_strieq(v, "none")) {
            free(p->vless_encryption);
            p->vless_encryption = q_strdup(v);
        } else if (p->proto == QPROTO_VMESS) {
            q_strlcpy(p->security, v, sizeof(p->security));
        }
    } else if (q_strieq(key, "alterId")) {
        p->alter_id = atoi(v);
    } else if (q_strieq(key, "flow")) {
        q_strlcpy(p->flow, v, sizeof(p->flow));
    } else if (q_strieq(key, "tls")) {
        p->tls.enabled = parse_truthy(v);
    } else if (q_strieq(key, "skip-cert-verify")) {
        p->tls.insecure = parse_truthy(v);
    } else if (q_strieq(key, "servername") || q_strieq(key, "sni")) {
        if (v[0]) q_strlcpy(p->tls.server_name, v, sizeof(p->tls.server_name));
    } else if (q_strieq(key, "client-fingerprint")) {
        if (v[0] && !q_strieq(v, "none")) {
            p->tls.utls_enabled = true;
            q_strlcpy(p->tls.utls_fingerprint, v, sizeof(p->tls.utls_fingerprint));
        }
    } else if (q_strieq(key, "alpn")) {
        /* Inline list like [h2, http/1.1] */
        if (v[0] == '[') {
            char *end = strrchr(v, ']');
            if (end) *end = '\0';
            char *inner = v + 1;
            QBuf ab; qbuf_init(&ab);
            char *cur = inner;
            while (cur && *cur) {
                char *comma = strchr(cur, ',');
                if (comma) *comma = '\0';
                yaml_unquote_inplace(cur);
                if (cur[0]) {
                    if (ab.len > 0) qbuf_append_byte(&ab, ',');
                    qbuf_append_cstr(&ab, cur);
                }
                cur = comma ? comma + 1 : NULL;
            }
            char *joined = qbuf_detach(&ab, NULL);
            if (joined) { q_strlcpy(p->tls.alpn, joined, sizeof(p->tls.alpn)); free(joined); }
        } else if (v[0]) {
            q_strlcpy(p->tls.alpn, v, sizeof(p->tls.alpn));
        }
    } else if (q_strieq(key, "network")) {
        if (q_strieq(v, "h2")) q_strlcpy(p->transport.type, "http", sizeof(p->transport.type));
        else if (q_strieq(v, "splithttp")) q_strlcpy(p->transport.type, "xhttp", sizeof(p->transport.type));
        else if (q_strieq(v, "websocket")) q_strlcpy(p->transport.type, "ws", sizeof(p->transport.type));
        else q_strlcpy(p->transport.type, v, sizeof(p->transport.type));
    } else if (q_strieq(key, "plugin")) {
        if (q_strieq(v, "obfs")) q_strlcpy(p->plugin, "obfs-local", sizeof(p->plugin));
        else q_strlcpy(p->plugin, v, sizeof(p->plugin));
    } else if (q_strieq(key, "ports")) {
        q_strlcpy(p->server_ports, v, sizeof(p->server_ports));
    } else if (q_strieq(key, "obfs")) {
        if (!q_strieq(v, "none")) q_strlcpy(p->obfs_type, v, sizeof(p->obfs_type));
    } else if (q_strieq(key, "obfs-password")) {
        q_strlcpy(p->obfs_password, v, sizeof(p->obfs_password));
    } else if (q_strieq(key, "up")) {
        p->up_mbps = parse_bandwidth_mbps(v);
    } else if (q_strieq(key, "down")) {
        p->down_mbps = parse_bandwidth_mbps(v);
    } else if (q_strieq(key, "auth-str") || q_strieq(key, "auth_str")) {
        q_strlcpy(p->auth_str, v, sizeof(p->auth_str));
    } else if (q_strieq(key, "protocol")) {
        q_strlcpy(p->hy_protocol, v, sizeof(p->hy_protocol));
    } else if (q_strieq(key, "congestion-controller")) {
        q_strlcpy(p->congestion_control, v, sizeof(p->congestion_control));
    } else if (q_strieq(key, "udp-relay-mode")) {
        q_strlcpy(p->udp_relay_mode, v, sizeof(p->udp_relay_mode));
    } else if (q_strieq(key, "private-key")) {
        q_strlcpy(p->wg_private_key, v, sizeof(p->wg_private_key));
    } else if (q_strieq(key, "public-key")) {
        q_strlcpy(p->wg_peer_public_key, v, sizeof(p->wg_peer_public_key));
    } else if (q_strieq(key, "preshared-key")) {
        q_strlcpy(p->wg_preshared_key, v, sizeof(p->wg_preshared_key));
    } else if (q_strieq(key, "ip") && p->proto == QPROTO_WIREGUARD) {
        q_strlcpy(p->wg_local_address, v, sizeof(p->wg_local_address));
    } else if (q_strieq(key, "mtu") && p->proto == QPROTO_WIREGUARD) {
        p->wg_mtu = atoi(v);
    } else if (q_strieq(key, "reserved") && p->proto == QPROTO_WIREGUARD) {
        if (v[0] == '[') {
            char *rb = strrchr(v, ']');
            if (rb) *rb = '\0';
            memmove(v, v + 1, strlen(v + 1) + 1);
            q_trim_inplace(v);
        }
        q_strlcpy(p->wg_reserved, v, sizeof(p->wg_reserved));
    }

    free(v);
}

static void parse_clash_flow_map(QProfile *p, bool *has_type, const char *section, const char *body) {
    const char *s = body;
    while (*s && (isspace((unsigned char)*s) || *s == '{')) s++;
    const char *end = body + strlen(body);
    while (end > s && (isspace((unsigned char)end[-1]) || end[-1] == '}')) end--;

    while (s < end) {
        while (s < end && (isspace((unsigned char)*s) || *s == ',')) s++;
        if (s >= end) break;
        const char *colon = NULL;
        bool in_sq = false, in_dq = false;
        int depth = 0;
        for (const char *c = s; c < end; c++) {
            if (*c == '\'' && !in_dq) in_sq = !in_sq;
            else if (*c == '"' && !in_sq && (c == s || c[-1] != '\\')) in_dq = !in_dq;
            else if (!in_sq && !in_dq) {
                if (*c == '{' || *c == '[') depth++;
                else if (*c == '}' || *c == ']') depth--;
                else if (*c == ':' && depth == 0 && (c + 1 >= end || c[1] == ' ' || c[1] == '\t' || c[1] == '{' || c[1] == '[')) {
                    colon = c;
                    break;
                }
            }
        }
        if (!colon) break;
        char *key = q_strndup(s, (size_t)(colon - s));
        if (key) yaml_unquote_inplace(key);

        const char *vs = colon + 1;
        while (vs < end && isspace((unsigned char)*vs)) vs++;
        const char *ve = vs;
        in_sq = false; in_dq = false; depth = 0;
        while (ve < end) {
            if (*ve == '\'' && !in_dq) in_sq = !in_sq;
            else if (*ve == '"' && !in_sq && (ve == vs || ve[-1] != '\\')) in_dq = !in_dq;
            else if (!in_sq && !in_dq) {
                if (*ve == '{' || *ve == '[') depth++;
                else if (*ve == '}' || *ve == ']') { if (depth > 0) depth--; }
                else if (*ve == ',' && depth == 0) break;
            }
            ve++;
        }
        char *val = q_strndup(vs, (size_t)(ve - vs));
        if (key && val) {
            q_trim_inplace(val);
            if (val[0] == '{') {
                parse_clash_flow_map(p, has_type, key, val);
            } else {
                apply_clash_kv(p, has_type, section, key, val);
            }
        }
        free(key);
        free(val);
        s = (ve < end && *ve == ',') ? (ve + 1) : ve;
    }
}

static int parse_clash_yaml(const char *text, const char *group_id, QProfile **arr, int *cnt, int *cap) {
    char *copy = q_strdup(text);
    if (!copy) return 0;

    bool in_proxies = false;
    int proxies_indent = -1;
    int item_indent = -1;
    char sec1[64] = "";
    int sec1_indent = -1;
    char sec2[64] = "";
    int sec2_indent = -1;

    QProfile cur;
    qprofile_init(&cur);
    bool have_cur = false;
    bool cur_has_type = false;
    int added = 0;

    char *line = copy;
    while (line && *line) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) {
            *nl = '\0';
            nl++;
            while (*nl == '\r' || *nl == '\n') nl++;
        }
        yaml_strip_inline_comment(line);
        int indent = 0;
        while (line[indent] == ' ') indent++;
        char *s = line + indent;
        q_trim_inplace(s);

        if (!s[0]) { line = nl; continue; }

        if (!in_proxies) {
            if (q_strieq(s, "proxies:") || q_starts_with_ci(s, "proxies:")) {
                const char *after = s + 8;
                while (*after == ' ' || *after == '\t') after++;
                if (!*after) {
                    in_proxies = true;
                    proxies_indent = indent;
                }
            }
            line = nl;
            continue;
        }

        if (indent <= proxies_indent && s[0] != '-') {
            break; /* Left proxies: section */
        }

        if (s[0] == '-' && (s[1] == ' ' || s[1] == '\t' || s[1] == '\0' || s[1] == '{')) {
            /* New list element: if inside nested section (like alpn: - h2), handle as list item! */
            if (have_cur && sec1[0] && indent > item_indent) {
                char *item_val = q_strdup(s + 1);
                if (item_val) {
                    yaml_unquote_inplace(item_val);
                    if (q_strieq(sec1, "alpn") && item_val[0]) {
                        if (cur.tls.alpn[0]) {
                            strncat(cur.tls.alpn, ",", sizeof(cur.tls.alpn) - strlen(cur.tls.alpn) - 1);
                        }
                        strncat(cur.tls.alpn, item_val, sizeof(cur.tls.alpn) - strlen(cur.tls.alpn) - 1);
                    }
                    free(item_val);
                }
                line = nl;
                continue;
            }

            if (have_cur && cur_has_type && cur.server[0] && cur.port > 0) {
                assign_fallback_name(&cur);
                if (append_profile_item(arr, cnt, cap, &cur, group_id)) added++;
            }
            qprofile_free(&cur);
            qprofile_init(&cur);
            have_cur = true;
            cur_has_type = false;
            item_indent = indent;
            sec1[0] = '\0'; sec1_indent = -1;
            sec2[0] = '\0'; sec2_indent = -1;

            char *after = s + 1;
            while (*after == ' ' || *after == '\t') after++;
            if (after[0] == '{') {
                parse_clash_flow_map(&cur, &cur_has_type, NULL, after);
            } else if (*after) {
                char *colon = strchr(after, ':');
                if (colon) {
                    *colon = '\0';
                    char *k = after;
                    char *v = colon + 1;
                    yaml_unquote_inplace(k);
                    q_trim_inplace(v);
                    if (v[0] == '{') parse_clash_flow_map(&cur, &cur_has_type, k, v);
                    else apply_clash_kv(&cur, &cur_has_type, NULL, k, v);
                }
            }
            line = nl;
            continue;
        }

        if (have_cur) {
            if (sec2_indent >= 0 && indent <= sec2_indent) { sec2[0] = '\0'; sec2_indent = -1; }
            if (sec1_indent >= 0 && indent <= sec1_indent) { sec1[0] = '\0'; sec1_indent = -1; }

            char *colon = strchr(s, ':');
            if (colon) {
                *colon = '\0';
                char *k = s;
                char *v = colon + 1;
                yaml_unquote_inplace(k);
                q_trim_inplace(v);
                if (!v[0]) {
                    if (!sec1[0]) {
                        q_strlcpy(sec1, k, sizeof(sec1));
                        sec1_indent = indent;
                    } else {
                        q_strlcpy(sec2, k, sizeof(sec2));
                        sec2_indent = indent;
                    }
                } else if (v[0] == '{') {
                    parse_clash_flow_map(&cur, &cur_has_type, k, v);
                } else {
                    const char *active_sec = sec2[0] ? sec2 : (sec1[0] ? sec1 : NULL);
                    apply_clash_kv(&cur, &cur_has_type, active_sec, k, v);
                }
            }
        }
        line = nl;
    }

    if (have_cur && cur_has_type && cur.server[0] && cur.port > 0) {
        assign_fallback_name(&cur);
        if (append_profile_item(arr, cnt, cap, &cur, group_id)) added++;
    }
    qprofile_free(&cur);
    free(copy);
    return added;
}

static bool is_html_payload(const char *s) {
    if (!s) return false;
    return q_starts_with_ci(s, "<!doctype") ||
           q_starts_with_ci(s, "<html") ||
           (q_contains_ci(s, "<html") && (q_contains_ci(s, "<head") || q_contains_ci(s, "<body")));
}

static char *try_decode_base64_text(const char *src) {
    if (!src || !*src) return NULL;
    QBuf compact;
    qbuf_init(&compact);
    for (const char *c = src; *c; c++) {
        if (!isspace((unsigned char)*c)) qbuf_append_byte(&compact, (uint8_t)*c);
    }
    uint8_t *dec = NULL;
    size_t dlen = 0;
    char *res = NULL;
    if (compact.len >= 4 && q_base64_decode(compact.data, compact.len, &dec, &dlen) && dlen > 0) {
        size_t bad = 0;
        for (size_t i = 0; i < dlen; i++) {
            unsigned char ch = dec[i];
            if (ch == 0 || (ch < 0x20 && ch != '\r' && ch != '\n' && ch != '\t')) bad++;
        }
        if (bad * 20 <= dlen) {
            res = q_strndup((const char *)dec, dlen);
        }
        free(dec);
    }
    qbuf_free(&compact);
    return res;
}

int qlink_parse_batch(
    const char *text,
    const char *group_id,
    QProfile **out_arr,
    int *out_count,
    char *out_err,
    size_t err_cap)
{
    if (!text || !out_arr || !out_count) return 0;

    /* Strip UTF-8 BOM if present. */
    const unsigned char *u = (const unsigned char *)text;
    if (u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF) text += 3;

    char *trimmed = q_strdup(text);
    if (!trimmed) return 0;
    q_trim_inplace(trimmed);
    if (!trimmed[0]) {
        free(trimmed);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Empty input");
        return 0;
    }

    if (is_html_payload(trimmed)) {
        free(trimmed);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Subscription returned an HTML webpage instead of proxy configs");
        return 0;
    }

    char *work = trimmed;
    char *decoded1 = NULL;
    char *decoded2 = NULL;

    for (int pass = 0; pass < 2; pass++) {
        if (work[0] == '{' || work[0] == '[' ||
            strstr(work, "://") != NULL ||
            has_clash_proxies_yaml(work) ||
            (q_contains_ci(work, "[Interface]") && q_contains_ci(work, "[Peer]"))) {
            break;
        }
        char *dec = try_decode_base64_text(work);
        if (!dec) break;
        q_trim_inplace(dec);
        if (!dec[0]) { free(dec); break; }
        if (pass == 0) decoded1 = dec;
        else decoded2 = dec;
        work = dec;
    }

    if (is_html_payload(work)) {
        free(decoded2);
        free(decoded1);
        free(trimmed);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Subscription returned an HTML webpage instead of proxy configs");
        return 0;
    }

    int cap = *out_count;
    int added = 0;

    if (work[0] == '{' || work[0] == '[') {
        QJsonVal *root = qj_parse(work, strlen(work));
        if (root) {
            if (root->type == QJSON_OBJECT) {
                const QJsonVal *obs = qj_obj_get(root, "outbounds");
                const QJsonVal *eps = qj_obj_get(root, "endpoints");
                const QJsonVal *srvs = qj_obj_get(root, "servers");
                if (obs && obs->type == QJSON_ARRAY) {
                    for (size_t i = 0; i < obs->u.arr.count; i++) {
                        QProfile p;
                        memset(&p, 0, sizeof(p));
                        bool ok_it = false;
                        if (qj_obj_get(obs->u.arr.items[i], "protocol")) {
                            ok_it = convert_xray_item(obs->u.arr.items[i], &p);
                        } else {
                            ok_it = convert_singbox_item(obs->u.arr.items[i], false, &p);
                        }
                        if (ok_it && append_profile_item(out_arr, out_count, &cap, &p, group_id)) added++;
                        qprofile_free(&p);
                    }
                }
                if (eps && eps->type == QJSON_ARRAY) {
                    for (size_t i = 0; i < eps->u.arr.count; i++) {
                        QProfile p;
                        if (convert_singbox_item(eps->u.arr.items[i], true, &p)) {
                            if (append_profile_item(out_arr, out_count, &cap, &p, group_id)) added++;
                        }
                        qprofile_free(&p);
                    }
                }
                if (srvs && srvs->type == QJSON_ARRAY) {
                    for (size_t i = 0; i < srvs->u.arr.count; i++) {
                        QProfile p;
                        if (convert_sip008_item(srvs->u.arr.items[i], &p)) {
                            if (append_profile_item(out_arr, out_count, &cap, &p, group_id)) added++;
                        }
                        qprofile_free(&p);
                    }
                }
                if (!obs && !eps && !srvs) {
                    QProfile p;
                    memset(&p, 0, sizeof(p));
                    bool ok_it = false;
                    if (qj_obj_get(root, "protocol")) ok_it = convert_xray_item(root, &p);
                    else if (qj_obj_get(root, "type")) ok_it = convert_singbox_item(root, false, &p);
                    else if (qj_obj_get(root, "method") && qj_obj_get(root, "server")) ok_it = convert_sip008_item(root, &p);
                    if (ok_it && append_profile_item(out_arr, out_count, &cap, &p, group_id)) added++;
                    qprofile_free(&p);
                }
            } else if (root->type == QJSON_ARRAY) {
                for (size_t i = 0; i < root->u.arr.count; i++) {
                    const QJsonVal *it = root->u.arr.items[i];
                    QProfile p;
                    memset(&p, 0, sizeof(p));
                    bool ok_it = false;
                    if (qj_obj_get(it, "protocol")) ok_it = convert_xray_item(it, &p);
                    else if (qj_obj_get(it, "method") && !qj_obj_get(it, "type")) ok_it = convert_sip008_item(it, &p);
                    else ok_it = convert_singbox_item(it, false, &p);
                    if (ok_it && append_profile_item(out_arr, out_count, &cap, &p, group_id)) added++;
                    qprofile_free(&p);
                }
            }
            qj_free(root);
            if (added == 0 && out_err && err_cap && !out_err[0]) {
                snprintf(out_err, err_cap, "No supported proxy nodes found in JSON payload");
            }
            free(decoded2);
            free(decoded1);
            free(trimmed);
            return added;
        }
    }

    if (has_clash_proxies_yaml(work)) {
        added += parse_clash_yaml(work, group_id, out_arr, out_count, &cap);
    } else if (q_contains_ci(work, "[Interface]") && q_contains_ci(work, "[Peer]")) {
        added += parse_wireguard_ini(work, group_id, out_arr, out_count, &cap);
    } else {
        char *line = work;
        while (line && *line) {
            char *nl = strpbrk(line, "\r\n");
            if (nl) {
                *nl = '\0';
                nl++;
                while (*nl == '\r' || *nl == '\n') nl++;
            }
            q_trim_inplace(line);
            if (line[0] && line[0] != '#' && strncmp(line, "//", 2) != 0) {
                QProfile p;
                char err_tmp[128] = "";
#ifdef __APPLE__
                /* Ignore web links in decoded subscription lists. */
                if (q_starts_with_ci(line, "http://") || q_starts_with_ci(line, "https://")) {
                    size_t size = strlen(line) + 1;
                    char *url = malloc(size);
                    bool feed = url && qlink_subscription_url(line, url, size);
                    free(url);
                    if (feed) { line = nl; continue; }
                }
#endif
                if (qlink_parse_single(line, &p, err_tmp, sizeof(err_tmp))) {
                    if (append_profile_item(out_arr, out_count, &cap, &p, group_id)) added++;
                }
                qprofile_free(&p);
            }
            line = nl;
        }
    }

    if (added == 0 && out_err && err_cap && !out_err[0]) {
        snprintf(out_err, err_cap, "No supported proxy links found in input");
    }
    free(decoded2);
    free(decoded1);
    free(trimmed);
    return added;
}

static void append_query_kv(QBuf *q, bool *first, const char *k, const char *v) {
    if (!v || !*v) return;
    char *ek = q_url_encode(k);
    char *ev = q_url_encode(v);
    qbuf_append_byte(q, *first ? '?' : '&');
    *first = false;
    qbuf_append_cstr(q, ek ? ek : k);
    qbuf_append_byte(q, '=');
    qbuf_append_cstr(q, ev ? ev : v);
    free(ek);
    free(ev);
}

static void append_tls_transport_query(QBuf *q, bool *first, const QProfile *p) {
    if (p->tls.reality_enabled) {
        append_query_kv(q, first, "security", "reality");
        append_query_kv(q, first, "pbk", p->tls.reality_public_key);
        append_query_kv(q, first, "sid", p->tls.reality_short_id);
        append_query_kv(q, first, "spx", p->spider_x);
        append_query_kv(q, first, "pqv", p->reality_pqv);
    } else if (p->tls.enabled) {
        append_query_kv(q, first, "security", "tls");
    } else {
        append_query_kv(q, first, "security", "none");
    }

    append_query_kv(q, first, "sni", p->tls.server_name);
    append_query_kv(q, first, "alpn", p->tls.alpn);
    if (p->tls.utls_enabled) append_query_kv(q, first, "fp", p->tls.utls_fingerprint);
    if (p->tls.insecure) append_query_kv(q, first, "allowInsecure", "1");

    if (p->transport.type[0] && !q_strieq(p->transport.type, "tcp")) {
        append_query_kv(q, first, "type", p->transport.type);
        append_query_kv(q, first, "host", p->transport.host);
        append_query_kv(q, first, "path", p->transport.path);
        append_query_kv(q, first, "serviceName", p->transport.service_name);
        append_query_kv(q, first, "authority", p->authority);
        append_query_kv(q, first, "mode", p->transport_mode);
        append_query_kv(q, first, "extra", p->xhttp_extra);
        if (p->transport.max_early_data > 0) {
            char edb[16];
            snprintf(edb, sizeof(edb), "%d", p->transport.max_early_data);
            append_query_kv(q, first, "ed", edb);
            append_query_kv(q, first, "eh", p->transport.early_data_header_name);
        }
    }
}

static void append_host_port(QBuf *b, const char *server, int port) {
    if (strchr(server, ':')) qbuf_appendf(b, "[%s]:%d", server, port);
    else qbuf_appendf(b, "%s:%d", server, port);
}

char *qprofile_export_link(const QProfile *p) {
    if (!p || p->proto == QPROTO_CUSTOM) return NULL;
    if (!p->server[0] || p->port <= 0) return NULL;

    if (p->proto == QPROTO_VMESS) {
        QJsonVal *obj = qj_obj();
        qj_obj_set_str(obj, "v", "2");
        qj_obj_set_str(obj, "ps", p->name);
        qj_obj_set_str(obj, "add", p->server);
        qj_obj_set_int(obj, "port", p->port);
        qj_obj_set_str(obj, "id", p->uuid);
        qj_obj_set_int(obj, "aid", p->alter_id);
        qj_obj_set_str(obj, "scy", p->security[0] ? p->security : "auto");
        qj_obj_set_str(obj, "net", p->transport.type[0] ? p->transport.type : "tcp");
        qj_obj_set_str(obj, "type", "none");
        qj_obj_set_str(obj, "host", p->transport.host);
        qj_obj_set_str(obj, "path", q_strieq(p->transport.type, "grpc") ? p->transport.service_name : p->transport.path);
        qj_obj_set_str(obj, "tls", p->tls.enabled ? "tls" : "");
        qj_obj_set_str(obj, "sni", p->tls.server_name);
        qj_obj_set_str(obj, "alpn", p->tls.alpn);
        qj_obj_set_str(obj, "fp", p->tls.utls_enabled ? p->tls.utls_fingerprint : "");
        char *raw_json = qj_stringify(obj, false);
        qj_free(obj);
        if (!raw_json) return NULL;
        char *b64 = q_base64_encode((const uint8_t *)raw_json, strlen(raw_json), false, true);
        free(raw_json);
        if (!b64) return NULL;
        QBuf b; qbuf_init(&b);
        qbuf_appendf(&b, "vmess://%s", b64);
        free(b64);
        return qbuf_detach(&b, NULL);
    }

    QBuf b;
    qbuf_init(&b);
    bool first_q = true;

    if (p->proto == QPROTO_VLESS) {
        char *eu = q_url_encode(p->uuid);
        qbuf_appendf(&b, "vless://%s@", eu ? eu : p->uuid);
        free(eu);
        append_host_port(&b, p->server, p->port);
        append_query_kv(&b, &first_q, "encryption",
                        (p->vless_encryption && p->vless_encryption[0]) ? p->vless_encryption : "none");
        append_query_kv(&b, &first_q, "flow", p->flow);
        append_tls_transport_query(&b, &first_q, p);
    } else if (p->proto == QPROTO_TROJAN) {
        char *ep = q_url_encode(p->password);
        qbuf_appendf(&b, "trojan://%s@", ep ? ep : p->password);
        free(ep);
        append_host_port(&b, p->server, p->port);
        append_tls_transport_query(&b, &first_q, p);
    } else if (p->proto == QPROTO_SS) {
        QBuf mp; qbuf_init(&mp);
        qbuf_appendf(&mp, "%s:%s", p->method, p->password);
        char *raw_mp = qbuf_detach(&mp, NULL);
        char *ui = raw_mp ? q_base64_encode((const uint8_t *)raw_mp, strlen(raw_mp), true, false) : NULL;
        free(raw_mp);
        qbuf_appendf(&b, "ss://%s@", ui ? ui : "");
        free(ui);
        append_host_port(&b, p->server, p->port);
        if (p->plugin[0]) {
            QBuf pv; qbuf_init(&pv);
            qbuf_append_cstr(&pv, p->plugin);
            if (p->plugin_opts[0]) qbuf_appendf(&pv, ";%s", p->plugin_opts);
            char *pvs = qbuf_detach(&pv, NULL);
            append_query_kv(&b, &first_q, "plugin", pvs);
            free(pvs);
        }
    } else if (p->proto == QPROTO_HYSTERIA2) {
        char *ep = q_url_encode(p->password);
        qbuf_appendf(&b, "hy2://%s@", ep ? ep : p->password);
        free(ep);
        append_host_port(&b, p->server, p->port);
        append_query_kv(&b, &first_q, "sni", p->tls.server_name);
        if (p->tls.insecure) append_query_kv(&b, &first_q, "insecure", "1");
        append_query_kv(&b, &first_q, "obfs", p->obfs_type);
        append_query_kv(&b, &first_q, "obfs-password", p->obfs_password);
        append_query_kv(&b, &first_q, "mport", p->server_ports);
    } else if (p->proto == QPROTO_TUIC) {
        char *eu = q_url_encode(p->uuid);
        char *ep = q_url_encode(p->password);
        qbuf_appendf(&b, "tuic://%s:%s@", eu ? eu : p->uuid, ep ? ep : p->password);
        free(eu); free(ep);
        append_host_port(&b, p->server, p->port);
        append_query_kv(&b, &first_q, "congestion_control", p->congestion_control);
        append_query_kv(&b, &first_q, "udp_relay_mode", p->udp_relay_mode);
        append_query_kv(&b, &first_q, "alpn", p->tls.alpn);
        append_query_kv(&b, &first_q, "sni", p->tls.server_name);
        if (p->tls.insecure) append_query_kv(&b, &first_q, "allow_insecure", "1");
    } else if (p->proto == QPROTO_SOCKS) {
        qbuf_append_cstr(&b, "socks5://");
        if (p->username[0]) {
            char *eu = q_url_encode(p->username);
            char *ep = q_url_encode(p->password);
            qbuf_appendf(&b, "%s:%s@", eu ? eu : p->username, ep ? ep : p->password);
            free(eu); free(ep);
        }
        append_host_port(&b, p->server, p->port);
    } else if (p->proto == QPROTO_HTTP) {
        qbuf_appendf(&b, "%s://", p->tls.enabled ? "https" : "http");
        if (p->username[0]) {
            char *eu = q_url_encode(p->username);
            char *ep = q_url_encode(p->password);
            qbuf_appendf(&b, "%s:%s@", eu ? eu : p->username, ep ? ep : p->password);
            free(eu); free(ep);
        }
        append_host_port(&b, p->server, p->port);
    } else if (p->proto == QPROTO_ANYTLS) {
        char *ep = q_url_encode(p->password);
        qbuf_appendf(&b, "anytls://%s@", ep ? ep : p->password);
        free(ep);
        append_host_port(&b, p->server, p->port);
        append_query_kv(&b, &first_q, "sni", p->tls.server_name);
        append_query_kv(&b, &first_q, "fp", p->tls.utls_fingerprint);
        if (p->tls.insecure) append_query_kv(&b, &first_q, "insecure", "1");
    } else if (p->proto == QPROTO_WIREGUARD) {
        char *ek = q_url_encode(p->wg_private_key);
        qbuf_appendf(&b, "wg://%s@", ek ? ek : p->wg_private_key);
        free(ek);
        append_host_port(&b, p->server, p->port);
        append_query_kv(&b, &first_q, "publickey", p->wg_peer_public_key);
        append_query_kv(&b, &first_q, "address", p->wg_local_address);
        append_query_kv(&b, &first_q, "presharedkey", p->wg_preshared_key);
        append_query_kv(&b, &first_q, "reserved", p->wg_reserved);
        if (p->wg_mtu > 0) {
            char mb[16];
            snprintf(mb, sizeof(mb), "%d", p->wg_mtu);
            append_query_kv(&b, &first_q, "mtu", mb);
        }
    } else {
        qbuf_free(&b);
        return NULL;
    }

    if (p->name[0]) {
        char *en = q_url_encode(p->name);
        qbuf_appendf(&b, "#%s", en ? en : p->name);
        free(en);
    }
    return qbuf_detach(&b, NULL);
}

bool qlink_subscription_url(const char *text,char *out_url,size_t cap) {
    if(!text || !out_url || !cap) return false;
    out_url[0]=0;
    while(isspace((unsigned char)*text)) text++;
    size_t n=strlen(text); while(n && isspace((unsigned char)text[n-1])) n--;
    if(n<8 || n>=cap) return false;
    bool https=n>=8 && q_starts_with_ci(text,"https://");
    if(!https && !q_starts_with_ci(text,"http://")) return false;
    const char *host=text+(https ? 8 : 7);
    const char *end=text+n;
    if(host>=end) return false;
    const char *authority_end=host;
    while(authority_end<end && *authority_end!='/' && *authority_end!='?' && *authority_end!='#') authority_end++;
    for(const char *p=text;p<end;p++) if(isspace((unsigned char)*p)) return false;
    for(const char *p=host;p<authority_end;p++) if(*p=='@') return false;
    /* Bare host:port is a manual HTTP proxy, not a feed URL. */
    if(authority_end==end) for(const char *p=host;p<authority_end;p++) if(*p==':') return false;
    if(authority_end==host) return false;
    memcpy(out_url,text,n); out_url[n]=0;
    return true;
}
