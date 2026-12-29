#include "core/models.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *qproto_name(QProto p) {
    switch (p) {
    case QPROTO_VLESS:     return "vless";
    case QPROTO_VMESS:     return "vmess";
    case QPROTO_TROJAN:    return "trojan";
    case QPROTO_SS:        return "shadowsocks";
    case QPROTO_HYSTERIA2: return "hysteria2";
    case QPROTO_HYSTERIA:  return "hysteria";
    case QPROTO_TUIC:      return "tuic";
    case QPROTO_SOCKS:     return "socks";
    case QPROTO_HTTP:      return "http";
    case QPROTO_WIREGUARD: return "wireguard";
    case QPROTO_ANYTLS:    return "anytls";
    case QPROTO_CUSTOM:    return "custom";
    default:               return "unknown";
    }
}

const char *qproto_short(QProto p) {
    switch (p) {
    case QPROTO_VLESS:     return "VLESS";
    case QPROTO_VMESS:     return "VMess";
    case QPROTO_TROJAN:    return "Trojan";
    case QPROTO_SS:        return "SS";
    case QPROTO_HYSTERIA2: return "Hy2";
    case QPROTO_HYSTERIA:  return "Hysteria";
    case QPROTO_TUIC:      return "TUIC";
    case QPROTO_SOCKS:     return "SOCKS5";
    case QPROTO_HTTP:      return "HTTP";
    case QPROTO_WIREGUARD: return "WireGuard";
    case QPROTO_ANYTLS:    return "AnyTLS";
    case QPROTO_CUSTOM:    return "Custom";
    default:               return "Proxy";
    }
}

QProto qproto_from_str(const char *s) {
    if (!s) return QPROTO_CUSTOM;
    if (q_strieq(s, "vless")) return QPROTO_VLESS;
    if (q_strieq(s, "vmess")) return QPROTO_VMESS;
    if (q_strieq(s, "trojan")) return QPROTO_TROJAN;
    if (q_strieq(s, "ss") || q_strieq(s, "shadowsocks")) return QPROTO_SS;
    if (q_strieq(s, "hy2") || q_strieq(s, "hysteria2")) return QPROTO_HYSTERIA2;
    if (q_strieq(s, "hy") || q_strieq(s, "hysteria")) return QPROTO_HYSTERIA;
    if (q_strieq(s, "tuic")) return QPROTO_TUIC;
    if (q_strieq(s, "socks") || q_strieq(s, "socks5")) return QPROTO_SOCKS;
    if (q_strieq(s, "http") || q_strieq(s, "https")) return QPROTO_HTTP;
    if (q_strieq(s, "wg") || q_strieq(s, "wireguard")) return QPROTO_WIREGUARD;
    if (q_strieq(s, "anytls")) return QPROTO_ANYTLS;
    return QPROTO_CUSTOM;
}

const char *qaction_name(QRouteAction a) {
    switch (a) {
    case QACTION_DIRECT: return "direct";
    case QACTION_BLOCK:  return "block";
    default:             return "proxy";
    }
}

QRouteAction qaction_from_str(const char *s) {
    if (q_strieq(s, "direct")) return QACTION_DIRECT;
    if (q_strieq(s, "block") || q_strieq(s, "reject")) return QACTION_BLOCK;
    return QACTION_PROXY;
}

const char *qconn_mode_name(QConnMode m) {
    switch (m) {
    case QMODE_TUN: return "tun";
    case QMODE_DNS: return "dns";
    default:        return "proxy";
    }
}

QConnMode qconn_mode_from_str(const char *s) {
    if (q_strieq(s, "tun")) return QMODE_TUN;
    if (q_strieq(s, "dns")) return QMODE_DNS;
    return QMODE_PROXY;
}

void qsettings_set_conn_mode(QSettings *s, QDnsConfig *dns, QConnMode mode) {
    if (!s) return;
    if (mode != QMODE_PROXY && mode != QMODE_TUN && mode != QMODE_DNS) mode = QMODE_PROXY;
    s->conn_mode = mode;
    if (mode == QMODE_PROXY) {
        s->enable_tun = false;
        s->system_proxy_on_connect = true;
    } else if (mode == QMODE_TUN) {
        s->enable_tun = true;
        s->system_proxy_on_connect = false;
        if (dns) dns->enable_dns = true;
    } else { /* QMODE_DNS */
        s->enable_tun = false;
        s->system_proxy_on_connect = false;
        if (dns) dns->enable_dns = true;
    }
}

void qsettings_set_allow_lan(QSettings *s, bool allow_lan) {
    if (!s) return;
    s->allow_lan = allow_lan;
    q_strlcpy(s->inbound_host, allow_lan ? "0.0.0.0" : "127.0.0.1", sizeof(s->inbound_host));
}

void qprofile_init(QProfile *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    q_gen_uuid(p->id, sizeof(p->id));
    p->proto = QPROTO_VLESS;
    p->port = 443;
    q_strlcpy(p->security, "auto", sizeof(p->security));
    q_strlcpy(p->packet_encoding, "xudp", sizeof(p->packet_encoding));
    q_strlcpy(p->congestion_control, "bbr", sizeof(p->congestion_control));
    q_strlcpy(p->udp_relay_mode, "native", sizeof(p->udp_relay_mode));
    p->wg_mtu = 1420;
    p->wg_keepalive = 25;
}

void qprofile_free(QProfile *p) {
    if (!p) return;
    free(p->custom_json);
    free(p->vless_encryption);
    free(p->reality_pqv);
    free(p->xhttp_extra);
    p->custom_json = NULL;
    p->vless_encryption = NULL;
    p->reality_pqv = NULL;
    p->xhttp_extra = NULL;
}

bool qprofile_copy(QProfile *dst, const QProfile *src) {
    if (!dst || !src) return false;
    *dst = *src;
    dst->custom_json = NULL;
    dst->vless_encryption = NULL;
    dst->reality_pqv = NULL;
    dst->xhttp_extra = NULL;
    if (src->custom_json) {
        dst->custom_json = q_strdup(src->custom_json);
        if (!dst->custom_json) { qprofile_free(dst); return false; }
    }
    if (src->vless_encryption) {
        dst->vless_encryption = q_strdup(src->vless_encryption);
        if (!dst->vless_encryption) { qprofile_free(dst); return false; }
    }
    if (src->reality_pqv) {
        dst->reality_pqv = q_strdup(src->reality_pqv);
        if (!dst->reality_pqv) { qprofile_free(dst); return false; }
    }
    if (src->xhttp_extra) {
        dst->xhttp_extra = q_strdup(src->xhttp_extra);
        if (!dst->xhttp_extra) { qprofile_free(dst); return false; }
    }
    return true;
}

bool qprofile_needs_xray(const QProfile *p) {
    if (!p) return false;
    if (p->proto == QPROTO_VLESS) {
        if (p->vless_encryption && p->vless_encryption[0] && !q_strieq(p->vless_encryption, "none")) {
            return true;
        }
        if (p->reality_pqv && p->reality_pqv[0]) {
            return true;
        }
        if (q_strieq(p->transport.type, "grpc") &&
            (p->authority[0] || q_strieq(p->transport_mode, "multi"))) {
            return true;
        }
    }
    if (p->transport.type[0] &&
        (q_strieq(p->transport.type, "xhttp") ||
         q_strieq(p->transport.type, "splithttp") ||
         q_strieq(p->transport.type, "kcp") ||
         q_strieq(p->transport.type, "mkcp") ||
         q_strieq(p->transport.type, "xdrive"))) {
        return true;
    }
    return false;
}

void qprofile_summary(const QProfile *p, char *out, size_t cap) {
    if (!p || !out || cap == 0) return;
    if (p->proto == QPROTO_CUSTOM) {
        q_strlcpy(out, "Custom sing-box outbound JSON", cap);
        return;
    }
    const char *trans = p->transport.type[0] ? p->transport.type : "tcp";
    const char *sec = "none";
    if (p->tls.reality_enabled) sec = "reality";
    else if (p->tls.enabled) sec = "tls";
    if (p->proto == QPROTO_WIREGUARD) {
        snprintf(out, cap, "%s:%d (%s)", p->server, p->port,
                 p->wg_local_address[0] ? p->wg_local_address : "wg");
    } else if (p->proto == QPROTO_SS) {
        snprintf(out, cap, "%s:%d (%s)", p->server, p->port, p->method[0] ? p->method : "ss");
    } else if (p->proto == QPROTO_HYSTERIA2 || p->proto == QPROTO_TUIC || p->proto == QPROTO_ANYTLS) {
        snprintf(out, cap, "%s:%d (%s)", p->server, p->port, qproto_short(p->proto));
    } else if (qprofile_needs_xray(p)) {
        snprintf(out, cap, "%s:%d (%s + %s, Xray)", p->server, p->port, trans, sec);
    } else {
        snprintf(out, cap, "%s:%d (%s + %s)", p->server, p->port, trans, sec);
    }
}

static void add_default_rules(QAppData *d) {
    const struct {
        bool enabled;
        const char *name;
        const char *type;
        const char *val;
        QRouteAction act;
    } defaults[] = {
        { true,  "Block QUIC on DNS/Ads (Example)", "domain_suffix", "doubleclick.net,googlesyndication.com", QACTION_BLOCK },
        { true,  "Direct Local Domains",            "domain_suffix", "local,lan,home.arpa,internal",            QACTION_DIRECT },
        { false, "Proxy AI & Developer Tools",      "domain_suffix", "openai.com,anthropic.com,github.com",    QACTION_PROXY }
    };
    for (size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++) {
        QRouteRule r;
        memset(&r, 0, sizeof(r));
        q_gen_uuid(r.id, sizeof(r.id));
        r.enabled = defaults[i].enabled;
        q_strlcpy(r.name, defaults[i].name, sizeof(r.name));
        q_strlcpy(r.match_type, defaults[i].type, sizeof(r.match_type));
        q_strlcpy(r.match_value, defaults[i].val, sizeof(r.match_value));
        r.action = defaults[i].act;
        qappdata_add_rule(d, &r);
    }
}

void qappdata_init_defaults(QAppData *d) {
    memset(d, 0, sizeof(*d));

    QGroup def_g;
    memset(&def_g, 0, sizeof(def_g));
    q_strlcpy(def_g.id, "default", sizeof(def_g.id));
    q_strlcpy(def_g.name, "Default", sizeof(def_g.name));
    q_strlcpy(def_g.user_agent, "QarchDesktop/1.0", sizeof(def_g.user_agent));
    qappdata_add_group(d, &def_g);

    d->dns.enable_dns = true;
    q_strlcpy(d->dns.remote_dns, "https://8.8.8.8/dns-query", sizeof(d->dns.remote_dns));
    q_strlcpy(d->dns.direct_dns, "udp://1.1.1.1", sizeof(d->dns.direct_dns));
    q_strlcpy(d->dns.domain_strategy, "prefer_ipv4", sizeof(d->dns.domain_strategy));
    d->dns.enable_fakeip = false;
    q_strlcpy(d->dns.fakeip_inet4, "198.18.0.0/15", sizeof(d->dns.fakeip_inet4));
    q_strlcpy(d->dns.fakeip_inet6, "2001:db8::/32", sizeof(d->dns.fakeip_inet6));
    d->dns.bypass_lan = true;
    d->dns.block_quic = false;
    d->dns.routing_mode = QROUTE_RULE;
    d->dns.dns_routing = true;
    d->dns.disable_ipv6 = false;
    d->dns.block_ads = false;
    d->dns.dns_final_direct = false;

    d->settings.conn_mode = QMODE_PROXY;
    q_strlcpy(d->settings.inbound_host, "127.0.0.1", sizeof(d->settings.inbound_host));
    d->settings.mixed_port = 2080;
    d->settings.dns_listen_port = 1053;
    d->settings.allow_lan = false;
    d->settings.enable_stats = true;
    d->settings.enable_sniff = true;
    d->settings.enable_tun = false;
    q_strlcpy(d->settings.tun_ipv4_cidr, "172.29.10.1/30", sizeof(d->settings.tun_ipv4_cidr));
    d->settings.tun_mtu = 1400;
    d->settings.tun_strict_route = false;
    d->settings.system_proxy_on_connect = true;
    d->settings.auto_local_proxy = true;
    d->settings.auto_connection = false;
    d->settings.start_with_system = false;
    d->settings.remember_last_profile = false;
    d->settings.minimize_to_tray = true;
    q_strlcpy(d->settings.proxy_bypass,
              "<local>;localhost;127.*;10.*;172.16.*;172.17.*;172.18.*;172.19.*;172.20.*;172.21.*;172.22.*;172.23.*;172.24.*;172.25.*;172.26.*;172.27.*;172.28.*;172.29.*;172.30.*;172.31.*;192.168.*;[::1]",
              sizeof(d->settings.proxy_bypass));
    q_strlcpy(d->settings.test_url, "http://cp.cloudflare.com/", sizeof(d->settings.test_url));
    d->settings.test_concurrency = 8;
    d->settings.test_timeout_ms = 5000;
    d->settings.sub_use_proxy = false;
    d->settings.debug_core = false;
    d->settings.theme_mode = 1; /* Light */
    q_strlcpy(d->settings.active_group_id, "default", sizeof(d->settings.active_group_id));
    d->settings.mobile_layout = true;
    d->settings.window_width = 420;
    d->settings.window_height = 760;
    d->settings.remember_window_size = true;

    d->settings.keep_connected_on_sleep_lid = true;

    q_strlcpy(d->settings.hotspot_ssid, "Qarch-VPN", sizeof(d->settings.hotspot_ssid));
    q_strlcpy(d->settings.hotspot_password, "qarch12345", sizeof(d->settings.hotspot_password));
    d->settings.hotspot_fail_closed = true;
    d->settings.hotspot_band = 0;

    q_gen_user_id(d->settings.user_id, sizeof(d->settings.user_id));
    q_strlcpy(d->settings.push_relay_url, "https://speed.parsico.org/api/push.php", sizeof(d->settings.push_relay_url));
    d->settings.theme_accent = 0; /* Devura */

    d->split.enabled = false;
    d->split.mode = QSPLIT_EXCLUSIVE;
    d->split.show_system_apps = false;
    d->split.ir_preset_enabled = false;

    add_default_rules(d);
    qappdata_ensure_builtin_ai_targets(d);
}

void qappdata_free(QAppData *d) {
    if (!d) return;
    for (int i = 0; i < d->profile_count; i++) qprofile_free(&d->profiles[i]);
    free(d->profiles);
    free(d->groups);
    free(d->rules);
    free(d->split_apps);
    free(d->split_dests);
    free(d->ai_targets);
    memset(d, 0, sizeof(*d));
}

QGroup *qappdata_add_group(QAppData *d, const QGroup *g) {
    if (!d || !g) return NULL;
    if (d->group_count == d->group_cap) {
        int ncap = d->group_cap ? d->group_cap * 2 : 8;
        QGroup *p = (QGroup *)realloc(d->groups, (size_t)ncap * sizeof(QGroup));
        if (!p) return NULL;
        d->groups = p;
        d->group_cap = ncap;
    }
    d->groups[d->group_count] = *g;
    if (!d->groups[d->group_count].id[0]) {
        q_gen_uuid(d->groups[d->group_count].id, sizeof(d->groups[d->group_count].id));
    }
    return &d->groups[d->group_count++];
}

bool qappdata_remove_group(QAppData *d, const char *group_id) {
    if (!d || !group_id) return false;
    int idx = -1;
    for (int i = 0; i < d->group_count; i++) {
        if (q_streq(d->groups[i].id, group_id)) { idx = i; break; }
    }
    if (idx < 0 || d->group_count <= 1) return false;

    /* Remove profiles belonging to this group */
    for (int i = d->profile_count - 1; i >= 0; i--) {
        if (q_streq(d->profiles[i].group_id, group_id)) {
            if (q_streq(d->settings.active_profile_id, d->profiles[i].id)) {
                d->settings.active_profile_id[0] = '\0';
            }
            qprofile_free(&d->profiles[i]);
            memmove(&d->profiles[i], &d->profiles[i + 1], (size_t)(d->profile_count - i - 1) * sizeof(QProfile));
            d->profile_count--;
        }
    }
    memmove(&d->groups[idx], &d->groups[idx + 1], (size_t)(d->group_count - idx - 1) * sizeof(QGroup));
    d->group_count--;
    if (q_streq(d->settings.active_group_id, group_id) && d->group_count > 0) {
        q_strlcpy(d->settings.active_group_id, d->groups[0].id, sizeof(d->settings.active_group_id));
    }
    return true;
}

bool qappdata_move_group(QAppData *d, int idx, int delta) {
    if (!d || idx < 0 || idx >= d->group_count || delta == 0) return false;
    int dst = idx + delta;
    if (dst < 0 || dst >= d->group_count) return false;
    QGroup tmp = d->groups[idx];
    if (dst < idx) {
        memmove(&d->groups[dst + 1], &d->groups[dst], (size_t)(idx - dst) * sizeof(QGroup));
    } else {
        memmove(&d->groups[idx], &d->groups[idx + 1], (size_t)(dst - idx) * sizeof(QGroup));
    }
    d->groups[dst] = tmp;
    return true;
}

QGroup *qappdata_find_group(QAppData *d, const char *group_id) {
    if (!d || !group_id) return NULL;
    for (int i = 0; i < d->group_count; i++) {
        if (q_streq(d->groups[i].id, group_id)) return &d->groups[i];
    }
    return NULL;
}

QProfile *qappdata_add_profile(QAppData *d, const QProfile *p) {
    if (!d || !p) return NULL;
    if (d->profile_count == d->profile_cap) {
        int ncap = d->profile_cap ? d->profile_cap * 2 : 16;
        QProfile *arr = (QProfile *)realloc(d->profiles, (size_t)ncap * sizeof(QProfile));
        if (!arr) return NULL;
        d->profiles = arr;
        d->profile_cap = ncap;
    }
    QProfile *dst = &d->profiles[d->profile_count];
    if (!qprofile_copy(dst, p)) return NULL;
    if (!dst->id[0]) q_gen_uuid(dst->id, sizeof(dst->id));
    if (!dst->group_id[0]) q_strlcpy(dst->group_id, "default", sizeof(dst->group_id));
    d->profile_count++;
    return dst;
}

bool qappdata_remove_profile(QAppData *d, const char *profile_id) {
    if (!d || !profile_id) return false;
    for (int i = 0; i < d->profile_count; i++) {
        if (q_streq(d->profiles[i].id, profile_id)) {
            qprofile_free(&d->profiles[i]);
            memmove(&d->profiles[i], &d->profiles[i + 1], (size_t)(d->profile_count - i - 1) * sizeof(QProfile));
            d->profile_count--;
            if (q_streq(d->settings.active_profile_id, profile_id)) {
                d->settings.active_profile_id[0] = 0;
            }
            return true;
        }
    }
    return false;
}

QProfile *qappdata_find_profile(QAppData *d, const char *profile_id) {
    if (!d || !profile_id) return NULL;
    for (int i = 0; i < d->profile_count; i++) {
        if (q_streq(d->profiles[i].id, profile_id)) return &d->profiles[i];
    }
    return NULL;
}

QProfile *qappdata_duplicate_profile(QAppData *d, const char *profile_id) {
    if (!d || !profile_id) return NULL;
    int orig_idx = -1;
    for (int i = 0; i < d->profile_count; i++) {
        if (q_streq(d->profiles[i].id, profile_id)) { orig_idx = i; break; }
    }
    if (orig_idx < 0) return NULL;

    QProfile copy;
    if (!qprofile_copy(&copy, &d->profiles[orig_idx])) return NULL;
    q_gen_uuid(copy.id, sizeof(copy.id));

    const char *suffix = " (Copy)";
    size_t slen = strlen(suffix);
    size_t nlen = strlen(copy.name);
    if (nlen + slen >= sizeof(copy.name)) nlen = sizeof(copy.name) - slen - 1;
    memcpy(copy.name + nlen, suffix, slen + 1);

    copy.upload_bytes = 0;
    copy.download_bytes = 0;
    copy.latency_ms = 0;
    copy.last_error[0] = '\0';
    copy.exit_ip[0] = '\0';
    copy.exit_country[0] = '\0';
    copy.dl_speed[0] = '\0';
    copy.ul_speed[0] = '\0';

    if (d->profile_count == d->profile_cap) {
        int ncap = d->profile_cap ? d->profile_cap * 2 : 16;
        QProfile *arr = (QProfile *)realloc(d->profiles, (size_t)ncap * sizeof(QProfile));
        if (!arr) { qprofile_free(&copy); return NULL; }
        d->profiles = arr;
        d->profile_cap = ncap;
    }

    int ins = orig_idx + 1;
    if (ins < d->profile_count) {
        memmove(&d->profiles[ins + 1], &d->profiles[ins], (size_t)(d->profile_count - ins) * sizeof(QProfile));
    }
    d->profiles[ins] = copy;
    d->profile_count++;
    return &d->profiles[ins];
}

bool qappdata_move_profile(QAppData *d, const char *profile_id, const char *target_group_id) {
    if (!d || !profile_id || !target_group_id) return false;
    QProfile *p = qappdata_find_profile(d, profile_id);
    QGroup *g = qappdata_find_group(d, target_group_id);
    if (!p || !g) return false;
    q_strlcpy(p->group_id, g->id, sizeof(p->group_id));
    return true;
}

static void clear_profile_test_state(QProfile *p) {
    if (!p) return;
    p->latency_ms = 0;
    p->last_error[0] = '\0';
    p->exit_ip[0] = '\0';
    p->exit_country[0] = '\0';
    p->dl_speed[0] = '\0';
    p->ul_speed[0] = '\0';
}

int qappdata_clear_test_results(QAppData *d, const char *group_id, const char *profile_id) {
    if (!d) return 0;
    if (profile_id && profile_id[0]) {
        QProfile *p = qappdata_find_profile(d, profile_id);
        if (!p) return 0;
        clear_profile_test_state(p);
        return 1;
    }
    int cleared = 0;
    for (int i = 0; i < d->profile_count; i++) {
        if (group_id && group_id[0] && !q_streq(d->profiles[i].group_id, group_id)) continue;
        clear_profile_test_state(&d->profiles[i]);
        cleared++;
    }
    return cleared;
}

int qappdata_reset_usage(QAppData *d, const char *group_id, const char *profile_id) {
    if (!d) return 0;
    if (profile_id && profile_id[0]) {
        QProfile *p = qappdata_find_profile(d, profile_id);
        if (!p) return 0;
        p->upload_bytes = 0;
        p->download_bytes = 0;
        return 1;
    }
    int reset = 0;
    for (int i = 0; i < d->profile_count; i++) {
        if (group_id && group_id[0] && !q_streq(d->profiles[i].group_id, group_id)) continue;
        d->profiles[i].upload_bytes = 0;
        d->profiles[i].download_bytes = 0;
        reset++;
    }
    return reset;
}

static bool profiles_equivalent(const QProfile *a, const QProfile *b) {
    if (!a || !b || a->proto != b->proto) return false;
    if (a->proto == QPROTO_CUSTOM) {
        return a->custom_json && b->custom_json && strcmp(a->custom_json, b->custom_json) == 0;
    }
    if (a->port != b->port || !q_strieq(a->server, b->server)) return false;
    if (!q_strieq(a->transport.type, b->transport.type)) return false;
    switch (a->proto) {
    case QPROTO_VLESS:
    case QPROTO_VMESS:
        return q_strieq(a->uuid, b->uuid);
    case QPROTO_TROJAN:
    case QPROTO_HYSTERIA2:
    case QPROTO_ANYTLS:
        return q_streq(a->password, b->password);
    case QPROTO_SS:
        return q_strieq(a->method, b->method) && q_streq(a->password, b->password);
    case QPROTO_WIREGUARD:
        return q_streq(a->wg_peer_public_key, b->wg_peer_public_key);
    case QPROTO_TUIC:
        return q_strieq(a->uuid, b->uuid) && q_streq(a->password, b->password);
    case QPROTO_HYSTERIA:
        return q_streq(a->auth_str, b->auth_str);
    case QPROTO_SOCKS:
    case QPROTO_HTTP:
        return q_streq(a->username, b->username) && q_streq(a->password, b->password);
    default:
        return q_streq(a->name, b->name);
    }
}

static int profile_quality_rank(const QAppData *d, const QProfile *p, int *out_lat) {
    if (q_streq(p->id, d->settings.active_profile_id)) { *out_lat = 0; return 3; }
    if (p->latency_ms > 0) { *out_lat = p->latency_ms; return 2; }
    if (p->latency_ms == 0) { *out_lat = 0; return 1; }
    *out_lat = 999999;
    return 0;
}

static bool profile_is_better_keeper(const QAppData *d, const QProfile *cand, const QProfile *cur) {
    int lc = 0, lb = 0;
    int rc = profile_quality_rank(d, cand, &lc);
    int rb = profile_quality_rank(d, cur, &lb);
    if (rc != rb) return rc > rb;
    if (rc == 2 && lc != lb) return lc < lb;
    return false;
}

int qappdata_remove_duplicates(QAppData *d, const char *group_id) {
    if (!d || d->profile_count <= 1) return 0;
    int removed = 0;
    for (int i = 0; i < d->profile_count; i++) {
        if (group_id && group_id[0] && !q_streq(d->profiles[i].group_id, group_id)) continue;
        for (int j = i + 1; j < d->profile_count; ) {
            if (group_id && group_id[0] && !q_streq(d->profiles[j].group_id, group_id)) {
                j++;
                continue;
            }
            if (!profiles_equivalent(&d->profiles[i], &d->profiles[j])) {
                j++;
                continue;
            }
            if (profile_is_better_keeper(d, &d->profiles[j], &d->profiles[i])) {
                QProfile tmp = d->profiles[i];
                d->profiles[i] = d->profiles[j];
                d->profiles[j] = tmp;
            }
            qprofile_free(&d->profiles[j]);
            if (j + 1 < d->profile_count) {
                memmove(&d->profiles[j], &d->profiles[j + 1], (size_t)(d->profile_count - j - 1) * sizeof(QProfile));
            }
            d->profile_count--;
            removed++;
        }
    }
    return removed;
}

int qappdata_remove_failed(QAppData *d, const char *group_id) {
    if (!d) return 0;
    int removed = 0;
    for (int i = d->profile_count - 1; i >= 0; i--) {
        if (group_id && group_id[0] && !q_streq(d->profiles[i].group_id, group_id)) continue;
        if (d->profiles[i].latency_ms < 0 && !q_streq(d->profiles[i].id, d->settings.active_profile_id)) {
            qprofile_free(&d->profiles[i]);
            if (i + 1 < d->profile_count) {
                memmove(&d->profiles[i], &d->profiles[i + 1], (size_t)(d->profile_count - i - 1) * sizeof(QProfile));
            }
            d->profile_count--;
            removed++;
        }
    }
    return removed;
}

int qappdata_clear_group_profiles(QAppData *d, const char *group_id) {
    if (!d || !group_id || !group_id[0]) return 0;
    int removed = 0;
    for (int i = d->profile_count - 1; i >= 0; i--) {
        if (q_streq(d->profiles[i].group_id, group_id)) {
            if (q_streq(d->settings.active_profile_id, d->profiles[i].id)) {
                d->settings.active_profile_id[0] = '\0';
            }
            qprofile_free(&d->profiles[i]);
            if (i + 1 < d->profile_count) {
                memmove(&d->profiles[i], &d->profiles[i + 1], (size_t)(d->profile_count - i - 1) * sizeof(QProfile));
            }
            d->profile_count--;
            removed++;
        }
    }
    return removed;
}

QRouteRule *qappdata_add_rule(QAppData *d, const QRouteRule *r) {
    if (!d || !r) return NULL;
    if (d->rule_count == d->rule_cap) {
        int ncap = d->rule_cap ? d->rule_cap * 2 : 16;
        QRouteRule *arr = (QRouteRule *)realloc(d->rules, (size_t)ncap * sizeof(QRouteRule));
        if (!arr) return NULL;
        d->rules = arr;
        d->rule_cap = ncap;
    }
    d->rules[d->rule_count] = *r;
    if (!d->rules[d->rule_count].id[0]) q_gen_uuid(d->rules[d->rule_count].id, sizeof(d->rules[d->rule_count].id));
    return &d->rules[d->rule_count++];
}

bool qappdata_remove_rule(QAppData *d, const char *rule_id) {
    if (!d || !rule_id) return false;
    for (int i = 0; i < d->rule_count; i++) {
        if (q_strieq(d->rules[i].id, rule_id)) {
            memmove(&d->rules[i], &d->rules[i + 1], (size_t)(d->rule_count - i - 1) * sizeof(QRouteRule));
            d->rule_count--;
            return true;
        }
    }
    return false;
}

bool qappdata_move_rule(QAppData *d, int idx, int delta) {
    if (!d || idx < 0 || idx >= d->rule_count || delta == 0) return false;
    int dst = idx + delta;
    if (dst < 0 || dst >= d->rule_count) return false;
    QRouteRule tmp = d->rules[idx];
    if (dst < idx) {
        memmove(&d->rules[dst + 1], &d->rules[dst], (size_t)(idx - dst) * sizeof(QRouteRule));
    } else {
        memmove(&d->rules[idx], &d->rules[idx + 1], (size_t)(dst - idx) * sizeof(QRouteRule));
    }
    d->rules[dst] = tmp;
    return true;
}

QRouteRule *qappdata_duplicate_rule(QAppData *d, int idx) {
    if (!d || idx < 0 || idx >= d->rule_count) return NULL;
    if (d->rule_count == d->rule_cap) {
        int ncap = d->rule_cap ? d->rule_cap * 2 : 16;
        QRouteRule *arr = (QRouteRule *)realloc(d->rules, (size_t)ncap * sizeof(QRouteRule));
        if (!arr) return NULL;
        d->rules = arr;
        d->rule_cap = ncap;
    }
    QRouteRule copy = d->rules[idx];
    q_gen_uuid(copy.id, sizeof(copy.id));
    const char *suffix = " (Copy)";
    size_t slen = strlen(suffix);
    size_t nlen = strlen(copy.name);
    if (nlen + slen >= sizeof(copy.name)) nlen = sizeof(copy.name) - slen - 1;
    memcpy(copy.name + nlen, suffix, slen + 1);

    int ins = idx + 1;
    if (ins < d->rule_count) {
        memmove(&d->rules[ins + 1], &d->rules[ins], (size_t)(d->rule_count - ins) * sizeof(QRouteRule));
    }
    d->rules[ins] = copy;
    d->rule_count++;
    return &d->rules[ins];
}

QSplitAppEntry *qappdata_upsert_split_app(QAppData *d, const QSplitAppEntry *app) {
    if (!d || !app || !app->id[0]) return NULL;
    for (int i = 0; i < d->split_app_count; i++) {
        if (q_strieq(d->split_apps[i].id, app->id)) {
            d->split_apps[i] = *app;
            return &d->split_apps[i];
        }
    }
    if (d->split_app_count == d->split_app_cap) {
        int ncap = d->split_app_cap ? d->split_app_cap * 2 : 16;
        QSplitAppEntry *arr = (QSplitAppEntry *)realloc(d->split_apps, (size_t)ncap * sizeof(QSplitAppEntry));
        if (!arr) return NULL;
        d->split_apps = arr;
        d->split_app_cap = ncap;
    }
    d->split_apps[d->split_app_count] = *app;
    return &d->split_apps[d->split_app_count++];
}

bool qappdata_remove_split_app(QAppData *d, const char *app_id) {
    if (!d || !app_id || !app_id[0]) return false;
    for (int i = 0; i < d->split_app_count; i++) {
        if (q_strieq(d->split_apps[i].id, app_id)) {
            if (i + 1 < d->split_app_count) {
                memmove(&d->split_apps[i], &d->split_apps[i + 1],
                        (size_t)(d->split_app_count - i - 1) * sizeof(QSplitAppEntry));
            }
            d->split_app_count--;
            return true;
        }
    }
    return false;
}

QSplitDestRule *qappdata_add_split_dest(QAppData *d, const QSplitDestRule *dest) {
    if (!d || !dest || !dest->value[0]) return NULL;
    for (int i = 0; i < d->split_dest_count; i++) {
        if (d->split_dests[i].kind == dest->kind && q_strieq(d->split_dests[i].value, dest->value)) {
            d->split_dests[i].enabled = dest->enabled;
            return &d->split_dests[i];
        }
    }
    if (d->split_dest_count == d->split_dest_cap) {
        int ncap = d->split_dest_cap ? d->split_dest_cap * 2 : 16;
        QSplitDestRule *arr = (QSplitDestRule *)realloc(d->split_dests, (size_t)ncap * sizeof(QSplitDestRule));
        if (!arr) return NULL;
        d->split_dests = arr;
        d->split_dest_cap = ncap;
    }
    d->split_dests[d->split_dest_count] = *dest;
    return &d->split_dests[d->split_dest_count++];
}

bool qappdata_remove_split_dest(QAppData *d, int idx) {
    if (!d || idx < 0 || idx >= d->split_dest_count) return false;
    if (idx + 1 < d->split_dest_count) {
        memmove(&d->split_dests[idx], &d->split_dests[idx + 1],
                (size_t)(d->split_dest_count - idx - 1) * sizeof(QSplitDestRule));
    }
    d->split_dest_count--;
    return true;
}

void qappdata_clear_split_dests(QAppData *d) {
    if (!d) return;
    d->split_dest_count = 0;
}

void qappdata_ensure_builtin_ai_targets(QAppData *d) {
    if (!d) return;
    static const struct {
        const char *id;
        const char *label;
        const char *exes;
    } builtins[5] = {
        { "codex",           "Codex",              "codex.exe;codex-cli.exe" },
        { "antigravity",     "Antigravity",        "antigravity.exe" },
        { "antigravity_ide", "Antigravity IDE",    "Antigravity.exe;Antigravity IDE.exe;language_server_windows_x64.exe" },
        { "vscode",          "Visual Studio Code", "Code.exe;Code - Insiders.exe;code-tunnel.exe" },
        { "claude",          "Claude",             "Claude.exe;claude.exe" }
    };
    for (size_t i = 0; i < 5; i++) {
        bool exists = false;
        for (int k = 0; k < d->ai_target_count; k++) {
            if (q_streq(d->ai_targets[k].id, builtins[i].id)) {
                exists = true;
                d->ai_targets[k].builtin = true;
                break;
            }
        }
        if (!exists) {
            QAiAppTarget t;
            memset(&t, 0, sizeof(t));
            q_strlcpy(t.id, builtins[i].id, sizeof(t.id));
            q_strlcpy(t.label, builtins[i].label, sizeof(t.label));
            q_strlcpy(t.exe_names, builtins[i].exes, sizeof(t.exe_names));
            t.builtin = true;
            t.enabled = false;
            t.fail_closed = true;
            qappdata_upsert_ai_target(d, &t);
        }
    }
}

QAiAppTarget *qappdata_upsert_ai_target(QAppData *d, const QAiAppTarget *t) {
    if (!d || !t || !t->label[0]) return NULL;
    const char *id = t->id;
    for (int i = 0; i < d->ai_target_count; i++) {
        if (id[0] && q_strieq(d->ai_targets[i].id, id)) {
            d->ai_targets[i] = *t;
            return &d->ai_targets[i];
        }
    }
    if (d->ai_target_count == d->ai_target_cap) {
        int ncap = d->ai_target_cap ? d->ai_target_cap * 2 : 8;
        QAiAppTarget *arr = (QAiAppTarget *)realloc(d->ai_targets, (size_t)ncap * sizeof(QAiAppTarget));
        if (!arr) return NULL;
        d->ai_targets = arr;
        d->ai_target_cap = ncap;
    }
    QAiAppTarget item = *t;
    if (!item.id[0]) q_gen_uuid(item.id, sizeof(item.id));
    d->ai_targets[d->ai_target_count] = item;
    return &d->ai_targets[d->ai_target_count++];
}

bool qappdata_remove_ai_target(QAppData *d, const char *target_id) {
    if (!d || !target_id || !target_id[0]) return false;
    for (int i = 0; i < d->ai_target_count; i++) {
        if (q_strieq(d->ai_targets[i].id, target_id)) {
            if (d->ai_targets[i].builtin) return false; /* Built-in targets cannot be removed, only toggled */
            if (i + 1 < d->ai_target_count) {
                memmove(&d->ai_targets[i], &d->ai_targets[i + 1],
                        (size_t)(d->ai_target_count - i - 1) * sizeof(QAiAppTarget));
            }
            d->ai_target_count--;
            return true;
        }
    }
    return false;
}
