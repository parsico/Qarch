#ifndef QARCH_APP_STATE_H
#define QARCH_APP_STATE_H

#include "core/models.h"
#include "core/push_client.h"
#include "core/policy.h"
#include "core/updater.h"
#include "ipc/libcore_pb.h"
#include "sys/ai_enforcer_win.h"
#include "sys/app_discovery_win.h"
#include "sys/geo_ip.h"
#include "sys/hotspot_win.h"
#include "sys/power_win.h"
#include "ui/svg_assets.h"

#include <cui/cui.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum QNavPage {
    QPAGE_DASHBOARD = 0,
    QPAGE_PROFILES,
    QPAGE_CONNECTIONS,
    QPAGE_ROUTING_DNS,
    QPAGE_LOGS_CORE,
    QPAGE_SETTINGS,
    QPAGE_COUNT
} QNavPage;

typedef enum QJobKind {
    QJOB_NONE = 0,
    QJOB_CONNECT,
    QJOB_DISCONNECT,
    QJOB_LOCAL_PROXY_START,
    QJOB_LOCAL_PROXY_STOP,
    QJOB_CHECK_CONFIG,
    QJOB_URL_TEST,
    QJOB_IP_TEST,
    QJOB_SPEED_TEST,
    QJOB_SYNC_SUBSCRIPTION,
    QJOB_WARP_REGISTER,
    QJOB_UPDATE_RULESETS,
    QJOB_RESOLVE_DOMAINS,
    QJOB_POLL_LIVE,
    QJOB_GEO_LOOKUP,
    QJOB_DISCOVER_APPS,
    QJOB_CHECK_UPDATES,
    QJOB_DOWNLOAD_UPDATE,
    QJOB_HOTSPOT_START,
    QJOB_HOTSPOT_STOP,
    QJOB_HOTSPOT_REFRESH,
    QJOB_FETCH_IR_PRESET
} QJobKind;

typedef struct QBatchTagTarget {
    char tag[32];
    char profile_id[48];
} QBatchTagTarget;

typedef struct QToastPending {
    bool active;
    cui_tone tone;
    char title[128];
    char desc[256];
} QToastPending;

typedef struct QBypassAppIconEntry {
    char key[512];
    cui_texture tex;
    bool attempted;
} QBypassAppIconEntry;

typedef struct QAppState {
    /* Core runtime status */
    bool smoke_mode;
    bool override_cfg_mode;
    bool allow_quit;
    char config_dir[512];
    char core_exe_path[512];
    bool is_admin;
    bool core_alive;
    uint32_t core_pid;
    bool connected;
    bool busy;
    char busy_label[128];
    bool conn_has_error;
    char conn_status_note[96];
    bool sys_proxy_active;
    bool local_proxy_active;
    bool local_proxy_has_error;
    int local_proxy_port;
    char local_proxy_host[64];
    char local_proxy_profile_id[48];
    char local_proxy_error[128];
    char default_iface[128];

    /* Persistent application model (UI-thread owned) */
    QAppData data;
    bool dirty_save;
    bool live_config_dirty;
    double save_dirty_since;

    /* On-demand public IP geolocation (memory-only, never persisted unnecessarily) */
    QGeoLocation geo_original;
    QGeoLocation geo_exit;
    bool geo_orig_loading;
    bool geo_exit_loading;
    uint64_t geo_orig_gen;
    uint64_t geo_exit_gen;

    /* Navigation & chrome */
    QNavPage page;
    bool palette_open;
    bool mobile_drawer;
    bool sidebar_expanded;
    bool dashboard_details;
    bool core_warning_dismissed;
    bool tun_warning_dismissed;

    /* Dashboard telemetry (60-second ring) */
    int dashboard_tab;
    char dashboard_lan_ip[48];
    uint64_t dashboard_app_memory;
    uint64_t dashboard_core_memory;
    double dashboard_metrics_at;
    float dl_history[60];
    float ul_history[60];
    double last_up_bytes;
    double last_down_bytes;
    double cur_ul_bps;
    double cur_dl_bps;
    double total_up_bytes;
    double total_down_bytes;
    double session_start_time;
    double last_poll_time;
    bool has_last_totals;

    /* Connections view */
    QPbConnMeta *active_conns;
    int active_conn_count;
    QPbConnMeta *closed_conns;
    int closed_conn_count;
    int conn_tab; /* 0 = Active, 1 = Closed */
    int selected_conn_idx;
    char conn_search[128];
    cui_table_sort conn_sort;

    /* Profiles view */
    int selected_group_idx;
    char selected_profile_id[48];
    char profile_search[128];
    bool profile_search_open;
    cui_table_sort profile_sort;
    char sel_ids[512][48];
    int sel_count;
    char open_row_menu_id[48];
    char open_row_del_id[48];
    bool smoke_open_first_row_menu;
    bool profile_tools_open;
    bool profile_delete_open;
    bool profile_delete_batch;
    char last_row_click_id[48];
    double last_row_click_time;

    /* QR Code Share dialog */
    bool qr_dlg_open;
    char qr_title[160];
    char qr_uri[4096];
    char qr_err[128];
    uint8_t *qr_rgba;
    int qr_img_w;
    int qr_img_h;
    bool qr_tex_dirty;
    cui_texture qr_tex;
    cui_ctx *qr_tex_ctx;

    /* Profile Config JSON Viewer dialog */
    bool cfg_view_open;
    char cfg_view_title[320];
    char cfg_view_json[32768];

    /* Move-to-Group dialog */
    bool move_dlg_open;
    int move_group_idx;
    bool move_use_batch;
    char move_single_id[48];

    /* Subscription Manager & sequential Sync-All queue */
    bool sub_mgr_open;
    int group_auto_update_idx; /* 0=Manual, 1=1h, 2=6h, 3=12h, 4=24h */
    char sync_all_queue[32][48];
    int sync_all_count;
    int sync_all_idx;

    /* Profile Add/Edit dialog */
    bool profile_dlg_open;
    bool profile_dlg_is_new;
    char profile_dlg_edit_id[48];
    QProfile profile_draft;
    int proto_combo_idx;
    int tls_mode_idx; /* 0=None, 1=TLS, 2=Reality */
    int transport_idx;
    char custom_json_buf[8192];
    char vless_enc_buf[2048];
    char reality_pqv_buf[3072];
    char xhttp_extra_buf[4096];

    /* Link import / export dialogs */
    bool import_dlg_open;
    char import_buf[16384];

    /* Push / Share Peer dialog */
    bool push_dlg_open;
    int push_dlg_tab; /* 0=Send, 1=Inbox */
    char push_target_id[48];
    char push_content_title[128];
    char push_content_payload[8192];
    bool push_is_sub;
    bool push_sending;
    char push_status_msg[128];
    QPushMessage push_inbox[16];
    int push_inbox_count;
    bool push_checking_inbox;

    /* .qarch Backup Export/Import dialog */
    bool backup_dlg_open;
    bool backup_is_export;
    bool backup_inc_settings;
    bool backup_inc_profiles;
    bool backup_inc_rules;
    char backup_file_path[MAX_PATH];

    /* Group / Subscription dialog */
    bool group_dlg_open;
    bool group_dlg_is_new;
    char group_dlg_id[48];
    char group_name_buf[128];
    char group_url_buf[512];
    char group_ua_buf[128];
    bool group_is_sub;
    bool group_auto_connect_best;

    /* Routing & DNS / Quick Shield state */
    int routing_subtab;     /* 0=Quick Shield, 1=DNS Resolvers, 2=Custom Rules */
    int split_screen_mode;  /* Legacy kept for ABI/test compatibility */
    char split_app_search[128];
    QAppDiscoveryList discovered_apps;
    bool discovery_loaded;
    bool discovery_loading;
    cui_texture *discovered_icon_tex;
    int discovered_icon_cap;
    cui_ctx *discovered_icon_ctx;
    QBypassAppIconEntry *bypass_icons;
    int bypass_icon_count;
    int bypass_icon_cap;
    cui_ctx *bypass_icon_ctx;
    char split_dest_input[256];
    char split_dest_err[128];
    bool split_bulk_dlg_open;
    char split_bulk_buf[16384];
    QDestImportPreview split_bulk_preview;
    bool split_bulk_preview_dirty;
    bool split_del_all_confirm;
    int split_mode_idx;
    int bypass_country_idx; /* 0=None, 1=ir, 2=cn, 3=ru */
    int routing_mode_idx;
    int dns_strategy_idx;
    bool rule_dlg_open;
    bool rule_dlg_is_new;
    char rule_dlg_id[48];
    char rule_name_buf[128];
    int rule_match_idx;
    char rule_val_buf[512];
    int rule_action_idx;
    bool rule_enabled_buf;
    int selected_rule_idx;
    char resolve_input[256];
    char resolve_output[1024];

    /* Power / Sleep / Wake / Lid Recovery (W2) */
    QPowerMonitor power_mon;
    QPowerLidPolicy lid_policy;
    bool lid_consent_dlg_open;
    bool lid_apply_ac;
    bool lid_apply_dc;

    /* VPN-Backed Wi-Fi Hotspot (W3) */
    QHotspotCapability hotspot_cap;
    QHotspotStatus hotspot_st;
    bool hotspot_probed;
    bool hotspot_busy;
    bool hotspot_start_pending;
    bool hotspot_show_pass;
    bool ai_diagnostics_open;

    /* Update Checker (W5) */
    QUpdateCheckResult update_res;
    bool update_checking;
    bool update_downloading;
    char update_verified_installer[512];
    char update_action_err[256];

    /* Force Proxy for AI (W6) */
    QAiTargetStatus ai_statuses[32];
    int ai_status_count;
    QAiLeakReport ai_leak_report;
    QAiWfpSession ai_wfp;
    bool ai_custom_dlg_open;
    char ai_custom_label[96];
    char ai_custom_exes[256];
    char ai_custom_path[512];
    bool ai_custom_fail_closed;

    /* Logs & Core inspector */
    int logs_subtab;
    cui_log_buffer log_buf;
    cui_log_line *log_lines;
    char *log_text;
    char *live_config_json;
    size_t live_config_cap;
    char *live_xray_json;
    bool live_need_xray;
    char live_xray_dns_strategy[32];
    int warp_mode_idx; /* 0=Primary, 1=Plus/Existing */
    char warp_pub[128];
    char warp_priv[128];
    char warp_result_summary[512];

    /* Settings edit mirrors */
    int settings_subtab; /* 0=Core & System, 1=Force Proxy for AI, 2=Hotspot & Power, 3=Updates */
    double mixed_port_num;
    double dns_port_num;
    double tun_mtu_num;
    double test_conc_num;
    double test_timeout_num;
    double win_w_num;
    double win_h_num;
    int theme_idx; /* 0=Dark, 1=Light */
    int auto_connection_rr; /* Round-robin start offset for Auto Connection probes */

    /* Action feedback toast queue (delivered inside cui frame) */
    QToastPending pending_toast;

    /* Cached sidebar brand icon texture (owned by logo_ctx renderer) */
    cui_texture logo_tex;
    cui_ctx *logo_ctx;

    /* Vector SVG assets manager (Qarch Connect/Disconnect & lipis/flag-icons pack) */
    QSvgAssets *svg;

    /* Backend opaque user pointer + command dispatch callback */
    void *backend;
    void (*dispatch_job)(
        struct QAppState *st,
        QJobKind kind,
        const char *arg_str,
        const char *arg_str2,
        const QBatchTagTarget *targets,
        int target_count);
    void (*request_elevate)(struct QAppState *st);
    void (*request_elevate_tun)(struct QAppState *st, bool auto_connect);
    void (*save_now)(struct QAppState *st);
    bool (*apply_window_size)(struct QAppState *st, int w, int h);
    void (*window_action)(struct QAppState *st, bool close);
    bool (*save_qr_png)(struct QAppState *st, const char *title);
    bool (*apply_autostart)(struct QAppState *st, bool enable);
    void (*restart_core)(struct QAppState *st);
    void (*restart_program)(struct QAppState *st);
    bool (*browse_exe)(struct QAppState *st, char *out_path, size_t path_cap, char *out_name, size_t name_cap, char *out_label, size_t label_cap);
    void (*refresh_ai_status)(struct QAppState *st);
    void (*refresh_lid_policy)(struct QAppState *st);
    bool (*apply_lid_do_nothing)(struct QAppState *st, bool apply_ac, bool apply_dc);
    bool (*launch_verified_update)(struct QAppState *st);
} QAppState;

void qstate_drop_discovered_textures(QAppState *st, cui_ctx *ui);

void qstate_init(QAppState *st, const char *config_dir);
void qstate_free(QAppState *st);
void qstate_sync_settings_mirrors(QAppState *st);
void qstate_rebuild_live_config(QAppState *st);
void qstate_push_log(QAppState *st, int level, double ts, const char *text);
void qstate_push_toast(QAppState *st, cui_tone tone, const char *title, const char *desc);
void qstate_record_speed_sample(QAppState *st, double dl_bps, double ul_bps);
void qstate_reset_live_throughput(QAppState *st, bool reset_totals);
void qstate_clear_connections(QAppState *st);
void qstate_populate_smoke_demo(QAppState *st);

bool qstate_is_selected(const QAppState *st, const char *profile_id);
void qstate_set_selected(QAppState *st, const char *profile_id, bool sel);
void qstate_toggle_selected(QAppState *st, const char *profile_id);
void qstate_clear_selection(QAppState *st);
void qstate_prune_selection(QAppState *st);
bool qstate_open_qr(QAppState *st, const char *title, const char *uri);

#endif
