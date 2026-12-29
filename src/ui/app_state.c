#include "ui/app_state.h"
#include "core/config_gen.h"
#include "core/storage.h"
#include "util/qr.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define Q_LOG_LINE_CAP 2048
#define Q_LOG_TEXT_CAP (256 * 1024)

void qstate_init(QAppState *st, const char *config_dir) {
    memset(st, 0, sizeof(*st));
    q_strlcpy(st->config_dir, config_dir ? config_dir : "", sizeof(st->config_dir));
    qappdata_init_defaults(&st->data);

    st->log_lines = (cui_log_line *)calloc(Q_LOG_LINE_CAP, sizeof(cui_log_line));
    st->log_text = (char *)calloc(Q_LOG_TEXT_CAP, 1);
    cui_log_init(&st->log_buf, st->log_lines, Q_LOG_LINE_CAP, st->log_text, Q_LOG_TEXT_CAP);

    q_strlcpy(st->resolve_input, "github.com", sizeof(st->resolve_input));
    st->selected_conn_idx = -1;
    st->selected_rule_idx = -1;
    st->profile_sort.column = -1;
    qpower_init(&st->power_mon);
    qai_wfp_init(&st->ai_wfp);
    st->lid_apply_ac = true;
    st->lid_apply_dc = true;
    qstate_sync_settings_mirrors(st);
}

void qstate_drop_discovered_textures(QAppState *st, cui_ctx *ui) {
    if (!st) return;
    if (st->discovered_icon_tex) {
        if (ui && st->discovered_icon_ctx == ui) {
            for (int i = 0; i < st->discovered_icon_cap; i++) {
                if (st->discovered_icon_tex[i]) {
                    cui_image_destroy(ui, st->discovered_icon_tex[i]);
                    st->discovered_icon_tex[i] = 0;
                }
            }
        }
        free(st->discovered_icon_tex);
        st->discovered_icon_tex = NULL;
    }
    st->discovered_icon_cap = 0;
    st->discovered_icon_ctx = NULL;

    if (st->bypass_icons) {
        if (ui && st->bypass_icon_ctx == ui) {
            for (int i = 0; i < st->bypass_icon_count; i++) {
                if (st->bypass_icons[i].tex) {
                    cui_image_destroy(ui, st->bypass_icons[i].tex);
                    st->bypass_icons[i].tex = 0;
                }
            }
        }
        free(st->bypass_icons);
        st->bypass_icons = NULL;
    }
    st->bypass_icon_count = 0;
    st->bypass_icon_cap = 0;
    st->bypass_icon_ctx = NULL;
}

void qstate_free(QAppState *st) {
    if (!st) return;
    qstate_drop_discovered_textures(st, NULL);
    qapp_discovery_list_free(&st->discovered_apps);
    qpolicy_free_bulk_dest_preview(&st->split_bulk_preview);
    qai_wfp_clear(&st->ai_wfp);
    qappdata_free(&st->data);
    qpb_connections_resp_free(&(QPbConnectionsResp){
        .active = st->active_conns, .active_count = st->active_conn_count,
        .closed = st->closed_conns, .closed_count = st->closed_conn_count
    });
    st->active_conns = NULL;
    st->closed_conns = NULL;
    st->active_conn_count = 0;
    st->closed_conn_count = 0;
    qprofile_free(&st->profile_draft);
    free(st->qr_rgba);
    free(st->log_lines);
    free(st->log_text);
    free(st->live_config_json);
    free(st->live_xray_json);
    st->qr_rgba = NULL;
    st->log_lines = NULL;
    st->log_text = NULL;
    st->live_config_json = NULL;
    st->live_xray_json = NULL;
    st->live_need_xray = false;
    st->live_config_dirty = false;
    st->geo_orig_loading = false;
    st->geo_exit_loading = false;
    memset(&st->geo_original, 0, sizeof(st->geo_original));
    memset(&st->geo_exit, 0, sizeof(st->geo_exit));
    st->svg = NULL;
}

static int find_strategy_idx(const char *s) {
    static const char *opts[] = { "auto", "prefer_ipv4", "prefer_ipv6", "ipv4_only", "ipv6_only" };
    for (int i = 0; i < 5; i++) {
        if (q_strieq(s, opts[i])) return i;
    }
    return 0;
}

static int find_bypass_country_idx(const char *cc) {
    if (!cc || !cc[0]) return 0;
    if (q_strieq(cc, "ir")) return 1;
    if (q_strieq(cc, "cn")) return 2;
    if (q_strieq(cc, "ru")) return 3;
    return 0;
}

void qstate_sync_settings_mirrors(QAppState *st) {
    if (!st) return;
    st->mixed_port_num = (double)(st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080);
    st->dns_port_num = (double)((st->data.settings.dns_listen_port > 0 && st->data.settings.dns_listen_port <= 65535)
                                    ? st->data.settings.dns_listen_port : 1053);
    st->tun_mtu_num = (double)(st->data.settings.tun_mtu > 0 ? st->data.settings.tun_mtu : 9000);
    st->test_conc_num = (double)(st->data.settings.test_concurrency > 0 ? st->data.settings.test_concurrency : 6);
    st->test_timeout_num = (double)(st->data.settings.test_timeout_ms > 0 ? st->data.settings.test_timeout_ms : 5000);
    st->win_w_num = (double)(st->data.settings.window_width >= 420 ? st->data.settings.window_width : 1080);
    st->win_h_num = (double)(st->data.settings.window_height >= 460 ? st->data.settings.window_height : 606);
    st->theme_idx = st->data.settings.theme_mode == 1 ? 1 : 0;
    st->routing_mode_idx = (int)st->data.dns.routing_mode;
    st->split_mode_idx = (st->data.split.mode == QSPLIT_INCLUSIVE) ? 1 : 0;
    st->dns_strategy_idx = find_strategy_idx(st->data.dns.domain_strategy);
    st->bypass_country_idx = find_bypass_country_idx(st->data.dns.bypass_country);

    st->selected_group_idx = 0;
    for (int i = 0; i < st->data.group_count; i++) {
        if (q_streq(st->data.groups[i].id, st->data.settings.active_group_id)) {
            st->selected_group_idx = i;
            break;
        }
    }
    if (st->data.settings.active_profile_id[0]) {
        q_strlcpy(st->selected_profile_id, st->data.settings.active_profile_id, sizeof(st->selected_profile_id));
    } else if (st->data.profile_count > 0) {
        q_strlcpy(st->selected_profile_id, st->data.profiles[0].id, sizeof(st->selected_profile_id));
    }
    qstate_prune_selection(st);
}

void qstate_rebuild_live_config(QAppState *st) {
    if (!st) return;
    const QProfile *active = NULL;
    if (st->data.settings.active_profile_id[0]) {
        active = qappdata_find_profile(&st->data, st->data.settings.active_profile_id);
    }
    if (!active && st->selected_profile_id[0]) {
        active = qappdata_find_profile(&st->data, st->selected_profile_id);
    }
    if (!active && st->data.profile_count > 0) {
        active = &st->data.profiles[0];
    }
    if (!active) {
        free(st->live_config_json);
        free(st->live_xray_json);
        st->live_config_json = q_strdup("// Add or select a profile to inspect generated sing-box config JSON.\n");
        st->live_xray_json = NULL;
        st->live_need_xray = false;
        st->live_xray_dns_strategy[0] = '\0';
        st->live_config_dirty = false;
        return;
    }

    QGeneratedConfig gen;
    memset(&gen, 0, sizeof(gen));
    char err[256] = "";
    if (qconfig_build_run_ex(&st->data, active, false, &gen, err, sizeof(err)) && gen.core_json) {
        free(st->live_config_json);
        free(st->live_xray_json);
        st->live_config_json = gen.core_json;
        st->live_config_cap = strlen(gen.core_json) + 1;
        st->live_xray_json = gen.xray_json;
        st->live_need_xray = gen.need_xray;
        q_strlcpy(st->live_xray_dns_strategy, gen.xray_dns_strategy, sizeof(st->live_xray_dns_strategy));
        gen.core_json = NULL;
        gen.xray_json = NULL;
        st->live_config_dirty = false;
    } else {
        qconfig_generated_free(&gen);
    }
}

void qstate_push_log(QAppState *st, int level, double ts, const char *text) {
    if (!st || !st->log_lines || !text) return;
    if (level < CUI_LOG_TRACE) level = CUI_LOG_INFO;
    if (level >= CUI_LOG_LEVEL_COUNT) level = CUI_LOG_ERROR;
    cui_log_append_text(&st->log_buf, (cui_log_level)level, ts, text, -1);
}

void qstate_push_toast(QAppState *st, cui_tone tone, const char *title, const char *desc) {
    if (!st) return;
    st->pending_toast.active = true;
    st->pending_toast.tone = tone;
    q_strlcpy(st->pending_toast.title, title ? title : "", sizeof(st->pending_toast.title));
    q_strlcpy(st->pending_toast.desc, desc ? desc : "", sizeof(st->pending_toast.desc));
}

void qstate_record_speed_sample(QAppState *st, double dl_bps, double ul_bps) {
    if (!st) return;
    for (int i = 0; i < 59; i++) {
        st->dl_history[i] = st->dl_history[i + 1];
        st->ul_history[i] = st->ul_history[i + 1];
    }
    st->dl_history[59] = (float)(dl_bps / 1024.0);
    st->ul_history[59] = (float)(ul_bps / 1024.0);
    st->cur_dl_bps = dl_bps;
    st->cur_ul_bps = ul_bps;
}

void qstate_reset_live_throughput(QAppState *st, bool reset_totals) {
    if (!st) return;
    st->cur_dl_bps = 0.0;
    st->cur_ul_bps = 0.0;
    st->last_down_bytes = 0.0;
    st->last_up_bytes = 0.0;
    st->has_last_totals = false;
    memset(st->dl_history, 0, sizeof(st->dl_history));
    memset(st->ul_history, 0, sizeof(st->ul_history));
    if (reset_totals) {
        st->total_down_bytes = 0.0;
        st->total_up_bytes = 0.0;
    }
}

void qstate_clear_connections(QAppState *st) {
    if (!st) return;
    qpb_connections_resp_free(&(QPbConnectionsResp){
        .active = st->active_conns, .active_count = st->active_conn_count,
        .closed = st->closed_conns, .closed_count = st->closed_conn_count
    });
    st->active_conns = NULL;
    st->closed_conns = NULL;
    st->active_conn_count = 0;
    st->closed_conn_count = 0;
    st->selected_conn_idx = -1;
}

void qstate_populate_smoke_demo(QAppState *st) {
    if (!st) return;
    st->smoke_mode = true;
    q_strlcpy(st->config_dir, "%APPDATA%\\QarchDesktop", sizeof(st->config_dir));
    st->core_alive = true;
    st->core_pid = 18420;
    st->connected = true;
    st->sys_proxy_active = true;
    st->is_admin = true;
    q_strlcpy(st->default_iface, "Intel(R) Ethernet I225-V", sizeof(st->default_iface));

    qappdata_free(&st->data);
    qappdata_init_defaults(&st->data);
    qsettings_set_conn_mode(&st->data.settings, &st->data.dns, QMODE_PROXY);
    st->data.group_count = 0;

    QGroup g1;
    memset(&g1, 0, sizeof(g1));
    q_strlcpy(g1.id, "grp-core", sizeof(g1.id));
    q_strlcpy(g1.name, "Edge Fleet", sizeof(g1.name));
    g1.is_subscription = true;
    g1.auto_connect_best = true;
    q_strlcpy(g1.sub_url, "https://sub.qarch.example/api/v1/client", sizeof(g1.sub_url));
    g1.sub_upload = 14LL * 1024 * 1024 * 1024;
    g1.sub_download = 128LL * 1024 * 1024 * 1024;
    g1.sub_total = 500LL * 1024 * 1024 * 1024;
    qappdata_add_group(&st->data, &g1);

    QGroup g_fa;
    memset(&g_fa, 0, sizeof(g_fa));
    q_strlcpy(g_fa.id, "grp-bikrant", sizeof(g_fa.id));
    q_strlcpy(g_fa.name, "بیکرانت | ۸۰٫۴گ از ۱۰۰گ | ۲ دی", sizeof(g_fa.name));
    g_fa.is_subscription = true;
    q_strlcpy(g_fa.sub_url, "https://sub.qarch.example/api/v1/persian", sizeof(g_fa.sub_url));
    g_fa.sub_upload = 10LL * 1024 * 1024 * 1024;
    g_fa.sub_download = 70LL * 1024 * 1024 * 1024;
    g_fa.sub_total = 100LL * 1024 * 1024 * 1024;
    qappdata_add_group(&st->data, &g_fa);

    QGroup g2;
    memset(&g2, 0, sizeof(g2));
    q_strlcpy(g2.id, "grp-warp", sizeof(g2.id));
    q_strlcpy(g2.name, "Personal & WARP", sizeof(g2.name));
    qappdata_add_group(&st->data, &g2);

    struct DemoSpec {
        const char *id, *gid, *name;
        QProto proto;
        const char *srv;
        int port;
        int lat;
        const char *ip, *cc, *dl, *ul;
        int64_t up, dn;
    };
    static const struct DemoSpec demos[] = {
        { "prof-1", "grp-core", "\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA Frankfurt Core \xE2\x9A\xA1 Reality", QPROTO_VLESS, "fra-edge-01.qarch.example", 443, 21, "172.64.142.19", "DE", "94.2 MB/s", "38.5 MB/s", 842012310, 4920148810 },
        { "prof-2", "grp-core", "\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5 Tokyo Edge \xF0\x9F\x8C\xB8 Hysteria2", QPROTO_HYSTERIA2, "nrt-edge-02.qarch.example", 8443, 58, "103.21.244.8", "JP", "148.0 MB/s", "52.1 MB/s", 142091100, 1289100230 },
        { "prof-3", "grp-core", "\xF0\x9F\x87\xB3\xF0\x9F\x87\xB1 Amsterdam \xF0\x9F\x9A\x80 Trojan WS", QPROTO_TROJAN, "ams-03.qarch.example", 443, 29, "185.199.108.4", "NL", "81.4 MB/s", "29.4 MB/s", 91204100, 742001900 },
        { "prof-4", "grp-core", "\xF0\x9F\x87\xA8\xF0\x9F\x87\xAD Zurich \xF0\x9F\x94\x92 AnyTLS", QPROTO_ANYTLS, "zrh-01.qarch.example", 443, 34, "193.138.218.5", "CH", "76.8 MB/s", "31.0 MB/s", 12004910, 88210400 },
        { "prof-5", "grp-core", "\xF0\x9F\x87\xAE\xF0\x9F\x87\xB7 Tehran Relay \xF0\x9F\xA6\x81 TUIC v5", QPROTO_TUIC, "ir-04.qarch.example", 443, 72, "45.88.194.12", "IR", "112.4 MB/s", "41.8 MB/s", 45120000, 319000000 },
        { "prof-6", "grp-warp", "\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8 Cloudflare WARP \xE2\x98\x81\xEF\xB8\x8F WG", QPROTO_WIREGUARD, "engage.cloudflareclient.com", 2408, 19, "104.28.14.99", "US", "118.6 MB/s", "49.2 MB/s", 229100400, 1840020100 },
        { "prof-7", "grp-bikrant", "\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA آلمان | Reality \xE2\x9A\xA1", QPROTO_VLESS, "de-bkr.qarch.example", 443, 28, "172.64.142.19", "DE", "88.0 MB/s", "34.1 MB/s", 31200400, 945001200 },
        { "prof-8", "grp-bikrant", "\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8 آمریکا | Hysteria2 \xF0\x9F\x9A\x80", QPROTO_HYSTERIA2, "us-bkr.qarch.example", 8443, 94, "104.28.14.99", "US", "74.5 MB/s", "28.9 MB/s", 11800200, 412008000 }
    };
    for (int i = 0; i < 8; i++) {
        QProfile p;
        qprofile_init(&p);
        q_strlcpy(p.id, demos[i].id, sizeof(p.id));
        q_strlcpy(p.group_id, demos[i].gid, sizeof(p.group_id));
        q_strlcpy(p.name, demos[i].name, sizeof(p.name));
        p.proto = demos[i].proto;
        q_strlcpy(p.server, demos[i].srv, sizeof(p.server));
        p.port = demos[i].port;
        p.latency_ms = demos[i].lat;
        q_strlcpy(p.exit_ip, demos[i].ip, sizeof(p.exit_ip));
        q_strlcpy(p.exit_country, demos[i].cc, sizeof(p.exit_country));
        q_strlcpy(p.dl_speed, demos[i].dl, sizeof(p.dl_speed));
        q_strlcpy(p.ul_speed, demos[i].ul, sizeof(p.ul_speed));
        p.upload_bytes = demos[i].up;
        p.download_bytes = demos[i].dn;
        if (p.proto == QPROTO_VLESS) {
            q_strlcpy(p.uuid, "b831381d-6324-4d53-ad4f-8cda48b30811", sizeof(p.uuid));
            q_strlcpy(p.flow, "xtls-rprx-vision", sizeof(p.flow));
            p.tls.enabled = true;
            p.tls.reality_enabled = true;
            p.tls.utls_enabled = true;
            q_strlcpy(p.tls.utls_fingerprint, "chrome", sizeof(p.tls.utls_fingerprint));
            q_strlcpy(p.tls.server_name, "www.cloudflare.com", sizeof(p.tls.server_name));
            q_strlcpy(p.tls.reality_public_key, "AQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQE", sizeof(p.tls.reality_public_key));
            q_strlcpy(p.tls.reality_short_id, "6ba85179", sizeof(p.tls.reality_short_id));
        } else if (p.proto == QPROTO_HYSTERIA2) {
            q_strlcpy(p.password, "demo-hy2-token", sizeof(p.password));
            p.up_mbps = 100; p.down_mbps = 300;
            p.tls.enabled = true;
            q_strlcpy(p.tls.server_name, demos[i].srv, sizeof(p.tls.server_name));
        } else if (p.proto == QPROTO_WIREGUARD) {
            q_strlcpy(p.wg_private_key, "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=", sizeof(p.wg_private_key));
            q_strlcpy(p.wg_peer_public_key, "bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo=", sizeof(p.wg_peer_public_key));
            q_strlcpy(p.wg_local_address, "172.16.0.2/32", sizeof(p.wg_local_address));
            q_strlcpy(p.wg_reserved, "12,34,56", sizeof(p.wg_reserved));
        } else {
            q_strlcpy(p.uuid, "b831381d-6324-4d53-ad4f-8cda48b30811", sizeof(p.uuid));
            q_strlcpy(p.password, "qarch-demo-secret", sizeof(p.password));
            p.tls.enabled = true;
        }
        qappdata_add_profile(&st->data, &p);
        qprofile_free(&p);
    }

    q_strlcpy(st->data.settings.active_group_id, "grp-core", sizeof(st->data.settings.active_group_id));
    q_strlcpy(st->data.settings.active_profile_id, "prof-1", sizeof(st->data.settings.active_profile_id));
    q_strlcpy(st->selected_profile_id, "prof-1", sizeof(st->selected_profile_id));

    for (int i = 0; i < 60; i++) {
        float wave = 2400.0f + 1350.0f * (float)((i * 7) % 11) / 10.0f + (float)((i % 5) * 280);
        float upw = 620.0f + 410.0f * (float)((i * 3) % 7) / 6.0f;
        st->dl_history[i] = wave;
        st->ul_history[i] = upw;
    }
    st->cur_dl_bps = 4820.0 * 1024.0;
    st->cur_ul_bps = 940.0 * 1024.0;
    st->total_down_bytes = 1284920190.0;
    st->total_up_bytes = 248910420.0;

    static const struct {
        const char *id, *proc, *dest, *rule, *ob, *proto, *net;
        int64_t dl, ul;
    } demo_conns[] = {
        { "c-1", "firefox.exe", "github.com:443", "final -> proxy", "proxy", "tls", "tcp", 48120300, 2941200 },
        { "c-2", "Code.exe", "api.github.com:443", "final -> proxy", "proxy", "tls", "tcp", 19420100, 1420190 },
        { "c-3", "steam.exe", "fastly.steamstatic.com:443", "domain_suffix -> direct", "direct", "tls", "tcp", 128940100, 3102000 },
        { "c-4", "chrome.exe", "doubleclick.net:443", "quic/ads -> reject", "block", "quic", "udp", 0, 1280 }
    };
    st->active_conn_count = 4;
    st->active_conns = (QPbConnMeta *)calloc(4, sizeof(QPbConnMeta));
    for (int i = 0; i < 4; i++) {
        st->active_conns[i].id = q_strdup(demo_conns[i].id);
        st->active_conns[i].process = q_strdup(demo_conns[i].proc);
        st->active_conns[i].dest = q_strdup(demo_conns[i].dest);
        st->active_conns[i].rule = q_strdup(demo_conns[i].rule);
        st->active_conns[i].outbound = q_strdup(demo_conns[i].ob);
        st->active_conns[i].protocol = q_strdup(demo_conns[i].proto);
        st->active_conns[i].network = q_strdup(demo_conns[i].net);
        st->active_conns[i].download = demo_conns[i].dl;
        st->active_conns[i].upload = demo_conns[i].ul;
    }

    qstate_push_log(st, CUI_LOG_INFO, 0.12, "QarchCore started (sing-box v1.15.0-alpha.13, IPC named pipe ready)");
    qstate_push_log(st, CUI_LOG_INFO, 0.18, "inbound/mixed[mixed-in]: tcp/udp server listening on 127.0.0.1:2080");
    qstate_push_log(st, CUI_LOG_INFO, 0.24, "dns: initialized local, direct, remote HTTPS (detour=proxy) resolvers");
    qstate_push_log(st, CUI_LOG_DEBUG, 0.41, "router: loaded bypass LAN + QUIC block + custom route rules");
    qstate_push_log(st, CUI_LOG_INFO, 0.89, "outbound/vless[proxy]: connected to fra-edge-01.qarch.example:443 (21 ms)");

    q_strlcpy(st->data.dns.bypass_domains, ".local, .lan, direct.example", sizeof(st->data.dns.bypass_domains));
    q_strlcpy(st->data.dns.bypass_ips, "192.168.0.0/16, 10.0.0.0/8", sizeof(st->data.dns.bypass_ips));
    q_strlcpy(st->data.dns.bypass_apps, "C:\\Windows\\explorer.exe, steam.exe, qBittorrent.exe", sizeof(st->data.dns.bypass_apps));
    st->data.dns.dns_routing = true;
    st->data.dns.enable_dns = true;

    memset(&st->geo_original, 0, sizeof(st->geo_original));
    st->geo_original.valid = true;
    q_strlcpy(st->geo_original.ip, "198.51.100.42", sizeof(st->geo_original.ip));
    q_strlcpy(st->geo_original.country_code, "us", sizeof(st->geo_original.country_code));
    q_strlcpy(st->geo_original.country, "United States", sizeof(st->geo_original.country));
    q_strlcpy(st->geo_original.region, "Virginia", sizeof(st->geo_original.region));
    q_strlcpy(st->geo_original.city, "Ashburn", sizeof(st->geo_original.city));
    q_strlcpy(st->geo_original.isp, "Verizon Business", sizeof(st->geo_original.isp));

    memset(&st->geo_exit, 0, sizeof(st->geo_exit));
    st->geo_exit.valid = true;
    q_strlcpy(st->geo_exit.ip, "172.64.142.19", sizeof(st->geo_exit.ip));
    q_strlcpy(st->geo_exit.country_code, "de", sizeof(st->geo_exit.country_code));
    q_strlcpy(st->geo_exit.country, "Germany", sizeof(st->geo_exit.country));
    q_strlcpy(st->geo_exit.region, "Hesse", sizeof(st->geo_exit.region));
    q_strlcpy(st->geo_exit.city, "Frankfurt am Main", sizeof(st->geo_exit.city));
    q_strlcpy(st->geo_exit.isp, "Datacamp Limited", sizeof(st->geo_exit.isp));

    /* Split Tunneling smoke demo (W1) */
    st->data.split.enabled = true;
    st->data.split.mode = QSPLIT_EXCLUSIVE;
    QSplitAppEntry d_apps[3] = {
        { .enabled = true,  .is_system = false },
        { .enabled = false, .is_system = false },
        { .enabled = false, .is_system = true  }
    };
    q_strlcpy(d_apps[0].name, "Steam", sizeof(d_apps[0].name));
    q_strlcpy(d_apps[0].exe_name, "steam.exe", sizeof(d_apps[0].exe_name));
    q_strlcpy(d_apps[0].exe_path, "C:\\Program Files (x86)\\Steam\\steam.exe", sizeof(d_apps[0].exe_path));
    qpolicy_canonical_app_id(d_apps[0].exe_path, d_apps[0].exe_name, d_apps[0].id, sizeof(d_apps[0].id));
    qappdata_upsert_split_app(&st->data, &d_apps[0]);

    st->discovered_apps.count = 3;
    st->discovered_apps.cap = 3;
    st->discovered_apps.items = (QDiscoveredApp *)calloc(3, sizeof(QDiscoveredApp));
    if (st->discovered_apps.items) {
        q_strlcpy(st->discovered_apps.items[0].id, d_apps[0].id, sizeof(st->discovered_apps.items[0].id));
        q_strlcpy(st->discovered_apps.items[0].name, "Steam", sizeof(st->discovered_apps.items[0].name));
        q_strlcpy(st->discovered_apps.items[0].exe_name, "steam.exe", sizeof(st->discovered_apps.items[0].exe_name));
        q_strlcpy(st->discovered_apps.items[0].exe_path, d_apps[0].exe_path, sizeof(st->discovered_apps.items[0].exe_path));
        st->discovered_apps.items[0].running = true;

        q_strlcpy(st->discovered_apps.items[1].name, "Mozilla Firefox", sizeof(st->discovered_apps.items[1].name));
        q_strlcpy(st->discovered_apps.items[1].exe_name, "firefox.exe", sizeof(st->discovered_apps.items[1].exe_name));
        q_strlcpy(st->discovered_apps.items[1].exe_path, "C:\\Program Files\\Mozilla Firefox\\firefox.exe", sizeof(st->discovered_apps.items[1].exe_path));
        qpolicy_canonical_app_id(st->discovered_apps.items[1].exe_path, "firefox.exe", st->discovered_apps.items[1].id, sizeof(st->discovered_apps.items[1].id));
        st->discovered_apps.items[1].running = true;

        q_strlcpy(st->discovered_apps.items[2].name, "Discord", sizeof(st->discovered_apps.items[2].name));
        q_strlcpy(st->discovered_apps.items[2].exe_name, "Discord.exe", sizeof(st->discovered_apps.items[2].exe_name));
        q_strlcpy(st->discovered_apps.items[2].exe_path, "C:\\Users\\User\\AppData\\Local\\Discord\\Discord.exe", sizeof(st->discovered_apps.items[2].exe_path));
        qpolicy_canonical_app_id(st->discovered_apps.items[2].exe_path, "Discord.exe", st->discovered_apps.items[2].id, sizeof(st->discovered_apps.items[2].id));
    }
    st->discovery_loaded = true;

    QSplitDestRule sd1 = { .kind = QDEST_CIDR, .enabled = true };
    q_strlcpy(sd1.value, "192.168.1.0/24", sizeof(sd1.value));
    QSplitDestRule sd2 = { .kind = QDEST_DOMAIN, .enabled = true };
    q_strlcpy(sd2.value, "*.shaparak.ir", sizeof(sd2.value));
    qappdata_add_split_dest(&st->data, &sd1);
    qappdata_add_split_dest(&st->data, &sd2);

    /* AI Force Proxy + Power + Hotspot + Updater smoke demo */
    st->data.ai_targets[0].enabled = true; /* Codex */
    st->data.ai_targets[1].enabled = true; /* Antigravity */
    st->data.ai_targets[3].enabled = true; /* Visual Studio Code */
    st->ai_status_count = st->data.ai_target_count;
    for (int i = 0; i < st->ai_status_count && i < 32; i++) {
        q_strlcpy(st->ai_statuses[i].id, st->data.ai_targets[i].id, sizeof(st->ai_statuses[i].id));
        if (i == 0 || i == 1 || i == 3) {
            st->ai_statuses[i].detected = true;
            st->ai_statuses[i].running = (i == 3);
            st->ai_statuses[i].state = QAI_STATE_PARTIAL;
            q_strlcpy(st->ai_statuses[i].reason, "Proxy Mode only covers proxy-aware apps; use TUN Mode for OS-level enforcement", sizeof(st->ai_statuses[i].reason));
        } else {
            st->ai_statuses[i].state = QAI_STATE_NOT_DETECTED;
            q_strlcpy(st->ai_statuses[i].reason, "Installed (Force Proxy disabled)", sizeof(st->ai_statuses[i].reason));
        }
    }
    st->ai_leak_report.enabled_count = 3;
    st->ai_leak_report.warning_count = 1;
    q_strlcpy(st->ai_leak_report.warnings[0], "Proxy Mode active: CLI/Electron helpers ignoring WinINet proxy bypass tunnel.", sizeof(st->ai_leak_report.warnings[0]));
    q_strlcpy(st->ai_leak_report.summary, "1 warning(s) detected across enabled AI targets.", sizeof(st->ai_leak_report.summary));

    st->power_mon.state = QPOWER_CONNECTED;
    q_strlcpy(st->power_mon.status_detail, "Tunnel active; power monitor armed.", sizeof(st->power_mon.status_detail));
    st->lid_policy.queried = true;
    st->lid_policy.ac_action = 1;
    st->lid_policy.dc_action = 1;
    q_strlcpy(st->lid_policy.ac_label, "Sleep", sizeof(st->lid_policy.ac_label));
    q_strlcpy(st->lid_policy.dc_label, "Sleep", sizeof(st->lid_policy.dc_label));

    st->hotspot_cap.probed = true;
    st->hotspot_cap.is_admin = true;
    st->hotspot_cap.has_wifi_adapter = true;
    st->hotspot_cap.mobile_hotspot_available = true;
    st->hotspot_cap.capable = true;
    st->hotspot_cap.preferred_backend = QHOTSPOT_MOBILE_TETHER;
    q_strlcpy(st->hotspot_cap.adapter_name, "Intel(R) Wi-Fi 6E AX211 160MHz", sizeof(st->hotspot_cap.adapter_name));
    q_strlcpy(st->hotspot_cap.limitation_reason, "Connect VPN in TUN Mode first so hotspot traffic traverses the encrypted tunnel.", sizeof(st->hotspot_cap.limitation_reason));
    st->hotspot_probed = true;
    q_strlcpy(st->hotspot_st.status_text, "Hotspot standby (192.168.137.0/24 -> qarch-tun when active)", sizeof(st->hotspot_st.status_text));

    q_strlcpy(st->update_res.status_text, "No internal update manifest is configured in this build.", sizeof(st->update_res.status_text));

    qstate_sync_settings_mirrors(st);
    qstate_rebuild_live_config(st);
}

bool qstate_is_selected(const QAppState *st, const char *profile_id) {
    if (!st || !profile_id || !profile_id[0]) return false;
    for (int i = 0; i < st->sel_count; i++) {
        if (q_streq(st->sel_ids[i], profile_id)) return true;
    }
    return false;
}

void qstate_set_selected(QAppState *st, const char *profile_id, bool sel) {
    if (!st || !profile_id || !profile_id[0]) return;
    int idx = -1;
    for (int i = 0; i < st->sel_count; i++) {
        if (q_streq(st->sel_ids[i], profile_id)) { idx = i; break; }
    }
    if (sel && idx < 0 && st->sel_count < 512) {
        q_strlcpy(st->sel_ids[st->sel_count++], profile_id, sizeof(st->sel_ids[0]));
    } else if (!sel && idx >= 0) {
        for (int i = idx; i + 1 < st->sel_count; i++) {
            q_strlcpy(st->sel_ids[i], st->sel_ids[i + 1], sizeof(st->sel_ids[0]));
        }
        st->sel_count--;
    }
}

void qstate_toggle_selected(QAppState *st, const char *profile_id) {
    if (!st || !profile_id) return;
    qstate_set_selected(st, profile_id, !qstate_is_selected(st, profile_id));
}

void qstate_clear_selection(QAppState *st) {
    if (st) st->sel_count = 0;
}

void qstate_prune_selection(QAppState *st) {
    if (!st) return;
    int kept = 0;
    for (int i = 0; i < st->sel_count; i++) {
        if (qappdata_find_profile(&st->data, st->sel_ids[i])) {
            if (kept != i) q_strlcpy(st->sel_ids[kept], st->sel_ids[i], sizeof(st->sel_ids[0]));
            kept++;
        }
    }
    st->sel_count = kept;
}

bool qstate_open_qr(QAppState *st, const char *title, const char *uri) {
    if (!st) return false;
    q_strlcpy(st->qr_title, title ? title : "Share QR Code", sizeof(st->qr_title));
    q_strlcpy(st->qr_uri, uri ? uri : "", sizeof(st->qr_uri));
    st->qr_err[0] = '\0';
    free(st->qr_rgba);
    st->qr_rgba = NULL;
    st->qr_img_w = 0;
    st->qr_img_h = 0;
    st->qr_tex_dirty = true;
    st->qr_dlg_open = true;

    if (!uri || !uri[0]) {
        q_strlcpy(st->qr_err, "No share link URI available for this entry.", sizeof(st->qr_err));
        return false;
    }

    QQrCode *qr = (QQrCode *)calloc(1, sizeof(QQrCode));
    if (!qr) {
        q_strlcpy(st->qr_err, "Out of memory allocating QR matrix.", sizeof(st->qr_err));
        return false;
    }
    bool ok = qqr_encode_text(uri, qr);
    if (!ok) {
        q_strlcpy(st->qr_err, "Payload exceeds ISO 18004 QR capacity (> 2,953 bytes).", sizeof(st->qr_err));
        free(qr);
        return false;
    }

    int w = 0, h = 0;
    uint8_t *rgba = qqr_render_rgba(qr, 280, &w, &h);
    free(qr);
    if (!rgba) {
        q_strlcpy(st->qr_err, "Failed to rasterize QR image buffer.", sizeof(st->qr_err));
        return false;
    }

    st->qr_rgba = rgba;
    st->qr_img_w = w;
    st->qr_img_h = h;
    return true;
}
