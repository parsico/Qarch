#include "core/storage.h"
#include "sys/win_sys.h"
#include "util/json.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void qstorage_db_path(const char *config_dir, char *out_path, size_t cap) {
    if (!out_path || cap == 0) return;
    if (!config_dir || !config_dir[0]) config_dir = ".";
    snprintf(out_path, cap, "%s\\qarch_desktop.json", config_dir);
}

static void deserialize_profile(const QJsonVal *o, QProfile *p) {
    qprofile_init(p);
    q_strlcpy(p->id, qj_obj_get_str(o, "id", p->id), sizeof(p->id));
    q_strlcpy(p->group_id, qj_obj_get_str(o, "group_id", "default"), sizeof(p->group_id));
    q_strlcpy(p->name, qj_obj_get_str(o, "name", "Unnamed"), sizeof(p->name));
    p->proto = qproto_from_str(qj_obj_get_str(o, "proto", "vless"));
    q_strlcpy(p->server, qj_obj_get_str(o, "server", ""), sizeof(p->server));
    p->port = (int)qj_obj_get_int(o, "port", 443);

    q_strlcpy(p->uuid, qj_obj_get_str(o, "uuid", ""), sizeof(p->uuid));
    q_strlcpy(p->password, qj_obj_get_str(o, "password", ""), sizeof(p->password));
    q_strlcpy(p->username, qj_obj_get_str(o, "username", ""), sizeof(p->username));
    q_strlcpy(p->method, qj_obj_get_str(o, "method", ""), sizeof(p->method));
    q_strlcpy(p->security, qj_obj_get_str(o, "security", "auto"), sizeof(p->security));
    p->alter_id = (int)qj_obj_get_int(o, "alter_id", 0);
    q_strlcpy(p->flow, qj_obj_get_str(o, "flow", ""), sizeof(p->flow));
    q_strlcpy(p->packet_encoding, qj_obj_get_str(o, "packet_encoding", "xudp"), sizeof(p->packet_encoding));
    p->udp_over_tcp = qj_obj_get_bool(o, "udp_over_tcp", false);

    q_strlcpy(p->plugin, qj_obj_get_str(o, "plugin", ""), sizeof(p->plugin));
    q_strlcpy(p->plugin_opts, qj_obj_get_str(o, "plugin_opts", ""), sizeof(p->plugin_opts));

    p->up_mbps = (int)qj_obj_get_int(o, "up_mbps", 0);
    p->down_mbps = (int)qj_obj_get_int(o, "down_mbps", 0);
    q_strlcpy(p->obfs_type, qj_obj_get_str(o, "obfs_type", ""), sizeof(p->obfs_type));
    q_strlcpy(p->obfs_password, qj_obj_get_str(o, "obfs_password", ""), sizeof(p->obfs_password));
    q_strlcpy(p->server_ports, qj_obj_get_str(o, "server_ports", ""), sizeof(p->server_ports));
    q_strlcpy(p->auth_str, qj_obj_get_str(o, "auth_str", ""), sizeof(p->auth_str));
    q_strlcpy(p->hy_protocol, qj_obj_get_str(o, "hy_protocol", ""), sizeof(p->hy_protocol));

    q_strlcpy(p->congestion_control, qj_obj_get_str(o, "congestion_control", "bbr"), sizeof(p->congestion_control));
    q_strlcpy(p->udp_relay_mode, qj_obj_get_str(o, "udp_relay_mode", "native"), sizeof(p->udp_relay_mode));
    p->zero_rtt = qj_obj_get_bool(o, "zero_rtt", false);

    q_strlcpy(p->idle_session_check_interval, qj_obj_get_str(o, "idle_session_check_interval", ""), sizeof(p->idle_session_check_interval));
    q_strlcpy(p->idle_session_timeout, qj_obj_get_str(o, "idle_session_timeout", ""), sizeof(p->idle_session_timeout));
    p->min_idle_session = (int)qj_obj_get_int(o, "min_idle_session", 0);

    q_strlcpy(p->wg_private_key, qj_obj_get_str(o, "wg_private_key", ""), sizeof(p->wg_private_key));
    q_strlcpy(p->wg_peer_public_key, qj_obj_get_str(o, "wg_peer_public_key", ""), sizeof(p->wg_peer_public_key));
    q_strlcpy(p->wg_preshared_key, qj_obj_get_str(o, "wg_preshared_key", ""), sizeof(p->wg_preshared_key));
    q_strlcpy(p->wg_local_address, qj_obj_get_str(o, "wg_local_address", ""), sizeof(p->wg_local_address));
    q_strlcpy(p->wg_reserved, qj_obj_get_str(o, "wg_reserved", ""), sizeof(p->wg_reserved));
    p->wg_mtu = (int)qj_obj_get_int(o, "wg_mtu", 1420);
    p->wg_keepalive = (int)qj_obj_get_int(o, "wg_keepalive", 25);

    const QJsonVal *tls = qj_obj_get(o, "tls");
    if (tls && tls->type == QJSON_OBJECT) {
        p->tls.enabled = qj_obj_get_bool(tls, "enabled", false);
        q_strlcpy(p->tls.server_name, qj_obj_get_str(tls, "server_name", ""), sizeof(p->tls.server_name));
        p->tls.insecure = qj_obj_get_bool(tls, "insecure", false);
        p->tls.disable_sni = qj_obj_get_bool(tls, "disable_sni", false);
        q_strlcpy(p->tls.alpn, qj_obj_get_str(tls, "alpn", ""), sizeof(p->tls.alpn));
        p->tls.utls_enabled = qj_obj_get_bool(tls, "utls_enabled", false);
        q_strlcpy(p->tls.utls_fingerprint, qj_obj_get_str(tls, "utls_fingerprint", ""), sizeof(p->tls.utls_fingerprint));
        p->tls.reality_enabled = qj_obj_get_bool(tls, "reality_enabled", false);
        q_strlcpy(p->tls.reality_public_key, qj_obj_get_str(tls, "reality_public_key", ""), sizeof(p->tls.reality_public_key));
        q_strlcpy(p->tls.reality_short_id, qj_obj_get_str(tls, "reality_short_id", ""), sizeof(p->tls.reality_short_id));
    }

    const QJsonVal *tr = qj_obj_get(o, "transport");
    if (tr && tr->type == QJSON_OBJECT) {
        q_strlcpy(p->transport.type, qj_obj_get_str(tr, "type", ""), sizeof(p->transport.type));
        q_strlcpy(p->transport.host, qj_obj_get_str(tr, "host", ""), sizeof(p->transport.host));
        q_strlcpy(p->transport.path, qj_obj_get_str(tr, "path", ""), sizeof(p->transport.path));
        q_strlcpy(p->transport.service_name, qj_obj_get_str(tr, "service_name", ""), sizeof(p->transport.service_name));
        p->transport.max_early_data = (int)qj_obj_get_int(tr, "max_early_data", 0);
        q_strlcpy(p->transport.early_data_header_name, qj_obj_get_str(tr, "early_data_header_name", ""), sizeof(p->transport.early_data_header_name));
    }

    const char *cj = qj_obj_get_str(o, "custom_json", NULL);
    if (cj && cj[0]) p->custom_json = q_strdup(cj);
    const char *ve = qj_obj_get_str(o, "vless_encryption", NULL);
    if (ve && ve[0]) p->vless_encryption = q_strdup(ve);
    const char *pqv = qj_obj_get_str(o, "reality_pqv", NULL);
    if (pqv && pqv[0]) p->reality_pqv = q_strdup(pqv);
    const char *xe = qj_obj_get_str(o, "xhttp_extra", NULL);
    if (xe && xe[0]) p->xhttp_extra = q_strdup(xe);
    q_strlcpy(p->authority, qj_obj_get_str(o, "authority", ""), sizeof(p->authority));
    q_strlcpy(p->transport_mode, qj_obj_get_str(o, "transport_mode", ""), sizeof(p->transport_mode));
    q_strlcpy(p->spider_x, qj_obj_get_str(o, "spider_x", ""), sizeof(p->spider_x));

    p->upload_bytes = qj_obj_get_int(o, "upload_bytes", 0);
    p->download_bytes = qj_obj_get_int(o, "download_bytes", 0);
    p->latency_ms = (int)qj_obj_get_int(o, "latency_ms", 0);
    q_strlcpy(p->last_error, qj_obj_get_str(o, "last_error", ""), sizeof(p->last_error));
    q_strlcpy(p->exit_ip, qj_obj_get_str(o, "exit_ip", ""), sizeof(p->exit_ip));
    q_strlcpy(p->exit_country, qj_obj_get_str(o, "exit_country", ""), sizeof(p->exit_country));
    q_strlcpy(p->dl_speed, qj_obj_get_str(o, "dl_speed", ""), sizeof(p->dl_speed));
    q_strlcpy(p->ul_speed, qj_obj_get_str(o, "ul_speed", ""), sizeof(p->ul_speed));
}

static QJsonVal *serialize_profile(const QProfile *p) {
    QJsonVal *o = qj_obj();
    qj_obj_set_str(o, "id", p->id);
    qj_obj_set_str(o, "group_id", p->group_id);
    qj_obj_set_str(o, "name", p->name);
    qj_obj_set_str(o, "proto", qproto_name(p->proto));
    qj_obj_set_str(o, "server", p->server);
    qj_obj_set_int(o, "port", p->port);

    if (p->uuid[0]) qj_obj_set_str(o, "uuid", p->uuid);
    if (p->password[0]) qj_obj_set_str(o, "password", p->password);
    if (p->username[0]) qj_obj_set_str(o, "username", p->username);
    if (p->method[0]) qj_obj_set_str(o, "method", p->method);
    if (p->security[0]) qj_obj_set_str(o, "security", p->security);
    if (p->alter_id) qj_obj_set_int(o, "alter_id", p->alter_id);
    if (p->flow[0]) qj_obj_set_str(o, "flow", p->flow);
    if (p->packet_encoding[0]) qj_obj_set_str(o, "packet_encoding", p->packet_encoding);
    if (p->udp_over_tcp) qj_obj_set_bool(o, "udp_over_tcp", true);

    if (p->plugin[0]) qj_obj_set_str(o, "plugin", p->plugin);
    if (p->plugin_opts[0]) qj_obj_set_str(o, "plugin_opts", p->plugin_opts);

    if (p->up_mbps) qj_obj_set_int(o, "up_mbps", p->up_mbps);
    if (p->down_mbps) qj_obj_set_int(o, "down_mbps", p->down_mbps);
    if (p->obfs_type[0]) qj_obj_set_str(o, "obfs_type", p->obfs_type);
    if (p->obfs_password[0]) qj_obj_set_str(o, "obfs_password", p->obfs_password);
    if (p->server_ports[0]) qj_obj_set_str(o, "server_ports", p->server_ports);
    if (p->auth_str[0]) qj_obj_set_str(o, "auth_str", p->auth_str);
    if (p->hy_protocol[0]) qj_obj_set_str(o, "hy_protocol", p->hy_protocol);

    if (p->congestion_control[0]) qj_obj_set_str(o, "congestion_control", p->congestion_control);
    if (p->udp_relay_mode[0]) qj_obj_set_str(o, "udp_relay_mode", p->udp_relay_mode);
    if (p->zero_rtt) qj_obj_set_bool(o, "zero_rtt", true);

    if (p->idle_session_check_interval[0]) qj_obj_set_str(o, "idle_session_check_interval", p->idle_session_check_interval);
    if (p->idle_session_timeout[0]) qj_obj_set_str(o, "idle_session_timeout", p->idle_session_timeout);
    if (p->min_idle_session) qj_obj_set_int(o, "min_idle_session", p->min_idle_session);

    if (p->proto == QPROTO_WIREGUARD || p->wg_private_key[0]) {
        qj_obj_set_str(o, "wg_private_key", p->wg_private_key);
        qj_obj_set_str(o, "wg_peer_public_key", p->wg_peer_public_key);
        qj_obj_set_str(o, "wg_preshared_key", p->wg_preshared_key);
        qj_obj_set_str(o, "wg_local_address", p->wg_local_address);
        qj_obj_set_str(o, "wg_reserved", p->wg_reserved);
        qj_obj_set_int(o, "wg_mtu", p->wg_mtu);
        qj_obj_set_int(o, "wg_keepalive", p->wg_keepalive);
    }

    QJsonVal *tls = qj_obj();
    qj_obj_set_bool(tls, "enabled", p->tls.enabled);
    if (p->tls.server_name[0]) qj_obj_set_str(tls, "server_name", p->tls.server_name);
    if (p->tls.insecure) qj_obj_set_bool(tls, "insecure", true);
    if (p->tls.disable_sni) qj_obj_set_bool(tls, "disable_sni", true);
    if (p->tls.alpn[0]) qj_obj_set_str(tls, "alpn", p->tls.alpn);
    if (p->tls.utls_enabled) qj_obj_set_bool(tls, "utls_enabled", true);
    if (p->tls.utls_fingerprint[0]) qj_obj_set_str(tls, "utls_fingerprint", p->tls.utls_fingerprint);
    if (p->tls.reality_enabled) qj_obj_set_bool(tls, "reality_enabled", true);
    if (p->tls.reality_public_key[0]) qj_obj_set_str(tls, "reality_public_key", p->tls.reality_public_key);
    if (p->tls.reality_short_id[0]) qj_obj_set_str(tls, "reality_short_id", p->tls.reality_short_id);
    qj_obj_set(o, "tls", tls);

    QJsonVal *tr = qj_obj();
    if (p->transport.type[0]) qj_obj_set_str(tr, "type", p->transport.type);
    if (p->transport.host[0]) qj_obj_set_str(tr, "host", p->transport.host);
    if (p->transport.path[0]) qj_obj_set_str(tr, "path", p->transport.path);
    if (p->transport.service_name[0]) qj_obj_set_str(tr, "service_name", p->transport.service_name);
    if (p->transport.max_early_data > 0) qj_obj_set_int(tr, "max_early_data", p->transport.max_early_data);
    if (p->transport.early_data_header_name[0]) qj_obj_set_str(tr, "early_data_header_name", p->transport.early_data_header_name);
    qj_obj_set(o, "transport", tr);

    if (p->custom_json && p->custom_json[0]) qj_obj_set_str(o, "custom_json", p->custom_json);
    if (p->vless_encryption && p->vless_encryption[0]) qj_obj_set_str(o, "vless_encryption", p->vless_encryption);
    if (p->reality_pqv && p->reality_pqv[0]) qj_obj_set_str(o, "reality_pqv", p->reality_pqv);
    if (p->xhttp_extra && p->xhttp_extra[0]) qj_obj_set_str(o, "xhttp_extra", p->xhttp_extra);
    if (p->authority[0]) qj_obj_set_str(o, "authority", p->authority);
    if (p->transport_mode[0]) qj_obj_set_str(o, "transport_mode", p->transport_mode);
    if (p->spider_x[0]) qj_obj_set_str(o, "spider_x", p->spider_x);
    if (p->upload_bytes) qj_obj_set_int(o, "upload_bytes", p->upload_bytes);
    if (p->download_bytes) qj_obj_set_int(o, "download_bytes", p->download_bytes);
    if (p->latency_ms) qj_obj_set_int(o, "latency_ms", p->latency_ms);
    if (p->last_error[0]) qj_obj_set_str(o, "last_error", p->last_error);
    if (p->exit_ip[0]) qj_obj_set_str(o, "exit_ip", p->exit_ip);
    if (p->exit_country[0]) qj_obj_set_str(o, "exit_country", p->exit_country);
    if (p->dl_speed[0]) qj_obj_set_str(o, "dl_speed", p->dl_speed);
    if (p->ul_speed[0]) qj_obj_set_str(o, "ul_speed", p->ul_speed);
    return o;
}

bool qstorage_load(const char *config_dir, QAppData *out, char *out_err, size_t err_cap) {
    qappdata_init_defaults(out);

    char path[512];
    qstorage_db_path(config_dir, path, sizeof(path));

    char *raw = NULL;
    size_t raw_len = 0;
    if (!qsys_read_file(path, &raw, &raw_len)) {
        /* Fresh state on first run */
        return true;
    }

    QJsonVal *root = qj_parse(raw, raw_len);
    free(raw);
    if (!root || root->type != QJSON_OBJECT) {
        qj_free(root);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid qarch_desktop.json format");
        return false;
    }

    const QJsonVal *groups = qj_obj_get(root, "groups");
    if (groups && groups->type == QJSON_ARRAY && groups->u.arr.count > 0) {
        out->group_count = 0;
        for (size_t i = 0; i < groups->u.arr.count; i++) {
            const QJsonVal *go = groups->u.arr.items[i];
            if (!go || go->type != QJSON_OBJECT) continue;
            QGroup g;
            memset(&g, 0, sizeof(g));
            q_strlcpy(g.id, qj_obj_get_str(go, "id", ""), sizeof(g.id));
            q_strlcpy(g.name, qj_obj_get_str(go, "name", "Group"), sizeof(g.name));
            q_strlcpy(g.sub_url, qj_obj_get_str(go, "sub_url", ""), sizeof(g.sub_url));
            g.is_subscription = qj_obj_get_bool(go, "is_subscription", false);
            g.auto_connect_best = qj_obj_get_bool(go, "auto_connect_best", false);
            q_strlcpy(g.user_agent, qj_obj_get_str(go, "user_agent", "QarchDesktop/1.0"), sizeof(g.user_agent));
            g.last_updated = qj_obj_get_int(go, "last_updated", 0);
            g.sub_upload = qj_obj_get_int(go, "sub_upload", 0);
            g.sub_download = qj_obj_get_int(go, "sub_download", 0);
            g.sub_total = qj_obj_get_int(go, "sub_total", 0);
            g.sub_expire = qj_obj_get_int(go, "sub_expire", 0);
            q_strlcpy(g.sub_last_error, qj_obj_get_str(go, "sub_last_error", ""), sizeof(g.sub_last_error));
            g.auto_update_minutes = (int)qj_obj_get_int(go, "auto_update_minutes", 0);
            qappdata_add_group(out, &g);
        }
    }

    const QJsonVal *profiles = qj_obj_get(root, "profiles");
    if (profiles && profiles->type == QJSON_ARRAY) {
        for (size_t i = 0; i < profiles->u.arr.count; i++) {
            const QJsonVal *po = profiles->u.arr.items[i];
            if (!po || po->type != QJSON_OBJECT) continue;
            QProfile p;
            deserialize_profile(po, &p);
            qappdata_add_profile(out, &p);
            qprofile_free(&p);
        }
    }

    const QJsonVal *rules = qj_obj_get(root, "rules");
    if (rules && rules->type == QJSON_ARRAY) {
        out->rule_count = 0;
        for (size_t i = 0; i < rules->u.arr.count; i++) {
            const QJsonVal *ro = rules->u.arr.items[i];
            if (!ro || ro->type != QJSON_OBJECT) continue;
            QRouteRule r;
            memset(&r, 0, sizeof(r));
            q_strlcpy(r.id, qj_obj_get_str(ro, "id", ""), sizeof(r.id));
            r.enabled = qj_obj_get_bool(ro, "enabled", true);
            q_strlcpy(r.name, qj_obj_get_str(ro, "name", "Rule"), sizeof(r.name));
            q_strlcpy(r.match_type, qj_obj_get_str(ro, "match_type", "domain_suffix"), sizeof(r.match_type));
            q_strlcpy(r.match_value, qj_obj_get_str(ro, "match_value", ""), sizeof(r.match_value));
            r.action = qaction_from_str(qj_obj_get_str(ro, "action", "proxy"));
            qappdata_add_rule(out, &r);
        }
    }

    const QJsonVal *dns = qj_obj_get(root, "dns");
    if (dns && dns->type == QJSON_OBJECT) {
        out->dns.enable_dns = qj_obj_get_bool(dns, "enable_dns", out->dns.enable_dns);
        q_strlcpy(out->dns.remote_dns, qj_obj_get_str(dns, "remote_dns", out->dns.remote_dns), sizeof(out->dns.remote_dns));
        q_strlcpy(out->dns.direct_dns, qj_obj_get_str(dns, "direct_dns", out->dns.direct_dns), sizeof(out->dns.direct_dns));
        q_strlcpy(out->dns.domain_strategy, qj_obj_get_str(dns, "domain_strategy", out->dns.domain_strategy), sizeof(out->dns.domain_strategy));
        out->dns.enable_fakeip = qj_obj_get_bool(dns, "enable_fakeip", out->dns.enable_fakeip);
        q_strlcpy(out->dns.fakeip_inet4, qj_obj_get_str(dns, "fakeip_inet4", out->dns.fakeip_inet4), sizeof(out->dns.fakeip_inet4));
        q_strlcpy(out->dns.fakeip_inet6, qj_obj_get_str(dns, "fakeip_inet6", out->dns.fakeip_inet6), sizeof(out->dns.fakeip_inet6));
        out->dns.bypass_lan = qj_obj_get_bool(dns, "bypass_lan", out->dns.bypass_lan);
        out->dns.block_quic = qj_obj_get_bool(dns, "block_quic", out->dns.block_quic);
        q_strlcpy(out->dns.bypass_domains, qj_obj_get_str(dns, "bypass_domains", out->dns.bypass_domains), sizeof(out->dns.bypass_domains));
        q_strlcpy(out->dns.bypass_ips, qj_obj_get_str(dns, "bypass_ips", out->dns.bypass_ips), sizeof(out->dns.bypass_ips));
        q_strlcpy(out->dns.bypass_apps, qj_obj_get_str(dns, "bypass_apps", out->dns.bypass_apps), sizeof(out->dns.bypass_apps));
        out->dns.dns_routing = qj_obj_get_bool(dns, "dns_routing", out->dns.dns_routing);
        out->dns.disable_ipv6 = qj_obj_get_bool(dns, "disable_ipv6", out->dns.disable_ipv6);
        out->dns.block_ads = qj_obj_get_bool(dns, "block_ads", out->dns.block_ads);
        out->dns.dns_final_direct = qj_obj_get_bool(dns, "dns_final_direct", out->dns.dns_final_direct);
        q_strlcpy(out->dns.bypass_country, qj_obj_get_str(dns, "bypass_country", out->dns.bypass_country), sizeof(out->dns.bypass_country));
        const char *rm = qj_obj_get_str(dns, "routing_mode", "rule");
        if (q_strieq(rm, "global")) out->dns.routing_mode = QROUTE_GLOBAL;
        else if (q_strieq(rm, "direct")) out->dns.routing_mode = QROUTE_DIRECT;
        else out->dns.routing_mode = QROUTE_RULE;
    }

    const QJsonVal *st = qj_obj_get(root, "settings");
    if (st && st->type == QJSON_OBJECT) {
        q_strlcpy(out->settings.inbound_host, qj_obj_get_str(st, "inbound_host", out->settings.inbound_host), sizeof(out->settings.inbound_host));
        out->settings.mixed_port = (int)qj_obj_get_int(st, "mixed_port", out->settings.mixed_port);
        int dp = (int)qj_obj_get_int(st, "dns_listen_port", out->settings.dns_listen_port);
        out->settings.dns_listen_port = (dp >= 1 && dp <= 65535) ? dp : 1053;
        out->settings.allow_lan = qj_obj_get_bool(st, "allow_lan", q_streq(out->settings.inbound_host, "0.0.0.0"));
        if (out->settings.allow_lan && q_streq(out->settings.inbound_host, "127.0.0.1")) {
            q_strlcpy(out->settings.inbound_host, "0.0.0.0", sizeof(out->settings.inbound_host));
        }
        out->settings.enable_stats = qj_obj_get_bool(st, "enable_stats", out->settings.enable_stats);
        out->settings.enable_sniff = qj_obj_get_bool(st, "enable_sniff", out->settings.enable_sniff);
        out->settings.enable_tun = qj_obj_get_bool(st, "enable_tun", out->settings.enable_tun);
        const char *cm = qj_obj_get_str(st, "conn_mode", NULL);
        QConnMode mode = (cm && cm[0]) ? qconn_mode_from_str(cm) : (out->settings.enable_tun ? QMODE_TUN : QMODE_PROXY);
        q_strlcpy(out->settings.tun_ipv4_cidr, qj_obj_get_str(st, "tun_ipv4_cidr", out->settings.tun_ipv4_cidr), sizeof(out->settings.tun_ipv4_cidr));
        {
            int tm = (int)qj_obj_get_int(st, "tun_mtu", out->settings.tun_mtu);
            /* Older builds persisted 9000; a TUN MTU above the physical link (plus tunnel
             * overhead) stalls large TCP payloads and breaks hotspot client browsing. */
            out->settings.tun_mtu = (tm >= 576 && tm <= 1500) ? tm : 1400;
        }
        out->settings.tun_strict_route = qj_obj_get_bool(st, "tun_strict_route", out->settings.tun_strict_route);
        out->settings.system_proxy_on_connect = qj_obj_get_bool(st, "system_proxy_on_connect", out->settings.system_proxy_on_connect);
        out->settings.auto_local_proxy = qj_obj_get_bool(st, "auto_local_proxy", out->settings.auto_local_proxy);
        out->settings.auto_connection = qj_obj_get_bool(st, "auto_connection", out->settings.auto_connection);
        out->settings.start_with_system = qj_obj_get_bool(st, "start_with_system", out->settings.start_with_system);
        out->settings.remember_last_profile = qj_obj_get_bool(st, "remember_last_profile", out->settings.remember_last_profile);
        out->settings.minimize_to_tray = qj_obj_get_bool(st, "minimize_to_tray", out->settings.minimize_to_tray);
        qsettings_set_conn_mode(&out->settings, &out->dns, mode);
        q_strlcpy(out->settings.proxy_bypass, qj_obj_get_str(st, "proxy_bypass", out->settings.proxy_bypass), sizeof(out->settings.proxy_bypass));
        {
            char norm_bp[512];
            if (qsys_normalize_wininet_proxy_bypass(out->settings.proxy_bypass, norm_bp, sizeof(norm_bp)) && norm_bp[0]) {
                q_strlcpy(out->settings.proxy_bypass, norm_bp, sizeof(out->settings.proxy_bypass));
            }
        }
        q_strlcpy(out->settings.test_url, qj_obj_get_str(st, "test_url", out->settings.test_url), sizeof(out->settings.test_url));
        out->settings.test_concurrency = (int)qj_obj_get_int(st, "test_concurrency", out->settings.test_concurrency);
        out->settings.test_timeout_ms = (int)qj_obj_get_int(st, "test_timeout_ms", out->settings.test_timeout_ms);
        out->settings.sub_use_proxy = qj_obj_get_bool(st, "sub_use_proxy", out->settings.sub_use_proxy);
        out->settings.debug_core = qj_obj_get_bool(st, "debug_core", out->settings.debug_core);
        out->settings.theme_mode = (int)qj_obj_get_int(st, "theme_mode", out->settings.theme_mode);
        q_strlcpy(out->settings.active_group_id, qj_obj_get_str(st, "active_group_id", out->settings.active_group_id), sizeof(out->settings.active_group_id));
        q_strlcpy(out->settings.active_profile_id, qj_obj_get_str(st, "active_profile_id", out->settings.active_profile_id), sizeof(out->settings.active_profile_id));
        out->settings.mobile_layout = true; /* Migrate old desktop preferences. */
        out->settings.window_width = 420;
        out->settings.window_height = 760;
        out->settings.remember_window_size = qj_obj_get_bool(st, "remember_window_size", out->settings.remember_window_size);

        out->settings.keep_connected_on_sleep_lid = qj_obj_get_bool(st, "keep_connected_on_sleep_lid", out->settings.keep_connected_on_sleep_lid);
        q_strlcpy(out->settings.hotspot_ssid, qj_obj_get_str(st, "hotspot_ssid", out->settings.hotspot_ssid), sizeof(out->settings.hotspot_ssid));
        q_strlcpy(out->settings.hotspot_password, qj_obj_get_str(st, "hotspot_password", out->settings.hotspot_password), sizeof(out->settings.hotspot_password));
        out->settings.hotspot_fail_closed = qj_obj_get_bool(st, "hotspot_fail_closed", out->settings.hotspot_fail_closed);
        out->settings.hotspot_band = (int)qj_obj_get_int(st, "hotspot_band", out->settings.hotspot_band);

        q_strlcpy(out->settings.update_manifest_url, qj_obj_get_str(st, "update_manifest_url", out->settings.update_manifest_url), sizeof(out->settings.update_manifest_url));
        out->settings.update_last_checked = qj_obj_get_int(st, "update_last_checked", out->settings.update_last_checked);
        q_strlcpy(out->settings.update_cached_version, qj_obj_get_str(st, "update_cached_version", out->settings.update_cached_version), sizeof(out->settings.update_cached_version));
        q_strlcpy(out->settings.update_cached_date, qj_obj_get_str(st, "update_cached_date", out->settings.update_cached_date), sizeof(out->settings.update_cached_date));
        q_strlcpy(out->settings.update_cached_sha256, qj_obj_get_str(st, "update_cached_sha256", out->settings.update_cached_sha256), sizeof(out->settings.update_cached_sha256));
        q_strlcpy(out->settings.update_cached_download_url, qj_obj_get_str(st, "update_cached_download_url", out->settings.update_cached_download_url), sizeof(out->settings.update_cached_download_url));
        q_strlcpy(out->settings.update_cached_notes, qj_obj_get_str(st, "update_cached_notes", out->settings.update_cached_notes), sizeof(out->settings.update_cached_notes));

        q_strlcpy(out->settings.user_id, qj_obj_get_str(st, "user_id", out->settings.user_id), sizeof(out->settings.user_id));
        if (!out->settings.user_id[0]) q_gen_user_id(out->settings.user_id, sizeof(out->settings.user_id));
        q_strlcpy(out->settings.push_relay_url, qj_obj_get_str(st, "push_relay_url", out->settings.push_relay_url), sizeof(out->settings.push_relay_url));
        out->settings.theme_accent = (int)qj_obj_get_int(st, "theme_accent", out->settings.theme_accent);
    }

    const QJsonVal *sp = qj_obj_get(root, "split");
    if (sp && sp->type == QJSON_OBJECT) {
        out->split.enabled = qj_obj_get_bool(sp, "enabled", out->split.enabled);
        const char *sm = qj_obj_get_str(sp, "mode", "exclusive");
        out->split.mode = q_strieq(sm, "inclusive") ? QSPLIT_INCLUSIVE : QSPLIT_EXCLUSIVE;
        out->split.show_system_apps = qj_obj_get_bool(sp, "show_system_apps", out->split.show_system_apps);
        out->split.ir_preset_enabled = qj_obj_get_bool(sp, "ir_preset_enabled", out->split.ir_preset_enabled);
        q_strlcpy(out->split.ir_preset_url, qj_obj_get_str(sp, "ir_preset_url", out->split.ir_preset_url), sizeof(out->split.ir_preset_url));
        q_strlcpy(out->split.ir_preset_version, qj_obj_get_str(sp, "ir_preset_version", out->split.ir_preset_version), sizeof(out->split.ir_preset_version));
        out->split.ir_preset_updated = qj_obj_get_int(sp, "ir_preset_updated", out->split.ir_preset_updated);
        q_strlcpy(out->split.ir_preset_error, qj_obj_get_str(sp, "ir_preset_error", out->split.ir_preset_error), sizeof(out->split.ir_preset_error));
    }

    const QJsonVal *sapps = qj_obj_get(root, "split_apps");
    if (sapps && sapps->type == QJSON_ARRAY) {
        out->split_app_count = 0;
        for (size_t i = 0; i < sapps->u.arr.count; i++) {
            const QJsonVal *ao = sapps->u.arr.items[i];
            if (!ao || ao->type != QJSON_OBJECT) continue;
            QSplitAppEntry e;
            memset(&e, 0, sizeof(e));
            q_strlcpy(e.id, qj_obj_get_str(ao, "id", ""), sizeof(e.id));
            q_strlcpy(e.name, qj_obj_get_str(ao, "name", ""), sizeof(e.name));
            q_strlcpy(e.exe_name, qj_obj_get_str(ao, "exe_name", ""), sizeof(e.exe_name));
            q_strlcpy(e.exe_path, qj_obj_get_str(ao, "exe_path", ""), sizeof(e.exe_path));
            e.is_system = qj_obj_get_bool(ao, "is_system", false);
            e.enabled = qj_obj_get_bool(ao, "enabled", true);
            if (e.id[0] || e.exe_name[0] || e.exe_path[0]) {
                qappdata_upsert_split_app(out, &e);
            }
        }
    }

    const QJsonVal *sdests = qj_obj_get(root, "split_dests");
    if (sdests && sdests->type == QJSON_ARRAY) {
        out->split_dest_count = 0;
        for (size_t i = 0; i < sdests->u.arr.count; i++) {
            const QJsonVal *dso = sdests->u.arr.items[i];
            if (!dso || dso->type != QJSON_OBJECT) continue;
            QSplitDestRule r;
            memset(&r, 0, sizeof(r));
            q_strlcpy(r.value, qj_obj_get_str(dso, "value", ""), sizeof(r.value));
            const char *ks = qj_obj_get_str(dso, "kind", "domain");
            if (q_strieq(ks, "ipv4")) r.kind = QDEST_IPV4;
            else if (q_strieq(ks, "ipv6")) r.kind = QDEST_IPV6;
            else if (q_strieq(ks, "cidr")) r.kind = QDEST_CIDR;
            else r.kind = QDEST_DOMAIN;
            r.enabled = qj_obj_get_bool(dso, "enabled", true);
            if (r.value[0]) qappdata_add_split_dest(out, &r);
        }
    }

    const QJsonVal *ais = qj_obj_get(root, "ai_targets");
    if (ais && ais->type == QJSON_ARRAY) {
        out->ai_target_count = 0;
        for (size_t i = 0; i < ais->u.arr.count; i++) {
            const QJsonVal *to = ais->u.arr.items[i];
            if (!to || to->type != QJSON_OBJECT) continue;
            QAiAppTarget t;
            memset(&t, 0, sizeof(t));
            q_strlcpy(t.id, qj_obj_get_str(to, "id", ""), sizeof(t.id));
            q_strlcpy(t.label, qj_obj_get_str(to, "label", ""), sizeof(t.label));
            t.builtin = qj_obj_get_bool(to, "builtin", false);
            t.enabled = qj_obj_get_bool(to, "enabled", false);
            t.fail_closed = qj_obj_get_bool(to, "fail_closed", false);
            q_strlcpy(t.exe_names, qj_obj_get_str(to, "exe_names", ""), sizeof(t.exe_names));
            q_strlcpy(t.exe_path, qj_obj_get_str(to, "exe_path", ""), sizeof(t.exe_path));
            if (t.id[0] || t.label[0]) qappdata_upsert_ai_target(out, &t);
        }
    }
    qappdata_ensure_builtin_ai_targets(out);

    qj_free(root);
    return true;
}

bool qstorage_save(const char *config_dir, const QAppData *data, char *out_err, size_t err_cap) {
    if (!config_dir || !data) return false;
    qsys_ensure_dir(config_dir);

    QJsonVal *root = qj_obj();
    qj_obj_set_int(root, "version", 1);

    QJsonVal *groups = qj_arr();
    for (int i = 0; i < data->group_count; i++) {
        const QGroup *g = &data->groups[i];
        QJsonVal *go = qj_obj();
        qj_obj_set_str(go, "id", g->id);
        qj_obj_set_str(go, "name", g->name);
        if (g->sub_url[0]) qj_obj_set_str(go, "sub_url", g->sub_url);
        qj_obj_set_bool(go, "is_subscription", g->is_subscription);
        if (g->auto_connect_best) qj_obj_set_bool(go, "auto_connect_best", true);
        if (g->user_agent[0]) qj_obj_set_str(go, "user_agent", g->user_agent);
        if (g->last_updated) qj_obj_set_int(go, "last_updated", g->last_updated);
        if (g->sub_upload) qj_obj_set_int(go, "sub_upload", g->sub_upload);
        if (g->sub_download) qj_obj_set_int(go, "sub_download", g->sub_download);
        if (g->sub_total) qj_obj_set_int(go, "sub_total", g->sub_total);
        if (g->sub_expire) qj_obj_set_int(go, "sub_expire", g->sub_expire);
        if (g->sub_last_error[0]) qj_obj_set_str(go, "sub_last_error", g->sub_last_error);
        if (g->auto_update_minutes > 0) qj_obj_set_int(go, "auto_update_minutes", g->auto_update_minutes);
        qj_arr_add(groups, go);
    }
    qj_obj_set(root, "groups", groups);

    QJsonVal *profiles = qj_arr();
    for (int i = 0; i < data->profile_count; i++) {
        qj_arr_add(profiles, serialize_profile(&data->profiles[i]));
    }
    qj_obj_set(root, "profiles", profiles);

    QJsonVal *rules = qj_arr();
    for (int i = 0; i < data->rule_count; i++) {
        const QRouteRule *r = &data->rules[i];
        QJsonVal *ro = qj_obj();
        qj_obj_set_str(ro, "id", r->id);
        qj_obj_set_bool(ro, "enabled", r->enabled);
        qj_obj_set_str(ro, "name", r->name);
        qj_obj_set_str(ro, "match_type", r->match_type);
        qj_obj_set_str(ro, "match_value", r->match_value);
        qj_obj_set_str(ro, "action", qaction_name(r->action));
        qj_arr_add(rules, ro);
    }
    qj_obj_set(root, "rules", rules);

    QJsonVal *dns = qj_obj();
    qj_obj_set_bool(dns, "enable_dns", data->dns.enable_dns);
    qj_obj_set_str(dns, "remote_dns", data->dns.remote_dns);
    qj_obj_set_str(dns, "direct_dns", data->dns.direct_dns);
    qj_obj_set_str(dns, "domain_strategy", data->dns.domain_strategy);
    qj_obj_set_bool(dns, "enable_fakeip", data->dns.enable_fakeip);
    qj_obj_set_str(dns, "fakeip_inet4", data->dns.fakeip_inet4);
    qj_obj_set_str(dns, "fakeip_inet6", data->dns.fakeip_inet6);
    qj_obj_set_bool(dns, "bypass_lan", data->dns.bypass_lan);
    qj_obj_set_bool(dns, "block_quic", data->dns.block_quic);
    if (data->dns.bypass_domains[0]) qj_obj_set_str(dns, "bypass_domains", data->dns.bypass_domains);
    if (data->dns.bypass_ips[0]) qj_obj_set_str(dns, "bypass_ips", data->dns.bypass_ips);
    if (data->dns.bypass_apps[0]) qj_obj_set_str(dns, "bypass_apps", data->dns.bypass_apps);
    qj_obj_set_bool(dns, "dns_routing", data->dns.dns_routing);
    qj_obj_set_bool(dns, "disable_ipv6", data->dns.disable_ipv6);
    qj_obj_set_bool(dns, "block_ads", data->dns.block_ads);
    qj_obj_set_bool(dns, "dns_final_direct", data->dns.dns_final_direct);
    if (data->dns.bypass_country[0]) qj_obj_set_str(dns, "bypass_country", data->dns.bypass_country);
    qj_obj_set_str(dns, "routing_mode",
        data->dns.routing_mode == QROUTE_GLOBAL ? "global" :
        data->dns.routing_mode == QROUTE_DIRECT ? "direct" : "rule");
    qj_obj_set(root, "dns", dns);

    QJsonVal *st = qj_obj();
    qj_obj_set_str(st, "conn_mode", qconn_mode_name(data->settings.conn_mode));
    qj_obj_set_str(st, "inbound_host", data->settings.inbound_host);
    qj_obj_set_int(st, "mixed_port", data->settings.mixed_port);
    qj_obj_set_int(st, "dns_listen_port", data->settings.dns_listen_port > 0 ? data->settings.dns_listen_port : 1053);
    qj_obj_set_bool(st, "allow_lan", data->settings.allow_lan);
    qj_obj_set_bool(st, "enable_stats", data->settings.enable_stats);
    qj_obj_set_bool(st, "enable_sniff", data->settings.enable_sniff);
    qj_obj_set_bool(st, "enable_tun", data->settings.enable_tun);
    qj_obj_set_str(st, "tun_ipv4_cidr", data->settings.tun_ipv4_cidr);
    qj_obj_set_int(st, "tun_mtu", data->settings.tun_mtu);
    qj_obj_set_bool(st, "tun_strict_route", data->settings.tun_strict_route);
    qj_obj_set_bool(st, "system_proxy_on_connect", data->settings.system_proxy_on_connect);
    qj_obj_set_bool(st, "auto_local_proxy", data->settings.auto_local_proxy);
    qj_obj_set_bool(st, "start_with_system", data->settings.start_with_system);
    qj_obj_set_bool(st, "remember_last_profile", data->settings.remember_last_profile);
    qj_obj_set_bool(st, "minimize_to_tray", data->settings.minimize_to_tray);
    qj_obj_set_bool(st, "auto_connection", data->settings.auto_connection);
    qj_obj_set_str(st, "proxy_bypass", data->settings.proxy_bypass);
    qj_obj_set_str(st, "test_url", data->settings.test_url);
    qj_obj_set_int(st, "test_concurrency", data->settings.test_concurrency);
    qj_obj_set_int(st, "test_timeout_ms", data->settings.test_timeout_ms);
    qj_obj_set_bool(st, "sub_use_proxy", data->settings.sub_use_proxy);
    qj_obj_set_bool(st, "debug_core", data->settings.debug_core);
    qj_obj_set_int(st, "theme_mode", data->settings.theme_mode);
    qj_obj_set_str(st, "active_group_id", data->settings.active_group_id);
    qj_obj_set_str(st, "active_profile_id", data->settings.active_profile_id);
    qj_obj_set_bool(st, "mobile_layout", data->settings.mobile_layout);
    qj_obj_set_int(st, "window_width", data->settings.window_width > 0 ? data->settings.window_width : 1080);
    qj_obj_set_int(st, "window_height", data->settings.window_height > 0 ? data->settings.window_height : 900);
    qj_obj_set_bool(st, "remember_window_size", data->settings.remember_window_size);
    qj_obj_set_bool(st, "keep_connected_on_sleep_lid", data->settings.keep_connected_on_sleep_lid);
    if (data->settings.hotspot_ssid[0]) qj_obj_set_str(st, "hotspot_ssid", data->settings.hotspot_ssid);
    if (data->settings.hotspot_password[0]) qj_obj_set_str(st, "hotspot_password", data->settings.hotspot_password);
    qj_obj_set_bool(st, "hotspot_fail_closed", data->settings.hotspot_fail_closed);
    if (data->settings.hotspot_band) qj_obj_set_int(st, "hotspot_band", data->settings.hotspot_band);
    if (data->settings.update_manifest_url[0]) qj_obj_set_str(st, "update_manifest_url", data->settings.update_manifest_url);
    if (data->settings.update_last_checked) qj_obj_set_int(st, "update_last_checked", data->settings.update_last_checked);
    if (data->settings.update_cached_version[0]) qj_obj_set_str(st, "update_cached_version", data->settings.update_cached_version);
    if (data->settings.update_cached_date[0]) qj_obj_set_str(st, "update_cached_date", data->settings.update_cached_date);
    if (data->settings.update_cached_sha256[0]) qj_obj_set_str(st, "update_cached_sha256", data->settings.update_cached_sha256);
    if (data->settings.update_cached_download_url[0]) qj_obj_set_str(st, "update_cached_download_url", data->settings.update_cached_download_url);
    if (data->settings.update_cached_notes[0]) qj_obj_set_str(st, "update_cached_notes", data->settings.update_cached_notes);
    if (data->settings.user_id[0]) qj_obj_set_str(st, "user_id", data->settings.user_id);
    if (data->settings.push_relay_url[0]) qj_obj_set_str(st, "push_relay_url", data->settings.push_relay_url);
    qj_obj_set_int(st, "theme_accent", data->settings.theme_accent);
    qj_obj_set(root, "settings", st);

    QJsonVal *sp = qj_obj();
    qj_obj_set_bool(sp, "enabled", data->split.enabled);
    qj_obj_set_str(sp, "mode", data->split.mode == QSPLIT_INCLUSIVE ? "inclusive" : "exclusive");
    qj_obj_set_bool(sp, "show_system_apps", data->split.show_system_apps);
    qj_obj_set_bool(sp, "ir_preset_enabled", data->split.ir_preset_enabled);
    if (data->split.ir_preset_url[0]) qj_obj_set_str(sp, "ir_preset_url", data->split.ir_preset_url);
    if (data->split.ir_preset_version[0]) qj_obj_set_str(sp, "ir_preset_version", data->split.ir_preset_version);
    if (data->split.ir_preset_updated) qj_obj_set_int(sp, "ir_preset_updated", data->split.ir_preset_updated);
    if (data->split.ir_preset_error[0]) qj_obj_set_str(sp, "ir_preset_error", data->split.ir_preset_error);
    qj_obj_set(root, "split", sp);

    QJsonVal *sapps = qj_arr();
    for (int i = 0; i < data->split_app_count; i++) {
        const QSplitAppEntry *e = &data->split_apps[i];
        QJsonVal *ao = qj_obj();
        qj_obj_set_str(ao, "id", e->id);
        qj_obj_set_str(ao, "name", e->name);
        if (e->exe_name[0]) qj_obj_set_str(ao, "exe_name", e->exe_name);
        if (e->exe_path[0]) qj_obj_set_str(ao, "exe_path", e->exe_path);
        if (e->is_system) qj_obj_set_bool(ao, "is_system", true);
        qj_obj_set_bool(ao, "enabled", e->enabled);
        qj_arr_add(sapps, ao);
    }
    qj_obj_set(root, "split_apps", sapps);

    QJsonVal *sdests = qj_arr();
    for (int i = 0; i < data->split_dest_count; i++) {
        const QSplitDestRule *r = &data->split_dests[i];
        QJsonVal *dso = qj_obj();
        qj_obj_set_str(dso, "value", r->value);
        const char *ks = "domain";
        if (r->kind == QDEST_IPV4) ks = "ipv4";
        else if (r->kind == QDEST_IPV6) ks = "ipv6";
        else if (r->kind == QDEST_CIDR) ks = "cidr";
        qj_obj_set_str(dso, "kind", ks);
        qj_obj_set_bool(dso, "enabled", r->enabled);
        qj_arr_add(sdests, dso);
    }
    qj_obj_set(root, "split_dests", sdests);

    QJsonVal *ais = qj_arr();
    for (int i = 0; i < data->ai_target_count; i++) {
        const QAiAppTarget *t = &data->ai_targets[i];
        QJsonVal *to = qj_obj();
        qj_obj_set_str(to, "id", t->id);
        qj_obj_set_str(to, "label", t->label);
        qj_obj_set_bool(to, "builtin", t->builtin);
        qj_obj_set_bool(to, "enabled", t->enabled);
        qj_obj_set_bool(to, "fail_closed", t->fail_closed);
        if (t->exe_names[0]) qj_obj_set_str(to, "exe_names", t->exe_names);
        if (t->exe_path[0]) qj_obj_set_str(to, "exe_path", t->exe_path);
        qj_arr_add(ais, to);
    }
    qj_obj_set(root, "ai_targets", ais);

    char *text = qj_stringify(root, true);
    qj_free(root);
    if (!text) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to serialize state");
        return false;
    }

    char path[512];
    qstorage_db_path(config_dir, path, sizeof(path));
    bool ok = qsys_write_file_atomic(path, text, strlen(text));
    free(text);
    if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "Failed to write %s", path);
    return ok;
}
