#include "core/policy.h"
#include "util/str_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

const char *qpolicy_dest_kind_label(QSplitDestKind kind) {
    switch (kind) {
    case QDEST_IPV4:   return "IPv4";
    case QDEST_IPV6:   return "IPv6";
    case QDEST_CIDR:   return "CIDR";
    default:           return "Host";
    }
}

void qpolicy_canonical_app_id(const char *exe_path, const char *exe_name, char *out_id, size_t cap) {
    if (!out_id || cap == 0) return;
    out_id[0] = '\0';
    const char *base = (exe_name && exe_name[0]) ? exe_name : NULL;
    if (!base && exe_path && exe_path[0]) {
        const char *sl = strrchr(exe_path, '\\');
        const char *fsl = strrchr(exe_path, '/');
        if (fsl && (!sl || fsl > sl)) sl = fsl;
        base = sl ? sl + 1 : exe_path;
    }
    const char *src = (exe_path && exe_path[0]) ? exe_path : (base ? base : "");
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        char c = src[i];
        if (c == '/') c = '\\';
        out_id[j++] = (char)tolower((unsigned char)c);
    }
    out_id[j] = '\0';
}

static bool parse_ipv4_exact(const char *s, uint8_t out[4], char *canon, size_t cap) {
    if (!s || !s[0]) return false;
    int parts[4] = {0};
    int cnt = 0;
    const char *p = s;
    while (*p) {
        if (cnt >= 4) return false;
        if (!isdigit((unsigned char)*p)) return false;
        int val = 0;
        int digits = 0;
        while (isdigit((unsigned char)*p)) {
            if (digits > 0 && val == 0) return false; /* reject ambiguous octal/leading zero like 010 */
            val = val * 10 + (*p - '0');
            if (val > 255) return false;
            p++;
            digits++;
        }
        parts[cnt++] = val;
        if (*p == '.') {
            p++;
            if (!*p) return false;
        } else if (*p == '\0') {
            break;
        } else {
            return false;
        }
    }
    if (cnt != 4) return false;
    for (int i = 0; i < 4; i++) out[i] = (uint8_t)parts[i];
    if (canon && cap) {
        snprintf(canon, cap, "%d.%d.%d.%d", parts[0], parts[1], parts[2], parts[3]);
    }
    return true;
}

static bool parse_ipv6_exact(const char *s, uint8_t out[16], char *canon, size_t cap) {
    if (!s || !s[0]) return false;
    char buf[128];
    const char *src = s;
    size_t len = strlen(src);
    if (len >= 2 && src[0] == '[' && src[len - 1] == ']') {
        if (len - 2 >= sizeof(buf)) return false;
        memcpy(buf, src + 1, len - 2);
        buf[len - 2] = '\0';
        src = buf;
    }
    if (!strchr(src, ':')) return false;
    if (inet_pton(AF_INET6, src, out) != 1) return false;
    if (canon && cap) {
        if (!inet_ntop(AF_INET6, out, canon, (socklen_t)cap)) {
            q_strlcpy(canon, src, cap);
        }
        for (size_t i = 0; canon[i]; i++) canon[i] = (char)tolower((unsigned char)canon[i]);
    }
    return true;
}

static bool is_valid_hostname(const char *s, char *canon, size_t cap) {
    if (!s || !s[0]) return false;
    char tmp[256];
    q_strlcpy(tmp, s, sizeof(tmp));
    size_t n = strlen(tmp);
    while (n > 0 && tmp[n - 1] == '.') tmp[--n] = '\0';
    if (n == 0 || n >= 253) return false;

    const char *check = tmp;
    bool has_wildcard = false;
    if (strncmp(check, "*.", 2) == 0) {
        has_wildcard = true;
        check += 2;
        if (!check[0]) return false;
    }

    bool all_digits_and_dots = true;
    int label_len = 0;
    int label_count = 0;
    for (const char *p = check; ; p++) {
        char c = *p;
        if (c == '.' || c == '\0') {
            if (label_len == 0 || label_len > 63) return false;
            if (p[-label_len] == '-' || p[-1] == '-') return false;
            label_count++;
            label_len = 0;
            if (c == '\0') break;
        } else {
            if (!(isalnum((unsigned char)c) || c == '-' || c == '_')) return false;
            if (!isdigit((unsigned char)c)) all_digits_and_dots = false;
            label_len++;
        }
    }
    if (all_digits_and_dots) return false; /* Invalid malformed IPv4 like 999.999.999.999 or 1.2.3 */
    if (!has_wildcard && label_count < 1) return false;
    if (label_count < 2 && strcmp(check, "localhost") != 0) return false;

    if (canon && cap) {
        size_t j = 0;
        for (size_t i = 0; tmp[i] && j + 1 < cap; i++) {
            canon[j++] = (char)tolower((unsigned char)tmp[i]);
        }
        canon[j] = '\0';
    }
    return true;
}

bool qpolicy_parse_dest_rule(const char *raw, QSplitDestRule *out_rule, char *out_err, size_t err_cap) {
    if (out_err && err_cap) out_err[0] = '\0';
    if (!raw || !out_rule) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Empty input");
        return false;
    }

    char buf[300];
    q_strlcpy(buf, raw, sizeof(buf));
    char *s = buf;
    while (*s && isspace((unsigned char)*s)) s++;
    size_t slen = strlen(s);
    while (slen > 0 && isspace((unsigned char)s[slen - 1])) s[--slen] = '\0';
    if (!*s) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Rule cannot be empty");
        return false;
    }

    if (strstr(s, "://") || strchr(s, ' ') || strchr(s, '\t')) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Enter an IP, CIDR, or hostname without URL scheme or spaces");
        return false;
    }

    memset(out_rule, 0, sizeof(*out_rule));
    out_rule->enabled = true;

    const char *slash = strchr(s, '/');
    if (slash) {
        if (strchr(slash + 1, '/')) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid CIDR format (multiple '/')");
            return false;
        }
        size_t ip_len = (size_t)(slash - s);
        if (ip_len == 0 || ip_len >= 128 || !slash[1]) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid CIDR prefix");
            return false;
        }
        char ip_part[128];
        memcpy(ip_part, s, ip_len);
        ip_part[ip_len] = '\0';

        for (const char *p = slash + 1; *p; p++) {
            if (!isdigit((unsigned char)*p)) {
                if (out_err && err_cap) snprintf(out_err, err_cap, "CIDR prefix must be numeric");
                return false;
            }
        }
        long prefix = strtol(slash + 1, NULL, 10);

        uint8_t ip4[4];
        uint8_t ip6[16];
        char canon_ip[128] = "";
        if (parse_ipv4_exact(ip_part, ip4, canon_ip, sizeof(canon_ip))) {
            if (prefix < 0 || prefix > 32) {
                if (out_err && err_cap) snprintf(out_err, err_cap, "IPv4 CIDR prefix must be between 0 and 32");
                return false;
            }
            out_rule->kind = QDEST_CIDR;
            snprintf(out_rule->value, sizeof(out_rule->value), "%s/%ld", canon_ip, prefix);
            return true;
        }
        if (parse_ipv6_exact(ip_part, ip6, canon_ip, sizeof(canon_ip))) {
            if (prefix < 0 || prefix > 128) {
                if (out_err && err_cap) snprintf(out_err, err_cap, "IPv6 CIDR prefix must be between 0 and 128");
                return false;
            }
            out_rule->kind = QDEST_CIDR;
            snprintf(out_rule->value, sizeof(out_rule->value), "%s/%ld", canon_ip, prefix);
            return true;
        }
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid CIDR IP address");
        return false;
    }

    uint8_t ip4[4];
    if (parse_ipv4_exact(s, ip4, out_rule->value, sizeof(out_rule->value))) {
        out_rule->kind = QDEST_IPV4;
        return true;
    }

    uint8_t ip6[16];
    if (parse_ipv6_exact(s, ip6, out_rule->value, sizeof(out_rule->value))) {
        out_rule->kind = QDEST_IPV6;
        return true;
    }

    if (is_valid_hostname(s, out_rule->value, sizeof(out_rule->value))) {
        out_rule->kind = QDEST_DOMAIN;
        return true;
    }

    if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid IPv4, IPv6, CIDR, or hostname");
    return false;
}

bool qpolicy_preview_bulk_dest_import(const QAppData *app, const char *text, QDestImportPreview *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!text || !text[0]) return true;

    int cap = 32;
    out->lines = (QDestImportLine *)calloc((size_t)cap, sizeof(QDestImportLine));
    if (!out->lines) return false;

    char *copy = q_strdup(text);
    if (!copy) {
        free(out->lines);
        out->lines = NULL;
        return false;
    }

    char *p = copy;
    int line_no = 0;
    while (*p) {
        line_no++;
        char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;
        char saved = *eol;
        *eol = '\0';

        char *s = p;
        while (*s && isspace((unsigned char)*s)) s++;
        size_t len = strlen(s);
        while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = '\0';

        if (saved == '\r' && eol[1] == '\n') p = eol + 2;
        else if (saved != '\0') p = eol + 1;
        else p = eol;

        if (!*s || s[0] == '#') continue;

        if (out->count == cap) {
            cap *= 2;
            QDestImportLine *nl = (QDestImportLine *)realloc(out->lines, (size_t)cap * sizeof(QDestImportLine));
            if (!nl) break;
            out->lines = nl;
        }

        QDestImportLine *dl = &out->lines[out->count++];
        memset(dl, 0, sizeof(*dl));
        dl->line_no = line_no;
        q_strlcpy(dl->raw, s, sizeof(dl->raw));
        dl->valid = qpolicy_parse_dest_rule(s, &dl->rule, dl->error, sizeof(dl->error));
        if (dl->valid) {
            bool dup = false;
            if (app) {
                for (int k = 0; k < app->split_dest_count; k++) {
                    if (app->split_dests[k].kind == dl->rule.kind &&
                        q_strieq(app->split_dests[k].value, dl->rule.value)) {
                        dup = true;
                        break;
                    }
                }
            }
            for (int k = 0; !dup && k < out->count - 1; k++) {
                if (out->lines[k].valid && out->lines[k].rule.kind == dl->rule.kind &&
                    q_strieq(out->lines[k].rule.value, dl->rule.value)) {
                    dup = true;
                    break;
                }
            }
            dl->duplicate = dup;
            if (dup) out->dup_count++;
            else out->valid_new_count++;
        } else {
            out->invalid_count++;
        }
    }

    free(copy);
    return true;
}

void qpolicy_free_bulk_dest_preview(QDestImportPreview *p) {
    if (!p) return;
    free(p->lines);
    memset(p, 0, sizeof(*p));
}

int qpolicy_commit_bulk_dest_import(QAppData *app, const QDestImportPreview *p) {
    if (!app || !p) return 0;
    int added = 0;
    for (int i = 0; i < p->count; i++) {
        if (p->lines[i].valid && !p->lines[i].duplicate) {
            if (qappdata_add_split_dest(app, &p->lines[i].rule)) added++;
        }
    }
    return added;
}

static const char *path_basename_cstr(const char *path) {
    if (!path) return "";
    const char *sl = strrchr(path, '\\');
    const char *fsl = strrchr(path, '/');
    if (fsl && (!sl || fsl > sl)) sl = fsl;
    return sl ? sl + 1 : path;
}

static bool match_semicolon_exe_list(const char *list, const char *exe_name, const char *exe_path) {
    if (!list || !list[0]) return false;
    const char *base = (exe_name && exe_name[0]) ? exe_name : path_basename_cstr(exe_path);
    if (!base || !base[0]) return false;
    const char *p = list;
    while (*p) {
        while (*p == ';' || *p == ',' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *end = p;
        while (*end && *end != ';' && *end != ',') end++;
        size_t len = (size_t)(end - p);
        while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
        if (len > 0 && strlen(base) == len && _strnicmp(p, base, len) == 0) {
            return true;
        }
        p = (*end) ? end + 1 : end;
    }
    return false;
}

static bool match_dest_rule(const QSplitDestRule *r, const char *dest) {
    if (!r || !r->enabled || !r->value[0] || !dest || !dest[0]) return false;
    if (r->kind == QDEST_DOMAIN) {
        const char *pat = r->value;
        if (strncmp(pat, "*.", 2) == 0) {
            const char *suf = pat + 1; /* ".example.com" */
            size_t dlen = strlen(dest);
            size_t slen = strlen(suf);
            if (dlen > slen && _stricmp(dest + dlen - slen, suf) == 0) return true;
            if (_stricmp(dest, pat + 2) == 0) return true;
            return false;
        }
        size_t dlen = strlen(dest);
        size_t plen = strlen(pat);
        if (_stricmp(dest, pat) == 0) return true;
        if (dlen > plen && dest[dlen - plen - 1] == '.' && _stricmp(dest + dlen - plen, pat) == 0) return true;
        return false;
    }
    return q_strieq(r->value, dest);
}

QPolicyAction qpolicy_evaluate(
    const QAppData *app,
    const char *exe_path,
    const char *exe_name,
    const char *dest_host_or_ip,
    bool from_hotspot_client)
{
    if (!app) return QPOL_DIRECT;

    const char *base = (exe_name && exe_name[0]) ? exe_name : path_basename_cstr(exe_path);

    /* Level 1: Core own outbound prevention & LAN/Loopback when bypass_lan enabled */
    if (base && (q_strieq(base, "QarchCore.exe") || q_strieq(base, "xray.exe") || q_strieq(base, "QarchDesktop.exe"))) {
        return QPOL_DIRECT;
    }
    if (app->dns.bypass_lan && dest_host_or_ip &&
        (q_streq(dest_host_or_ip, "127.0.0.1") || q_streq(dest_host_or_ip, "::1") ||
         q_strieq(dest_host_or_ip, "localhost"))) {
        return QPOL_DIRECT;
    }

    /* Level 2: Force Proxy for AI targets (takes strict precedence over Split Tunnel bypass) */
    for (int i = 0; i < app->ai_target_count; i++) {
        const QAiAppTarget *t = &app->ai_targets[i];
        if (!t->enabled) continue;
        if (t->exe_path[0] && exe_path && exe_path[0] && q_strieq(t->exe_path, exe_path)) {
            return QPOL_PROXY;
        }
        if (match_semicolon_exe_list(t->exe_names, exe_name, exe_path)) {
            return QPOL_PROXY;
        }
    }

    /* Level 3: Windscribe-style Split Tunneling (App rules > Destination rules) */
    if (app->split.enabled) {
        char req_id[128] = "";
        qpolicy_canonical_app_id(exe_path, exe_name, req_id, sizeof(req_id));
        for (int i = 0; i < app->split_app_count; i++) {
            const QSplitAppEntry *sa = &app->split_apps[i];
            if (!sa->enabled) continue;
            bool match = (req_id[0] && q_strieq(sa->id, req_id)) ||
                         (base && base[0] && sa->exe_name[0] && q_strieq(sa->exe_name, base)) ||
                         (exe_path && exe_path[0] && sa->exe_path[0] && q_strieq(sa->exe_path, exe_path));
            if (match) {
                return app->split.mode == QSPLIT_EXCLUSIVE ? QPOL_DIRECT : QPOL_PROXY;
            }
        }
        for (int i = 0; i < app->split_dest_count; i++) {
            if (match_dest_rule(&app->split_dests[i], dest_host_or_ip)) {
                return app->split.mode == QSPLIT_EXCLUSIVE ? QPOL_DIRECT : QPOL_PROXY;
            }
        }
    }

    /* Level 4: VPN-backed Hotspot client traffic always routes through VPN */
    if (from_hotspot_client) {
        return app->dns.routing_mode == QROUTE_DIRECT ? QPOL_DIRECT : QPOL_PROXY;
    }

    /* Level 5: Default final outbound */
    if (app->dns.routing_mode == QROUTE_DIRECT) return QPOL_DIRECT;
    if (app->split.enabled && app->split.mode == QSPLIT_INCLUSIVE) {
        return QPOL_DIRECT;
    }
    return QPOL_PROXY;
}

void qpolicy_check_conflicts(const QAppData *app, QPolicyConflictReport *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!app) return;

    char buf[512] = "";
    if (app->split.enabled && app->split.mode == QSPLIT_INCLUSIVE) {
        if (app->dns.routing_mode == QROUTE_DIRECT) {
            q_strlcat(buf, "Routing Mode is Direct, so Inclusive Split Tunneling will not send selected traffic through VPN. ", sizeof(buf));
        }
        if (app->settings.conn_mode == QMODE_TUN && app->settings.tun_strict_route) {
            q_strlcat(buf, "TUN Strict Route is enabled alongside Inclusive Split Tunneling (unselected traffic goes Direct outside tunnel). ", sizeof(buf));
        }
    }
    if (app->split.enabled && app->split.mode == QSPLIT_EXCLUSIVE) {
        for (int i = 0; i < app->ai_target_count; i++) {
            const QAiAppTarget *ai = &app->ai_targets[i];
            if (!ai->enabled) continue;
            for (int j = 0; j < app->split_app_count; j++) {
                const QSplitAppEntry *sa = &app->split_apps[j];
                if (!sa->enabled) continue;
                if (match_semicolon_exe_list(ai->exe_names, sa->exe_name, sa->exe_path)) {
                    snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf),
                             "Force Proxy for AI ('%s') overrides Split Tunnel bypass. ", ai->label);
                    break;
                }
            }
        }
    }
    if (buf[0]) {
        out->has_warnings = true;
        q_strlcpy(out->summary, buf, sizeof(out->summary));
    }
}
