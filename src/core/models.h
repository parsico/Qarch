#ifndef QARCH_MODELS_H
#define QARCH_MODELS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum QProto {
    QPROTO_VLESS = 0,
    QPROTO_VMESS,
    QPROTO_TROJAN,
    QPROTO_SS,
    QPROTO_HYSTERIA2,
    QPROTO_HYSTERIA,
    QPROTO_TUIC,
    QPROTO_SOCKS,
    QPROTO_HTTP,
    QPROTO_WIREGUARD,
    QPROTO_ANYTLS,
    QPROTO_CUSTOM,
    QPROTO_COUNT
} QProto;

typedef enum QRouteAction {
    QACTION_PROXY = 0,
    QACTION_DIRECT = 1,
    QACTION_BLOCK = 2
} QRouteAction;

typedef enum QRoutingMode {
    QROUTE_RULE = 0,
    QROUTE_GLOBAL = 1,
    QROUTE_DIRECT = 2
} QRoutingMode;

typedef enum QConnMode {
    QMODE_PROXY = 0,
    QMODE_TUN = 1,
    QMODE_DNS = 2
} QConnMode;

typedef struct QTlsConfig {
    bool enabled;
    char server_name[256];
    bool insecure;
    bool disable_sni;
    char alpn[128];
    bool utls_enabled;
    char utls_fingerprint[64];
    bool reality_enabled;
    char reality_public_key[128];
    char reality_short_id[64];
} QTlsConfig;

typedef struct QTransportConfig {
    char type[32];        /* "", "tcp", "ws", "grpc", "http", "httpupgrade", "quic" */
    char host[256];
    char path[512];
    char service_name[256];
    int max_early_data;
    char early_data_header_name[64];
} QTransportConfig;

typedef struct QProfile {
    char id[48];
    char group_id[48];
    char name[256];
    QProto proto;
    char server[256];
    int port;

    /* Common auth */
    char uuid[96];
    char password[256];
    char username[128];
    char method[64];          /* Shadowsocks cipher */
    char security[64];        /* VMess encryption */
    int alter_id;             /* VMess alterId */
    char flow[64];            /* VLESS flow e.g. xtls-rprx-vision */
    char packet_encoding[32]; /* "xudp", "packetaddr", or "" */
    bool udp_over_tcp;

    /* Shadowsocks plugin */
    char plugin[64];
    char plugin_opts[256];

    /* Hysteria / Hysteria2 */
    int up_mbps;
    int down_mbps;
    char obfs_type[32];
    char obfs_password[128];
    char server_ports[128];
    char auth_str[128];
    char hy_protocol[32];

    /* TUIC */
    char congestion_control[32];
    char udp_relay_mode[32];
    bool zero_rtt;

    /* AnyTLS */
    char idle_session_check_interval[32];
    char idle_session_timeout[32];
    int min_idle_session;

    /* WireGuard */
    char wg_private_key[128];
    char wg_peer_public_key[128];
    char wg_preshared_key[128];
    char wg_local_address[256];
    char wg_reserved[64];
    int wg_mtu;
    int wg_keepalive;

    QTlsConfig tls;
    QTransportConfig transport;

    /* Raw sing-box outbound/endpoint JSON for QPROTO_CUSTOM */
    char *custom_json;

    /* Post-Quantum VLESS / Xray-sidecar transport fields */
    char *vless_encryption;
    char *reality_pqv;
    char *xhttp_extra;
    char authority[256];
    char transport_mode[64];
    char spider_x[256];

    /* Runtime / persisted counters & probe state */
    int64_t upload_bytes;
    int64_t download_bytes;
    int latency_ms;          /* 0 = untested, <0 = error, >0 = ms */
    char last_error[512];
    char exit_ip[64];
    char exit_country[16];
    char dl_speed[32];
    char ul_speed[32];
} QProfile;

typedef struct QGroup {
    char id[48];
    char name[128];
    char sub_url[512];
    bool is_subscription;
    bool auto_connect_best;
    char user_agent[128];
    int64_t last_updated;
    int64_t sub_upload;
    int64_t sub_download;
    int64_t sub_total;
    int64_t sub_expire;
    char sub_last_error[256];
    int auto_update_minutes;
} QGroup;

typedef enum QSplitMode {
    QSPLIT_EXCLUSIVE = 0, /* Selected apps & destinations BYPASS VPN (direct); all else via VPN */
    QSPLIT_INCLUSIVE = 1  /* ONLY selected apps & destinations use VPN (proxy); all else direct */
} QSplitMode;

typedef enum QSplitDestKind {
    QDEST_IPV4 = 0,
    QDEST_IPV6 = 1,
    QDEST_CIDR = 2,
    QDEST_DOMAIN = 3
} QSplitDestKind;

typedef struct QSplitAppEntry {
    char id[128];          /* Canonical stable ID (normalized lowercase basename or normalized path) */
    char name[128];        /* Human display label */
    char exe_name[128];    /* e.g. "steam.exe" */
    char exe_path[512];    /* Resolved canonical exe path (optional) */
    bool is_system;
    bool enabled;
} QSplitAppEntry;

typedef struct QSplitDestRule {
    char value[256];       /* Canonical normalized IP, CIDR, or lowercase hostname */
    QSplitDestKind kind;
    bool enabled;
} QSplitDestRule;

typedef struct QAiAppTarget {
    char id[64];           /* Stable target ID: "codex", "antigravity", "antigravity_ide", "vscode", "claude", or custom */
    char label[96];        /* Display label */
    bool builtin;
    bool enabled;
    bool fail_closed;      /* Enforce WFP block on direct internet when VPN is disconnected (Admin required) */
    char exe_names[512];   /* Semicolon-separated executable names (including helpers) */
    char exe_path[512];    /* Optional explicit executable path */
} QAiAppTarget;

typedef struct QSplitConfig {
    bool enabled;
    QSplitMode mode;
    bool show_system_apps;
    bool ir_preset_enabled;
    char ir_preset_url[512];      /* Owner-configured verified source URL (empty placeholder by default) */
    char ir_preset_version[64];
    int64_t ir_preset_updated;
    char ir_preset_error[256];
} QSplitConfig;

typedef struct QRouteRule {
    char id[48];
    bool enabled;
    char name[128];
    char match_type[32];   /* domain_suffix, domain, domain_keyword, ip_cidr, process_name, port, protocol, rule_set */
    char match_value[512];
    QRouteAction action;
} QRouteRule;

typedef struct QDnsConfig {
    bool enable_dns;
    char remote_dns[256];
    char direct_dns[256];
    char domain_strategy[32];
    bool enable_fakeip;
    char fakeip_inet4[64];
    char fakeip_inet6[64];
    bool bypass_lan;
    bool block_quic;
    QRoutingMode routing_mode;
    char bypass_domains[2048];
    char bypass_ips[1024];
    char bypass_apps[1024];
    bool dns_routing;
    bool disable_ipv6;
    bool block_ads;
    bool dns_final_direct;
    char bypass_country[16];
} QDnsConfig;

typedef struct QSettings {
    QConnMode conn_mode;
    char inbound_host[64];
    int mixed_port;
    int dns_listen_port;
    bool allow_lan;
    bool enable_stats;
    bool enable_sniff;
    bool enable_tun;
    char tun_ipv4_cidr[64];
    int tun_mtu;
    bool tun_strict_route;
    bool system_proxy_on_connect;
    bool auto_local_proxy;
    bool auto_connection; /* Round-robin group probe + connect to fastest node */
    bool start_with_system;
    bool remember_last_profile;
    bool minimize_to_tray;
    char proxy_bypass[512];
    char test_url[256];
    int test_concurrency;
    int test_timeout_ms;
    bool sub_use_proxy;
    bool debug_core;
    int theme_mode; /* 0 = Dark, 1 = Light */
    char active_group_id[48];
    char active_profile_id[48];
    bool mobile_layout; /* Compatibility field; the application always uses compact layout. */
    int window_width;
    int window_height;
    bool remember_window_size;

    /* Power & recovery (W2) */
    bool keep_connected_on_sleep_lid;

    /* VPN-Backed Wi-Fi Hotspot (W3) */
    char hotspot_ssid[64];
    char hotspot_password[64];
    bool hotspot_fail_closed;
    int hotspot_band; /* 0=Auto, 1=2.4GHz, 2=5GHz */

    /* Update checker (W5) */
    char update_manifest_url[512];
    int64_t update_last_checked;
    char update_cached_version[32];
    char update_cached_date[32];
    char update_cached_sha256[68];
    char update_cached_download_url[512];
    char update_cached_notes[1024];

    /* Peer-to-Peer Push & User ID */
    char user_id[32];
    char push_relay_url[512];
    int theme_accent; /* 0=Devura, 1=Amber Noir, 2=Super AMOLED, 3=Dark AMOLED, 4=Midnight Violet, 5=Graphite, 6=Deep Ocean, 7=Quiet Forest, 8=Warm Ember, 9=Cobalt Night, 10=Rose Quartz, 11=Midnight Teal */
} QSettings;

typedef struct QAppData {
    QGroup *groups;
    int group_count;
    int group_cap;

    QProfile *profiles;
    int profile_count;
    int profile_cap;

    QRouteRule *rules;
    int rule_count;
    int rule_cap;

    QSplitConfig split;
    QSplitAppEntry *split_apps;
    int split_app_count;
    int split_app_cap;

    QSplitDestRule *split_dests;
    int split_dest_count;
    int split_dest_cap;

    QAiAppTarget *ai_targets;
    int ai_target_count;
    int ai_target_cap;

    QDnsConfig dns;
    QSettings settings;
} QAppData;

const char *qproto_name(QProto p);
const char *qproto_short(QProto p);
QProto qproto_from_str(const char *s);
const char *qaction_name(QRouteAction a);
QRouteAction qaction_from_str(const char *s);
const char *qconn_mode_name(QConnMode m);
QConnMode qconn_mode_from_str(const char *s);
void qsettings_set_conn_mode(QSettings *s, QDnsConfig *dns, QConnMode mode);
void qsettings_set_allow_lan(QSettings *s, bool allow_lan);

void qprofile_init(QProfile *p);
void qprofile_free(QProfile *p);
bool qprofile_copy(QProfile *dst, const QProfile *src);
void qprofile_summary(const QProfile *p, char *out, size_t cap);
bool qprofile_needs_xray(const QProfile *p);

void qappdata_init_defaults(QAppData *d);
void qappdata_free(QAppData *d);

QGroup *qappdata_add_group(QAppData *d, const QGroup *g);
bool qappdata_remove_group(QAppData *d, const char *group_id);
bool qappdata_move_group(QAppData *d, int idx, int delta);
QGroup *qappdata_find_group(QAppData *d, const char *group_id);

QProfile *qappdata_add_profile(QAppData *d, const QProfile *p);
bool qappdata_remove_profile(QAppData *d, const char *profile_id);
QProfile *qappdata_find_profile(QAppData *d, const char *profile_id);
QProfile *qappdata_duplicate_profile(QAppData *d, const char *profile_id);
bool qappdata_move_profile(QAppData *d, const char *profile_id, const char *target_group_id);
int qappdata_clear_test_results(QAppData *d, const char *group_id, const char *profile_id);
int qappdata_reset_usage(QAppData *d, const char *group_id, const char *profile_id);
int qappdata_remove_duplicates(QAppData *d, const char *group_id);
int qappdata_remove_failed(QAppData *d, const char *group_id);
int qappdata_clear_group_profiles(QAppData *d, const char *group_id);

QRouteRule *qappdata_add_rule(QAppData *d, const QRouteRule *r);
bool qappdata_remove_rule(QAppData *d, const char *rule_id);
bool qappdata_move_rule(QAppData *d, int idx, int delta);
QRouteRule *qappdata_duplicate_rule(QAppData *d, int idx);

QSplitAppEntry *qappdata_upsert_split_app(QAppData *d, const QSplitAppEntry *app);
bool qappdata_remove_split_app(QAppData *d, const char *app_id);
QSplitDestRule *qappdata_add_split_dest(QAppData *d, const QSplitDestRule *dest);
bool qappdata_remove_split_dest(QAppData *d, int idx);
void qappdata_clear_split_dests(QAppData *d);

void qappdata_ensure_builtin_ai_targets(QAppData *d);
QAiAppTarget *qappdata_upsert_ai_target(QAppData *d, const QAiAppTarget *t);
bool qappdata_remove_ai_target(QAppData *d, const char *target_id);

#endif
