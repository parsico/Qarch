#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#endif

#include "core/config_gen.h"
#include "util/json.h"
#include "util/str_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void qconfig_generated_free(QGeneratedConfig *g) {
    if (!g) return;
    free(g->core_json);
    free(g->xray_json);
    memset(g, 0, sizeof(*g));
}

static bool is_ip_literal(const char *s) {
    if (!s || !*s) return false;
    bool has_dot = false, has_colon = false;
    for (const char *p = s; *p; p++) {
        if (*p == '.') has_dot = true;
        else if (*p == ':') has_colon = true;
        else if (!isxdigit((unsigned char)*p)) return false;
    }
    if (has_colon) return true;
    if (has_dot) {
        for (const char *p = s; *p; p++) {
            if (*p != '.' && !isdigit((unsigned char)*p)) return false;
        }
        return true;
    }
    return false;
}

static void parse_host_port_opt(const char *hp, char *host, size_t hcap, int *port) {
    *port = 0;
    host[0] = '\0';
    if (!hp || !*hp) return;
    if (hp[0] == '[') {
        const char *rb = strchr(hp, ']');
        if (rb) {
            size_t n = (size_t)(rb - (hp + 1));
            if (n >= hcap) n = hcap - 1;
            memcpy(host, hp + 1, n);
            host[n] = '\0';
            if (rb[1] == ':') *port = atoi(rb + 2);
            return;
        }
    }
    const char *colon = strrchr(hp, ':');
    const char *first_colon = strchr(hp, ':');
    if (colon && colon == first_colon) {
        size_t n = (size_t)(colon - hp);
        if (n >= hcap) n = hcap - 1;
        memcpy(host, hp, n);
        host[n] = '\0';
        *port = atoi(colon + 1);
    } else {
        q_strlcpy(host, hp, hcap);
    }
}

static void gen_random_auth(char *out, size_t out_size) {
    static const char alnum[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    if (!out || out_size == 0) return;
    size_t len = out_size - 1;
    uint8_t *rnd = (uint8_t *)malloc(len + 1);
    if (!rnd) {
        out[0] = '\0';
        return;
    }
#ifdef _WIN32
    if (BCryptGenRandom(NULL, rnd, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        uint64_t t = (uint64_t)GetTickCount64() ^ 0x9E3779B97F4A7C15ULL;
        for (size_t i = 0; i < len; i++) {
            t = t * 6364136223846793005ULL + 1442695040888963407ULL;
            rnd[i] = (uint8_t)(t >> 56);
        }
    }
#else
    for (size_t i = 0; i < len; i++) rnd[i] = (uint8_t)(rand() & 0xFF);
#endif
    for (size_t i = 0; i < len; i++) {
        out[i] = alnum[rnd[i] % (sizeof(alnum) - 1)];
    }
    out[len] = '\0';
    free(rnd);
}

/* Reserve `count` distinct localhost TCP ports simultaneously so the OS never
 * reuses an ephemeral port across multiple Xray bridges inside one config. */
static bool reserve_local_ports(int *out_ports, int count) {
    if (count <= 0) return true;
    if (!out_ports) return false;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;

    SOCKET *socks = (SOCKET *)malloc((size_t)count * sizeof(SOCKET));
    if (!socks) {
        WSACleanup();
        return false;
    }
    for (int i = 0; i < count; i++) socks[i] = INVALID_SOCKET;

    bool ok = true;
    for (int i = 0; i < count; i++) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) {
            ok = false;
            break;
        }
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sa.sin_port = 0;
        if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
            closesocket(s);
            ok = false;
            break;
        }
        int slen = (int)sizeof(sa);
        if (getsockname(s, (struct sockaddr *)&sa, &slen) != 0) {
            closesocket(s);
            ok = false;
            break;
        }
        socks[i] = s;
        out_ports[i] = (int)ntohs(sa.sin_port);
        if (out_ports[i] <= 0) {
            ok = false;
            break;
        }
    }

    for (int i = 0; i < count; i++) {
        if (socks[i] != INVALID_SOCKET) closesocket(socks[i]);
    }
    free(socks);
    WSACleanup();
    return ok;
#else
    for (int i = 0; i < count; i++) out_ports[i] = 32000 + i;
    return true;
#endif
}

static void map_xray_dns_strategy(const char *strat, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (q_strieq(strat, "prefer_ipv4")) q_strlcpy(out, "UseIPv4v6", cap);
    else if (q_strieq(strat, "prefer_ipv6")) q_strlcpy(out, "UseIPv6v4", cap);
    else if (q_strieq(strat, "ipv4_only")) q_strlcpy(out, "ForceIPv4", cap);
    else if (q_strieq(strat, "ipv6_only")) q_strlcpy(out, "ForceIPv6", cap);
    else q_strlcpy(out, "UseIP", cap);
}

static void upgrade_udp_dns_for_xray(const char *addr_raw, char *out, size_t cap) {
    char buf[256];
    q_strlcpy(buf, (addr_raw && addr_raw[0]) ? addr_raw : "https://8.8.8.8/dns-query", sizeof(buf));
    q_trim_inplace(buf);

    /* Keep TCP / TLS / HTTPS / H3 remote resolvers unchanged. */
    if (q_starts_with_ci(buf, "https://") || q_starts_with_ci(buf, "h3://") ||
        q_starts_with_ci(buf, "tls://") || q_starts_with_ci(buf, "tcp://")) {
        q_strlcpy(out, buf, cap);
        return;
    }

    const char *hp = buf;
    if (q_starts_with_ci(buf, "udp://")) hp = buf + 6;
    else if (q_starts_with_ci(buf, "quic://")) hp = buf + 7;

    char host[256];
    int port = 0;
    parse_host_port_opt(hp, host, sizeof(host), &port);

    if (q_streq(host, "1.1.1.1") || q_streq(host, "1.0.0.1")) {
        q_strlcpy(out, "https://1.1.1.1/dns-query", cap);
    } else if (q_streq(host, "9.9.9.9") || q_streq(host, "149.112.112.112")) {
        q_strlcpy(out, "https://9.9.9.9/dns-query", cap);
    } else if (q_streq(host, "94.140.14.14") || q_streq(host, "94.140.15.15")) {
        q_strlcpy(out, "https://94.140.14.14/dns-query", cap);
    } else if (q_streq(host, "223.5.5.5") || q_streq(host, "223.6.6.6")) {
        q_strlcpy(out, "https://223.5.5.5/dns-query", cap);
    } else {
        q_strlcpy(out, "https://8.8.8.8/dns-query", cap);
    }
}

static QJsonVal *build_dns_server(const char *tag, const char *addr_raw, const char *detour, const char *domain_resolver) {
    QJsonVal *obj = qj_obj();
    qj_obj_set_str(obj, "tag", tag);

    char buf[256];
    q_strlcpy(buf, addr_raw ? addr_raw : "local", sizeof(buf));
    q_trim_inplace(buf);

    if (!buf[0] || q_strieq(buf, "local") || q_strieq(buf, "system")) {
        qj_obj_set_str(obj, "type", "local");
        return obj;
    }

    const char *type = "udp";
    const char *rest = buf;
    const char *path = NULL;
    int default_port = 53;

    if (q_starts_with_ci(buf, "https://")) {
        type = "https";
        rest = buf + 8;
        default_port = 443;
    } else if (q_starts_with_ci(buf, "h3://")) {
        type = "h3";
        rest = buf + 5;
        default_port = 443;
    } else if (q_starts_with_ci(buf, "tls://")) {
        type = "tls";
        rest = buf + 6;
        default_port = 853;
    } else if (q_starts_with_ci(buf, "quic://")) {
        type = "quic";
        rest = buf + 7;
        default_port = 853;
    } else if (q_starts_with_ci(buf, "tcp://")) {
        type = "tcp";
        rest = buf + 6;
        default_port = 53;
    } else if (q_starts_with_ci(buf, "udp://")) {
        type = "udp";
        rest = buf + 6;
        default_port = 53;
    }

    char hp[256];
    const char *slash = strchr(rest, '/');
    if (slash) {
        size_t n = (size_t)(slash - rest);
        if (n >= sizeof(hp)) n = sizeof(hp) - 1;
        memcpy(hp, rest, n);
        hp[n] = '\0';
        path = slash;
    } else {
        q_strlcpy(hp, rest, sizeof(hp));
    }

    char host[256];
    int port = 0;
    parse_host_port_opt(hp, host, sizeof(host), &port);

    qj_obj_set_str(obj, "type", type);
    qj_obj_set_str(obj, "server", host);
    if (port > 0 && port != default_port) {
        qj_obj_set_int(obj, "server_port", port);
    }
    if ((q_strieq(type, "https") || q_strieq(type, "h3")) && path && path[0]) {
        qj_obj_set_str(obj, "path", path);
    }
    if (!is_ip_literal(host) && domain_resolver && domain_resolver[0]) {
        qj_obj_set_str(obj, "domain_resolver", domain_resolver);
    }
    if (detour && detour[0]) {
        qj_obj_set_str(obj, "detour", detour);
    }
    return obj;
}

static QJsonVal *split_csv_str_array(const char *csv) {
    QJsonVal *arr = qj_arr();
    if (!csv || !*csv) return arr;
    char *copy = q_strdup(csv);
    if (!copy) return arr;
    char *cur = copy;
    while (cur && *cur) {
        char *sep = strpbrk(cur, ",;\r\n");
        if (sep) *sep = '\0';
        q_trim_inplace(cur);
        if (cur[0] && cur[0] != '#' && !(cur[0] == '/' && cur[1] == '/')) {
            qj_arr_add_str(arr, cur);
        }
        cur = sep ? (sep + 1) : NULL;
    }
    free(copy);
    return arr;
}

typedef struct QRuleSetItem {
    char tag[96];
    char url[512];
} QRuleSetItem;

typedef struct QRuleSetList {
    QRuleSetItem items[64];
    int count;
} QRuleSetList;

static void rs_list_add(QRuleSetList *list, const char *tag, const char *url) {
    if (!list || !tag || !tag[0] || !url || !url[0]) return;
    for (int i = 0; i < list->count; i++) {
        if (q_streq(list->items[i].tag, tag)) return;
    }
    if (list->count >= 64) return;
    q_strlcpy(list->items[list->count].tag, tag, sizeof(list->items[0].tag));
    q_strlcpy(list->items[list->count].url, url, sizeof(list->items[0].url));
    list->count++;
}

static bool resolve_rule_set_token(const char *tok_raw, char *out_tag, size_t tag_cap, char *out_url, size_t url_cap) {
    if (!tok_raw || !*tok_raw) return false;
    char tok[512];
    q_strlcpy(tok, tok_raw, sizeof(tok));
    q_trim_inplace(tok);
    if (!tok[0]) return false;

    const char *bar = strchr(tok, '|');
    if (bar && bar > tok) {
        size_t tlen = (size_t)(bar - tok);
        if (tlen >= tag_cap) tlen = tag_cap - 1;
        memcpy(out_tag, tok, tlen);
        out_tag[tlen] = '\0';
        q_trim_inplace(out_tag);
        q_strlcpy(out_url, bar + 1, url_cap);
        q_trim_inplace(out_url);
        return out_tag[0] && out_url[0];
    }

    if (q_starts_with_ci(tok, "http://") || q_starts_with_ci(tok, "https://")) {
        const char *slash = strrchr(tok, '/');
        const char *base = slash ? (slash + 1) : "custom-ruleset";
        q_strlcpy(out_tag, base, tag_cap);
        char *dot = strrchr(out_tag, '.');
        if (dot && q_strieq(dot, ".srs")) *dot = '\0';
        if (!out_tag[0]) q_strlcpy(out_tag, "custom-ruleset", tag_cap);
        q_strlcpy(out_url, tok, url_cap);
        return true;
    }

    q_strlcpy(out_tag, tok, tag_cap);
    if (q_strieq(tok, "throne-adblocksingbox") || q_strieq(tok, "adblocksingbox")) {
        q_strlcpy(out_tag, "throne-adblocksingbox", tag_cap);
        q_strlcpy(out_url, "https://cdn.jsdelivr.net/gh/217heidai/adblockfilters@main/rules/adblocksingbox.srs", url_cap);
        return true;
    }
    if (q_starts_with_ci(tok, "geoip-")) {
        snprintf(out_url, url_cap, "https://raw.githubusercontent.com/SagerNet/sing-geoip/rule-set/%.120s.srs", tok);
        return true;
    }
    if (q_starts_with_ci(tok, "geosite-")) {
        snprintf(out_url, url_cap, "https://raw.githubusercontent.com/SagerNet/sing-geosite/rule-set/%.120s.srs", tok);
        return true;
    }
    /* Unknown bare tag without URL: cannot fabricate remote URL safely. */
    out_url[0] = '\0';
    return false;
}

static QJsonVal *build_rule_set_tags_array(const char *csv, QRuleSetList *reg) {
    QJsonVal *tags = qj_arr();
    if (!csv || !*csv) return tags;
    char *copy = q_strdup(csv);
    if (!copy) return tags;
    char *cur = copy;
    while (cur && *cur) {
        char *sep = strpbrk(cur, ",;\r\n");
        if (sep) *sep = '\0';
        q_trim_inplace(cur);
        if (cur[0] && cur[0] != '#' && !(cur[0] == '/' && cur[1] == '/')) {
            char tag[96] = "", url[512] = "";
            if (resolve_rule_set_token(cur, tag, sizeof(tag), url, sizeof(url))) {
                if (reg) rs_list_add(reg, tag, url);
                qj_arr_add_str(tags, tag);
            } else if (tag[0]) {
                qj_arr_add_str(tags, tag);
            }
        }
        cur = sep ? (sep + 1) : NULL;
    }
    free(copy);
    return tags;
}

static bool append_bypass_domain_match_fields(const char *raw, QJsonVal *target_rule) {
    if (!raw || !*raw || !target_rule) return false;
    QJsonVal *exact = qj_arr();
    QJsonVal *suffix = qj_arr();
    QJsonVal *keyword = qj_arr();
    QJsonVal *regex = qj_arr();

    char *copy = q_strdup(raw);
    if (copy) {
        char *cur = copy;
        while (cur && *cur) {
            char *sep = strpbrk(cur, ",;\r\n");
            if (sep) *sep = '\0';
            q_trim_inplace(cur);
            if (cur[0] && cur[0] != '#' && !(cur[0] == '/' && cur[1] == '/')) {
                if (q_starts_with_ci(cur, "full:")) {
                    if (cur[5]) qj_arr_add_str(exact, cur + 5);
                } else if (q_starts_with_ci(cur, "domain:")) {
                    if (cur[7]) qj_arr_add_str(exact, cur + 7);
                } else if (q_starts_with_ci(cur, "keyword:")) {
                    if (cur[8]) qj_arr_add_str(keyword, cur + 8);
                } else if (q_starts_with_ci(cur, "regexp:")) {
                    if (cur[7]) qj_arr_add_str(regex, cur + 7);
                } else if (q_starts_with_ci(cur, "regex:")) {
                    if (cur[6]) qj_arr_add_str(regex, cur + 6);
                } else if (q_starts_with_ci(cur, "suffix:")) {
                    if (cur[7]) qj_arr_add_str(suffix, cur + 7);
                } else {
                    qj_arr_add_str(suffix, cur);
                }
            }
            cur = sep ? (sep + 1) : NULL;
        }
        free(copy);
    }

    size_t total = exact->u.arr.count + suffix->u.arr.count + keyword->u.arr.count + regex->u.arr.count;
    if (exact->u.arr.count > 0) qj_obj_set(target_rule, "domain", exact); else qj_free(exact);
    if (suffix->u.arr.count > 0) qj_obj_set(target_rule, "domain_suffix", suffix); else qj_free(suffix);
    if (keyword->u.arr.count > 0) qj_obj_set(target_rule, "domain_keyword", keyword); else qj_free(keyword);
    if (regex->u.arr.count > 0) qj_obj_set(target_rule, "domain_regex", regex); else qj_free(regex);
    return total > 0;
}

static QJsonVal *build_cidr_array(const char *raw) {
    QJsonVal *arr = qj_arr();
    if (!raw || !*raw) return arr;
    char *copy = q_strdup(raw);
    if (!copy) return arr;
    char *cur = copy;
    while (cur && *cur) {
        char *sep = strpbrk(cur, ",;\r\n");
        if (sep) *sep = '\0';
        q_trim_inplace(cur);
        if (cur[0] && cur[0] != '#' && !(cur[0] == '/' && cur[1] == '/')) {
            if (strchr(cur, '/')) {
                qj_arr_add_str(arr, cur);
            } else if (is_ip_literal(cur)) {
                char cidr[128];
                snprintf(cidr, sizeof(cidr), "%s%s", cur, strchr(cur, ':') ? "/128" : "/32");
                qj_arr_add_str(arr, cidr);
            }
        }
        cur = sep ? (sep + 1) : NULL;
    }
    free(copy);
    return arr;
}

static void add_str_unique(QJsonVal *arr, const char *s);
static void normalize_win_path_str(const char *src, char *dst, size_t cap);

static void build_process_arrays(const char *raw, QJsonVal **out_names, QJsonVal **out_paths) {
    QJsonVal *names = qj_arr();
    QJsonVal *paths = qj_arr();
    if (raw && *raw) {
        char *copy = q_strdup(raw);
        if (copy) {
            char *cur = copy;
            while (cur && *cur) {
                char *sep = strpbrk(cur, ",;\r\n");
                if (sep) *sep = '\0';
                q_trim_inplace(cur);
                if (cur[0] && cur[0] != '#' && !(cur[0] == '/' && cur[1] == '/')) {
                    const char *bs = strrchr(cur, '\\');
                    const char *fs = strrchr(cur, '/');
                    const char *base = cur;
                    if (bs && bs >= base) base = bs + 1;
                    if (fs && fs >= base) base = fs + 1;

                    /* Always add basename and its case variants to process_name */
                    if (base && base[0]) {
                        add_str_unique(names, base);
                        char lower[256], upper[256], cap[256];
                        q_strlcpy(lower, base, sizeof(lower));
                        q_strlcpy(upper, base, sizeof(upper));
                        q_strlcpy(cap, base, sizeof(cap));
                        for (size_t ci = 0; lower[ci]; ci++) lower[ci] = (char)tolower((unsigned char)lower[ci]);
                        for (size_t ci = 0; upper[ci]; ci++) upper[ci] = (char)toupper((unsigned char)upper[ci]);
                        if (cap[0]) cap[0] = (char)toupper((unsigned char)cap[0]);
                        add_str_unique(names, lower);
                        add_str_unique(names, upper);
                        add_str_unique(names, cap);
                    }

                    if (strchr(cur, '\\') || strchr(cur, '/')) {
                        char norm_w[512], norm_u[512];
                        normalize_win_path_str(cur, norm_w, sizeof(norm_w));
                        add_str_unique(paths, norm_w);
                        q_strlcpy(norm_u, norm_w, sizeof(norm_u));
                        for (size_t ui = 0; norm_u[ui]; ui++) if (norm_u[ui] == '\\') norm_u[ui] = '/';
                        add_str_unique(paths, norm_u);
                    }
                }
                cur = sep ? (sep + 1) : NULL;
            }
            free(copy);
        }
    }
    *out_names = names;
    *out_paths = paths;
}

static QJsonVal *build_wg_address_array(const char *csv) {
    QJsonVal *arr = qj_arr();
    const char *src = (csv && csv[0]) ? csv : "10.0.0.2/32";
    char *copy = q_strdup(src);
    if (!copy) {
        qj_arr_add_str(arr, "10.0.0.2/32");
        return arr;
    }
    char *cur = copy;
    while (cur && *cur) {
        char *comma = strchr(cur, ',');
        if (comma) *comma = '\0';
        q_trim_inplace(cur);
        if (cur[0]) {
            if (strchr(cur, '/')) {
                qj_arr_add_str(arr, cur);
            } else {
                char with_cidr[128];
                snprintf(with_cidr, sizeof(with_cidr), "%s%s",
                         cur, strchr(cur, ':') ? "/128" : "/32");
                qj_arr_add_str(arr, with_cidr);
            }
        }
        cur = comma ? (comma + 1) : NULL;
    }
    free(copy);
    if (arr->u.arr.count == 0) {
        qj_arr_add_str(arr, "10.0.0.2/32");
    }
    return arr;
}

static QJsonVal *build_tls_obj(const QTlsConfig *tls, const char *server_fallback, bool allow_utls) {
    if (!tls || !tls->enabled) return NULL;
    QJsonVal *obj = qj_obj();
    qj_obj_set_bool(obj, "enabled", true);
    if (tls->disable_sni) {
        qj_obj_set_bool(obj, "disable_sni", true);
    } else if (tls->server_name[0]) {
        qj_obj_set_str(obj, "server_name", tls->server_name);
    } else if (server_fallback && server_fallback[0] && !is_ip_literal(server_fallback)) {
        qj_obj_set_str(obj, "server_name", server_fallback);
    }

    if (tls->insecure) qj_obj_set_bool(obj, "insecure", true);
    if (tls->alpn[0]) {
        QJsonVal *alpn = split_csv_str_array(tls->alpn);
        if (alpn->u.arr.count > 0) qj_obj_set(obj, "alpn", alpn);
        else qj_free(alpn);
    }

    if (allow_utls && (tls->utls_enabled || tls->reality_enabled)) {
        char fp[64];
        q_strlcpy(fp, tls->utls_fingerprint, sizeof(fp));
        q_trim_inplace(fp);
        if (!q_strieq(fp, "unsafe") && !q_strieq(fp, "none")) {
            QJsonVal *utls = qj_obj();
            qj_obj_set_bool(utls, "enabled", true);
            qj_obj_set_str(utls, "fingerprint", fp[0] ? fp : "chrome");
            qj_obj_set(obj, "utls", utls);
        }
    }

    if (tls->reality_enabled) {
        char pbk[128], sid[64];
        q_strlcpy(pbk, tls->reality_public_key, sizeof(pbk));
        q_strlcpy(sid, tls->reality_short_id, sizeof(sid));
        q_trim_inplace(pbk);
        q_trim_inplace(sid);

        QJsonVal *rl = qj_obj();
        qj_obj_set_bool(rl, "enabled", true);
        qj_obj_set_str(rl, "public_key", pbk);
        if (sid[0]) qj_obj_set_str(rl, "short_id", sid);
        qj_obj_set(obj, "reality", rl);
    }

    return obj;
}

static void extract_ws_ed_path(const char *raw_path, int existing_ed, char *out_path, size_t cap, int *out_ed) {
    q_strlcpy(out_path, (raw_path && raw_path[0]) ? raw_path : "/", cap);
    int ed = existing_ed;
    char *q = strstr(out_path, "?ed=");
    if (!q) q = strstr(out_path, "&ed=");
    if (q) {
        int parsed = atoi(q + 4);
        if (parsed > 0 && ed <= 0) ed = parsed;
        if (q[0] == '?' && strchr(q + 4, '&')) {
            /* preserve remaining query params */
            char *amp = strchr(q + 4, '&');
            *q = '?';
            memmove(q + 1, amp + 1, strlen(amp + 1) + 1);
        } else {
            *q = '\0';
        }
        if (!out_path[0]) q_strlcpy(out_path, "/", cap);
    }
    *out_ed = ed;
}

static QJsonVal *build_transport_obj(const QTransportConfig *tr) {
    if (!tr || !tr->type[0] || q_strieq(tr->type, "tcp") || q_strieq(tr->type, "raw")) return NULL;
    const char *tp = tr->type;
    if (q_strieq(tp, "websocket")) tp = "ws";

    QJsonVal *obj = qj_obj();
    qj_obj_set_str(obj, "type", tp);

    if (q_strieq(tp, "ws")) {
        char path[512];
        int ed = 0;
        extract_ws_ed_path(tr->path, tr->max_early_data, path, sizeof(path), &ed);
        qj_obj_set_str(obj, "path", path);
        if (tr->host[0]) {
            QJsonVal *hdr = qj_obj();
            qj_obj_set_str(hdr, "Host", tr->host);
            qj_obj_set(obj, "headers", hdr);
        }
        if (ed > 0) {
            qj_obj_set_int(obj, "max_early_data", ed);
            qj_obj_set_str(obj, "early_data_header_name",
                tr->early_data_header_name[0] ? tr->early_data_header_name : "Sec-WebSocket-Protocol");
        }
    } else if (q_strieq(tp, "http")) {
        if (tr->host[0]) {
            qj_obj_set(obj, "host", split_csv_str_array(tr->host));
        }
        if (tr->path[0]) qj_obj_set_str(obj, "path", tr->path);
    } else if (q_strieq(tp, "httpupgrade")) {
        if (tr->host[0]) qj_obj_set_str(obj, "host", tr->host);
        if (tr->path[0]) qj_obj_set_str(obj, "path", tr->path);
    } else if (q_strieq(tp, "grpc")) {
        const char *sn = tr->service_name[0] ? tr->service_name : tr->path;
        if (sn && sn[0]) qj_obj_set_str(obj, "service_name", sn);
    }

    return obj;
}

static QJsonVal *build_wg_reserved_array(const char *res_str) {
    if (!res_str || !*res_str) return NULL;
    if (strchr(res_str, ',')) {
        int v[3] = {0, 0, 0};
        if (sscanf(res_str, "%d , %d , %d", &v[0], &v[1], &v[2]) == 3) {
            QJsonVal *arr = qj_arr();
            qj_arr_add_int(arr, v[0] & 0xFF);
            qj_arr_add_int(arr, v[1] & 0xFF);
            qj_arr_add_int(arr, v[2] & 0xFF);
            return arr;
        }
    }
    uint8_t *dec = NULL;
    size_t dlen = 0;
    if (q_base64_decode(res_str, strlen(res_str), &dec, &dlen)) {
        if (dlen >= 3) {
            QJsonVal *arr = qj_arr();
            qj_arr_add_int(arr, dec[0]);
            qj_arr_add_int(arr, dec[1]);
            qj_arr_add_int(arr, dec[2]);
            free(dec);
            return arr;
        }
        free(dec);
    }
    return NULL;
}

static QJsonVal *build_server_ports_array(const char *mport) {
    if (!mport || !*mport) return NULL;
    QJsonVal *arr = qj_arr();
    char *copy = q_strdup(mport);
    if (!copy) { qj_free(arr); return NULL; }
    char *cur = copy;
    while (cur && *cur) {
        char *comma = strchr(cur, ',');
        if (comma) *comma = '\0';
        q_trim_inplace(cur);
        if (cur[0]) {
            char *dash = strchr(cur, '-');
            char item[64];
            if (dash) {
                *dash = ':';
                q_strlcpy(item, cur, sizeof(item));
            } else if (strchr(cur, ':')) {
                q_strlcpy(item, cur, sizeof(item));
            } else {
                int p = atoi(cur);
                if (p > 0) snprintf(item, sizeof(item), "%d:%d", p, p);
                else item[0] = '\0';
            }
            if (item[0]) qj_arr_add_str(arr, item);
        }
        cur = comma ? (comma + 1) : NULL;
    }
    free(copy);
    if (arr->u.arr.count == 0) {
        qj_free(arr);
        return NULL;
    }
    return arr;
}

static bool vless_flow_valid_for_tcp_tls(const QProfile *p) {
    if (!p || !p->flow[0] || q_strieq(p->flow, "none")) return false;
    if (!p->tls.enabled) return false;
    const char *tp = p->transport.type;
    return !tp[0] || q_strieq(tp, "tcp") || q_strieq(tp, "raw");
}

static QJsonVal *build_socks_bridge_outbound(const char *tag, int port, const char *auth) {
    QJsonVal *ob = qj_obj();
    qj_obj_set_str(ob, "type", "socks");
    qj_obj_set_str(ob, "tag", tag);
    qj_obj_set_str(ob, "version", "5");
    qj_obj_set_str(ob, "server", "127.0.0.1");
    qj_obj_set_int(ob, "server_port", port);
    qj_obj_set_str(ob, "username", auth);
    qj_obj_set_str(ob, "password", auth);
    return ob;
}

static const char *normalize_xray_net(const char *t) {
    if (!t || !t[0] || q_strieq(t, "tcp") || q_strieq(t, "raw")) return "raw";
    if (q_strieq(t, "splithttp") || q_strieq(t, "xhttp")) return "xhttp";
    if (q_strieq(t, "websocket") || q_strieq(t, "ws")) return "ws";
    if (q_strieq(t, "mkcp") || q_strieq(t, "kcp")) return "kcp";
    if (q_strieq(t, "grpc")) return "grpc";
    if (q_strieq(t, "httpupgrade")) return "httpupgrade";
    return t;
}

static QJsonVal *build_xray_stream_settings(const QProfile *p) {
    QJsonVal *ss = qj_obj();
    const char *net = normalize_xray_net(p->transport.type);
    const char *sec = p->tls.reality_enabled ? "reality" : (p->tls.enabled ? "tls" : "none");

    qj_obj_set_str(ss, "network", net);
    qj_obj_set_str(ss, "security", sec);

    if (q_streq(sec, "tls")) {
        QJsonVal *ts = qj_obj();
        if (!p->tls.disable_sni) {
            if (p->tls.server_name[0]) qj_obj_set_str(ts, "serverName", p->tls.server_name);
            else if (p->server[0] && !is_ip_literal(p->server)) qj_obj_set_str(ts, "serverName", p->server);
        }
        if (p->tls.alpn[0]) {
            QJsonVal *alpn = split_csv_str_array(p->tls.alpn);
            if (alpn->u.arr.count > 0) qj_obj_set(ts, "alpn", alpn);
            else qj_free(alpn);
        }
        char fp[64];
        q_strlcpy(fp, p->tls.utls_fingerprint, sizeof(fp));
        q_trim_inplace(fp);
        if (!q_strieq(fp, "unsafe") && !q_strieq(fp, "none")) {
            qj_obj_set_str(ts, "fingerprint", fp[0] ? fp : "chrome");
        }
        if (p->tls.insecure) {
            qj_obj_set_bool(ts, "allowInsecure", true);
        }
        qj_obj_set(ss, "tlsSettings", ts);
    } else if (q_streq(sec, "reality")) {
        QJsonVal *rl = qj_obj();
        qj_obj_set_bool(rl, "show", false);
        if (p->tls.server_name[0]) qj_obj_set_str(rl, "serverName", p->tls.server_name);
        else if (p->server[0] && !is_ip_literal(p->server)) qj_obj_set_str(rl, "serverName", p->server);

        char fp[64];
        q_strlcpy(fp, p->tls.utls_fingerprint, sizeof(fp));
        q_trim_inplace(fp);
        if (!q_strieq(fp, "unsafe") && !q_strieq(fp, "none")) {
            qj_obj_set_str(rl, "fingerprint", fp[0] ? fp : "chrome");
        }

        char pbk[128], sid[64], spx[256];
        q_strlcpy(pbk, p->tls.reality_public_key, sizeof(pbk));
        q_strlcpy(sid, p->tls.reality_short_id, sizeof(sid));
        q_strlcpy(spx, p->spider_x, sizeof(spx));
        q_trim_inplace(pbk);
        q_trim_inplace(sid);
        q_trim_inplace(spx);

        if (pbk[0]) qj_obj_set_str(rl, "password", pbk);
        if (sid[0]) qj_obj_set_str(rl, "shortId", sid);
        if (spx[0]) {
            if (spx[0] == '/') {
                qj_obj_set_str(rl, "spiderX", spx);
            } else {
                char spx_slash[260];
                snprintf(spx_slash, sizeof(spx_slash), "/%s", spx);
                qj_obj_set_str(rl, "spiderX", spx_slash);
            }
        }
        if (p->reality_pqv && p->reality_pqv[0]) {
            char *pqv = q_strdup(p->reality_pqv);
            if (pqv) {
                q_trim_inplace(pqv);
                if (pqv[0]) qj_obj_set_str(rl, "mldsa65Verify", pqv);
                free(pqv);
            }
        }
        qj_obj_set(ss, "realitySettings", rl);
    }

    if (q_streq(net, "ws")) {
        QJsonVal *ws = qj_obj();
        char clean_path[512];
        int ed = 0;
        extract_ws_ed_path(p->transport.path, p->transport.max_early_data, clean_path, sizeof(clean_path), &ed);
        if (ed > 0) {
            char full_path[544];
            snprintf(full_path, sizeof(full_path), "%s%sed=%d",
                     clean_path, strchr(clean_path, '?') ? "&" : "?", ed);
            qj_obj_set_str(ws, "path", full_path);
        } else {
            qj_obj_set_str(ws, "path", clean_path);
        }
        if (p->transport.host[0]) qj_obj_set_str(ws, "host", p->transport.host);
        qj_obj_set(ss, "wsSettings", ws);
    } else if (q_streq(net, "httpupgrade")) {
        QJsonVal *hu = qj_obj();
        char clean_path[512];
        int ed = 0;
        extract_ws_ed_path(p->transport.path, p->transport.max_early_data, clean_path, sizeof(clean_path), &ed);
        if (ed > 0) {
            char full_path[544];
            snprintf(full_path, sizeof(full_path), "%s%sed=%d",
                     clean_path, strchr(clean_path, '?') ? "&" : "?", ed);
            qj_obj_set_str(hu, "path", full_path);
        } else if (p->transport.path[0]) {
            qj_obj_set_str(hu, "path", clean_path);
        }
        if (p->transport.host[0]) qj_obj_set_str(hu, "host", p->transport.host);
        qj_obj_set(ss, "httpupgradeSettings", hu);
    } else if (q_streq(net, "grpc")) {
        QJsonVal *gr = qj_obj();
        if (p->authority[0]) qj_obj_set_str(gr, "authority", p->authority);
        const char *sn = p->transport.service_name[0] ? p->transport.service_name : p->transport.path;
        if (sn && sn[0]) qj_obj_set_str(gr, "serviceName", sn);
        if (q_strieq(p->transport_mode, "multi")) qj_obj_set_bool(gr, "multiMode", true);
        qj_obj_set(ss, "grpcSettings", gr);
    } else if (q_streq(net, "xhttp")) {
        QJsonVal *xh = qj_obj();
        if (p->transport.host[0]) qj_obj_set_str(xh, "host", p->transport.host);
        if (p->transport.path[0]) qj_obj_set_str(xh, "path", p->transport.path);
        if (p->transport_mode[0]) qj_obj_set_str(xh, "mode", p->transport_mode);
        if (p->xhttp_extra && p->xhttp_extra[0]) {
            QJsonVal *ex = qj_parse(p->xhttp_extra, strlen(p->xhttp_extra));
            if (ex && ex->type == QJSON_OBJECT) {
                qj_obj_set(xh, "extra", ex);
            } else {
                qj_free(ex);
            }
        }
        qj_obj_set(ss, "xhttpSettings", xh);
    } else if (q_streq(net, "kcp")) {
        QJsonVal *kcp = qj_obj();
        qj_obj_set_int(kcp, "mtu", 1350);
        qj_obj_set_int(kcp, "tti", 50);
        qj_obj_set(ss, "kcpSettings", kcp);
    }

    return ss;
}

static QJsonVal *build_xray_outbound(const QProfile *p, const char *xray_tag, char *out_err, size_t err_cap) {
    if (!p || !xray_tag) return NULL;
    QJsonVal *ob = qj_obj();
    qj_obj_set_str(ob, "tag", xray_tag);

    if (p->proto == QPROTO_VLESS) {
        qj_obj_set_str(ob, "protocol", "vless");
        QJsonVal *settings = qj_obj();
        qj_obj_set_str(settings, "address", p->server);
        qj_obj_set_int(settings, "port", p->port > 0 ? p->port : 443);
        qj_obj_set_str(settings, "id", p->uuid);
        qj_obj_set_str(settings, "encryption",
                       (p->vless_encryption && p->vless_encryption[0]) ? p->vless_encryption : "none");
        if (vless_flow_valid_for_tcp_tls(p)) {
            qj_obj_set_str(settings, "flow", p->flow);
        }
        qj_obj_set(ob, "settings", settings);
    } else if (p->proto == QPROTO_VMESS) {
        qj_obj_set_str(ob, "protocol", "vmess");
        QJsonVal *settings = qj_obj();
        QJsonVal *vnext = qj_arr();
        QJsonVal *srv = qj_obj();
        qj_obj_set_str(srv, "address", p->server);
        qj_obj_set_int(srv, "port", p->port > 0 ? p->port : 443);
        QJsonVal *users = qj_arr();
        QJsonVal *u = qj_obj();
        qj_obj_set_str(u, "id", p->uuid);
        qj_obj_set_int(u, "alterId", p->alter_id);
        qj_obj_set_str(u, "security", p->security[0] ? p->security : "auto");
        qj_arr_add(users, u);
        qj_obj_set(srv, "users", users);
        qj_arr_add(vnext, srv);
        qj_obj_set(settings, "vnext", vnext);
        qj_obj_set(ob, "settings", settings);
    } else if (p->proto == QPROTO_TROJAN) {
        qj_obj_set_str(ob, "protocol", "trojan");
        QJsonVal *settings = qj_obj();
        QJsonVal *srvs = qj_arr();
        QJsonVal *srv = qj_obj();
        qj_obj_set_str(srv, "address", p->server);
        qj_obj_set_int(srv, "port", p->port > 0 ? p->port : 443);
        qj_obj_set_str(srv, "password", p->password);
        qj_arr_add(srvs, srv);
        qj_obj_set(settings, "servers", srvs);
        qj_obj_set(ob, "settings", settings);
    } else if (p->proto == QPROTO_SS) {
        qj_obj_set_str(ob, "protocol", "shadowsocks");
        QJsonVal *settings = qj_obj();
        QJsonVal *srvs = qj_arr();
        QJsonVal *srv = qj_obj();
        qj_obj_set_str(srv, "address", p->server);
        qj_obj_set_int(srv, "port", p->port > 0 ? p->port : 8388);
        qj_obj_set_str(srv, "method", p->method[0] ? p->method : "aes-256-gcm");
        qj_obj_set_str(srv, "password", p->password);
        qj_arr_add(srvs, srv);
        qj_obj_set(settings, "servers", srvs);
        qj_obj_set(ob, "settings", settings);
    } else {
        qj_free(ob);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Protocol %s cannot run in Xray sidecar", qproto_name(p->proto));
        return NULL;
    }

    qj_obj_set(ob, "streamSettings", build_xray_stream_settings(p));
    return ob;
}

static QJsonVal *build_xray_socks_inbound(const char *tag, int port, const char *auth) {
    QJsonVal *inb = qj_obj();
    qj_obj_set_str(inb, "tag", tag);
    qj_obj_set_str(inb, "listen", "127.0.0.1");
    qj_obj_set_int(inb, "port", port);
    qj_obj_set_str(inb, "protocol", "socks");

    QJsonVal *settings = qj_obj();
    qj_obj_set_str(settings, "auth", "password");
    qj_obj_set_bool(settings, "udp", true);
    QJsonVal *accts = qj_arr();
    QJsonVal *acct = qj_obj();
    qj_obj_set_str(acct, "user", auth);
    qj_obj_set_str(acct, "pass", auth);
    qj_arr_add(accts, acct);
    qj_obj_set(settings, "accounts", accts);

    qj_obj_set(inb, "settings", settings);
    return inb;
}

static QJsonVal *build_xray_doc(bool debug_core, QJsonVal *inbounds, QJsonVal *outbounds, QJsonVal *rules) {
    QJsonVal *xroot = qj_obj();
    QJsonVal *log = qj_obj();
    qj_obj_set_str(log, "loglevel", debug_core ? "info" : "warning");
    qj_obj_set_str(log, "access", debug_core ? "" : "none");
    qj_obj_set(xroot, "log", log);
    qj_obj_set(xroot, "inbounds", inbounds);
    qj_obj_set(xroot, "outbounds", outbounds);
    QJsonVal *routing = qj_obj();
    qj_obj_set_str(routing, "domainStrategy", "AsIs");
    qj_obj_set(routing, "rules", rules);
    qj_obj_set(xroot, "routing", routing);
    return xroot;
}

static QJsonVal *build_profile_node(const QProfile *p, const char *tag, bool *out_is_endpoint, char *out_err, size_t err_cap) {
    *out_is_endpoint = false;
    if (!p) return NULL;

    if (p->proto == QPROTO_CUSTOM) {
        if (!p->custom_json || !p->custom_json[0]) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "Custom profile JSON is empty");
            return NULL;
        }
        QJsonVal *c = qj_parse(p->custom_json, strlen(p->custom_json));
        if (!c || c->type != QJSON_OBJECT) {
            qj_free(c);
            if (out_err && err_cap) snprintf(out_err, err_cap, "Custom profile JSON must be an object");
            return NULL;
        }
        const char *tp = qj_obj_get_str(c, "type", "");
        if (q_strieq(tp, "wireguard")) *out_is_endpoint = true;
        qj_obj_set_str(c, "tag", tag);
        return c;
    }

    if (p->proto == QPROTO_WIREGUARD) {
        *out_is_endpoint = true;
        QJsonVal *ep = qj_obj();
        qj_obj_set_str(ep, "type", "wireguard");
        qj_obj_set_str(ep, "tag", tag);
        qj_obj_set(ep, "address", build_wg_address_array(p->wg_local_address));
        qj_obj_set_str(ep, "private_key", p->wg_private_key);
        qj_obj_set_int(ep, "mtu", p->wg_mtu > 0 ? p->wg_mtu : 1408);

        QJsonVal *peers = qj_arr();
        QJsonVal *peer = qj_obj();
        qj_obj_set_str(peer, "address", p->server);
        qj_obj_set_int(peer, "port", p->port > 0 ? p->port : 51820);
        qj_obj_set_str(peer, "public_key", p->wg_peer_public_key);
        if (p->wg_preshared_key[0]) qj_obj_set_str(peer, "pre_shared_key", p->wg_preshared_key);
        QJsonVal *aips = qj_arr();
        qj_arr_add_str(aips, "0.0.0.0/0");
        qj_arr_add_str(aips, "::/0");
        qj_obj_set(peer, "allowed_ips", aips);
        if (p->wg_keepalive > 0) qj_obj_set_int(peer, "persistent_keepalive_interval", p->wg_keepalive);
        QJsonVal *res = build_wg_reserved_array(p->wg_reserved);
        if (res) qj_obj_set(peer, "reserved", res);
        qj_arr_add(peers, peer);
        qj_obj_set(ep, "peers", peers);
        return ep;
    }

    QJsonVal *ob = qj_obj();
    qj_obj_set_str(ob, "tag", tag);
    qj_obj_set_str(ob, "server", p->server);
    if (p->port > 0) qj_obj_set_int(ob, "server_port", p->port);

    if (p->proto == QPROTO_VLESS) {
        qj_obj_set_str(ob, "type", "vless");
        qj_obj_set_str(ob, "uuid", p->uuid);
        if (vless_flow_valid_for_tcp_tls(p)) qj_obj_set_str(ob, "flow", p->flow);
        if (p->packet_encoding[0]) qj_obj_set_str(ob, "packet_encoding", p->packet_encoding);
    } else if (p->proto == QPROTO_VMESS) {
        qj_obj_set_str(ob, "type", "vmess");
        qj_obj_set_str(ob, "uuid", p->uuid);
        qj_obj_set_str(ob, "security", p->security[0] ? p->security : "auto");
        qj_obj_set_int(ob, "alter_id", p->alter_id);
    } else if (p->proto == QPROTO_TROJAN) {
        qj_obj_set_str(ob, "type", "trojan");
        qj_obj_set_str(ob, "password", p->password);
    } else if (p->proto == QPROTO_SS) {
        qj_obj_set_str(ob, "type", "shadowsocks");
        qj_obj_set_str(ob, "method", p->method);
        qj_obj_set_str(ob, "password", p->password);
        if (p->plugin[0]) qj_obj_set_str(ob, "plugin", p->plugin);
        if (p->plugin_opts[0]) qj_obj_set_str(ob, "plugin_opts", p->plugin_opts);
    } else if (p->proto == QPROTO_HYSTERIA2) {
        qj_obj_set_str(ob, "type", "hysteria2");
        qj_obj_set_str(ob, "password", p->password);
        QJsonVal *sp = build_server_ports_array(p->server_ports);
        if (sp) {
            qj_obj_set(ob, "server_ports", sp);
            qj_obj_del(ob, "server_port");
        }
        if (p->up_mbps > 0) qj_obj_set_int(ob, "up_mbps", p->up_mbps);
        if (p->down_mbps > 0) qj_obj_set_int(ob, "down_mbps", p->down_mbps);
        if (p->obfs_type[0]) {
            QJsonVal *obfs = qj_obj();
            qj_obj_set_str(obfs, "type", p->obfs_type);
            if (p->obfs_password[0]) qj_obj_set_str(obfs, "password", p->obfs_password);
            qj_obj_set(ob, "obfs", obfs);
        }
    } else if (p->proto == QPROTO_HYSTERIA) {
        qj_obj_set_str(ob, "type", "hysteria");
        if (p->auth_str[0]) qj_obj_set_str(ob, "auth_str", p->auth_str);
        qj_obj_set_int(ob, "up_mbps", p->up_mbps > 0 ? p->up_mbps : 100);
        qj_obj_set_int(ob, "down_mbps", p->down_mbps > 0 ? p->down_mbps : 100);
        if (p->obfs_password[0]) qj_obj_set_str(ob, "obfs", p->obfs_password);
    } else if (p->proto == QPROTO_TUIC) {
        qj_obj_set_str(ob, "type", "tuic");
        qj_obj_set_str(ob, "uuid", p->uuid);
        if (p->password[0]) qj_obj_set_str(ob, "password", p->password);
        qj_obj_set_str(ob, "congestion_control", p->congestion_control[0] ? p->congestion_control : "bbr");
        qj_obj_set_str(ob, "udp_relay_mode", p->udp_relay_mode[0] ? p->udp_relay_mode : "native");
        if (p->zero_rtt) qj_obj_set_bool(ob, "zero_rtt_handshake", true);
    } else if (p->proto == QPROTO_SOCKS) {
        qj_obj_set_str(ob, "type", "socks");
        qj_obj_set_str(ob, "version", "5");
        if (p->username[0]) qj_obj_set_str(ob, "username", p->username);
        if (p->password[0]) qj_obj_set_str(ob, "password", p->password);
    } else if (p->proto == QPROTO_HTTP) {
        qj_obj_set_str(ob, "type", "http");
        if (p->username[0]) qj_obj_set_str(ob, "username", p->username);
        if (p->password[0]) qj_obj_set_str(ob, "password", p->password);
    } else if (p->proto == QPROTO_ANYTLS) {
        qj_obj_set_str(ob, "type", "anytls");
        qj_obj_set_str(ob, "password", p->password);
        if (p->idle_session_check_interval[0]) qj_obj_set_str(ob, "idle_session_check_interval", p->idle_session_check_interval);
        if (p->idle_session_timeout[0]) qj_obj_set_str(ob, "idle_session_timeout", p->idle_session_timeout);
        if (p->min_idle_session > 0) qj_obj_set_int(ob, "min_idle_session", p->min_idle_session);
    }

    /* sing-box forbids tls.utls on QUIC-based transports (Hysteria, Hysteria2, TUIC, quic transport). */
    bool allow_utls = (p->proto != QPROTO_HYSTERIA && p->proto != QPROTO_HYSTERIA2 &&
                       p->proto != QPROTO_TUIC && !q_strieq(p->transport.type, "quic"));
    QJsonVal *tls = build_tls_obj(&p->tls, p->server, allow_utls);
    if (tls) qj_obj_set(ob, "tls", tls);

    if (p->proto == QPROTO_VLESS || p->proto == QPROTO_VMESS || p->proto == QPROTO_TROJAN) {
        QJsonVal *tr = build_transport_obj(&p->transport);
        if (tr) qj_obj_set(ob, "transport", tr);
    }

    return ob;
}

static void add_cidr_unique(QJsonVal *arr, const char *raw) {
    if (!arr || !raw || !raw[0]) return;
    char buf[160];
    if (strchr(raw, '/')) {
        q_strlcpy(buf, raw, sizeof(buf));
    } else if (strchr(raw, ':')) {
        snprintf(buf, sizeof(buf), "%s/128", raw);
    } else {
        snprintf(buf, sizeof(buf), "%s/32", raw);
    }
    for (size_t i = 0; i < arr->u.arr.count; i++) {
        const QJsonVal *it = arr->u.arr.items[i];
        if (it && it->type == QJSON_STRING && q_strieq(it->u.string, buf)) return;
    }
    qj_arr_add_str(arr, buf);
}

static void add_str_unique(QJsonVal *arr, const char *s) {
    if (!arr || !s || !s[0]) return;
    for (size_t i = 0; i < arr->u.arr.count; i++) {
        const QJsonVal *it = arr->u.arr.items[i];
        if (it && it->type == QJSON_STRING && q_strieq(it->u.string, s)) return;
    }
    qj_arr_add_str(arr, s);
}

static void add_str_unique_cs(QJsonVal *arr, const char *s) {
    if (!arr || !s || !s[0]) return;
    for (size_t i = 0; i < arr->u.arr.count; i++) {
        const QJsonVal *it = arr->u.arr.items[i];
        if (it && it->type == QJSON_STRING && q_streq(it->u.string, s)) return;
    }
    qj_arr_add_str(arr, s);
}

static void normalize_win_path_str(const char *src, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!src) return;
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        dst[j++] = (src[i] == '/') ? '\\' : src[i];
    }
    dst[j] = '\0';
}

static void append_process_regex_token(QJsonVal *arr, const char *tok, bool is_path) {
    if (!arr || !tok || !tok[0]) return;
    char norm[600];
    if (is_path) normalize_win_path_str(tok, norm, sizeof(norm));
    else q_strlcpy(norm, tok, sizeof(norm));

    char pat[1280];
    size_t o = 0;
    const char *pfx = is_path ? "(?i)^" : "(?i)(?:^|[\\\\/])";
    size_t plen = strlen(pfx);
    if (plen + 4 >= sizeof(pat)) return;
    memcpy(pat, pfx, plen);
    o = plen;

    for (size_t i = 0; norm[i] && o + 4 < sizeof(pat); i++) {
        unsigned char c = (unsigned char)norm[i];
        if (strchr(".+*?()[]{}^$|\\", (int)c)) {
            pat[o++] = '\\';
        }
        pat[o++] = (char)c;
    }
    if (o + 2 < sizeof(pat)) {
        pat[o++] = '$';
        pat[o] = '\0';
        add_str_unique_cs(arr, pat);
    }
}

static void append_split_dest_domain_rules(const QAppData *app, QJsonVal *rules_arr, const char *target_key, const char *target_val) {
    if (!app || !app->split.enabled || app->split_dest_count <= 0) return;
    QJsonVal *domains = qj_arr();
    QJsonVal *suffixes = qj_arr();
    for (int i = 0; i < app->split_dest_count; i++) {
        const QSplitDestRule *r = &app->split_dests[i];
        if (!r->enabled || r->kind != QDEST_DOMAIN || !r->value[0]) continue;
        if (strncmp(r->value, "*.", 2) == 0 && r->value[2]) {
            char dot_suf[260];
            snprintf(dot_suf, sizeof(dot_suf), ".%s", r->value + 2);
            add_str_unique(domains, r->value + 2);
            add_str_unique(suffixes, dot_suf);
        } else {
            char dot_suf[260];
            snprintf(dot_suf, sizeof(dot_suf), ".%s", r->value);
            add_str_unique(domains, r->value);
            add_str_unique(suffixes, dot_suf);
        }
    }
    if (domains->u.arr.count > 0) {
        QJsonVal *rd = qj_obj();
        qj_obj_set(rd, "domain", domains);
        qj_obj_set_str(rd, "action", "route");
        qj_obj_set_str(rd, target_key, target_val);
        qj_arr_add(rules_arr, rd);
    } else {
        qj_free(domains);
    }
    if (suffixes->u.arr.count > 0) {
        QJsonVal *rs = qj_obj();
        qj_obj_set(rs, "domain_suffix", suffixes);
        qj_obj_set_str(rs, "action", "route");
        qj_obj_set_str(rs, target_key, target_val);
        qj_arr_add(rules_arr, rs);
    } else {
        qj_free(suffixes);
    }
}

static bool add_user_rule(const QRouteRule *r, QJsonVal *rules_arr, QRuleSetList *rs_reg) {
    if (!r || !r->enabled || !r->match_value[0]) return false;
    QJsonVal *rule = qj_obj();

    if (q_strieq(r->match_type, "port")) {
        QJsonVal *ports = qj_arr();
        char *copy = q_strdup(r->match_value);
        char *cur = copy;
        while (cur && *cur) {
            char *sep = strpbrk(cur, ",;\r\n");
            if (sep) *sep = '\0';
            q_trim_inplace(cur);
            int pt = atoi(cur);
            if (pt > 0 && pt <= 65535) qj_arr_add_int(ports, pt);
            cur = sep ? (sep + 1) : NULL;
        }
        free(copy);
        if (ports->u.arr.count == 0) { qj_free(ports); qj_free(rule); return false; }
        qj_obj_set(rule, "port", ports);
    } else if (q_strieq(r->match_type, "protocol")) {
        QJsonVal *arr = split_csv_str_array(r->match_value);
        if (arr->u.arr.count == 0) { qj_free(arr); qj_free(rule); return false; }
        qj_obj_set(rule, "protocol", arr);
    } else if (q_strieq(r->match_type, "rule_set")) {
        QJsonVal *arr = build_rule_set_tags_array(r->match_value, rs_reg);
        if (arr->u.arr.count == 0) { qj_free(arr); qj_free(rule); return false; }
        qj_obj_set(rule, "rule_set", arr);
    } else if (q_strieq(r->match_type, "ip_cidr")) {
        QJsonVal *arr = build_cidr_array(r->match_value);
        if (arr->u.arr.count == 0) { qj_free(arr); qj_free(rule); return false; }
        qj_obj_set(rule, "ip_cidr", arr);
    } else {
        bool is_pname = q_strieq(r->match_type, "process_name");
        bool is_ppath = q_strieq(r->match_type, "process_path");
        const char *field = "domain_suffix";
        if (q_strieq(r->match_type, "domain")) field = "domain";
        else if (q_strieq(r->match_type, "domain_keyword")) field = "domain_keyword";
        else if (q_strieq(r->match_type, "domain_regex")) field = "domain_regex";
        else if (is_pname) field = "process_name";
        else if (is_ppath) field = "process_path";
        QJsonVal *arr = split_csv_str_array(r->match_value);
        if (arr->u.arr.count == 0) { qj_free(arr); qj_free(rule); return false; }
        qj_obj_set(rule, field, arr);

        if (r->action == QACTION_BLOCK) {
            qj_obj_set_str(rule, "action", "reject");
        } else {
            qj_obj_set_str(rule, "action", "route");
            qj_obj_set_str(rule, "outbound", r->action == QACTION_DIRECT ? "direct" : "proxy");
        }
        qj_arr_add(rules_arr, rule);

        /* Case-insensitive Windows process fallback rule alongside exact match */
        if (is_pname || is_ppath) {
            QJsonVal *preg = qj_arr();
            for (size_t i = 0; i < arr->u.arr.count; i++) {
                const QJsonVal *it = arr->u.arr.items[i];
                if (it && it->type == QJSON_STRING && it->u.string[0]) {
                    bool tok_is_path = is_ppath || strchr(it->u.string, '\\') || strchr(it->u.string, '/');
                    append_process_regex_token(preg, it->u.string, tok_is_path);
                }
            }
            if (preg->u.arr.count > 0) {
                QJsonVal *rr = qj_obj();
                qj_obj_set(rr, "process_path_regex", preg);
                if (r->action == QACTION_BLOCK) {
                    qj_obj_set_str(rr, "action", "reject");
                } else {
                    qj_obj_set_str(rr, "action", "route");
                    qj_obj_set_str(rr, "outbound", r->action == QACTION_DIRECT ? "direct" : "proxy");
                }
                qj_arr_add(rules_arr, rr);
            } else {
                qj_free(preg);
            }
        }
        return true;
    }

    if (r->action == QACTION_BLOCK) {
        qj_obj_set_str(rule, "action", "reject");
    } else {
        qj_obj_set_str(rule, "action", "route");
        qj_obj_set_str(rule, "outbound", r->action == QACTION_DIRECT ? "direct" : "proxy");
    }
    qj_arr_add(rules_arr, rule);
    return true;
}

static QJsonVal *build_dns_section(
    const QAppData *app,
    bool force_dns_on,
    bool include_proxy_detour,
    bool allow_fakeip,
    bool proxy_uses_xray,
    bool allow_rulesets,
    QRuleSetList *rs_reg)
{
    if (!force_dns_on && !app->dns.enable_dns) {
        QJsonVal *dns = qj_obj();
        QJsonVal *servers = qj_arr();
        qj_arr_add(servers, build_dns_server("dns-local", "local", NULL, NULL));
        qj_obj_set(dns, "servers", servers);
        qj_obj_set_str(dns, "final", "dns-local");
        return dns;
    }

    QJsonVal *dns = qj_obj();
    QJsonVal *servers = qj_arr();

    qj_arr_add(servers, build_dns_server("dns-local", "local", NULL, NULL));
    qj_arr_add(servers, build_dns_server("dns-direct",
        app->dns.direct_dns[0] ? app->dns.direct_dns : "223.5.5.5", NULL, "dns-local"));

    if (include_proxy_detour) {
        char remote_addr[256];
        if (proxy_uses_xray) {
            upgrade_udp_dns_for_xray(app->dns.remote_dns, remote_addr, sizeof(remote_addr));
        } else {
            q_strlcpy(remote_addr, app->dns.remote_dns[0] ? app->dns.remote_dns : "https://8.8.8.8/dns-query", sizeof(remote_addr));
        }
        qj_arr_add(servers, build_dns_server("dns-remote", remote_addr, "proxy", "dns-direct"));
    }

    bool use_fake = allow_fakeip && app->dns.enable_fakeip && app->dns.routing_mode != QROUTE_DIRECT;
    if (use_fake) {
        QJsonVal *fk = qj_obj();
        qj_obj_set_str(fk, "tag", "dns-fake");
        qj_obj_set_str(fk, "type", "fakeip");
        qj_obj_set_str(fk, "inet4_range", app->dns.fakeip_inet4[0] ? app->dns.fakeip_inet4 : "198.18.0.0/15");
        qj_obj_set_str(fk, "inet6_range", app->dns.fakeip_inet6[0] ? app->dns.fakeip_inet6 : "2001:db8::/32");
        qj_arr_add(servers, fk);
    }
    qj_obj_set(dns, "servers", servers);

    QJsonVal *drules = qj_arr();

    if (app->dns.disable_ipv6) {
        QJsonVal *r6 = qj_obj();
        QJsonVal *qt = qj_arr();
        qj_arr_add_str(qt, "AAAA");
        qj_obj_set(r6, "query_type", qt);
        qj_obj_set_str(r6, "action", "predefined");
        qj_obj_set_str(r6, "rcode", "NOERROR");
        qj_arr_add(drules, r6);
    }

    if (allow_rulesets && app->dns.block_ads && app->dns.routing_mode != QROUTE_DIRECT) {
        rs_list_add(rs_reg, "throne-adblocksingbox",
                    "https://cdn.jsdelivr.net/gh/217heidai/adblockfilters@main/rules/adblocksingbox.srs");
        QJsonVal *adr = qj_obj();
        QJsonVal *arr = qj_arr();
        qj_arr_add_str(arr, "throne-adblocksingbox");
        qj_obj_set(adr, "rule_set", arr);
        qj_obj_set_str(adr, "action", "reject");
        qj_arr_add(drules, adr);
    }

    if (app->dns.dns_routing && app->dns.routing_mode == QROUTE_RULE) {
        if (allow_rulesets && app->dns.bypass_country[0]) {
            char gstag[96], gsurl[512];
            snprintf(gstag, sizeof(gstag), "geosite-%s", app->dns.bypass_country);
            snprintf(gsurl, sizeof(gsurl), "https://raw.githubusercontent.com/SagerNet/sing-geosite/rule-set/%s.srs", gstag);
            rs_list_add(rs_reg, gstag, gsurl);
            QJsonVal *cr = qj_obj();
            QJsonVal *arr = qj_arr();
            qj_arr_add_str(arr, gstag);
            qj_obj_set(cr, "rule_set", arr);
            qj_obj_set_str(cr, "action", "route");
            qj_obj_set_str(cr, "server", "dns-direct");
            qj_arr_add(drules, cr);
        }

    }

    if (app->dns.dns_routing && app->dns.routing_mode != QROUTE_DIRECT) {
        if (app->dns.bypass_domains[0]) {
            QJsonVal *bdr = qj_obj();
            if (append_bypass_domain_match_fields(app->dns.bypass_domains, bdr)) {
                qj_obj_set_str(bdr, "action", "route");
                qj_obj_set_str(bdr, "server", "dns-direct");
                qj_arr_add(drules, bdr);
            } else {
                qj_free(bdr);
            }
        }

    }

    if (app->dns.dns_routing && app->dns.routing_mode == QROUTE_RULE) {
        if (app->dns.bypass_apps[0]) {
            QJsonVal *pnames = NULL, *ppaths = NULL;
            build_process_arrays(app->dns.bypass_apps, &pnames, &ppaths);
            if (pnames && pnames->u.arr.count > 0) {
                QJsonVal *bdr = qj_obj();
                qj_obj_set(bdr, "process_name", pnames);
                qj_obj_set_str(bdr, "action", "route");
                qj_obj_set_str(bdr, "server", "dns-direct");
                qj_arr_add(drules, bdr);
            } else if (pnames) {
                qj_free(pnames);
            }
            if (ppaths) qj_free(ppaths);
        }

        for (int i = 0; i < app->rule_count; i++) {
            const QRouteRule *r = &app->rules[i];
            if (!r->enabled || !r->match_value[0]) continue;
            bool is_dom = q_strieq(r->match_type, "domain") ||
                          q_strieq(r->match_type, "domain_suffix") ||
                          q_strieq(r->match_type, "domain_keyword") ||
                          q_strieq(r->match_type, "domain_regex");
            bool is_rs = allow_rulesets && q_strieq(r->match_type, "rule_set");
            if (!is_dom && !is_rs) continue;

            if (r->action == QACTION_DIRECT || r->action == QACTION_BLOCK ||
                (r->action == QACTION_PROXY && include_proxy_detour && !use_fake && app->dns.dns_final_direct)) {
                QJsonVal *vals = is_rs ? build_rule_set_tags_array(r->match_value, rs_reg)
                                       : split_csv_str_array(r->match_value);
                if (vals->u.arr.count == 0) {
                    qj_free(vals);
                    continue;
                }
                QJsonVal *dr = qj_obj();
                qj_obj_set(dr, r->match_type, vals);
                if (r->action == QACTION_BLOCK) {
                    qj_obj_set_str(dr, "action", "reject");
                } else {
                    qj_obj_set_str(dr, "action", "route");
                    qj_obj_set_str(dr, "server", r->action == QACTION_DIRECT ? "dns-direct" : "dns-remote");
                }
                qj_arr_add(drules, dr);
            }
        }

        if (app->split.enabled && app->split_dest_count > 0) {
            const char *dns_srv = (app->split.mode == QSPLIT_INCLUSIVE) ? "dns-remote" : "dns-direct";
            if (include_proxy_detour || app->split.mode == QSPLIT_EXCLUSIVE) {
                append_split_dest_domain_rules(app, drules, "server", dns_srv);
            }
        }
    }

    if (use_fake) {
        QJsonVal *fr = qj_obj();
        QJsonVal *qt = qj_arr();
        qj_arr_add_str(qt, "A");
        if (!app->dns.disable_ipv6) qj_arr_add_str(qt, "AAAA");
        qj_obj_set(fr, "query_type", qt);
        qj_obj_set_str(fr, "action", "route");
        qj_obj_set_str(fr, "server", "dns-fake");
        qj_arr_add(drules, fr);
    }

    bool has_rules = drules->u.arr.count > 0;
    if (has_rules) qj_obj_set(dns, "rules", drules);
    else qj_free(drules);

    if (include_proxy_detour && app->dns.routing_mode != QROUTE_DIRECT) {
        if (use_fake) qj_obj_set_str(dns, "final", "dns-fake");
        else if (app->dns.dns_final_direct || (app->split.enabled && app->split.mode == QSPLIT_INCLUSIVE)) {
            qj_obj_set_str(dns, "final", "dns-direct");
        } else {
            qj_obj_set_str(dns, "final", "dns-remote");
        }
    } else {
        qj_obj_set_str(dns, "final", "dns-direct");
    }

    if (use_fake || has_rules) {
        qj_obj_set_bool(dns, "independent_cache", true);
    }

    if (app->dns.domain_strategy[0] && !q_strieq(app->dns.domain_strategy, "auto")) {
        qj_obj_set_str(dns, "strategy", app->dns.domain_strategy);
    }
    return dns;
}

bool qconfig_build_run_mode_ex(
    const QAppData *app,
    const QProfile *active,
    QConnMode mode_override,
    bool for_check,
    QGeneratedConfig *out_cfg,
    char *out_err,
    size_t err_cap)
{
    if (!app || !active || !out_cfg) return false;
    memset(out_cfg, 0, sizeof(*out_cfg));

    bool is_ep = false;
    bool need_xray = qprofile_needs_xray(active);
    QJsonVal *proxy_node = NULL;

    if (need_xray) {
        int port = 0;
        if (!reserve_local_ports(&port, 1) || port <= 0) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "Could not reserve local bridge port for Xray sidecar");
            return false;
        }
        char auth[36];
        gen_random_auth(auth, sizeof(auth));

        QJsonVal *xob = build_xray_outbound(active, "proxy-xray", out_err, err_cap);
        if (!xob) return false;

        QJsonVal *xinbs = qj_arr();
        qj_arr_add(xinbs, build_xray_socks_inbound("proxy-xray-inbound", port, auth));

        QJsonVal *xouts = qj_arr();
        qj_arr_add(xouts, xob);

        QJsonVal *xrules = qj_arr();
        QJsonVal *xr = qj_obj();
        qj_obj_set_str(xr, "type", "field");
        QJsonVal *itags = qj_arr();
        qj_arr_add_str(itags, "proxy-xray-inbound");
        qj_obj_set(xr, "inboundTag", itags);
        qj_obj_set_str(xr, "outboundTag", "proxy-xray");
        qj_arr_add(xrules, xr);

        QJsonVal *xroot = build_xray_doc(app->settings.debug_core, xinbs, xouts, xrules);
        out_cfg->xray_json = qj_stringify(xroot, true);
        qj_free(xroot);
        if (!out_cfg->xray_json) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory encoding Xray config");
            return false;
        }
        out_cfg->need_xray = true;
        map_xray_dns_strategy(app->dns.domain_strategy, out_cfg->xray_dns_strategy, sizeof(out_cfg->xray_dns_strategy));

        proxy_node = build_socks_bridge_outbound("proxy", port, auth);
    } else {
        proxy_node = build_profile_node(active, "proxy", &is_ep, out_err, err_cap);
        if (!proxy_node) return false;
    }

    QRuleSetList rs_reg;
    memset(&rs_reg, 0, sizeof(rs_reg));

    QJsonVal *root = qj_obj();

    QJsonVal *log = qj_obj();
    qj_obj_set_bool(log, "disabled", false);
    qj_obj_set_str(log, "level", app->settings.debug_core ? "debug" : "info");
    qj_obj_set_bool(log, "timestamp", true);
    qj_obj_set(root, "log", log);

    QConnMode mode = mode_override;
    bool eff_dns = (mode == QMODE_TUN || mode == QMODE_DNS) ? true : app->dns.enable_dns;
    const char *listen_host = app->settings.allow_lan
        ? "0.0.0.0"
        : (app->settings.inbound_host[0] ? app->settings.inbound_host : "127.0.0.1");
    int mixed_port = app->settings.mixed_port > 0 ? app->settings.mixed_port : 2080;
    int dns_port = (app->settings.dns_listen_port > 0 && app->settings.dns_listen_port <= 65535)
        ? app->settings.dns_listen_port : 1053;

    qj_obj_set(root, "dns", build_dns_section(app, eff_dns, true, true, need_xray, true, &rs_reg));

    QJsonVal *inbounds = qj_arr();
    if (mode == QMODE_PROXY) {
        QJsonVal *mixed = qj_obj();
        qj_obj_set_str(mixed, "type", "mixed");
        qj_obj_set_str(mixed, "tag", "mixed-in");
        qj_obj_set_str(mixed, "listen", listen_host);
        qj_obj_set_int(mixed, "listen_port", mixed_port);
        qj_arr_add(inbounds, mixed);
    } else if (mode == QMODE_TUN) {
        QJsonVal *tun = qj_obj();
        qj_obj_set_str(tun, "type", "tun");
        qj_obj_set_str(tun, "tag", "tun-in");
        qj_obj_set_str(tun, "interface_name", "qarch-tun");
        QJsonVal *taddr = qj_arr();
        qj_arr_add_str(taddr, app->settings.tun_ipv4_cidr[0] ? app->settings.tun_ipv4_cidr : "172.29.10.1/30");
        qj_obj_set(tun, "address", taddr);
        qj_obj_set_int(tun, "mtu", app->settings.tun_mtu > 0 ? app->settings.tun_mtu : 1400);
        qj_obj_set_bool(tun, "auto_route", true);
        if (app->settings.tun_strict_route) qj_obj_set_bool(tun, "strict_route", true);
        {
            /* Always exclude Windows Mobile Hotspot / ICS subnet from TUN auto_route so ICS DHCP & DNS proxy
             * (192.168.137.1:53) and host<->AP local packets never get trapped inside Wintun; client internet
             * traffic is still forwarded through qarch-tun via Level 4 source_ip_cidr rule. */
            QJsonVal *ex_ips = build_cidr_array(app->dns.routing_mode != QROUTE_DIRECT ? app->dns.bypass_ips : "");
            add_cidr_unique(ex_ips, "192.168.137.0/24");
            if (app->dns.routing_mode == QROUTE_RULE && app->split.enabled && app->split.mode == QSPLIT_EXCLUSIVE) {
                for (int i = 0; i < app->split_dest_count; i++) {
                    const QSplitDestRule *dr = &app->split_dests[i];
                    if (dr->enabled && dr->kind != QDEST_DOMAIN && dr->value[0]) {
                        add_cidr_unique(ex_ips, dr->value);
                    }
                }
            }
            if (ex_ips->u.arr.count > 0) qj_obj_set(tun, "route_exclude_address", ex_ips);
            else qj_free(ex_ips);
        }
        qj_obj_set_str(tun, "stack", "mixed");
        qj_arr_add(inbounds, tun);

        /* Also keep local HTTP/SOCKS listener active during TUN mode for apps explicitly pointed at local port */
        QJsonVal *mixed = qj_obj();
        qj_obj_set_str(mixed, "type", "mixed");
        qj_obj_set_str(mixed, "tag", "mixed-in");
        qj_obj_set_str(mixed, "listen", listen_host);
        qj_obj_set_int(mixed, "listen_port", mixed_port);
        qj_arr_add(inbounds, mixed);
    } else { /* QMODE_DNS */
        QJsonVal *dns_in = qj_obj();
        qj_obj_set_str(dns_in, "type", "direct");
        qj_obj_set_str(dns_in, "tag", "dns-in");
        qj_obj_set_str(dns_in, "listen", listen_host);
        qj_obj_set_int(dns_in, "listen_port", dns_port);
        qj_arr_add(inbounds, dns_in);

        if (mixed_port != dns_port) {
            QJsonVal *mixed = qj_obj();
            qj_obj_set_str(mixed, "type", "mixed");
            qj_obj_set_str(mixed, "tag", "mixed-in");
            qj_obj_set_str(mixed, "listen", listen_host);
            qj_obj_set_int(mixed, "listen_port", mixed_port);
            qj_arr_add(inbounds, mixed);
        }
    }
    qj_obj_set(root, "inbounds", inbounds);

    if (is_ep) {
        QJsonVal *eps = qj_arr();
        qj_arr_add(eps, proxy_node);
        qj_obj_set(root, "endpoints", eps);
    }

    QJsonVal *outbounds = qj_arr();
    if (!is_ep) qj_arr_add(outbounds, proxy_node);
    QJsonVal *direct = qj_obj();
    qj_obj_set_str(direct, "type", "direct");
    qj_obj_set_str(direct, "tag", "direct");
    qj_arr_add(outbounds, direct);
    qj_obj_set(root, "outbounds", outbounds);

    QJsonVal *route = qj_obj();
    qj_obj_set_bool(route, "auto_detect_interface", true);
    qj_obj_set_bool(route, "find_process", true);
    qj_obj_set_str(route, "default_domain_resolver", eff_dns ? "dns-direct" : "dns-local");

    QJsonVal *rules = qj_arr();
    if (app->settings.enable_sniff || mode == QMODE_TUN || mode == QMODE_DNS) {
        QJsonVal *r_sniff = qj_obj();
        qj_obj_set_str(r_sniff, "action", "sniff");
        qj_arr_add(rules, r_sniff);
    }
    if (eff_dns) {
        QJsonVal *r_dns = qj_obj();
        qj_obj_set_str(r_dns, "protocol", "dns");
        qj_obj_set_str(r_dns, "action", "hijack-dns");
        qj_arr_add(rules, r_dns);
    }
    if (mode == QMODE_DNS) {
        QJsonVal *r_din = qj_obj();
        QJsonVal *in_arr = qj_arr();
        qj_arr_add_str(in_arr, "dns-in");
        qj_obj_set(r_din, "inbound", in_arr);
        qj_obj_set_str(r_din, "action", "hijack-dns");
        qj_arr_add(rules, r_din);
    }

    /* Level 1: Core & Xray own outbound loop prevention */
    {
        QJsonVal *rself = qj_obj();
        QJsonVal *snames = qj_arr();
        qj_arr_add_str(snames, "QarchCore.exe");
        qj_arr_add_str(snames, "xray.exe");
        qj_obj_set(rself, "process_name", snames);
        qj_obj_set_str(rself, "action", "route");
        qj_obj_set_str(rself, "outbound", "direct");
        qj_arr_add(rules, rself);

        QJsonVal *rself_re = qj_obj();
        QJsonVal *sreg = qj_arr();
        append_process_regex_token(sreg, "QarchCore.exe", false);
        append_process_regex_token(sreg, "xray.exe", false);
        qj_obj_set(rself_re, "process_path_regex", sreg);
        qj_obj_set_str(rself_re, "action", "route");
        qj_obj_set_str(rself_re, "outbound", "direct");
        qj_arr_add(rules, rself_re);
    }

    /* Hotspot: Hotspot client subnet always uses proxy in TUN / Inclusive Split (when not Direct) */
    if (app->dns.routing_mode != QROUTE_DIRECT &&
        (mode == QMODE_TUN || (app->split.enabled && app->split.mode == QSPLIT_INCLUSIVE))) {
        /* Reject QUIC (UDP port 443) for hotspot clients so Chrome and YouTube fall back to TCP TLS immediately */
        QJsonVal *rhs_quic = qj_obj();
        QJsonVal *hcidrs_quic = qj_arr();
        qj_arr_add_str(hcidrs_quic, "192.168.137.0/24");
        qj_obj_set(rhs_quic, "source_ip_cidr", hcidrs_quic);
        qj_obj_set_str(rhs_quic, "network", "udp");
        QJsonVal *ports = qj_arr();
        qj_arr_add_int(ports, 443);
        qj_obj_set(rhs_quic, "port", ports);
        qj_obj_set_str(rhs_quic, "action", "reject");
        qj_arr_add(rules, rhs_quic);

        QJsonVal *rhs = qj_obj();
        QJsonVal *hcidrs = qj_arr();
        qj_arr_add_str(hcidrs, "192.168.137.0/24");
        qj_obj_set(rhs, "source_ip_cidr", hcidrs);
        qj_obj_set_str(rhs, "action", "route");
        qj_obj_set_str(rhs, "outbound", "proxy");
        qj_arr_add(rules, rhs);
    }

    /* Level 1.5: Bypassed applications (Quick Shield) always route direct immediately */
    if (app->dns.bypass_apps[0]) {
        QJsonVal *pnames = NULL, *ppaths = NULL;
        QJsonVal *preg = qj_arr();
        build_process_arrays(app->dns.bypass_apps, &pnames, &ppaths);
        for (size_t k = 0; k < pnames->u.arr.count; k++) {
            append_process_regex_token(preg, pnames->u.arr.items[k]->u.string, false);
        }
        for (size_t k = 0; k < ppaths->u.arr.count; k++) {
            append_process_regex_token(preg, ppaths->u.arr.items[k]->u.string, true);
        }
        if (pnames->u.arr.count > 0) {
            QJsonVal *rp = qj_obj();
            qj_obj_set(rp, "process_name", pnames);
            qj_obj_set_str(rp, "action", "route");
            qj_obj_set_str(rp, "outbound", "direct");
            qj_arr_add(rules, rp);
        } else qj_free(pnames);
        if (ppaths->u.arr.count > 0) {
            QJsonVal *rpp = qj_obj();
            qj_obj_set(rpp, "process_path", ppaths);
            qj_obj_set_str(rpp, "action", "route");
            qj_obj_set_str(rpp, "outbound", "direct");
            qj_arr_add(rules, rpp);
        } else qj_free(ppaths);
        if (preg->u.arr.count > 0) {
            QJsonVal *rpr = qj_obj();
            qj_obj_set(rpr, "process_path_regex", preg);
            qj_obj_set_str(rpr, "action", "route");
            qj_obj_set_str(rpr, "outbound", "direct");
            qj_arr_add(rules, rpr);
        } else qj_free(preg);
    }

    if (app->dns.block_ads && app->dns.routing_mode != QROUTE_DIRECT) {
        rs_list_add(&rs_reg, "throne-adblocksingbox",
                    "https://cdn.jsdelivr.net/gh/217heidai/adblockfilters@main/rules/adblocksingbox.srs");
        QJsonVal *r_ads = qj_obj();
        QJsonVal *arr = qj_arr();
        qj_arr_add_str(arr, "throne-adblocksingbox");
        qj_obj_set(r_ads, "rule_set", arr);
        qj_obj_set_str(r_ads, "action", "reject");
        qj_arr_add(rules, r_ads);
    }
    if (app->dns.block_quic) {
        QJsonVal *r_quic = qj_obj();
        qj_obj_set_str(r_quic, "protocol", "quic");
        qj_obj_set_str(r_quic, "action", "reject");
        qj_arr_add(rules, r_quic);
    }
    if (app->dns.bypass_lan) {
        QJsonVal *r_lan = qj_obj();
        qj_obj_set_bool(r_lan, "ip_is_private", true);
        qj_obj_set_str(r_lan, "action", "route");
        qj_obj_set_str(r_lan, "outbound", "direct");
        qj_arr_add(rules, r_lan);
    }

    /* Level 2: Force Proxy for AI targets (takes strict precedence over Split Tunnel bypasses) */
    if (app->dns.routing_mode != QROUTE_DIRECT && app->ai_target_count > 0) {
        QJsonVal *ai_names = qj_arr();
        QJsonVal *ai_paths = qj_arr();
        QJsonVal *ai_regex = qj_arr();
        for (int i = 0; i < app->ai_target_count; i++) {
            const QAiAppTarget *t = &app->ai_targets[i];
            if (!t->enabled) continue;
            if (t->exe_names[0]) {
                QJsonVal *tn = NULL, *tp = NULL;
                build_process_arrays(t->exe_names, &tn, &tp);
                for (size_t k = 0; k < tn->u.arr.count; k++) {
                    const char *nv = tn->u.arr.items[k]->u.string;
                    add_str_unique(ai_names, nv);
                    append_process_regex_token(ai_regex, nv, false);
                }
                for (size_t k = 0; k < tp->u.arr.count; k++) {
                    char np[512];
                    normalize_win_path_str(tp->u.arr.items[k]->u.string, np, sizeof(np));
                    add_str_unique(ai_paths, np);
                    append_process_regex_token(ai_regex, np, true);
                }
                qj_free(tn);
                qj_free(tp);
            }
            if (t->exe_path[0]) {
                char np[512];
                normalize_win_path_str(t->exe_path, np, sizeof(np));
                add_str_unique(ai_paths, np);
                append_process_regex_token(ai_regex, np, true);
            }
        }
        if (ai_names->u.arr.count > 0) {
            QJsonVal *ra = qj_obj();
            qj_obj_set(ra, "process_name", ai_names);
            qj_obj_set_str(ra, "action", "route");
            qj_obj_set_str(ra, "outbound", "proxy");
            qj_arr_add(rules, ra);
        } else {
            qj_free(ai_names);
        }
        if (ai_paths->u.arr.count > 0) {
            QJsonVal *rap = qj_obj();
            qj_obj_set(rap, "process_path", ai_paths);
            qj_obj_set_str(rap, "action", "route");
            qj_obj_set_str(rap, "outbound", "proxy");
            qj_arr_add(rules, rap);
        } else {
            qj_free(ai_paths);
        }
        if (ai_regex->u.arr.count > 0) {
            QJsonVal *rar = qj_obj();
            qj_obj_set(rar, "process_path_regex", ai_regex);
            qj_obj_set_str(rar, "action", "route");
            qj_obj_set_str(rar, "outbound", "proxy");
            qj_arr_add(rules, rar);
        } else {
            qj_free(ai_regex);
        }
    }

    if (app->dns.routing_mode == QROUTE_RULE) {
        /* Level 3: Windscribe-style Split Tunneling (App rules -> Dest rules) */
        if (app->split.enabled) {
            const char *split_out = (app->split.mode == QSPLIT_INCLUSIVE) ? "proxy" : "direct";
            QJsonVal *sp_names = qj_arr();
            QJsonVal *sp_paths = qj_arr();
            QJsonVal *sp_regex = qj_arr();
            for (int i = 0; i < app->split_app_count; i++) {
                const QSplitAppEntry *sa = &app->split_apps[i];
                if (!sa->enabled) continue;
                bool ambiguous_sys = sa->exe_path[0] && sa->exe_name[0] && q_strieq(sa->exe_name, "convert.exe");
                if (sa->exe_name[0] && !ambiguous_sys) {
                    add_str_unique(sp_names, sa->exe_name);
                    append_process_regex_token(sp_regex, sa->exe_name, false);
                }
                if (sa->exe_path[0]) {
                    char np[512];
                    normalize_win_path_str(sa->exe_path, np, sizeof(np));
                    add_str_unique(sp_paths, np);
                    append_process_regex_token(sp_regex, np, true);
                }
            }
            if (sp_names->u.arr.count > 0) {
                QJsonVal *rsn = qj_obj();
                qj_obj_set(rsn, "process_name", sp_names);
                qj_obj_set_str(rsn, "action", "route");
                qj_obj_set_str(rsn, "outbound", split_out);
                qj_arr_add(rules, rsn);
            } else {
                qj_free(sp_names);
            }
            if (sp_paths->u.arr.count > 0) {
                QJsonVal *rsp = qj_obj();
                qj_obj_set(rsp, "process_path", sp_paths);
                qj_obj_set_str(rsp, "action", "route");
                qj_obj_set_str(rsp, "outbound", split_out);
                qj_arr_add(rules, rsp);
            } else {
                qj_free(sp_paths);
            }
            if (sp_regex->u.arr.count > 0) {
                QJsonVal *rsr = qj_obj();
                qj_obj_set(rsr, "process_path_regex", sp_regex);
                qj_obj_set_str(rsr, "action", "route");
                qj_obj_set_str(rsr, "outbound", split_out);
                qj_arr_add(rules, rsr);
            } else {
                qj_free(sp_regex);
            }

            QJsonVal *sp_cidrs = qj_arr();
            for (int i = 0; i < app->split_dest_count; i++) {
                const QSplitDestRule *dr = &app->split_dests[i];
                if (!dr->enabled || dr->kind == QDEST_DOMAIN || !dr->value[0]) continue;
                add_cidr_unique(sp_cidrs, dr->value);
            }
            if (sp_cidrs->u.arr.count > 0) {
                QJsonVal *rsc = qj_obj();
                qj_obj_set(rsc, "ip_cidr", sp_cidrs);
                qj_obj_set_str(rsc, "action", "route");
                qj_obj_set_str(rsc, "outbound", split_out);
                qj_arr_add(rules, rsc);
            } else {
                qj_free(sp_cidrs);
            }

            append_split_dest_domain_rules(app, rules, "outbound", split_out);
        }

        for (int i = 0; i < app->rule_count; i++) {
            add_user_rule(&app->rules[i], rules, &rs_reg);
        }
        if (app->dns.bypass_apps[0]) {
            QJsonVal *pnames = NULL, *ppaths = NULL;
            QJsonVal *preg = qj_arr();
            build_process_arrays(app->dns.bypass_apps, &pnames, &ppaths);
            for (size_t k = 0; k < pnames->u.arr.count; k++) {
                append_process_regex_token(preg, pnames->u.arr.items[k]->u.string, false);
            }
            for (size_t k = 0; k < ppaths->u.arr.count; k++) {
                append_process_regex_token(preg, ppaths->u.arr.items[k]->u.string, true);
            }
            if (pnames->u.arr.count > 0) {
                QJsonVal *rp = qj_obj();
                qj_obj_set(rp, "process_name", pnames);
                qj_obj_set_str(rp, "action", "route");
                qj_obj_set_str(rp, "outbound", "direct");
                qj_arr_add(rules, rp);
            } else qj_free(pnames);
            if (ppaths->u.arr.count > 0) {
                QJsonVal *rpp = qj_obj();
                qj_obj_set(rpp, "process_path", ppaths);
                qj_obj_set_str(rpp, "action", "route");
                qj_obj_set_str(rpp, "outbound", "direct");
                qj_arr_add(rules, rpp);
            } else qj_free(ppaths);
            if (preg->u.arr.count > 0) {
                QJsonVal *rpr = qj_obj();
                qj_obj_set(rpr, "process_path_regex", preg);
                qj_obj_set_str(rpr, "action", "route");
                qj_obj_set_str(rpr, "outbound", "direct");
                qj_arr_add(rules, rpr);
            } else qj_free(preg);
        }
    }

    if (app->dns.routing_mode != QROUTE_DIRECT) {
        if (app->dns.bypass_domains[0]) {
            QJsonVal *rbd = qj_obj();
            if (append_bypass_domain_match_fields(app->dns.bypass_domains, rbd)) {
                qj_obj_set_str(rbd, "action", "route");
                qj_obj_set_str(rbd, "outbound", "direct");
                qj_arr_add(rules, rbd);
            } else qj_free(rbd);
        }
        if (app->dns.bypass_ips[0]) {
            QJsonVal *bips = build_cidr_array(app->dns.bypass_ips);
            if (bips->u.arr.count > 0) {
                QJsonVal *rbi = qj_obj();
                qj_obj_set(rbi, "ip_cidr", bips);
                qj_obj_set_str(rbi, "action", "route");
                qj_obj_set_str(rbi, "outbound", "direct");
                qj_arr_add(rules, rbi);
            } else qj_free(bips);
        }
    }

    if (app->dns.routing_mode == QROUTE_RULE) {
        if (app->dns.bypass_country[0]) {
            char gstag[96], gsurl[512], gitag[96], giurl[512];
            snprintf(gstag, sizeof(gstag), "geosite-%s", app->dns.bypass_country);
            snprintf(gsurl, sizeof(gsurl), "https://raw.githubusercontent.com/SagerNet/sing-geosite/rule-set/%s.srs", gstag);
            snprintf(gitag, sizeof(gitag), "geoip-%s", app->dns.bypass_country);
            snprintf(giurl, sizeof(giurl), "https://raw.githubusercontent.com/SagerNet/sing-geoip/rule-set/%s.srs", gitag);
            rs_list_add(&rs_reg, gstag, gsurl);
            rs_list_add(&rs_reg, gitag, giurl);

            QJsonVal *rc = qj_obj();
            QJsonVal *tags = qj_arr();
            qj_arr_add_str(tags, gstag);
            qj_arr_add_str(tags, gitag);
            qj_obj_set(rc, "rule_set", tags);
            qj_obj_set_str(rc, "action", "route");
            qj_obj_set_str(rc, "outbound", "direct");
            qj_arr_add(rules, rc);
        }
    }

    qj_obj_set(route, "rules", rules);

    if (rs_reg.count > 0) {
        QJsonVal *rsets = qj_arr();
        for (int i = 0; i < rs_reg.count; i++) {
            QJsonVal *item = qj_obj();
            qj_obj_set_str(item, "tag", rs_reg.items[i].tag);
            qj_obj_set_str(item, "type", "remote");
            qj_obj_set_str(item, "format", "binary");
            qj_obj_set_str(item, "url", rs_reg.items[i].url);
            if (q_streq(rs_reg.items[i].tag, "throne-adblocksingbox")) {
                qj_obj_set_str(item, "download_detour", "direct");
            }
            qj_arr_add(rsets, item);
        }
        qj_obj_set(route, "rule_set", rsets);
    }

    const char *final_out = "proxy";
    if (app->dns.routing_mode == QROUTE_DIRECT ||
        (app->dns.routing_mode == QROUTE_RULE && app->split.enabled && app->split.mode == QSPLIT_INCLUSIVE)) {
        final_out = "direct";
    }
    qj_obj_set_str(route, "final", final_out);
    qj_obj_set(root, "route", route);

    if (!for_check && app->settings.enable_stats) {
        QJsonVal *svcs = qj_arr();
        QJsonVal *api = qj_obj();
        qj_obj_set_str(api, "type", "api");
        qj_obj_set_str(api, "listen", "127.0.0.1");
        qj_obj_set_int(api, "listen_port", 0);
        qj_obj_set_str(api, "secret", "");
        qj_arr_add(svcs, api);
        qj_obj_set(root, "services", svcs);
    }

    out_cfg->core_json = qj_stringify(root, true);
    qj_free(root);
    if (!out_cfg->core_json) {
        qconfig_generated_free(out_cfg);
        return false;
    }
    return true;
}

bool qconfig_build_run_ex(
    const QAppData *app,
    const QProfile *active,
    bool for_check,
    QGeneratedConfig *out_cfg,
    char *out_err,
    size_t err_cap)
{
    if (!app) return false;
    return qconfig_build_run_mode_ex(app, active, app->settings.conn_mode, for_check, out_cfg, out_err, err_cap);
}

bool qconfig_build_run(
    const QAppData *app,
    const QProfile *active,
    bool for_check,
    char **out_json,
    char *out_err,
    size_t err_cap)
{
    if (!out_json) return false;
    *out_json = NULL;
    QGeneratedConfig gen;
    if (!qconfig_build_run_ex(app, active, for_check, &gen, out_err, err_cap)) {
        qconfig_generated_free(&gen);
        return false;
    }
    *out_json = gen.core_json;
    gen.core_json = NULL;
    qconfig_generated_free(&gen);
    return *out_json != NULL;
}

bool qconfig_build_batch_test_ex(
    const QAppData *app,
    const QProfile *const *profiles,
    int count,
    char ***out_tags,
    int *out_tag_count,
    QGeneratedConfig *out_cfg,
    char *out_err,
    size_t err_cap)
{
    if (!app || !profiles || count <= 0 || !out_tags || !out_tag_count || !out_cfg) return false;
    *out_tags = NULL;
    *out_tag_count = 0;
    memset(out_cfg, 0, sizeof(*out_cfg));

    char **tags = (char **)calloc((size_t)count, sizeof(char *));
    if (!tags) return false;

    int xray_needed_count = 0;
    for (int i = 0; i < count; i++) {
        if (profiles[i] && qprofile_needs_xray(profiles[i])) xray_needed_count++;
    }

    int *xray_ports = NULL;
    if (xray_needed_count > 0) {
        xray_ports = (int *)calloc((size_t)xray_needed_count, sizeof(int));
        if (!xray_ports || !reserve_local_ports(xray_ports, xray_needed_count)) {
            free(xray_ports);
            free(tags);
            if (out_err && err_cap) snprintf(out_err, err_cap, "Could not reserve local bridge ports for batch test");
            return false;
        }
    }

    QJsonVal *root = qj_obj();
    QJsonVal *log = qj_obj();
    qj_obj_set_bool(log, "disabled", true);
    qj_obj_set(root, "log", log);

    QRuleSetList rs_unused;
    memset(&rs_unused, 0, sizeof(rs_unused));
    qj_obj_set(root, "dns", build_dns_section(app, false, false, false, false, false, &rs_unused));

    QJsonVal *outbounds = qj_arr();
    QJsonVal *endpoints = qj_arr();
    QJsonVal *xinbounds = NULL;
    QJsonVal *xoutbounds = NULL;
    QJsonVal *xrules = NULL;
    if (xray_needed_count > 0) {
        xinbounds = qj_arr();
        xoutbounds = qj_arr();
        xrules = qj_arr();
    }

    int valid_cnt = 0;
    int xi = 0;

    for (int i = 0; i < count; i++) {
        if (!profiles[i]) continue;
        char tag[32];
        snprintf(tag, sizeof(tag), "p-%d", i);
        char err_tmp[256] = "";

        if (qprofile_needs_xray(profiles[i])) {
            char xtag[48], xitag[64], auth[36];
            snprintf(xtag, sizeof(xtag), "p-%d-xray", i);
            snprintf(xitag, sizeof(xitag), "p-%d-xray-inbound", i);
            gen_random_auth(auth, sizeof(auth));
            int port = xray_ports[xi++];

            QJsonVal *xob = build_xray_outbound(profiles[i], xtag, err_tmp, sizeof(err_tmp));
            if (!xob) continue;

            qj_arr_add(xoutbounds, xob);
            qj_arr_add(xinbounds, build_xray_socks_inbound(xitag, port, auth));

            QJsonVal *xr = qj_obj();
            qj_obj_set_str(xr, "type", "field");
            QJsonVal *itags = qj_arr();
            qj_arr_add_str(itags, xitag);
            qj_obj_set(xr, "inboundTag", itags);
            qj_obj_set_str(xr, "outboundTag", xtag);
            qj_arr_add(xrules, xr);

            qj_arr_add(outbounds, build_socks_bridge_outbound(tag, port, auth));
            tags[valid_cnt++] = q_strdup(tag);
        } else {
            bool is_ep = false;
            QJsonVal *node = build_profile_node(profiles[i], tag, &is_ep, err_tmp, sizeof(err_tmp));
            if (!node) continue;
            tags[valid_cnt++] = q_strdup(tag);
            if (is_ep) qj_arr_add(endpoints, node);
            else qj_arr_add(outbounds, node);
        }
    }
    free(xray_ports);

    if (valid_cnt == 0) {
        free(tags);
        qj_free(outbounds);
        qj_free(endpoints);
        qj_free(xinbounds);
        qj_free(xoutbounds);
        qj_free(xrules);
        qj_free(root);
        if (out_err && err_cap) snprintf(out_err, err_cap, "No testable profiles selected");
        return false;
    }

    QJsonVal *direct = qj_obj();
    qj_obj_set_str(direct, "type", "direct");
    qj_obj_set_str(direct, "tag", "direct");
    qj_arr_add(outbounds, direct);

    qj_obj_set(root, "outbounds", outbounds);
    if (endpoints->u.arr.count > 0) qj_obj_set(root, "endpoints", endpoints);
    else qj_free(endpoints);

    QJsonVal *route = qj_obj();
    qj_obj_set_bool(route, "auto_detect_interface", true);
    qj_obj_set_str(route, "default_domain_resolver", app->dns.enable_dns ? "dns-direct" : "dns-local");
    qj_obj_set_str(route, "final", "direct");
    qj_obj_set(root, "route", route);

    out_cfg->core_json = qj_stringify(root, false);
    qj_free(root);

    if (xoutbounds && xoutbounds->u.arr.count > 0) {
        QJsonVal *xroot = build_xray_doc(app->settings.debug_core, xinbounds, xoutbounds, xrules);
        out_cfg->xray_json = qj_stringify(xroot, false);
        qj_free(xroot);
        out_cfg->need_xray = (out_cfg->xray_json != NULL);
        map_xray_dns_strategy(app->dns.domain_strategy, out_cfg->xray_dns_strategy, sizeof(out_cfg->xray_dns_strategy));
    } else {
        qj_free(xinbounds);
        qj_free(xoutbounds);
        qj_free(xrules);
    }

    if (!out_cfg->core_json || (xray_needed_count > 0 && xoutbounds && xoutbounds->u.arr.count > 0 && !out_cfg->xray_json)) {
        for (int i = 0; i < valid_cnt; i++) free(tags[i]);
        free(tags);
        qconfig_generated_free(out_cfg);
        return false;
    }

    *out_tags = tags;
    *out_tag_count = valid_cnt;
    return true;
}

bool qconfig_build_batch_test(
    const QAppData *app,
    const QProfile *const *profiles,
    int count,
    char ***out_tags,
    int *out_tag_count,
    char **out_json,
    char *out_err,
    size_t err_cap)
{
    if (!out_json) return false;
    *out_json = NULL;
    QGeneratedConfig gen;
    if (!qconfig_build_batch_test_ex(app, profiles, count, out_tags, out_tag_count, &gen, out_err, err_cap)) {
        qconfig_generated_free(&gen);
        return false;
    }
    *out_json = gen.core_json;
    gen.core_json = NULL;
    qconfig_generated_free(&gen);
    return *out_json != NULL;
}

bool qconfig_build_dns_probe(const QAppData *app, char **out_json) {
    if (!app || !out_json) return false;
    *out_json = NULL;

    QJsonVal *root = qj_obj();
    QJsonVal *log = qj_obj();
    qj_obj_set_bool(log, "disabled", true);
    qj_obj_set(root, "log", log);
    QRuleSetList rs_unused;
    memset(&rs_unused, 0, sizeof(rs_unused));
    qj_obj_set(root, "dns", build_dns_section(app, false, false, false, false, false, &rs_unused));

    QJsonVal *outbounds = qj_arr();
    QJsonVal *direct = qj_obj();
    qj_obj_set_str(direct, "type", "direct");
    qj_obj_set_str(direct, "tag", "direct");
    qj_arr_add(outbounds, direct);
    qj_obj_set(root, "outbounds", outbounds);

    QJsonVal *route = qj_obj();
    qj_obj_set_str(route, "default_domain_resolver", app->dns.enable_dns ? "dns-direct" : "dns-local");
    qj_obj_set_str(route, "final", "direct");
    qj_obj_set(root, "route", route);

    *out_json = qj_stringify(root, false);
    qj_free(root);
    return *out_json != NULL;
}

char *qconfig_build_xray_json(const QProfile *p) {
    QJsonVal *node = build_xray_outbound(p, "proxy", NULL, 0);
    if (!node) return NULL;
    char *json = qj_stringify(node, true);
    qj_free(node);
    return json;
}

char *qconfig_build_profile_outbound_json(const QProfile *p) {
    if (!p) return NULL;
    char err[256] = "";
    QJsonVal *node = NULL;
    if (qprofile_needs_xray(p)) {
        node = build_xray_outbound(p, "proxy", err, sizeof(err));
    } else {
        bool is_ep = false;
        node = build_profile_node(p, "proxy", &is_ep, err, sizeof(err));
    }
    if (!node) return NULL;
    char *json = qj_stringify(node, true);
    qj_free(node);
    return json;
}

bool qconfig_override_tun_cidr(const char *config_json, const char *new_cidr, char **out_json) {
    if (!config_json || !config_json[0] || !new_cidr || !new_cidr[0] || !out_json) return false;
    *out_json = NULL;

    QJsonVal *root = qj_parse(config_json, strlen(config_json));
    if (!root || root->type != QJSON_OBJECT) {
        qj_free(root);
        return false;
    }

    QJsonVal *inbounds = qj_obj_get_mut(root, "inbounds");
    if (!inbounds || inbounds->type != QJSON_ARRAY) {
        qj_free(root);
        return false;
    }

    bool updated = false;
    for (size_t i = 0; i < inbounds->u.arr.count; i++) {
        QJsonVal *inb = inbounds->u.arr.items[i];
        if (!inb || inb->type != QJSON_OBJECT) continue;
        if (q_streq(qj_obj_get_str(inb, "type", ""), "tun")) {
            QJsonVal *addr = qj_arr();
            qj_arr_add_str(addr, new_cidr);
            qj_obj_set(inb, "address", addr);
            updated = true;
            break;
        }
    }

    if (updated) {
        *out_json = qj_stringify(root, true);
    }
    qj_free(root);
    return updated && *out_json != NULL;
}
