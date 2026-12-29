#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>

#ifndef DWMWA_EXTENDED_FRAME_BOUNDS
#define DWMWA_EXTENDED_FRAME_BOUNDS 9
#endif
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

#include "core/config_gen.h"
#include "core/link_parser.h"
#include "core/storage.h"
#include "core/updater.h"
#include "ipc/core_manager.h"
#include "sys/ai_enforcer_win.h"
#include "sys/app_discovery_win.h"
#include "sys/geo_ip.h"
#include "sys/hotspot_win.h"
#include "sys/power_win.h"
#include "sys/tray_win.h"
#include "sys/win_sys.h"
#include "ui/app_state.h"
#include "ui/app_ui.h"
#include "ui/svg_assets.h"
#include "util/str_util.h"

#include <cui/cui_app.h>
#include <cui/cui_render.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define QARCH_APP_ICON_ID 1

static char g_emergency_proxy_host[64] = "127.0.0.1";
static volatile LONG g_emergency_proxy_port = 2080;

static void update_emergency_proxy_target(const char *host, int port) {
    if (host && host[0]) q_strlcpy(g_emergency_proxy_host, host, sizeof(g_emergency_proxy_host));
    else q_strlcpy(g_emergency_proxy_host, "127.0.0.1", sizeof(g_emergency_proxy_host));
    if (port > 0 && port <= 65535) InterlockedExchange(&g_emergency_proxy_port, (LONG)port);
}

static void emergency_clear_proxy(void) {
    LONG p = InterlockedCompareExchange(&g_emergency_proxy_port, 2080, 2080);
    qsys_clear_qarch_system_proxy(g_emergency_proxy_host, (int)p, NULL, 0);
}

static BOOL WINAPI qarch_console_ctrl_handler(DWORD ctrl_type) {
    switch (ctrl_type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        emergency_clear_proxy();
        break;
    default:
        break;
    }
    return FALSE;
}

static void qarch_load_app_fonts(cui_ctx *ui, const char *exe_dir, const char *emoji_path) {
    if (!ui) return;

    char ep[1024] = "";
    const char *use_emoji = (emoji_path && emoji_path[0]) ? emoji_path : NULL;
    if (!use_emoji && qsvg_find_emoji_font_path(exe_dir, ep, sizeof(ep))) {
        use_emoji = ep;
    }
    if (use_emoji && use_emoji[0]) {
        cui_emoji_font_load_file(ui, use_emoji);
    }

    /* Use the bundled Inter/Geist roles; Persian keeps its YekanBakh fallback. */
    char reg_path[1024] = "";
    char sb_path[1024] = "";
    cui_font f_reg = -1;
    cui_font f_sb = -1;

    if (qsvg_find_asset_path(exe_dir, "assets/fonts/YekanBakh-Regular.ttf", reg_path, sizeof(reg_path))) {
        f_reg = cui_font_load_file(ui, reg_path);
    }
    if (qsvg_find_asset_path(exe_dir, "assets/fonts/YekanBakh-SemiBold.ttf", sb_path, sizeof(sb_path))) {
        f_sb = cui_font_load_file(ui, sb_path);
    }
    if (f_sb < 0) f_sb = f_reg;

    if (f_reg >= 0) {
        cui_font_add_fallback(ui, CUI_FONT_BODY, f_reg);
        cui_font_add_fallback(ui, CUI_FONT_MONO, f_reg);
    }
    if (f_sb >= 0) {
        cui_font_add_fallback(ui, CUI_FONT_MEDIUM, f_sb);
        cui_font_add_fallback(ui, CUI_FONT_DISPLAY, f_sb);
    }
}

static double qarch_now_sec(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER cnt;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&cnt);
    return (double)cnt.QuadPart / (double)freq.QuadPart;
}

/* ---- Background Job Queue ---- */

typedef struct QJobRequest {
    QJobKind kind;
    uint64_t gen;
    char arg1[512];
    char arg2[512];
    char *config_json;
    char *xray_json;
    bool need_xray;
    char xray_dns_strategy[32];
    QBatchTagTarget *targets;
    int target_count;

    QConnMode conn_mode;
    bool tun_enabled;
    char tun_cidr[64];
    int tun_mtu;
    bool tun_strict_route;
    int dns_listen_port;
    bool allow_lan;
    bool disable_stats;
    bool sys_proxy_on_connect;
    char inbound_host[64];
    int mixed_port;
    char proxy_bypass[4096];
    char test_url[256];
    int test_conc;
    int test_timeout_ms;
    char sub_ua[128];
    bool sub_use_proxy;
    bool connected_snapshot;
    char proxy_addr[128];
    bool debug_core;

    /* Snapshots for Updater, Hotspot & Presets */
    QSettings settings_snap;
    bool is_admin_snap;
    QUpdateManifest update_manifest;
    QHotspotStatus hotspot_snap;

    struct QJobRequest *next;
} QJobRequest;

typedef struct QJobResult {
    QJobKind kind;
    uint64_t gen;
    bool ok;
    char error[1024];
    char arg1[512];
    char arg2[512];

    bool connected;
    QConnMode conn_mode;
    bool sys_proxy_active;
    bool core_alive;
    uint32_t core_pid;

    QGeoLocation geo_loc;

    QPbURLTestResp url_resp;
    QPbIPTestResp ip_resp;
    QPbSpeedTestResp speed_resp;
    QPbUpdateRuleSetsResp ruleset_resp;
    QPbResolveDomainsResp resolve_resp;
    QPbWgKeyPairResp wg_kp;
    QPbWarpRegisterResp warp_resp;
    QPbStatsResp stats_resp;
    QPbConnectionsResp conns_resp;

    QProfile *sub_profiles;
    int sub_profile_count;
    bool sub_has_info;
    int64_t sub_upload;
    int64_t sub_download;
    int64_t sub_total;
    int64_t sub_expire;
    char sub_title[128];

    QBatchTagTarget *targets;
    int target_count;

    QAppDiscoveryList discovered_apps;
    QUpdateCheckResult update_res;
    char downloaded_path[512];
    QHotspotCapability hotspot_cap;
    QHotspotStatus hotspot_st;
    char *preset_body;

    struct QJobResult *next;
} QJobResult;

typedef struct QBackend {
    QCoreManager *core;
    cui_app *app;
    HWND hwnd;
    QTray *tray;
    QAppState *st_ptr;
    char config_dir[512];
    char core_exe_path[512];

    CRITICAL_SECTION lock;
    HANDLE wake_event;
    HANDLE worker_thread;
    HANDLE background_thread, background_event;
    QJobRequest *background_head, *background_tail;
    bool stop_requested;

    QJobRequest *req_head;
    QJobRequest *req_tail;
    QJobResult *res_head;
    QJobResult *res_tail;

    int pending_interactive;
    bool poll_in_flight;

    double last_poll_dispatch;
    double next_poll_time;
    double last_sub_auto_check;
    double next_update_check;
    char update_notified_version[32];
    double last_resize_check;
    bool was_minimized;
    bool win_size_dirty;
    double win_resize_time;
    int last_win_w;
    int last_win_h;

    bool core_active_mode_valid;
    QConnMode active_conn_mode;

    bool tray_last_init;
    bool tray_last_connected;
    bool tray_last_busy;
    bool tray_last_error;
    bool tray_last_local_proxy;
    int tray_last_local_port;
    char tray_last_note[96];
    QConnMode tray_last_mode;
    char tray_last_profile[48];

    double last_ai_eval;
    double last_hotspot_poll;
    double last_hotspot_cap_refresh;
    QNavPage last_ui_page;
    int last_settings_subtab;
    HANDLE hotspot_thread;
    int titlebar_theme; /* -1 unknown, 0 light, 1 dark */
} QBackend;

static const char *qarch_mode_display_name(QConnMode mode) {
    switch (mode) {
    case QMODE_TUN: return "TUN";
    case QMODE_DNS: return "DNS";
    default:        return "Proxy";
    }
}

static const char *qarch_normalize_local_host(const char *host, bool allow_lan) {
    if (allow_lan || !host || !host[0] ||
        q_streq(host, "0.0.0.0") || q_streq(host, "::") || q_streq(host, "::0")) {
        return "127.0.0.1";
    }
    return host;
}

static void qarch_exe_dir(char *out_dir, size_t cap) {
    if (!out_dir || cap == 0) return;
    out_dir[0] = '\0';
    wchar_t wbuf[1024];
    DWORD n = GetModuleFileNameW(NULL, wbuf, 1024);
    if (n == 0 || n >= 1024) return;
    for (DWORD i = n; i > 0; i--) {
        if (wbuf[i - 1] == L'\\' || wbuf[i - 1] == L'/') {
            wbuf[i - 1] = L'\0';
            break;
        }
    }
    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, out_dir, (int)cap, NULL, NULL);
}

static float qwin_dpi_scale(HWND hwnd) {
    typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
    static PFN_GetDpiForWindow pGetDpiForWindow = NULL;
    static bool checked = false;
    if (!checked) {
        checked = true;
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        if (u32) {
            pGetDpiForWindow = (PFN_GetDpiForWindow)(void *)GetProcAddress(u32, "GetDpiForWindow");
        }
    }
    if (hwnd && pGetDpiForWindow) {
        UINT dpi = pGetDpiForWindow(hwnd);
        if (dpi >= 96) return (float)dpi / 96.0f;
    }
    HDC hdc = GetDC(hwnd);
    int lpx = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return lpx > 0 ? ((float)lpx / 96.0f) : 1.0f;
}

static void qwin_measure_outer_logical(HWND hwnd, int *out_w, int *out_h) {
    if (!hwnd || !out_w || !out_h) return;
    RECT ext = {0};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof(ext)))) {
        GetWindowRect(hwnd, &ext);
    }
    float s = qwin_dpi_scale(hwnd);
    if (s <= 0.1f) s = 1.0f;
    *out_w = (int)(((double)(ext.right - ext.left) / (double)s) + 0.5);
    *out_h = (int)(((double)(ext.bottom - ext.top) / (double)s) + 0.5);
}

static void qwin_apply_titlebar_theme(HWND hwnd, bool dark) {
    if (!hwnd) return;
    BOOL immersive = dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersive, sizeof immersive))) {
        DwmSetWindowAttribute(hwnd, 19, &immersive, sizeof immersive);
    }
    /* Explicit caption/text/border colors keep the frame aligned with the app theme
     * even when Windows is forcing a dark system theme or an accent-colored title bar. */
    COLORREF caption = dark ? RGB(0x14, 0x17, 0x35) : RGB(0xf3, 0xf8, 0xff);
    COLORREF text = dark ? RGB(0xe8, 0xee, 0xf4) : RGB(0x18, 0x1d, 0x23);
    COLORREF border = (COLORREF)0xFFFFFFFE; /* DWMWA_COLOR_NONE */
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof caption);
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &text, sizeof text);
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof border);
    /* Round the frame so the title bar and the inner client corners curve together. */
    int corner_pref = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner_pref, sizeof corner_pref);
}

static void window_action_cb(QAppState *st, bool close) {
    QBackend *be = st ? st->backend : NULL;
    if (!be || !be->hwnd) return;
    if (close) PostMessageW(be->hwnd, WM_CLOSE, 0, 0);
    else ShowWindow(be->hwnd, SW_MINIMIZE);
}

static bool qwin_apply_outer_logical(HWND hwnd, int target_w, int target_h) {
    if (!hwnd) return false;
    if(target_w<420) target_w=420;
    if(target_w>1180) target_w=1180;
    if(target_h<660) target_h=660;
    if(target_h>860) target_h=860;

    float s = qwin_dpi_scale(hwnd);
    if (s <= 0.1f) s = 1.0f;
    int phys_w = (int)((double)target_w * (double)s + 0.5);
    int phys_h = (int)((double)target_h * (double)s + 0.5);

    RECT wr = {0}, ext = {0};
    GetWindowRect(hwnd, &wr);
    int extra_w = 0, extra_h = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof(ext)))) {
        int wr_w = wr.right - wr.left;
        int wr_h = wr.bottom - wr.top;
        int ext_w = ext.right - ext.left;
        int ext_h = ext.bottom - ext.top;
        if (wr_w >= ext_w && wr_h >= ext_h) {
            extra_w = wr_w - ext_w;
            extra_h = wr_h - ext_h;
        }
    }
    return SetWindowPos(hwnd, NULL, 0, 0, phys_w + extra_w, phys_h + extra_h,
                        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

static void job_request_free(QJobRequest *r) {
    if (!r) return;
    free(r->config_json);
    free(r->xray_json);
    free(r->targets);
    free(r);
}

static void job_result_free(QJobResult *r) {
    if (!r) return;
    qpb_url_test_resp_free(&r->url_resp);
    qpb_ip_test_resp_free(&r->ip_resp);
    qpb_speed_test_resp_free(&r->speed_resp);
    qpb_update_rule_sets_resp_free(&r->ruleset_resp);
    qpb_resolve_domains_resp_free(&r->resolve_resp);
    qpb_wg_keypair_resp_free(&r->wg_kp);
    qpb_warp_register_resp_free(&r->warp_resp);
    qpb_stats_resp_free(&r->stats_resp);
    qpb_connections_resp_free(&r->conns_resp);
    for (int i = 0; i < r->sub_profile_count; i++) {
        qprofile_free(&r->sub_profiles[i]);
    }
    free(r->sub_profiles);
    free(r->targets);
    qapp_discovery_list_free(&r->discovered_apps);
    free(r->preset_body);
    free(r);
}

static void push_result(QBackend *be, QJobResult *res) {
    EnterCriticalSection(&be->lock);
    res->next = NULL;
    if (be->res_tail) be->res_tail->next = res;
    else be->res_head = res;
    be->res_tail = res;
    HWND w = be->hwnd;
    LeaveCriticalSection(&be->lock);
    if (w) PostMessageW(w, WM_NULL, 0, 0);
}

static QJobResult *pop_result(QBackend *be) {
    EnterCriticalSection(&be->lock);
    QJobResult *r = be->res_head;
    if (r) {
        be->res_head = r->next;
        if (!be->res_head) be->res_tail = NULL;
        r->next = NULL;
    }
    LeaveCriticalSection(&be->lock);
    return r;
}

static bool ensure_core_running(QBackend *be, bool debug, char *err, size_t cap) {
    if (qcore_is_alive(be->core)) return true;
    const char *exe = be->core_exe_path[0] ? be->core_exe_path : NULL;
    if (qcore_launch(be->core, exe, be->config_dir, debug, err, cap)) {
        const char *loaded = qcore_exe_path(be->core);
        if (loaded && loaded[0]) q_strlcpy(be->core_exe_path, loaded, sizeof(be->core_exe_path));
        return true;
    }
    return false;
}

static int parse_tag_index(const char *tag, const QBatchTagTarget *targets, int count) {
    if (!tag || !targets || count <= 0) return -1;
    for (int i = 0; i < count; i++) {
        if (q_streq(targets[i].tag, tag)) return i;
    }
    if (!targets[0].tag[0] && tag[0] == 'p' && tag[1] == '-') {
        int idx = atoi(tag + 2);
        if (idx >= 0 && idx < count) return idx;
    }
    return -1;
}

static void record_job_error(QJobResult *res, QCoreManager *core, const char *op, const char *raw_err, const char *fallback) {
    const char *msg = (raw_err && raw_err[0]) ? raw_err : (fallback ? fallback : "Unknown error");
    if (core) qcore_log(core, QLOG_ERROR, "[%s] %s", op ? op : "Core", msg);
    q_extract_core_error(msg, res->error, sizeof(res->error));
    if (!res->error[0]) q_strlcpy(res->error, msg, sizeof(res->error));
}

static void execute_job(QBackend *be, QJobRequest *req) {
    QJobResult *res = (QJobResult *)calloc(1, sizeof(QJobResult));
    if (!res) return;
    res->kind = req->kind;
    res->gen = req->gen;
    q_strlcpy(res->arg1, req->arg1, sizeof(res->arg1));
    q_strlcpy(res->arg2, req->arg2, sizeof(res->arg2));
    res->targets = req->targets;
    res->target_count = req->target_count;
    req->targets = NULL;
    req->target_count = 0;

    char err[2048] = "";

    switch (req->kind) {
    case QJOB_CONNECT: {
        res->conn_mode = req->conn_mode;

        /* Safe teardown of any previously active mode/proxy before activating next mode */
        qsys_clear_system_proxy(NULL, 0);
        if (qcore_is_alive(be->core)) {
            char stop_err[256] = "";
            qcore_rpc_stop(be->core, stop_err, sizeof(stop_err));
            if (be->core_active_mode_valid && be->active_conn_mode == QMODE_TUN) {
                Sleep(300); /* Allow Wintun adapter/routes to finish teardown */
            }
            be->core_active_mode_valid = false;
        }

        if (!req->config_json || !req->config_json[0]) {
            res->ok = false;
            record_job_error(res, be->core, "Connect", NULL, "Empty sing-box configuration generated");
            break;
        }

        if (req->conn_mode == QMODE_TUN && !qsys_is_elevated()) {
            res->ok = false;
            res->connected = false;
            record_job_error(res, be->core, "Connect",
                             "TUN Mode requires Administrator privileges. Click Elevate & Restart as Admin.",
                             "Administrator privileges required");
            break;
        }

        if (!ensure_core_running(be, req->debug_core, err, sizeof(err))) {
            res->ok = false;
            record_job_error(res, be->core, "Connect", err, "QarchCore.exe unavailable");
            break;
        }

        qcore_log(be->core, QLOG_INFO, "Starting sing-box (%s mode%s)",
                  qarch_mode_display_name(req->conn_mode),
                  req->need_xray ? " + Xray sidecar" : "");
        if (req->need_xray) {
            qcore_log(be->core, QLOG_INFO, "Xray DNS strategy=%s",
                      req->xray_dns_strategy[0] ? req->xray_dns_strategy : "UseIP");
        }

        char resolved_tun_cidr[64] = "";
        char *effective_cfg_json = NULL;
        const char *cfg_to_use = req->config_json;
        if (req->conn_mode == QMODE_TUN) {
            const char *pref_cidr = req->tun_cidr[0] ? req->tun_cidr : "172.29.10.1/30";
            char conflict_desc[192] = "";
            if (qsys_pick_available_tun_cidr(pref_cidr, NULL, resolved_tun_cidr, sizeof(resolved_tun_cidr),
                                             conflict_desc, sizeof(conflict_desc))) {
                if (!q_strieq(resolved_tun_cidr, pref_cidr)) {
                    qcore_log(be->core, QLOG_WARN,
                              "TUN CIDR '%s' conflicts with %s; using '%s' instead",
                              pref_cidr,
                              conflict_desc[0] ? conflict_desc : "an active Windows interface",
                              resolved_tun_cidr);
                    if (qconfig_override_tun_cidr(req->config_json, resolved_tun_cidr, &effective_cfg_json)) {
                        cfg_to_use = effective_cfg_json;
                    }
                }
            } else {
                q_strlcpy(resolved_tun_cidr, pref_cidr, sizeof(resolved_tun_cidr));
            }
        }
        const char *tun_arg = (req->conn_mode == QMODE_TUN) ? resolved_tun_cidr : "";

        bool started = qcore_rpc_start_ex(be->core, cfg_to_use, req->disable_stats,
                                          tun_arg, req->need_xray,
                                          req->xray_json ? req->xray_json : "",
                                          req->xray_dns_strategy,
                                          err, sizeof(err));
        if (!started && req->conn_mode == QMODE_TUN &&
            (q_contains_ci(err, "already exists") || q_contains_ci(err, "set ipv4 address"))) {
            qcore_log(be->core, QLOG_WARN,
                      "TUN interface IP setup hit conflict on '%s' (%s); retrying with fresh subnet",
                      resolved_tun_cidr, err);
            char retry_cidr[64] = "";
            char retry_conflict[192] = "";
            if (qsys_pick_available_tun_cidr(resolved_tun_cidr, resolved_tun_cidr, retry_cidr, sizeof(retry_cidr),
                                             retry_conflict, sizeof(retry_conflict)) &&
                !q_strieq(retry_cidr, resolved_tun_cidr)) {
                char *retry_json = NULL;
                if (qconfig_override_tun_cidr(req->config_json, retry_cidr, &retry_json)) {
                    free(effective_cfg_json);
                    effective_cfg_json = retry_json;
                    cfg_to_use = effective_cfg_json;
                }
                q_strlcpy(resolved_tun_cidr, retry_cidr, sizeof(resolved_tun_cidr));
                tun_arg = resolved_tun_cidr;
                Sleep(350);
                err[0] = '\0';
                started = qcore_rpc_start_ex(be->core, cfg_to_use, req->disable_stats,
                                             tun_arg, req->need_xray,
                                             req->xray_json ? req->xray_json : "",
                                             req->xray_dns_strategy,
                                             err, sizeof(err));
            }
        }
        free(effective_cfg_json);

        if (!started) {
            res->ok = false;
            res->connected = false;
            record_job_error(res, be->core, "Start", err, "Failed to start sing-box tunnel");
            break;
        }

        /* Verify real listener / Wintun / WinINet proxy activation before reporting connected */
        const char *local_host = qarch_normalize_local_host(req->inbound_host, req->allow_lan);
        int mport = req->mixed_port > 0 ? req->mixed_port : 2080;
        bool verified = qcore_is_alive(be->core);
        char verify_err[512] = "";
        if (!verified) {
            snprintf(verify_err, sizeof(verify_err), "QarchCore terminated immediately after tunnel start");
        }

        if (verified && req->conn_mode == QMODE_PROXY) {
            if (!qsys_is_tcp_port_listening(local_host, mport, 2000)) {
                verified = false;
                snprintf(verify_err, sizeof(verify_err),
                         "Proxy listener %s:%d did not open within 2.0s (check port conflict or firewall)",
                         local_host, mport);
            } else if (req->sys_proxy_on_connect) {
                char perr[256] = "";
                if (!qsys_set_system_proxy(local_host, mport, req->proxy_bypass, perr, sizeof(perr))) {
                    verified = false;
                    snprintf(verify_err, sizeof(verify_err),
                             "Failed to apply Windows system proxy (%s)", perr[0] ? perr : "WinINet error");
                } else if (!qsys_is_system_proxy_matching(local_host, mport)) {
                    verified = false;
                    snprintf(verify_err, sizeof(verify_err),
                             "Windows system proxy verification failed for %s:%d", local_host, mport);
                } else {
                    res->sys_proxy_active = true;
                    qcore_log(be->core, QLOG_INFO, "Proxy Mode verified: listening on %s:%d, Windows system proxy active",
                              local_host, mport);
                }
            } else {
                qsys_clear_qarch_system_proxy(local_host, mport, NULL, 0);
                res->sys_proxy_active = false;
                qcore_log(be->core, QLOG_INFO, "Proxy Mode verified: local mixed proxy listening on %s:%d (manual mode)",
                          local_host, mport);
            }
        } else if (verified && req->conn_mode == QMODE_TUN) {
            qsys_clear_qarch_system_proxy(local_host, mport, NULL, 0);
            bool tun_up = false;
            for (int a = 0; a < 25 && qcore_is_alive(be->core); a++) {
                if (qsys_is_tun_adapter_up("qarch-tun")) {
                    tun_up = true;
                    break;
                }
                Sleep(100);
            }
            if (!tun_up) {
                verified = false;
                snprintf(verify_err, sizeof(verify_err),
                         "TUN interface 'qarch-tun' did not come up within 2.5s (core alive=%s)",
                         qcore_is_alive(be->core) ? "yes" : "no");
            } else {
                res->sys_proxy_active = false;
                qcore_log(be->core, QLOG_INFO, "TUN Mode verified: adapter 'qarch-tun' is Up");
            }
        } else if (verified && req->conn_mode == QMODE_DNS) {
            qsys_clear_qarch_system_proxy(local_host, mport, NULL, 0);
            int dport = (req->dns_listen_port > 0 && req->dns_listen_port <= 65535) ? req->dns_listen_port : 1053;
            if (!qsys_is_tcp_port_listening(local_host, dport, 2000)) {
                verified = false;
                snprintf(verify_err, sizeof(verify_err),
                         "DNS listener %s:%d did not open within 2.0s (check port conflict or firewall)",
                         local_host, dport);
            } else {
                uint8_t rcode = 0xFF;
                if (qsys_probe_dns_udp(local_host, dport, "example.com", 1200, &rcode)) {
                    qcore_log(be->core, QLOG_INFO, "DNS Mode verified: %s:%d active (UDP DNS probe rcode=%u)",
                              local_host, dport, (unsigned)rcode);
                } else {
                    qcore_log(be->core, QLOG_WARN,
                              "DNS listener %s:%d bound, but UDP DNS query probe timed out (check upstream DNS/profile)",
                              local_host, dport);
                }
                res->sys_proxy_active = false;
            }
        }

        if (!verified) {
            qsys_clear_qarch_system_proxy(local_host, mport, NULL, 0);
            if (qcore_is_alive(be->core)) {
                qcore_rpc_stop(be->core, NULL, 0);
                if (req->conn_mode == QMODE_TUN) Sleep(250);
            }
            be->core_active_mode_valid = false;
            res->ok = false;
            res->connected = false;
            res->sys_proxy_active = qsys_is_system_proxy_active();
            record_job_error(res, be->core, "Verify", verify_err, "Tunnel failed verification checks");
        } else {
            be->core_active_mode_valid = true;
            be->active_conn_mode = req->conn_mode;
            res->ok = true;
            res->connected = true;
        }
        break;
    }

    case QJOB_LOCAL_PROXY_START: {
        res->conn_mode = QMODE_PROXY;
        res->connected = false;
        const char *local_host = qarch_normalize_local_host(req->inbound_host, req->allow_lan);
        int mport = req->mixed_port > 0 ? req->mixed_port : 2080;

        qsys_clear_qarch_system_proxy(local_host, mport, NULL, 0);
        res->sys_proxy_active = qsys_is_system_proxy_active();
        if (qcore_is_alive(be->core) && be->core_active_mode_valid) {
            char stop_err[256] = "";
            qcore_rpc_stop(be->core, stop_err, sizeof(stop_err));
            if (be->active_conn_mode == QMODE_TUN) {
                Sleep(300);
            }
            be->core_active_mode_valid = false;
        }

        if (!req->config_json || !req->config_json[0]) {
            res->ok = false;
            record_job_error(res, be->core, "LocalProxy", NULL, "Empty local proxy configuration generated");
            break;
        }
        if (!ensure_core_running(be, req->debug_core, err, sizeof(err))) {
            res->ok = false;
            record_job_error(res, be->core, "LocalProxy", err, "QarchCore.exe unavailable");
            break;
        }

        bool started = qcore_rpc_start_ex(be->core, req->config_json, req->disable_stats,
                                          "", req->need_xray,
                                          req->xray_json ? req->xray_json : "",
                                          req->xray_dns_strategy,
                                          err, sizeof(err));
        if (!started) {
            res->ok = false;
            record_job_error(res, be->core, "LocalProxy", err, "Failed to start local HTTP/SOCKS listener");
            break;
        }

        bool verified = qcore_is_alive(be->core) && qsys_is_tcp_port_listening(local_host, mport, 2000);
        if (!verified) {
            if (qcore_is_alive(be->core)) qcore_rpc_stop(be->core, NULL, 0);
            be->core_active_mode_valid = false;
            res->ok = false;
            char verr[256];
            snprintf(verr, sizeof(verr), "Local HTTP/SOCKS listener %s:%d failed to bind", local_host, mport);
            record_job_error(res, be->core, "LocalProxy", verr, verr);
            break;
        }

        be->core_active_mode_valid = true;
        be->active_conn_mode = QMODE_PROXY;
        res->ok = true;
        q_strlcpy(res->arg2, local_host, sizeof(res->arg2));
        qcore_log(be->core, QLOG_INFO, "Standby local HTTP/SOCKS proxy listening on %s:%d (NekoRay mode)", local_host, mport);
        break;
    }

    case QJOB_LOCAL_PROXY_STOP: {
        if (q_streq(req->arg1, "__core_exit__")) {
            const char *host = qarch_normalize_local_host(req->inbound_host, req->allow_lan);
            res->ok = qsys_clear_qarch_system_proxy(host, req->mixed_port, res->error, sizeof(res->error));
            res->sys_proxy_active = qsys_is_system_proxy_active();
            break;
        }
        res->conn_mode = QMODE_PROXY;
        res->connected = false;
        if (qcore_is_alive(be->core) && be->core_active_mode_valid) {
            qcore_rpc_stop(be->core, err, sizeof(err));
        }
        be->core_active_mode_valid = false;
        res->sys_proxy_active = qsys_is_system_proxy_active();
        res->ok = true;
        break;
    }

    case QJOB_DISCONNECT: {
        const char *disc_host = qarch_normalize_local_host(req->inbound_host, req->allow_lan);
        int disc_port = req->mixed_port > 0 ? req->mixed_port : 2080;
        if (q_streq(req->arg1, "close_conns_all")) {
            if (!qcore_is_alive(be->core)) {
                res->ok = false;
                record_job_error(res, be->core, "CloseConns", NULL, "Core is not running");
                break;
            }
            QPbConnectionsResp cur;
            memset(&cur, 0, sizeof(cur));
            if (qcore_rpc_query_connections(be->core, &cur, err, sizeof(err)) && cur.active_count > 0) {
                const char **ids = (const char **)calloc((size_t)cur.active_count, sizeof(const char *));
                if (ids) {
                    int n = 0;
                    for (int i = 0; i < cur.active_count; i++) {
                        if (cur.active[i].id && cur.active[i].id[0]) ids[n++] = cur.active[i].id;
                    }
                    if (n > 0) {
                        QPbCloseConnectionsResp cresp;
                        memset(&cresp, 0, sizeof(cresp));
                        qcore_rpc_close_connections(be->core, ids, n, &cresp, err, sizeof(err));
                        qpb_close_connections_resp_free(&cresp);
                    }
                    free(ids);
                }
            }
            qpb_connections_resp_free(&cur);
            res->ok = qcore_rpc_query_connections(be->core, &res->conns_resp, err, sizeof(err));
            if (!res->ok) record_job_error(res, be->core, "CloseConns", err, "Failed querying connections");
        } else if (q_streq(req->arg1, "__restart_core__")) {
            qsys_clear_qarch_system_proxy(disc_host, disc_port, NULL, 0);
            res->sys_proxy_active = qsys_is_system_proxy_active();
            qcore_shutdown(be->core);
            be->core_active_mode_valid = false;
            Sleep(250);
            res->ok = ensure_core_running(be, req->debug_core, err, sizeof(err));
            if (!res->ok) record_job_error(res, be->core, "RestartCore", err, "Failed to relaunch QarchCore.exe");
            res->connected = false;
        } else {
            char perr[256] = "";
            qsys_clear_qarch_system_proxy(disc_host, disc_port, perr, sizeof(perr));
            res->sys_proxy_active = qsys_is_system_proxy_active();
            if (qcore_is_alive(be->core)) {
                res->ok = qcore_rpc_stop(be->core, err, sizeof(err));
                if (!res->ok) {
                    record_job_error(res, be->core, "Stop", err, "Stop failed");
                    qcore_shutdown(be->core);
                }
                if (be->core_active_mode_valid && be->active_conn_mode == QMODE_TUN) {
                    Sleep(200);
                }
            } else {
                res->ok = true;
            }
            be->core_active_mode_valid = false;
            res->connected = false;
        }
        break;
    }

    case QJOB_CHECK_CONFIG: {
        if (!ensure_core_running(be, req->debug_core, err, sizeof(err))) {
            res->ok = false;
            record_job_error(res, be->core, "CheckConfig", err, "Core unavailable");
            break;
        }
        res->ok = qcore_rpc_check_config_ex(be->core,
                                            req->config_json ? req->config_json : "{}",
                                            req->need_xray,
                                            req->xray_json ? req->xray_json : "",
                                            req->xray_dns_strategy,
                                            err, sizeof(err));
        if (!res->ok) record_job_error(res, be->core, "CheckConfig", err, "Validation failed");
        break;
    }

    case QJOB_URL_TEST:
    case QJOB_IP_TEST:
    case QJOB_SPEED_TEST: {
        if (!ensure_core_running(be, req->debug_core, err, sizeof(err))) {
            res->ok = false;
            record_job_error(res, be->core, "Probe", err, "Core unavailable");
            break;
        }
        const char **tags = NULL;
        int n = res->target_count;
        if (n > 0) {
            tags = (const char **)calloc((size_t)n, sizeof(const char *));
            for (int i = 0; i < n; i++) tags[i] = res->targets[i].tag;
        }
        if (req->kind == QJOB_URL_TEST) {
            res->ok = qcore_rpc_test_ex(be->core, req->config_json, tags, n, false,
                                        req->test_url, false, req->test_conc, req->test_timeout_ms,
                                        req->need_xray, req->xray_json ? req->xray_json : "", req->xray_dns_strategy,
                                        &res->url_resp, err, sizeof(err));
        } else if (req->kind == QJOB_IP_TEST) {
            res->ok = qcore_rpc_ip_test_ex(be->core, req->config_json, tags, n, false,
                                           req->test_conc, req->test_timeout_ms,
                                           req->need_xray, req->xray_json ? req->xray_json : "", req->xray_dns_strategy,
                                           &res->ip_resp, err, sizeof(err));
        } else {
            int32_t st_to = req->test_timeout_ms > 0 ? req->test_timeout_ms * 3 : 15000;
            res->ok = qcore_rpc_speed_test_ex(be->core, req->config_json, tags, n, false, false,
                                              true, true, true, "", st_to, false, 1,
                                              req->need_xray, req->xray_json ? req->xray_json : "", req->xray_dns_strategy,
                                              &res->speed_resp, err, sizeof(err));
        }
        free(tags);
        if (!res->ok) record_job_error(res, be->core, "Probe", err, "Benchmark RPC failed");
        break;
    }

    case QJOB_SYNC_SUBSCRIPTION: {
        QHttpResponse http;
        memset(&http, 0, sizeof(http));
        const char *proxy = (req->sub_use_proxy && req->connected_snapshot && req->proxy_addr[0])
                                ? req->proxy_addr : NULL;
        if (!qsys_http_get(req->arg2, req->sub_ua[0] ? req->sub_ua : "QarchDesktop/1.0",
                           proxy, 15000, &http, err, sizeof(err))) {
            res->ok = false;
            record_job_error(res, be->core, "SubSync", err, "Subscription download failed");
            qsys_http_response_free(&http);
            break;
        }
        if (http.status_code < 200 || http.status_code >= 300) {
            res->ok = false;
            snprintf(err, sizeof(err), "HTTP %d fetching subscription", http.status_code);
            record_job_error(res, be->core, "SubSync", err, "HTTP error");
            qsys_http_response_free(&http);
            break;
        }
        int parsed = qlink_parse_batch(http.body ? http.body : "", req->arg1,
                                       &res->sub_profiles, &res->sub_profile_count,
                                       err, sizeof(err));
        if (parsed <= 0 && res->sub_profile_count == 0) {
            res->ok = false;
            record_job_error(res, be->core, "SubParse", err, "No valid server profiles in subscription response");
        } else {
            res->ok = true;
            res->sub_has_info = http.has_sub_info;
            res->sub_upload = http.sub_upload;
            res->sub_download = http.sub_download;
            res->sub_total = http.sub_total;
            res->sub_expire = http.sub_expire;
            if (http.profile_title) q_strlcpy(res->sub_title, http.profile_title, sizeof(res->sub_title));
        }
        qsys_http_response_free(&http);
        break;
    }

    case QJOB_WARP_REGISTER: {
        if (!ensure_core_running(be, req->debug_core, err, sizeof(err))) {
            res->ok = false;
            record_job_error(res, be->core, "WARP", err, "Core unavailable");
            break;
        }
        if (q_streq(req->arg1, "keypair_only")) {
            res->ok = qcore_rpc_gen_wg_keypair(be->core, &res->wg_kp, err, sizeof(err));
            if (res->ok && res->wg_kp.error && res->wg_kp.error[0]) {
                res->ok = false;
                record_job_error(res, be->core, "WGKeyPair", res->wg_kp.error, "Keygen failed");
            }
        } else {
            const char *proxy = (req->connected_snapshot && req->proxy_addr[0]) ? req->proxy_addr : "";
            res->ok = qcore_rpc_warp_register(be->core, "wg", proxy, NULL, 0, &res->warp_resp, err, sizeof(err));
            if (res->ok && res->warp_resp.error && res->warp_resp.error[0]) {
                res->ok = false;
                record_job_error(res, be->core, "WARP", res->warp_resp.error, "Registration failed");
            }
        }
        if (!res->ok && !res->error[0]) record_job_error(res, be->core, "WARP", err, "WARP failed");
        break;
    }

    case QJOB_UPDATE_RULESETS: {
        if (!ensure_core_running(be, req->debug_core, err, sizeof(err))) {
            res->ok = false;
            record_job_error(res, be->core, "RuleSets", err, "Core unavailable");
            break;
        }
        res->ok = qcore_rpc_update_rule_sets(be->core, &res->ruleset_resp, err, sizeof(err));
        if (res->ok && res->ruleset_resp.error && res->ruleset_resp.error[0]) {
            res->ok = false;
            record_job_error(res, be->core, "RuleSets", res->ruleset_resp.error, "Update failed");
        }
        if (!res->ok && !res->error[0]) record_job_error(res, be->core, "RuleSets", err, "Rule-set update failed");
        break;
    }

    case QJOB_RESOLVE_DOMAINS: {
        if (!ensure_core_running(be, req->debug_core, err, sizeof(err))) {
            res->ok = false;
            record_job_error(res, be->core, "Resolve", err, "Core unavailable");
            break;
        }
        char *copy = q_strdup(req->arg1);
        const char *doms[32];
        int dcnt = 0;
        if (copy) {
            char *p = copy;
            while (*p && dcnt < 32) {
                while (*p == ',' || *p == ' ' || *p == '\t' || *p == ';') p++;
                if (!*p) break;
                char *start = p;
                while (*p && *p != ',' && *p != ' ' && *p != '\t' && *p != ';') p++;
                if (*p) *p++ = '\0';
                if (start[0]) doms[dcnt++] = start;
            }
        }
        if (dcnt == 0) {
            res->ok = false;
            q_strlcpy(res->error, "Enter one or more domain names", sizeof(res->error));
        } else {
            res->ok = qcore_rpc_resolve_domains(be->core, doms, dcnt,
                                                req->config_json ? req->config_json : "",
                                                &res->resolve_resp, err, sizeof(err));
            if (!res->ok) record_job_error(res, be->core, "Resolve", err, "ResolveDomains RPC failed");
        }
        free(copy);
        break;
    }

    case QJOB_POLL_LIVE: {
        if (qcore_is_alive(be->core)) {
            bool s_ok = qcore_rpc_query_stats(be->core, &res->stats_resp, err, sizeof(err));
            bool c_ok = qcore_rpc_query_connections(be->core, &res->conns_resp, err, sizeof(err));
            res->ok = s_ok || c_ok;
        } else {
            res->ok = false;
        }
        break;
    }

    case QJOB_GEO_LOOKUP: {
        const char *proxy = req->arg2[0] ? req->arg2 : NULL;
        res->ok = qgeo_fetch_public_location(proxy, &res->geo_loc);
        if (!res->ok && res->geo_loc.error[0]) {
            q_strlcpy(res->error, res->geo_loc.error, sizeof(res->error));
        }
        break;
    }

    case QJOB_DISCOVER_APPS: {
        res->ok = qapp_discover_windows_apps(&res->discovered_apps, true);
        if (!res->ok) q_strlcpy(res->error, "Failed to enumerate Windows applications", sizeof(res->error));
        break;
    }

    case QJOB_CHECK_UPDATES: {
        bool force = q_streq(req->arg1, "force");
        const char *proxy = (req->connected_snapshot && req->conn_mode == QMODE_PROXY && req->proxy_addr[0])
                                ? req->proxy_addr : NULL;
        res->ok = qupdate_check_now(&req->settings_snap, proxy, force, &res->update_res);
        if (!res->ok && res->update_res.error[0]) {
            q_strlcpy(res->error, res->update_res.error, sizeof(res->error));
        }
        break;
    }

    case QJOB_DOWNLOAD_UPDATE: {
        const char *proxy = (req->connected_snapshot && req->conn_mode == QMODE_PROXY && req->proxy_addr[0])
                                ? req->proxy_addr : NULL;
        res->ok = qupdate_download_and_verify(&req->update_manifest, proxy,
                                              res->downloaded_path, sizeof(res->downloaded_path),
                                              res->error, sizeof(res->error));
        break;
    }

    case QJOB_HOTSPOT_START: {
        res->hotspot_st = req->hotspot_snap;
        res->ok = qhotspot_start(&req->settings_snap, req->connected_snapshot, req->is_admin_snap, &res->hotspot_st);
        qhotspot_probe_capability(&res->hotspot_cap, req->is_admin_snap);
        if (!res->ok) q_strlcpy(res->error, res->hotspot_st.last_error, sizeof(res->error));
        break;
    }

    case QJOB_HOTSPOT_STOP: {
        res->hotspot_st = req->hotspot_snap;
        res->ok = qhotspot_stop(&res->hotspot_st);
        qhotspot_probe_capability(&res->hotspot_cap, req->is_admin_snap);
        if (!res->ok) q_strlcpy(res->error, res->hotspot_st.last_error, sizeof(res->error));
        break;
    }

    case QJOB_HOTSPOT_REFRESH: {
        /* Never probe WLAN/icssvc from the shared worker: those calls can block for
         * seconds and starve connect/disconnect jobs. UI refreshes the cheap TUN bit. */
        res->hotspot_st = req->hotspot_snap;
        res->ok = qhotspot_refresh_status(&res->hotspot_st);
        break;
    }

    case QJOB_FETCH_IR_PRESET: {
        if (!req->arg1[0]) {
            res->ok = false;
            q_strlcpy(res->error, "Iran bypass preset source URL is not configured.", sizeof(res->error));
            break;
        }
        QHttpResponse http;
        memset(&http, 0, sizeof(http));
        const char *proxy = (req->connected_snapshot && req->conn_mode == QMODE_PROXY && req->proxy_addr[0])
                                ? req->proxy_addr : NULL;
        if (!qsys_http_get(req->arg1, "QarchDesktop/1.0", proxy, 15000, &http, err, sizeof(err))) {
            res->ok = false;
            q_strlcpy(res->error, err[0] ? err : "HTTP fetch failed", sizeof(res->error));
            qsys_http_response_free(&http);
            break;
        }
        if (http.status_code < 200 || http.status_code >= 300 || !http.body) {
            res->ok = false;
            snprintf(res->error, sizeof(res->error), "HTTP %d fetching preset list", http.status_code);
            qsys_http_response_free(&http);
            break;
        }
        res->preset_body = q_strdup(http.body);
        res->ok = (res->preset_body != NULL);
        qsys_http_response_free(&http);
        break;
    }

    default:
        res->ok = false;
        break;
    }

    res->core_alive = qcore_is_alive(be->core);
    res->core_pid = qcore_pid(be->core);
    push_result(be, res);
}

static DWORD WINAPI background_proc(LPVOID param) {
    QBackend *be = param;
    for (;;) {
        WaitForSingleObject(be->background_event, INFINITE);
        for (;;) {
            EnterCriticalSection(&be->lock);
            if (be->stop_requested) {
                LeaveCriticalSection(&be->lock);
                return 0;
            }
            QJobRequest *req = be->background_head;
            if (req && !(be->background_head = req->next)) be->background_tail = NULL;
            LeaveCriticalSection(&be->lock);
            if (!req) break;
            req->next = NULL;
            execute_job(be, req);
            job_request_free(req);
        }
    }
}

static void stop_workers(QBackend *be) {
    SetEvent(be->wake_event);
    if (be->background_event) SetEvent(be->background_event);
    HANDLE threads[] = {be->worker_thread, be->background_thread};
    for (int i = 0; i < 2; i++) if (threads[i]) {
        WaitForSingleObject(threads[i], INFINITE);
        CloseHandle(threads[i]);
    }
    if (be->background_event) CloseHandle(be->background_event);
    while (be->background_head) {
        QJobRequest *r = be->background_head;
        be->background_head = r->next;
        job_request_free(r);
    }
}

static DWORD WINAPI worker_proc(LPVOID param) {
    QBackend *be = (QBackend *)param;
    for (;;) {
        WaitForSingleObject(be->wake_event, INFINITE);
        for (;;) {
            EnterCriticalSection(&be->lock);
            if (be->stop_requested) {
                LeaveCriticalSection(&be->lock);
                return 0;
            }
            QJobRequest *req = be->req_head;
            if (req) {
                be->req_head = req->next;
                if (!be->req_head) be->req_tail = NULL;
                req->next = NULL;
            }
            LeaveCriticalSection(&be->lock);
            if (!req) break;
            execute_job(be, req);
            job_request_free(req);
        }
        EnterCriticalSection(&be->lock);
        bool stop = be->stop_requested;
        LeaveCriticalSection(&be->lock);
        if (stop) break;
    }
    return 0;
}

static void build_effective_proxy_bypass(const QAppData *app, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!app) {
        qsys_normalize_wininet_proxy_bypass(NULL, out, cap);
        return;
    }
    QBuf b;
    qbuf_init(&b);
    if (app->settings.proxy_bypass[0]) {
        qbuf_append_cstr(&b, app->settings.proxy_bypass);
    } else {
        qbuf_append_cstr(&b, "<local>;localhost;127.*;10.*;172.16.*;172.17.*;172.18.*;172.19.*;172.20.*;172.21.*;172.22.*;172.23.*;172.24.*;172.25.*;172.26.*;172.27.*;172.28.*;172.29.*;172.30.*;172.31.*;192.168.*;[::1]");
    }
    if (app->dns.routing_mode == QROUTE_RULE) {
        if (app->split.enabled && app->split.mode == QSPLIT_EXCLUSIVE) {
            for (int i = 0; i < app->split_dest_count; i++) {
                const QSplitDestRule *dr = &app->split_dests[i];
                if (!dr->enabled || !dr->value[0]) continue;
                qbuf_appendf(&b, ";%s", dr->value);
                if (dr->kind == QDEST_DOMAIN && strncmp(dr->value, "*.", 2) != 0 && !q_strieq(dr->value, "localhost")) {
                    qbuf_appendf(&b, ";*.%s", dr->value);
                }
            }
        }
    }
    if (app->dns.routing_mode != QROUTE_DIRECT && app->dns.bypass_ips[0]) {
        qbuf_appendf(&b, ";%s", app->dns.bypass_ips);
    }
    qsys_normalize_wininet_proxy_bypass(b.data ? b.data : "", out, cap);
    qbuf_free(&b);
}

typedef struct QHotspotThreadArg {
    QBackend *be;
    QJobRequest *req;
} QHotspotThreadArg;

static DWORD WINAPI hotspot_worker_proc(LPVOID param) {
    QHotspotThreadArg *arg = (QHotspotThreadArg *)param;
    if (arg && arg->be && arg->req) {
        QBackend *be = arg->be;
        QJobRequest *req = arg->req;
        QJobResult *res = (QJobResult *)calloc(1, sizeof(QJobResult));
        if (res) {
            res->kind = req->kind;
            res->hotspot_st = req->hotspot_snap;
            if (req->kind == QJOB_HOTSPOT_START) {
                res->ok = qhotspot_start(&req->settings_snap, req->connected_snapshot,
                                         req->is_admin_snap, &res->hotspot_st);
                qhotspot_probe_capability(&res->hotspot_cap, req->is_admin_snap);
                if (!res->ok) q_strlcpy(res->error, res->hotspot_st.last_error, sizeof(res->error));
            } else if (req->kind == QJOB_HOTSPOT_STOP) {
                res->ok = qhotspot_stop(&res->hotspot_st);
                qhotspot_probe_capability(&res->hotspot_cap, req->is_admin_snap);
                if (!res->ok) q_strlcpy(res->error, res->hotspot_st.last_error, sizeof(res->error));
            }
            push_result(be, res);
        }
        job_request_free(req);
    }
    free(arg);
    return 0;
}

static void dispatch_job_cb(
    QAppState *st,
    QJobKind kind,
    const char *arg_str,
    const char *arg_str2,
    const QBatchTagTarget *targets,
    int target_count)
{
    if (!st || !st->backend) return;
    QBackend *be = (QBackend *)st->backend;

    if(st->hotspot_busy && (kind==QJOB_CONNECT || kind==QJOB_DISCONNECT)) {
        qstate_push_toast(st,CUI_TONE_INFO,"Wi-Fi sharing is being configured","Wait for the Wi-Fi operation to finish.");
        return;
    }
    if ((kind == QJOB_HOTSPOT_START || kind == QJOB_HOTSPOT_STOP) && st->hotspot_busy) {
        return;
    }

    if(kind==QJOB_HOTSPOT_START && !st->hotspot_st.active && !q_streq(arg_str,"__tunnel_ready__")) {
        char error[256]="";
        if(st->busy || !qhotspot_validate_config(st->data.settings.hotspot_ssid,st->data.settings.hotspot_password,error,sizeof(error))) {
            qstate_push_toast(st,CUI_TONE_WARNING,"Hotspot not ready",st->busy ? "Wait for the current operation to finish." : error);
            return;
        }
        if(!qappdata_find_profile(&st->data,st->data.settings.active_profile_id)) {
            qstate_push_toast(st,CUI_TONE_INFO,"Choose a server first","Select a server in Profiles, then start Wi-Fi sharing.");
            return;
        }
        st->hotspot_start_pending=true;
        st->data.settings.hotspot_fail_closed=true;
        qsettings_set_conn_mode(&st->data.settings,&st->data.dns,QMODE_TUN);
        qstate_sync_settings_mirrors(st);
        dispatch_job_cb(st,QJOB_CONNECT,st->data.settings.active_profile_id,NULL,NULL,0);
        if(!st->busy) st->hotspot_start_pending=false;
        return;
    }
    if(kind==QJOB_CONNECT && st->hotspot_st.active) {
        qsettings_set_conn_mode(&st->data.settings,&st->data.dns,QMODE_TUN);
        qstate_sync_settings_mirrors(st);
    }
    if((kind==QJOB_CONNECT || kind==QJOB_DISCONNECT) && st->hotspot_st.active) {
        char guard_error[256]="";
        if(!qhotspot_set_fail_closed_block(true,st->is_admin,guard_error,sizeof(guard_error))) {
            qstate_push_toast(st,CUI_TONE_DANGER,"Could not protect Wi-Fi clients",guard_error);
            return;
        }
    }

    if (kind == QJOB_POLL_LIVE) {
        EnterCriticalSection(&be->lock);
        bool skip = be->poll_in_flight;
        if (!skip) be->poll_in_flight = true;
        LeaveCriticalSection(&be->lock);
        if (skip) return;
    }

    QJobRequest *req = (QJobRequest *)calloc(1, sizeof(QJobRequest));
    if (!req) {
        if (kind == QJOB_POLL_LIVE) {
            EnterCriticalSection(&be->lock);
            be->poll_in_flight = false;
            LeaveCriticalSection(&be->lock);
        }
        return;
    }

    req->kind = kind;
    if (arg_str) q_strlcpy(req->arg1, arg_str, sizeof(req->arg1));
    if (arg_str2) q_strlcpy(req->arg2, arg_str2, sizeof(req->arg2));

    req->conn_mode = st->data.settings.conn_mode;
    req->tun_enabled = (st->data.settings.conn_mode == QMODE_TUN);
    q_strlcpy(req->tun_cidr, st->data.settings.tun_ipv4_cidr, sizeof(req->tun_cidr));
    req->tun_mtu = st->data.settings.tun_mtu > 0 ? st->data.settings.tun_mtu : 1400;
    req->tun_strict_route = st->data.settings.tun_strict_route;
    req->dns_listen_port = (st->data.settings.dns_listen_port > 0 && st->data.settings.dns_listen_port <= 65535)
                               ? st->data.settings.dns_listen_port : 1053;
    req->allow_lan = st->data.settings.allow_lan;
    req->disable_stats = !st->data.settings.enable_stats;
    req->sys_proxy_on_connect = (req->conn_mode == QMODE_PROXY) && st->data.settings.system_proxy_on_connect;
    q_strlcpy(req->inbound_host, st->data.settings.inbound_host, sizeof(req->inbound_host));
    req->mixed_port = st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080;
    update_emergency_proxy_target(qarch_normalize_local_host(req->inbound_host, req->allow_lan), req->mixed_port);
    if (kind == QJOB_CONNECT && req->conn_mode == QMODE_PROXY) {
        build_effective_proxy_bypass(&st->data, req->proxy_bypass, sizeof(req->proxy_bypass));
    } else {
        q_strlcpy(req->proxy_bypass, st->data.settings.proxy_bypass, sizeof(req->proxy_bypass));
    }
    q_strlcpy(req->test_url, st->data.settings.test_url, sizeof(req->test_url));
    req->test_conc = st->data.settings.test_concurrency;
    req->test_timeout_ms = st->data.settings.test_timeout_ms;
    req->sub_use_proxy = st->data.settings.sub_use_proxy;
    req->connected_snapshot = st->connected;
    req->debug_core = st->data.settings.debug_core;
    snprintf(req->proxy_addr, sizeof(req->proxy_addr), "%s:%d",
             qarch_normalize_local_host(st->data.settings.inbound_host, st->data.settings.allow_lan),
             st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080);

    if (kind == QJOB_SYNC_SUBSCRIPTION && arg_str) {
        const QGroup *g = qappdata_find_group(&st->data, arg_str);
        if (g && g->user_agent[0]) q_strlcpy(req->sub_ua, g->user_agent, sizeof(req->sub_ua));
    }

    if (targets && target_count > 0) {
        req->targets = (QBatchTagTarget *)calloc((size_t)target_count, sizeof(QBatchTagTarget));
        if (req->targets) {
            memcpy(req->targets, targets, (size_t)target_count * sizeof(QBatchTagTarget));
            req->target_count = target_count;
        }
    }

    char cfg_err[512] = "";
    if (kind == QJOB_CONNECT) {
        const QProfile *act = qappdata_find_profile(&st->data, arg_str ? arg_str : st->data.settings.active_profile_id);
        if (!act) {
            job_request_free(req);
            qstate_push_toast(st, CUI_TONE_WARNING, "No profile selected", "Select or import a server first.");
            return;
        }
        q_strlcpy(req->arg1, act->id, sizeof(req->arg1));
        QAppData eff_app = st->data;
        if (req->conn_mode == QMODE_TUN && (st->hotspot_st.active || st->hotspot_start_pending)) {
            if (eff_app.settings.tun_mtu <= 0 || eff_app.settings.tun_mtu > 1500) {
                eff_app.settings.tun_mtu = 1500;
            }
            eff_app.settings.tun_strict_route = false;
            eff_app.dns.routing_mode=QROUTE_GLOBAL;
            eff_app.dns.bypass_apps[0]=0;
            eff_app.split.enabled=false;
            req->tun_mtu = eff_app.settings.tun_mtu;
            req->tun_strict_route = false;
        }
        QGeneratedConfig gen;
        memset(&gen, 0, sizeof(gen));
        if (!qconfig_build_run_ex(&eff_app, act, false, &gen, cfg_err, sizeof(cfg_err))) {
            qconfig_generated_free(&gen);
            job_request_free(req);
            qstate_push_toast(st, CUI_TONE_DANGER, "Config build failed", cfg_err);
            return;
        }
        req->config_json = gen.core_json;
        req->xray_json = gen.xray_json;
        req->need_xray = gen.need_xray;
        q_strlcpy(req->xray_dns_strategy, gen.xray_dns_strategy, sizeof(req->xray_dns_strategy));
        snprintf(st->busy_label, sizeof(st->busy_label), "Connecting %s%s...",
                 qarch_mode_display_name(req->conn_mode),
                 req->need_xray ? " (+ Xray)" : "");
    } else if (kind == QJOB_LOCAL_PROXY_START) {
        if (!st->data.settings.auto_local_proxy || st->connected) {
            job_request_free(req);
            return;
        }
        const QProfile *act = qappdata_find_profile(&st->data, (arg_str && arg_str[0]) ? arg_str : st->data.settings.active_profile_id);
        if (!act) {
            job_request_free(req);
            return;
        }
        q_strlcpy(req->arg1, act->id, sizeof(req->arg1));
        req->conn_mode = QMODE_PROXY;
        req->tun_enabled = false;
        req->sys_proxy_on_connect = false;
        QGeneratedConfig gen;
        memset(&gen, 0, sizeof(gen));
        if (!qconfig_build_run_mode_ex(&st->data, act, QMODE_PROXY, false, &gen, cfg_err, sizeof(cfg_err))) {
            qconfig_generated_free(&gen);
            job_request_free(req);
            st->local_proxy_active = false;
            st->local_proxy_has_error = true;
            q_strlcpy(st->local_proxy_error, cfg_err[0] ? cfg_err : "Config build failed", sizeof(st->local_proxy_error));
            return;
        }
        req->config_json = gen.core_json;
        req->xray_json = gen.xray_json;
        req->need_xray = gen.need_xray;
        q_strlcpy(req->xray_dns_strategy, gen.xray_dns_strategy, sizeof(req->xray_dns_strategy));
    } else if (kind == QJOB_LOCAL_PROXY_STOP) {
        req->conn_mode = QMODE_PROXY;
        req->tun_enabled = false;
        req->sys_proxy_on_connect = false;
    } else if (kind == QJOB_CHECK_CONFIG) {
        if (q_streq(arg_str, "__live__")) {
            const QProfile *act = qappdata_find_profile(&st->data, st->data.settings.active_profile_id);
            if (!act && st->selected_profile_id[0]) act = qappdata_find_profile(&st->data, st->selected_profile_id);
            if (!act && st->data.profile_count > 0) act = &st->data.profiles[0];
            if (!act) {
                job_request_free(req);
                qstate_push_toast(st, CUI_TONE_WARNING, "No profile selected", "Add or select a server profile first.");
                return;
            }
            QGeneratedConfig gen;
            memset(&gen, 0, sizeof(gen));
            if (!qconfig_build_run_ex(&st->data, act, true, &gen, cfg_err, sizeof(cfg_err))) {
                qconfig_generated_free(&gen);
                job_request_free(req);
                qstate_push_toast(st, CUI_TONE_DANGER, "Config build failed", cfg_err);
                return;
            }
            req->config_json = gen.core_json;
            req->xray_json = gen.xray_json;
            req->need_xray = gen.need_xray;
            q_strlcpy(req->xray_dns_strategy, gen.xray_dns_strategy, sizeof(req->xray_dns_strategy));
        } else if (arg_str && arg_str[0]) {
            req->config_json = q_strdup(arg_str);
        }
        q_strlcpy(st->busy_label, "Validating config...", sizeof(st->busy_label));
    } else if (kind == QJOB_URL_TEST || kind == QJOB_IP_TEST || kind == QJOB_SPEED_TEST) {
        if (req->target_count > 0) {
            const QProfile **ptrs = (const QProfile **)calloc((size_t)req->target_count, sizeof(const QProfile *));
            int valid_cnt = 0;
            QBatchTagTarget *packed = (QBatchTagTarget *)calloc((size_t)req->target_count, sizeof(QBatchTagTarget));
            if (ptrs && packed) {
                for (int i = 0; i < req->target_count; i++) {
                    const QProfile *p = qappdata_find_profile(&st->data, req->targets[i].profile_id);
                    if (p) {
                        ptrs[valid_cnt] = p;
                        snprintf(packed[valid_cnt].tag, sizeof(packed[valid_cnt].tag), "p-%d", valid_cnt);
                        q_strlcpy(packed[valid_cnt].profile_id, p->id, sizeof(packed[valid_cnt].profile_id));
                        valid_cnt++;
                    }
                }
            }
            free(req->targets);
            req->targets = packed;
            req->target_count = valid_cnt;

            char **built_tags = NULL;
            int built_cnt = 0;
            QGeneratedConfig gen;
            memset(&gen, 0, sizeof(gen));
            bool ok_b = valid_cnt > 0 && qconfig_build_batch_test_ex(
                &st->data, ptrs, valid_cnt, &built_tags, &built_cnt, &gen, cfg_err, sizeof(cfg_err));

            if (ok_b && built_cnt > 0 && built_cnt < valid_cnt) {
                int kept = 0;
                for (int i = 0; i < valid_cnt; i++) {
                    bool found = false;
                    for (int j = 0; j < built_cnt; j++) {
                        if (built_tags[j] && q_streq(packed[i].tag, built_tags[j])) {
                            found = true;
                            break;
                        }
                    }
                    if (found) {
                        if (kept != i) packed[kept] = packed[i];
                        kept++;
                    }
                }
                req->target_count = kept;
            }

            for (int i = 0; i < built_cnt; i++) free(built_tags[i]);
            free(built_tags);
            free(ptrs);

            if (!ok_b) {
                qconfig_generated_free(&gen);
                job_request_free(req);
                qstate_push_toast(st, CUI_TONE_DANGER, "Benchmark build failed", cfg_err[0] ? cfg_err : "No valid targets");
                return;
            }
            req->config_json = gen.core_json;
            req->xray_json = gen.xray_json;
            req->need_xray = gen.need_xray;
            q_strlcpy(req->xray_dns_strategy, gen.xray_dns_strategy, sizeof(req->xray_dns_strategy));
        }
        if (kind == QJOB_URL_TEST && q_streq(arg_str2, "__auto_connect__")) {
            q_strlcpy(st->busy_label, "Finding best server (least ping)...", sizeof(st->busy_label));
        } else {
            q_strlcpy(st->busy_label,
                      kind == QJOB_URL_TEST ? "Probing latency..." :
                      (kind == QJOB_IP_TEST ? "Checking exit IP..." : "Running speed test..."),
                      sizeof(st->busy_label));
        }
    } else if (kind == QJOB_RESOLVE_DOMAINS) {
        if (!st->connected) {
            qconfig_build_dns_probe(&st->data, &req->config_json);
        }
        q_strlcpy(st->busy_label, "Resolving domains...", sizeof(st->busy_label));
    } else if (kind == QJOB_SYNC_SUBSCRIPTION) {
        q_strlcpy(st->busy_label, "Syncing subscription...", sizeof(st->busy_label));
    } else if (kind == QJOB_WARP_REGISTER) {
        q_strlcpy(st->busy_label, "Contacting WARP...", sizeof(st->busy_label));
    } else if (kind == QJOB_UPDATE_RULESETS) {
        q_strlcpy(st->busy_label, "Updating rule sets...", sizeof(st->busy_label));
    } else if (kind == QJOB_DISCONNECT) {
        q_strlcpy(st->busy_label,
                  q_streq(req->arg1, "close_conns_all") ? "Closing connections..." : "Stopping tunnel...",
                  sizeof(st->busy_label));
    } else if (kind == QJOB_GEO_LOOKUP) {
        if (q_streq(arg_str, "exit")) {
            st->geo_exit_gen++;
            req->gen = st->geo_exit_gen;
            st->geo_exit_loading = true;
        } else {
            st->geo_orig_gen++;
            req->gen = st->geo_orig_gen;
            st->geo_orig_loading = true;
        }
    } else if (kind == QJOB_DISCOVER_APPS) {
        st->discovery_loading = true;
    } else if (kind == QJOB_CHECK_UPDATES) {
        req->settings_snap = st->data.settings;
        st->update_checking = true;
        st->update_action_err[0] = '\0';
    } else if (kind == QJOB_DOWNLOAD_UPDATE) {
        req->update_manifest = st->update_res.manifest;
        st->update_downloading = true;
        st->update_action_err[0] = '\0';
        st->update_verified_installer[0] = '\0';
        q_strlcpy(st->busy_label, "Downloading & verifying update...", sizeof(st->busy_label));
    } else if (kind == QJOB_HOTSPOT_START || kind == QJOB_HOTSPOT_STOP || kind == QJOB_HOTSPOT_REFRESH) {
        req->settings_snap = st->data.settings;
        req->is_admin_snap = st->is_admin;
        req->hotspot_snap = st->hotspot_st;
        if (kind == QJOB_HOTSPOT_START || kind == QJOB_HOTSPOT_STOP) {
            if (be->hotspot_thread) {
                WaitForSingleObject(be->hotspot_thread, 0);
                CloseHandle(be->hotspot_thread);
                be->hotspot_thread = NULL;
            }
            QHotspotThreadArg *harg = (QHotspotThreadArg *)calloc(1, sizeof(QHotspotThreadArg));
            if (!harg) {
                job_request_free(req);
                return;
            }
            harg->be = be;
            harg->req = req;
            st->hotspot_busy = true;
            if (kind == QJOB_HOTSPOT_START) {
                q_strlcpy(st->hotspot_st.status_text, "Starting Wi-Fi Hotspot...", sizeof(st->hotspot_st.status_text));
                st->hotspot_st.last_error[0] = '\0';
            } else {
                q_strlcpy(st->hotspot_st.status_text, "Stopping Wi-Fi Hotspot...", sizeof(st->hotspot_st.status_text));
            }
            HANDLE ht = CreateThread(NULL, 0, hotspot_worker_proc, harg, 0, NULL);
            if (!ht) {
                st->hotspot_busy = false;
                free(harg);
                job_request_free(req);
                qstate_push_toast(st, CUI_TONE_DANGER, "Hotspot worker error", "Failed to start background hotspot thread.");
                return;
            }
            be->hotspot_thread = ht;
            return;
        }
    } else if (kind == QJOB_FETCH_IR_PRESET) {
        q_strlcpy(req->arg1, st->data.split.ir_preset_url, sizeof(req->arg1));
        q_strlcpy(st->busy_label, "Fetching Iran bypass preset...", sizeof(st->busy_label));
    }

    EnterCriticalSection(&be->lock);
    bool non_blocking = (kind == QJOB_POLL_LIVE || kind == QJOB_GEO_LOOKUP ||
                         kind == QJOB_DISCOVER_APPS || kind == QJOB_CHECK_UPDATES ||
                         kind == QJOB_HOTSPOT_REFRESH ||
                         kind == QJOB_LOCAL_PROXY_START || kind == QJOB_LOCAL_PROXY_STOP);
    if (!non_blocking) {
        be->pending_interactive++;
        st->busy = true;
    }
    req->next = NULL;
    if (be->background_thread && (kind == QJOB_GEO_LOOKUP ||
        kind == QJOB_CHECK_UPDATES || kind == QJOB_DISCOVER_APPS)) {
        if (be->background_tail) be->background_tail->next = req;
        else be->background_head = req;
        be->background_tail = req;
        LeaveCriticalSection(&be->lock);
        SetEvent(be->background_event);
        return;
    }
    if (be->req_tail) be->req_tail->next = req;
    else be->req_head = req;
    be->req_tail = req;
    LeaveCriticalSection(&be->lock);
    SetEvent(be->wake_event);
}

static bool dispatch_auto_best_group(QAppState *st, const char *group_id) {
    if (!st || !group_id || !group_id[0] || st->data.profile_count <= 0) return false;
    QBatchTagTarget *targets = (QBatchTagTarget *)calloc((size_t)st->data.profile_count, sizeof(QBatchTagTarget));
    if (!targets) return false;
    int tcnt = 0;
    for (int i = 0; i < st->data.profile_count; i++) {
        const QProfile *p = &st->data.profiles[i];
        if (!q_streq(p->group_id, group_id)) continue;
        snprintf(targets[tcnt].tag, sizeof(targets[tcnt].tag), "p-%d", tcnt);
        q_strlcpy(targets[tcnt].profile_id, p->id, sizeof(targets[tcnt].profile_id));
        tcnt++;
    }
    if (tcnt > 0) {
        dispatch_job_cb(st, QJOB_URL_TEST, group_id, "__auto_connect__", targets, tcnt);
    }
    free(targets);
    return tcnt > 0;
}

static void refresh_ai_status_cb(QAppState *st) {
    if (!st || st->smoke_mode) return;
    qai_evaluate_targets(&st->data, st->connected, st->is_admin,
                         st->active_conns, st->active_conn_count,
                         &st->ai_wfp, st->ai_statuses, 32, &st->ai_leak_report);
    st->ai_status_count = st->data.ai_target_count > 32 ? 32 : st->data.ai_target_count;
    qai_wfp_sync(&st->ai_wfp, &st->data, st->ai_statuses, st->ai_status_count,
                 st->connected, st->is_admin);
    qai_evaluate_targets(&st->data, st->connected, st->is_admin,
                         st->active_conns, st->active_conn_count,
                         &st->ai_wfp, st->ai_statuses, 32, &st->ai_leak_report);
    st->ai_status_count = st->data.ai_target_count > 32 ? 32 : st->data.ai_target_count;
}

static void apply_job_result(QAppState *st, QBackend *be, QJobResult *res) {
    if (res->kind != QJOB_HOTSPOT_START && res->kind != QJOB_HOTSPOT_STOP) {
        st->core_alive = res->core_alive;
        st->core_pid = res->core_pid;
    }

    if (res->kind == QJOB_POLL_LIVE) {
        EnterCriticalSection(&be->lock);
        be->poll_in_flight = false;
        LeaveCriticalSection(&be->lock);
    } else if (res->kind != QJOB_GEO_LOOKUP &&
               res->kind != QJOB_DISCOVER_APPS &&
               res->kind != QJOB_CHECK_UPDATES &&
               res->kind != QJOB_HOTSPOT_REFRESH &&
               res->kind != QJOB_HOTSPOT_START &&
               res->kind != QJOB_HOTSPOT_STOP &&
               res->kind != QJOB_LOCAL_PROXY_START &&
               res->kind != QJOB_LOCAL_PROXY_STOP) {
        EnterCriticalSection(&be->lock);
        if (be->pending_interactive > 0) be->pending_interactive--;
        st->busy = (be->pending_interactive > 0);
        if (!st->busy) st->busy_label[0] = '\0';
        LeaveCriticalSection(&be->lock);
    }

    switch (res->kind) {
    case QJOB_CONNECT:
        if (res->ok && res->connected) {
            st->connected = true;
            st->local_proxy_active = false;
            st->local_proxy_has_error = false;
            st->local_proxy_error[0] = '\0';
            st->conn_has_error = false;
            st->conn_status_note[0] = '\0';
            st->sys_proxy_active = res->sys_proxy_active;
            qstate_reset_live_throughput(st, true);
            qstate_clear_connections(st);
            st->session_start_time = qarch_now_sec();
            st->last_poll_time = st->session_start_time;
            st->has_last_totals = true;
            be->next_poll_time = st->session_start_time + 0.5;
            q_strlcpy(st->data.settings.active_profile_id, res->arg1, sizeof(st->data.settings.active_profile_id));
            const QProfile *act = qappdata_find_profile(&st->data, res->arg1);
            char title_buf[64];
            snprintf(title_buf, sizeof(title_buf), "%s connected", qarch_mode_display_name(res->conn_mode));
            qstate_push_toast(st, CUI_TONE_SUCCESS, title_buf, act ? act->name : "sing-box active");
            qstorage_save(st->config_dir, &st->data, NULL, 0);
            st->dirty_save = false;
            st->save_dirty_since = 0.0;

            qpower_mark_recovered(&st->power_mon);
            if((st->hotspot_start_pending || st->hotspot_st.active) && res->conn_mode==QMODE_TUN) {
                st->hotspot_start_pending=false;
                dispatch_job_cb(st,QJOB_HOTSPOT_START,"__tunnel_ready__",NULL,NULL,0);
            }
            refresh_ai_status_cb(st);
            dispatch_job_cb(st, QJOB_HOTSPOT_REFRESH, NULL, NULL, NULL, 0);

            /* One-shot on-demand exit location refresh after connect (no polling). */
            st->geo_exit_gen++;
            memset(&st->geo_exit, 0, sizeof(st->geo_exit));
            st->geo_exit_loading = false;
            if (res->conn_mode == QMODE_TUN) {
                dispatch_job_cb(st, QJOB_GEO_LOOKUP, "exit", "direct://", NULL, 0);
            } else if (res->conn_mode == QMODE_PROXY) {
                char proxy_uri[160];
                const char *conn_host = qarch_normalize_local_host(st->data.settings.inbound_host,
                                                                   st->data.settings.allow_lan);
                snprintf(proxy_uri, sizeof(proxy_uri), "http://%s:%d",
                         conn_host,
                         st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080);
                dispatch_job_cb(st, QJOB_GEO_LOOKUP, "exit", proxy_uri, NULL, 0);
                if (!st->geo_original.valid && !st->geo_orig_loading) {
                    dispatch_job_cb(st, QJOB_GEO_LOOKUP, "original", "direct://", NULL, 0);
                }
            }
        } else {
            st->connected = false;
            st->local_proxy_active = false;
            st->conn_has_error = true;
            q_strlcpy(st->conn_status_note, res->error[0] ? res->error : "Connection failed", sizeof(st->conn_status_note));
            st->sys_proxy_active = res->sys_proxy_active;
            qstate_reset_live_throughput(st, false);
            qstate_clear_connections(st);
            st->hotspot_start_pending=false;
            qstate_push_toast(st, CUI_TONE_DANGER, "Connection failed", res->error[0] ? res->error : "Unknown core error");
        }
        break;

    case QJOB_LOCAL_PROXY_START:
        if (st->connected) break;
        if (res->ok) {
            st->local_proxy_active = true;
            st->local_proxy_has_error = false;
            st->local_proxy_error[0] = '\0';
            st->local_proxy_port = st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080;
            q_strlcpy(st->local_proxy_host, res->arg2[0] ? res->arg2 : "127.0.0.1", sizeof(st->local_proxy_host));
            q_strlcpy(st->local_proxy_profile_id, res->arg1, sizeof(st->local_proxy_profile_id));
            st->sys_proxy_active = res->sys_proxy_active;
            qstate_reset_live_throughput(st, true);
            qstate_clear_connections(st);
            st->last_poll_time = qarch_now_sec();
            st->has_last_totals = true;
            be->next_poll_time = st->last_poll_time + 0.5;
        } else {
            st->local_proxy_active = false;
            st->local_proxy_has_error = true;
            st->local_proxy_port = 0;
            st->local_proxy_profile_id[0] = '\0';
            q_strlcpy(st->local_proxy_error, res->error[0] ? res->error : "Failed starting local HTTP/SOCKS listener",
                      sizeof(st->local_proxy_error));
            qstate_reset_live_throughput(st, false);
            qstate_clear_connections(st);
        }
        break;

    case QJOB_LOCAL_PROXY_STOP:
        if (q_streq(res->arg1, "__core_exit__")) {
            st->sys_proxy_active = res->sys_proxy_active;
            if (!res->ok) qstate_push_toast(st,CUI_TONE_WARNING,"Check system proxy",res->error);
            break;
        }
        st->local_proxy_active = false;
        st->local_proxy_has_error = false;
        st->local_proxy_error[0] = '\0';
        st->local_proxy_port = 0;
        st->local_proxy_profile_id[0] = '\0';
        if (!st->connected) {
            qstate_reset_live_throughput(st, false);
            qstate_clear_connections(st);
        }
        break;

    case QJOB_DISCONNECT:
        if (q_streq(res->arg1, "close_conns_all")) {
            qpb_connections_resp_free(&(QPbConnectionsResp){
                .active = st->active_conns, .active_count = st->active_conn_count,
                .closed = st->closed_conns, .closed_count = st->closed_conn_count
            });
            st->active_conns = res->conns_resp.active;
            st->active_conn_count = res->conns_resp.active_count;
            st->closed_conns = res->conns_resp.closed;
            st->closed_conn_count = res->conns_resp.closed_count;
            res->conns_resp.active = NULL;
            res->conns_resp.closed = NULL;
            res->conns_resp.active_count = 0;
            res->conns_resp.closed_count = 0;
            qstate_push_toast(st, CUI_TONE_INFO, "Closed active streams", NULL);
        } else if (q_streq(res->arg1, "__restart_core__")) {
            st->connected = false;
            st->local_proxy_active = false;
            st->sys_proxy_active = false;
            qstate_reset_live_throughput(st, false);
            qstate_clear_connections(st);
            st->geo_exit_gen++;
            memset(&st->geo_exit, 0, sizeof(st->geo_exit));
            st->geo_exit_loading = false;
            if (res->ok && res->arg2[0]) {
                dispatch_job_cb(st, QJOB_CONNECT, res->arg2, NULL, NULL, 0);
            } else if (res->ok) {
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Core restarted", "QarchCore.exe ready");
                if (st->data.settings.auto_local_proxy &&
                    st->data.settings.active_profile_id[0] &&
                    qappdata_find_profile(&st->data, st->data.settings.active_profile_id)) {
                    dispatch_job_cb(st, QJOB_LOCAL_PROXY_START, st->data.settings.active_profile_id, NULL, NULL, 0);
                }
            } else {
                qstate_push_toast(st, CUI_TONE_DANGER, "Core restart failed", res->error);
            }
        } else {
            st->connected = false;
            st->local_proxy_active = false;
            st->conn_has_error = false;
            st->conn_status_note[0] = '\0';
            st->sys_proxy_active = false;
            qstate_reset_live_throughput(st, false);
            qstate_clear_connections(st);
            st->geo_exit_gen++;
            memset(&st->geo_exit, 0, sizeof(st->geo_exit));
            st->geo_exit_loading = false;
            if (st->dirty_save) {
                if (qstorage_save(st->config_dir, &st->data, NULL, 0)) {
                    st->dirty_save = false;
                    st->save_dirty_since = 0.0;
                }
            }
            dispatch_job_cb(st, QJOB_GEO_LOOKUP, "original", "direct://", NULL, 0);
            bool sleeping = (st->power_mon.suspended || st->power_mon.state == QPOWER_SLEEPING);
            if (!sleeping) {
                st->power_mon.state = QPOWER_IDLE;
                st->power_mon.desired_reconnect = false;
                st->power_mon.status_detail[0] = '\0';
            }
            if (st->hotspot_st.active && st->is_admin) {
                qhotspot_set_fail_closed_block(true, true, NULL, 0);
            }
            refresh_ai_status_cb(st);
            dispatch_job_cb(st, QJOB_HOTSPOT_REFRESH, NULL, NULL, NULL, 0);
            if (res->ok) qstate_push_toast(st, CUI_TONE_NEUTRAL, "Tunnel disconnected", NULL);
            else qstate_push_toast(st, CUI_TONE_WARNING, "Core stopped after disconnect error", res->error);
            if (!sleeping && st->data.settings.auto_local_proxy &&
                st->data.settings.active_profile_id[0] &&
                qappdata_find_profile(&st->data, st->data.settings.active_profile_id)) {
                dispatch_job_cb(st, QJOB_LOCAL_PROXY_START, st->data.settings.active_profile_id, NULL, NULL, 0);
            }
        }
        break;

    case QJOB_CHECK_CONFIG:
        if (res->ok) {
            qstate_push_toast(st, CUI_TONE_SUCCESS, "Config valid",
                              st->live_need_xray ? "sing-box + Xray accepted the generated schema"
                                                 : "sing-box accepted the generated schema");
        } else {
            qstate_push_toast(st, CUI_TONE_DANGER, "Config validation error", res->error);
        }
        break;

    case QJOB_URL_TEST:
        if (!res->ok) {
            qstate_push_toast(st, CUI_TONE_DANGER, "URL test failed", res->error);
        } else {
            int updated = 0;
            int reachable = 0;
            for (int i = 0; i < res->url_resp.count; i++) {
                const QPbURLTestResult *it = &res->url_resp.results[i];
                int tidx = parse_tag_index(it->outbound_tag, res->targets, res->target_count);
                if (tidx < 0) continue;
                QProfile *p = qappdata_find_profile(&st->data, res->targets[tidx].profile_id);
                if (!p) continue;
                if (it->error && it->error[0]) {
                    p->latency_ms = -1;
                    char clean_err[512] = "";
                    q_extract_core_error(it->error, clean_err, sizeof(clean_err));
                    q_strlcpy(p->last_error, clean_err[0] ? clean_err : it->error, sizeof(p->last_error));
                    qcore_log(be->core, QLOG_WARN, "URL test [%s] failed: %s", p->name, p->last_error);
                } else {
                    p->latency_ms = it->latency_ms > 0 ? it->latency_ms : -1;
                    p->last_error[0] = '\0';
                    if (p->latency_ms > 0) reachable++;
                }
                updated++;
            }
            if (qstorage_save(st->config_dir, &st->data, NULL, 0)) {
                st->dirty_save = false;
                st->save_dirty_since = 0.0;
            }

            if (q_streq(res->arg2, "__auto_connect__")) {
                const QProfile *best = NULL;
                for (int i = 0; i < res->target_count; i++) {
                    const QProfile *cand = qappdata_find_profile(&st->data, res->targets[i].profile_id);
                    if (cand && cand->latency_ms > 0) {
                        if (!best || cand->latency_ms < best->latency_ms) {
                            best = cand;
                        }
                    }
                }
                if (best) {
                    char best_id[48];
                    char best_name[128];
                    int best_ms = best->latency_ms;
                    q_strlcpy(best_id, best->id, sizeof(best_id));
                    q_strlcpy(best_name, best->name, sizeof(best_name));
                    q_strlcpy(st->data.settings.active_profile_id, best_id, sizeof(st->data.settings.active_profile_id));
                    q_strlcpy(st->selected_profile_id, best_id, sizeof(st->selected_profile_id));
                    qstate_rebuild_live_config(st);
                    if (qstorage_save(st->config_dir, &st->data, NULL, 0)) {
                        st->dirty_save = false;
                        st->save_dirty_since = 0.0;
                    }
                    char msg[128];
                    snprintf(msg, sizeof(msg), "%.64s (%d ms)", best_name, best_ms);
                    qcore_log(be->core, QLOG_INFO, "Auto-Connect selected lowest-ping node: %s", msg);
                    qstate_push_toast(st, CUI_TONE_SUCCESS, "Connecting best server", msg);
                    dispatch_job_cb(st, QJOB_CONNECT, best_id, NULL, NULL, 0);
                } else {
                    qcore_log(be->core, QLOG_WARN, "Auto-Connect found no reachable server out of %d tested", updated);
                    qstate_push_toast(st, CUI_TONE_WARNING, "No reachable servers", "All tested configurations timed out or failed.");
                }
            } else {
                char msg[64];
                snprintf(msg, sizeof(msg), "Tested %d profile(s), %d reachable", updated, reachable);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "URL test complete", msg);
            }
        }
        break;

    case QJOB_IP_TEST:
        if (!res->ok) {
            qstate_push_toast(st, CUI_TONE_DANGER, "IP test failed", res->error);
        } else {
            int ok_cnt = 0;
            for (int i = 0; i < res->ip_resp.count; i++) {
                const QPbIPTestResult *it = &res->ip_resp.results[i];
                int tidx = parse_tag_index(it->outbound_tag, res->targets, res->target_count);
                if (tidx < 0) continue;
                QProfile *p = qappdata_find_profile(&st->data, res->targets[tidx].profile_id);
                if (!p) continue;
                if (it->error && it->error[0]) {
                    char clean_err[512] = "";
                    q_extract_core_error(it->error, clean_err, sizeof(clean_err));
                    q_strlcpy(p->last_error, clean_err[0] ? clean_err : it->error, sizeof(p->last_error));
                    qcore_log(be->core, QLOG_WARN, "IP test [%s] failed: %s", p->name, p->last_error);
                } else {
                    q_strlcpy(p->exit_ip, it->ip ? it->ip : "", sizeof(p->exit_ip));
                    q_strlcpy(p->exit_country, it->country_code ? it->country_code : "", sizeof(p->exit_country));
                    p->last_error[0] = '\0';
                    ok_cnt++;
                }
            }
            if (qstorage_save(st->config_dir, &st->data, NULL, 0)) {
                st->dirty_save = false;
                st->save_dirty_since = 0.0;
            }
            char msg[64];
            snprintf(msg, sizeof(msg), "Verified exit GeoIP for %d node(s)", ok_cnt);
            qstate_push_toast(st, CUI_TONE_SUCCESS, "IP test finished", msg);
        }
        break;

    case QJOB_SPEED_TEST:
        if (!res->ok) {
            qstate_push_toast(st, CUI_TONE_DANGER, "Speed test failed", res->error);
        } else {
            int ok_cnt = 0;
            for (int i = 0; i < res->speed_resp.count; i++) {
                const QPbSpeedTestResult *it = &res->speed_resp.results[i];
                int tidx = parse_tag_index(it->outbound_tag, res->targets, res->target_count);
                if (tidx < 0) continue;
                QProfile *p = qappdata_find_profile(&st->data, res->targets[tidx].profile_id);
                if (!p) continue;
                if (it->error && it->error[0]) {
                    char clean_err[512] = "";
                    q_extract_core_error(it->error, clean_err, sizeof(clean_err));
                    q_strlcpy(p->last_error, clean_err[0] ? clean_err : it->error, sizeof(p->last_error));
                    qcore_log(be->core, QLOG_WARN, "Speed test [%s] failed: %s", p->name, p->last_error);
                } else {
                    if (it->dl_speed && it->dl_speed[0]) q_strlcpy(p->dl_speed, it->dl_speed, sizeof(p->dl_speed));
                    if (it->ul_speed && it->ul_speed[0]) q_strlcpy(p->ul_speed, it->ul_speed, sizeof(p->ul_speed));
                    if (it->latency > 0) p->latency_ms = it->latency;
                    if (it->server_country && it->server_country[0] && !p->exit_country[0]) {
                        q_strlcpy(p->exit_country, it->server_country, sizeof(p->exit_country));
                    }
                    p->last_error[0] = '\0';
                    ok_cnt++;
                }
            }
            if (qstorage_save(st->config_dir, &st->data, NULL, 0)) {
                st->dirty_save = false;
                st->save_dirty_since = 0.0;
            }
            char msg[64];
            snprintf(msg, sizeof(msg), "Completed benchmark for %d node(s)", ok_cnt);
            qstate_push_toast(st, CUI_TONE_SUCCESS, "Speed test complete", msg);
        }
        break;

    case QJOB_SYNC_SUBSCRIPTION:
        if (!res->ok) {
            QGroup *g = qappdata_find_group(&st->data, res->arg1);
            if (g) {
                q_strlcpy(g->sub_last_error, res->error[0] ? res->error : "Subscription sync failed",
                          sizeof(g->sub_last_error));
                if (qstorage_save(st->config_dir, &st->data, NULL, 0)) {
                    st->dirty_save = false;
                    st->save_dirty_since = 0.0;
                }
            }
            qstate_push_toast(st, CUI_TONE_DANGER, "Subscription sync failed", res->error);
        } else {
            QGroup *g = qappdata_find_group(&st->data, res->arg1);
            bool auto_best = false;
            if (g) {
                if (res->sub_has_info) {
                    g->sub_upload = res->sub_upload;
                    g->sub_download = res->sub_download;
                    g->sub_total = res->sub_total;
                    g->sub_expire = res->sub_expire;
                }
                if (res->sub_title[0] &&
                    (q_strieq(g->name, "Subscription") || q_strieq(g->name, "New Subscription") || !g->name[0])) {
                    q_strlcpy(g->name, res->sub_title, sizeof(g->name));
                }
                g->last_updated = (int64_t)time(NULL);
                g->sub_last_error[0] = '\0';
                auto_best = g->auto_connect_best;
            }
            if (res->sub_profile_count > 0) {
                /* Remove old profiles belonging to this group and replace with synced list */
                for (int i = st->data.profile_count - 1; i >= 0; i--) {
                    if (q_streq(st->data.profiles[i].group_id, res->arg1)) {
                        char rm_id[48];
                        q_strlcpy(rm_id, st->data.profiles[i].id, sizeof(rm_id));
                        qappdata_remove_profile(&st->data, rm_id);
                    }
                }
                for (int i = 0; i < res->sub_profile_count; i++) {
                    qappdata_add_profile(&st->data, &res->sub_profiles[i]);
                    if (i == 0 && (!st->selected_profile_id[0] || !qappdata_find_profile(&st->data, st->selected_profile_id))) {
                        q_strlcpy(st->selected_profile_id, res->sub_profiles[i].id, sizeof(st->selected_profile_id));
                    }
                    if (i == 0 && (!st->data.settings.active_profile_id[0] ||
                                   !qappdata_find_profile(&st->data, st->data.settings.active_profile_id))) {
                        q_strlcpy(st->data.settings.active_profile_id, res->sub_profiles[i].id,
                                  sizeof(st->data.settings.active_profile_id));
                    }
                }
                qstate_prune_selection(st);
            }
            qstate_rebuild_live_config(st);
            if (qstorage_save(st->config_dir, &st->data, NULL, 0)) {
                st->dirty_save = false;
                st->save_dirty_since = 0.0;
            }
            if (!st->connected && st->data.settings.auto_local_proxy && !auto_best &&
                st->data.settings.active_profile_id[0] &&
                qappdata_find_profile(&st->data, st->data.settings.active_profile_id)) {
                dispatch_job_cb(st, QJOB_LOCAL_PROXY_START, st->data.settings.active_profile_id, NULL, NULL, 0);
            }

            if ((auto_best || st->data.settings.auto_connection) && res->sub_profile_count > 0 && st->sync_all_count <= 0) {
                QBatchTagTarget *targets = (QBatchTagTarget *)calloc((size_t)st->data.profile_count + 1, sizeof(QBatchTagTarget));
                int tcnt = 0;
                if (targets) {
                    for (int i = 0; i < st->data.profile_count; i++) {
                        if (q_streq(st->data.profiles[i].group_id, res->arg1)) {
                            snprintf(targets[tcnt].tag, sizeof(targets[tcnt].tag), "p-%d", tcnt);
                            q_strlcpy(targets[tcnt].profile_id, st->data.profiles[i].id, sizeof(targets[tcnt].profile_id));
                            tcnt++;
                        }
                    }
                    if (tcnt > 0) {
                        char msg[96];
                        snprintf(msg, sizeof(msg), "Loaded %d server(s), probing best ping...", res->sub_profile_count);
                        qstate_push_toast(st, CUI_TONE_INFO, "Subscription synced", msg);
                        dispatch_job_cb(st, QJOB_URL_TEST, res->arg1, "__auto_connect__", targets, tcnt);
                    }
                    free(targets);
                }
            } else {
                char msg[64];
                snprintf(msg, sizeof(msg), "Loaded %d server(s)", res->sub_profile_count);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Subscription synced", msg);
            }
        }
        /* Advance sequential Sync-All queue if active */
        if (st->sync_all_count > 0 && st->sync_all_idx < st->sync_all_count) {
            if (q_streq(res->arg1, st->sync_all_queue[st->sync_all_idx])) {
                st->sync_all_idx++;
            }
            bool dispatched = false;
            while (st->sync_all_idx < st->sync_all_count) {
                const QGroup *nx = qappdata_find_group(&st->data, st->sync_all_queue[st->sync_all_idx]);
                if (nx && nx->is_subscription && nx->sub_url[0]) {
                    dispatch_job_cb(st, QJOB_SYNC_SUBSCRIPTION, nx->id, nx->sub_url, NULL, 0);
                    dispatched = true;
                    break;
                }
                st->sync_all_idx++;
            }
            if (!dispatched) {
                st->sync_all_count = 0;
                st->sync_all_idx = 0;
            }
        }
        break;

    case QJOB_WARP_REGISTER:
        if (!res->ok) {
            qstate_push_toast(st, CUI_TONE_DANGER, "WARP operation failed", res->error);
        } else if (q_streq(res->arg1, "keypair_only")) {
            q_strlcpy(st->warp_pub, res->wg_kp.public_key ? res->wg_kp.public_key : "", sizeof(st->warp_pub));
            q_strlcpy(st->warp_priv, res->wg_kp.private_key ? res->wg_kp.private_key : "", sizeof(st->warp_priv));
            qstate_push_toast(st, CUI_TONE_SUCCESS, "WireGuard keypair generated", NULL);
        } else {
            const QPbWarpRegisterResp *w = &res->warp_resp;
            QProfile p;
            qprofile_init(&p);
            const char *gid = (st->data.group_count > 0) ? st->data.groups[0].id : "default";
            q_strlcpy(p.group_id, gid, sizeof(p.group_id));
            q_strlcpy(p.name, w->device_id && w->device_id[0] ? w->device_id : "Cloudflare WARP", sizeof(p.name));
            p.proto = QPROTO_WIREGUARD;
            const char *ep = w->endpoint ? w->endpoint : "engage.cloudflareclient.com:2408";
            const char *colon = strrchr(ep, ':');
            if (colon) {
                size_t hlen = (size_t)(colon - ep);
                if (hlen >= sizeof(p.server)) hlen = sizeof(p.server) - 1;
                memcpy(p.server, ep, hlen);
                p.server[hlen] = '\0';
                p.port = atoi(colon + 1);
            } else {
                q_strlcpy(p.server, ep, sizeof(p.server));
                p.port = 2408;
            }
            if (p.port <= 0) p.port = 2408;
            q_strlcpy(p.wg_private_key, w->private_key ? w->private_key : "", sizeof(p.wg_private_key));
            q_strlcpy(p.wg_peer_public_key, w->peer_public_key ? w->peer_public_key : "", sizeof(p.wg_peer_public_key));
            if (w->ipv4 && w->ipv4[0] && w->ipv6 && w->ipv6[0]) {
                snprintf(p.wg_local_address, sizeof(p.wg_local_address), "%s, %s", w->ipv4, w->ipv6);
            } else if (w->ipv4 && w->ipv4[0]) {
                q_strlcpy(p.wg_local_address, w->ipv4, sizeof(p.wg_local_address));
            } else {
                q_strlcpy(p.wg_local_address, "172.16.0.2/32", sizeof(p.wg_local_address));
            }
            if (w->reserved_count >= 3) {
                snprintf(p.wg_reserved, sizeof(p.wg_reserved), "%d,%d,%d", w->reserved[0], w->reserved[1], w->reserved[2]);
            }
            p.wg_mtu = 1280;
            qappdata_add_profile(&st->data, &p);
            q_strlcpy(st->selected_profile_id, p.id, sizeof(st->selected_profile_id));
            q_strlcpy(st->warp_priv, p.wg_private_key, sizeof(st->warp_priv));
            q_strlcpy(st->warp_pub, p.wg_peer_public_key, sizeof(st->warp_pub));
            snprintf(st->warp_result_summary, sizeof(st->warp_result_summary),
                     "Added profile '%.80s' -> %.120s:%d (%.120s)", p.name, p.server, p.port, p.wg_local_address);
            qprofile_free(&p);
            if (qstorage_save(st->config_dir, &st->data, NULL, 0)) {
                st->dirty_save = false;
                st->save_dirty_since = 0.0;
            }
            qstate_push_toast(st, CUI_TONE_SUCCESS, "WARP registered & added", st->warp_result_summary);
        }
        break;

    case QJOB_UPDATE_RULESETS:
        if (!res->ok) {
            qstate_push_toast(st, CUI_TONE_DANGER, "Rule-set update failed", res->error);
        } else {
            char msg[64];
            snprintf(msg, sizeof(msg), "Updated %d rule-set(s)", (int)res->ruleset_resp.updated);
            qstate_push_toast(st, CUI_TONE_SUCCESS, "Rule sets updated", msg);
        }
        break;

    case QJOB_RESOLVE_DOMAINS:
        if (!res->ok) {
            snprintf(st->resolve_output, sizeof(st->resolve_output), "Error: %.1000s", res->error);
            qstate_push_toast(st, CUI_TONE_DANGER, "DNS resolve failed", res->error);
        } else {
            QBuf out;
            qbuf_init(&out);
            for (int i = 0; i < res->resolve_resp.count; i++) {
                const QPbResolvedDomain *d = &res->resolve_resp.results[i];
                qbuf_appendf(&out, "%s -> ", d->domain ? d->domain : "?");
                if (d->error && d->error[0]) {
                    qbuf_appendf(&out, "ERROR: %s", d->error);
                } else if (d->address_count == 0) {
                    qbuf_append_cstr(&out, "(no records)");
                } else {
                    for (int j = 0; j < d->address_count; j++) {
                        if (j > 0) qbuf_append_cstr(&out, ", ");
                        qbuf_append_cstr(&out, d->addresses[j] ? d->addresses[j] : "");
                    }
                }
                qbuf_append_byte(&out, '\n');
            }
            if (out.data) q_strlcpy(st->resolve_output, out.data, sizeof(st->resolve_output));
            qbuf_free(&out);
        }
        break;

    case QJOB_POLL_LIVE:
        if ((st->connected || st->local_proxy_active) && res->ok) {
            double now = qarch_now_sec();
            double dt = st->has_last_totals ? (now - st->last_poll_time) : 0.5;
            if (dt < 0.1) dt = 0.1;
            if (dt > 10.0) dt = 10.0;

            double sum_dl = 0.0, sum_ul = 0.0;
            int64_t proxy_dl = 0, proxy_ul = 0;

            /* QueryStats resets outbound counters on each read and returns bytes transferred
             * since the previous poll. Count strictly tunneled/proxied outbound tags only. */
            for (int i = 0; i < res->stats_resp.down_count; i++) {
                const char *tag = res->stats_resp.downs[i].tag;
                int64_t bytes = res->stats_resp.downs[i].bytes;
                if (!tag || !tag[0] || bytes <= 0) continue;
                if (q_streq(tag, "direct") || q_streq(tag, "bypass") ||
                    q_streq(tag, "dns-out") || q_streq(tag, "dns") ||
                    q_streq(tag, "block") || q_streq(tag, "reject")) {
                    continue;
                }
                sum_dl += (double)bytes;
                if (q_streq(tag, "proxy") || q_streq(tag, "proxy-xray")) proxy_dl += bytes;
            }
            for (int i = 0; i < res->stats_resp.up_count; i++) {
                const char *tag = res->stats_resp.ups[i].tag;
                int64_t bytes = res->stats_resp.ups[i].bytes;
                if (!tag || !tag[0] || bytes <= 0) continue;
                if (q_streq(tag, "direct") || q_streq(tag, "bypass") ||
                    q_streq(tag, "dns-out") || q_streq(tag, "dns") ||
                    q_streq(tag, "block") || q_streq(tag, "reject")) {
                    continue;
                }
                sum_ul += (double)bytes;
                if (q_streq(tag, "proxy") || q_streq(tag, "proxy-xray")) proxy_ul += bytes;
            }

            qstate_record_speed_sample(st, sum_dl / dt, sum_ul / dt);
            st->total_down_bytes += sum_dl;
            st->total_up_bytes += sum_ul;

            QProfile *act = qappdata_find_profile(&st->data, st->data.settings.active_profile_id);
            int64_t act_dl = proxy_dl > 0 ? proxy_dl : (int64_t)sum_dl;
            int64_t act_ul = proxy_ul > 0 ? proxy_ul : (int64_t)sum_ul;
            if (act && (act_dl > 0 || act_ul > 0)) {
                act->download_bytes += act_dl;
                act->upload_bytes += act_ul;
                st->dirty_save = true;
                if (st->save_dirty_since <= 0.0) st->save_dirty_since = now + 29.2; /* batch traffic saves ~30s */
            }
            st->last_poll_time = now;
            st->has_last_totals = true;

            /* Swap connection lists */
            qpb_connections_resp_free(&(QPbConnectionsResp){
                .active = st->active_conns, .active_count = st->active_conn_count,
                .closed = st->closed_conns, .closed_count = st->closed_conn_count
            });
            st->active_conns = res->conns_resp.active;
            st->active_conn_count = res->conns_resp.active_count;
            st->closed_conns = res->conns_resp.closed;
            st->closed_conn_count = res->conns_resp.closed_count;
            res->conns_resp.active = NULL;
            res->conns_resp.closed = NULL;
            res->conns_resp.active_count = 0;
            res->conns_resp.closed_count = 0;
        }
        break;

    case QJOB_GEO_LOOKUP:
        if (q_streq(res->arg1, "exit")) {
            if (res->gen == st->geo_exit_gen) {
                st->geo_exit_loading = false;
                if (res->ok && res->geo_loc.valid) {
                    st->geo_exit = res->geo_loc;
                    QProfile *act = qappdata_find_profile(&st->data, st->data.settings.active_profile_id);
                    if (act) {
                        if (res->geo_loc.ip[0]) q_strlcpy(act->exit_ip, res->geo_loc.ip, sizeof(act->exit_ip));
                        if (res->geo_loc.country_code[0]) {
                            q_strlcpy(act->exit_country, res->geo_loc.country_code, sizeof(act->exit_country));
                            for (int ci = 0; act->exit_country[ci]; ci++) {
                                if (act->exit_country[ci] >= 'a' && act->exit_country[ci] <= 'z')
                                    act->exit_country[ci] = (char)(act->exit_country[ci] - 'a' + 'A');
                            }
                        }
                    }
                } else if (!st->geo_exit.valid) {
                    st->geo_exit = res->geo_loc;
                }
            }
        } else {
            if (res->gen == st->geo_orig_gen) {
                st->geo_orig_loading = false;
                if (res->ok && res->geo_loc.valid) {
                    st->geo_original = res->geo_loc;
                } else if (!st->geo_original.valid) {
                    st->geo_original = res->geo_loc;
                }
            }
        }
        break;

    case QJOB_DISCOVER_APPS: {
        st->discovery_loading = false;
        if (res->ok) {
            if (be->app) qstate_drop_discovered_textures(st, cui_app_ui(be->app));
            qapp_discovery_list_free(&st->discovered_apps);
            st->discovered_apps = res->discovered_apps;
            memset(&res->discovered_apps, 0, sizeof(res->discovered_apps));
            st->discovery_loaded = true;
        }
        break;
    }

    case QJOB_CHECK_UPDATES:
        st->update_checking = false;
        st->update_res = res->update_res;
        if (res->ok) st->update_action_err[0] = 0;
        if (res->update_res.checked_at > 0) {
            st->data.settings.update_last_checked = res->update_res.checked_at;
            if (res->update_res.manifest.valid) {
                q_strlcpy(st->data.settings.update_cached_version, res->update_res.manifest.version, sizeof(st->data.settings.update_cached_version));
                q_strlcpy(st->data.settings.update_cached_date, res->update_res.manifest.release_date, sizeof(st->data.settings.update_cached_date));
                q_strlcpy(st->data.settings.update_cached_sha256, res->update_res.manifest.sha256, sizeof(st->data.settings.update_cached_sha256));
                q_strlcpy(st->data.settings.update_cached_download_url, res->update_res.manifest.download_url, sizeof(st->data.settings.update_cached_download_url));
                q_strlcpy(st->data.settings.update_cached_notes, res->update_res.manifest.notes, sizeof(st->data.settings.update_cached_notes));
            }
            st->dirty_save = true;
            if (st->save_dirty_since <= 0.0) st->save_dirty_since = -1.0;
        }
        if (!res->ok && res->error[0]) {
            q_strlcpy(st->update_action_err, res->error, sizeof(st->update_action_err));
            if (!q_streq(res->arg1, "auto"))
                qstate_push_toast(st, CUI_TONE_WARNING, "Update check notice", res->error);
        } else if (res->update_res.update_available &&
                   !q_streq(be->update_notified_version, res->update_res.manifest.version)) {
            q_strlcpy(be->update_notified_version, res->update_res.manifest.version,
                      sizeof(be->update_notified_version));
            qstate_push_toast(st, CUI_TONE_INFO, "Update available",
                              "Open Settings > Updates to get the new version.");
        }
        break;

    case QJOB_DOWNLOAD_UPDATE:
        st->update_downloading = false;
        if (res->ok && res->downloaded_path[0]) {
            q_strlcpy(st->update_verified_installer, res->downloaded_path, sizeof(st->update_verified_installer));
            st->update_action_err[0] = '\0';
            qstate_push_toast(st, CUI_TONE_SUCCESS, "Update downloaded & verified",
                              "SHA-256 checksum & Authenticode signature verified.");
        } else {
            st->update_verified_installer[0] = '\0';
            q_strlcpy(st->update_action_err, res->error[0] ? res->error : "Verification failed", sizeof(st->update_action_err));
            qstate_push_toast(st, CUI_TONE_DANGER, "Update verification failed", st->update_action_err);
        }
        break;

    case QJOB_HOTSPOT_START:
        st->hotspot_busy = false;
        st->hotspot_cap = res->hotspot_cap;
        st->hotspot_probed = true;
        st->hotspot_st = res->hotspot_st;
        if (res->ok && st->hotspot_st.active) {
            qstate_push_toast(st, CUI_TONE_SUCCESS, "Wi-Fi Hotspot active", st->hotspot_st.status_text);
        } else {
            qstate_push_toast(st, CUI_TONE_DANGER, "Hotspot start failed", res->error[0] ? res->error : "Unable to start hotspot");
        }
        break;

    case QJOB_HOTSPOT_STOP:
        st->hotspot_busy = false;
        st->hotspot_cap = res->hotspot_cap;
        st->hotspot_probed = true;
        st->hotspot_st = res->hotspot_st;
        if (res->ok) {
            qstate_push_toast(st, CUI_TONE_NEUTRAL, "Wi-Fi Hotspot stopped", NULL);
            if(st->connected) dispatch_job_cb(st,QJOB_CONNECT,st->data.settings.active_profile_id,NULL,NULL,0);
        } else {
            qstate_push_toast(st, CUI_TONE_WARNING, "Hotspot stop error", res->error);
        }
        break;

    case QJOB_HOTSPOT_REFRESH:
        qhotspot_refresh_capability_fast(&st->hotspot_cap, st->is_admin);
        st->hotspot_probed = true;
        st->hotspot_st.client_count = res->hotspot_st.client_count;
        memcpy(st->hotspot_st.clients, res->hotspot_st.clients, sizeof(st->hotspot_st.clients));
        break;

    case QJOB_FETCH_IR_PRESET:
        if (!res->ok || !res->preset_body) {
            q_strlcpy(st->data.split.ir_preset_error, res->error[0] ? res->error : "Failed fetching preset", sizeof(st->data.split.ir_preset_error));
            st->dirty_save = true;
            if (st->save_dirty_since <= 0.0) st->save_dirty_since = -1.0;
            qstate_push_toast(st, CUI_TONE_DANGER, "Preset sync failed", st->data.split.ir_preset_error);
        } else {
            QDestImportPreview prev;
            if (qpolicy_preview_bulk_dest_import(&st->data, res->preset_body, &prev)) {
                int added = qpolicy_commit_bulk_dest_import(&st->data, &prev);
                qpolicy_free_bulk_dest_preview(&prev);
                st->data.split.ir_preset_error[0] = '\0';
                st->data.split.ir_preset_updated = (int64_t)time(NULL);
                snprintf(st->data.split.ir_preset_version, sizeof(st->data.split.ir_preset_version), "%d rules", st->data.split_dest_count);
                st->live_config_dirty = true;
                st->dirty_save = true;
                if (st->save_dirty_since <= 0.0) st->save_dirty_since = -1.0;
                char msg[96];
                snprintf(msg, sizeof(msg), "Imported %d new IP/CIDR/domain rule(s) into Split Tunneling", added);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Iran Bypass Preset synced", msg);
            } else {
                q_strlcpy(st->data.split.ir_preset_error, "Downloaded preset contained no parseable rules.", sizeof(st->data.split.ir_preset_error));
                qstate_push_toast(st, CUI_TONE_WARNING, "Preset parse failed", st->data.split.ir_preset_error);
            }
        }
        break;

    default:
        break;
    }
}

static void save_now_cb(QAppState *st) {
    if (!st) return;
    char err[256] = "";
    if (qstorage_save(st->config_dir, &st->data, err, sizeof(err))) {
        st->dirty_save = false;
        st->save_dirty_since = 0.0;
    }
}

static bool apply_window_size_cb(QAppState *st, int w, int h) {
    if (!st || !st->backend) return false;
    QBackend *be = (QBackend *)st->backend;
    if (!be->hwnd) return false;
    w = 420;
    h = 760;
    st->data.settings.mobile_layout = true;
    if (IsZoomed(be->hwnd) || IsIconic(be->hwnd)) {
        ShowWindow(be->hwnd, SW_RESTORE);
    }
    bool ok = qwin_apply_outer_logical(be->hwnd, w, h);
    if(!ok) return false;
    int mw = w, mh = h;
    qwin_measure_outer_logical(be->hwnd, &mw, &mh);
    be->last_win_w = mw;
    be->last_win_h = mh;
    be->win_size_dirty = false;
    st->data.settings.window_width = w;
    st->data.settings.window_height = h;
    st->win_w_num = (double)w;
    st->win_h_num = (double)h;
    save_now_cb(st);
    return ok;
}

static bool save_qr_png_cb(QAppState *st, const char *title) {
    if (!st || !st->backend || !st->qr_rgba || st->qr_img_w <= 0 || st->qr_img_h <= 0) {
        return false;
    }
    QBackend *be = (QBackend *)st->backend;
    char def_name[128] = "";
    const char *src = (title && title[0]) ? title : "qarch-qr";
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 5 < sizeof(def_name); i++) {
        unsigned char ch = (unsigned char)src[i];
        if (strchr("\\/:*?\"<>|", (int)ch)) ch = '_';
        if (ch < 0x20) continue;
        def_name[j++] = (char)ch;
    }
    if (j == 0) {
        q_strlcpy(def_name, "qarch-qr.png", sizeof(def_name));
    } else {
        def_name[j] = '\0';
        q_strlcat(def_name, ".png", sizeof(def_name));
    }

    char out_path[1024] = "";
    if (!cui_app_file_dialog(be->app, &(cui_file_dialog_opts){
        .kind = CUI_FILE_SAVE,
        .title = "Save QR Code PNG",
        .filter_name = "PNG Image",
        .filter = "png",
        .default_name = def_name
    }, out_path, sizeof(out_path))) {
        return false;
    }
    size_t plen = strlen(out_path);
    if (plen < 4 || !q_strieq(out_path + plen - 4, ".png")) {
        q_strlcat(out_path, ".png", sizeof(out_path));
    }
    bool ok = cui_write_png(out_path, st->qr_rgba, st->qr_img_w, st->qr_img_h, st->qr_img_w * 4);
    if (ok) qstate_push_toast(st, CUI_TONE_SUCCESS, "Saved QR PNG", out_path);
    else qstate_push_toast(st, CUI_TONE_DANGER, "Failed saving PNG", out_path);
    return ok;
}

static void tray_fill_snapshot_cb(void *user, QTraySnapshot *out);
static int  tray_get_profiles_cb(void *user, QTrayProfileEntry *out_items, int max_items);
static void tray_on_command_cb(void *user, QTrayCmd cmd, int arg_idx, const char *arg_str);
static bool tray_should_quit_on_close_cb(void *user);
static void tray_on_system_endsession_cb(void *user);
static void tray_on_power_event_cb(void *user, UINT msg, WPARAM wp, LPARAM lp);

static bool browse_exe_cb(
    QAppState *st,
    char *out_path,
    size_t path_cap,
    char *out_name,
    size_t name_cap,
    char *out_label,
    size_t label_cap)
{
    if (!st || !st->backend || !out_path || path_cap == 0) return false;
    QBackend *be = (QBackend *)st->backend;
    /* Always use the native Windows common item dialog so a Cancel never returns a
     * stale previous selection and repeatedly adds the same executable. */
    return qapp_browse_for_exe(be->hwnd, out_path, path_cap, out_name, name_cap, out_label, label_cap);
}

static void refresh_lid_policy_cb(QAppState *st) {
    if (!st) return;
    char err[192] = "";
    if (!qpower_query_lid_policy(&st->lid_policy, err, sizeof(err)) && err[0]) {
        qstate_push_toast(st, CUI_TONE_WARNING, "Lid policy read failed", err);
    }
}

static bool apply_lid_do_nothing_cb(QAppState *st, bool apply_ac, bool apply_dc) {
    if (!st) return false;
    if (!st->is_admin) {
        qstate_push_toast(st, CUI_TONE_WARNING, "Administrator privileges required",
                          "Elevate Qarch as Administrator to modify Windows lid-close power policy.");
        return false;
    }
    char err[256] = "";
    if (!qpower_set_lid_do_nothing(apply_ac, apply_dc, err, sizeof(err))) {
        qstate_push_toast(st, CUI_TONE_DANGER, "Failed updating lid policy", err[0] ? err : "powercfg error");
        return false;
    }
    qpower_query_lid_policy(&st->lid_policy, NULL, 0);
    qstate_push_toast(st, CUI_TONE_SUCCESS, "Lid-close policy updated",
                      "Windows lid-close action set to 'Do nothing' for selected power source(s).");
    return true;
}

static bool launch_verified_update_cb(QAppState *st) {
    if (!st) return false;
    if (!st->update_verified_installer[0]) {
        qstate_push_toast(st, CUI_TONE_DANGER, "No verified update ready",
                          "Download and verify both SHA-256 checksum and Authenticode signature first.");
        return false;
    }
    char err[256] = "";
    if (!qupdate_verify_authenticode(st->update_verified_installer, err, sizeof(err))) {
        q_strlcpy(st->update_action_err, err[0] ? err : "Authenticode verification failed", sizeof(st->update_action_err));
        st->update_verified_installer[0] = '\0';
        qstate_push_toast(st, CUI_TONE_DANGER, "Installer blocked (signature check failed)", st->update_action_err);
        return false;
    }
    if (st->update_res.manifest.sha256[0]) {
        char actual_sha[68] = "";
        if (!qupdate_compute_sha256_file(st->update_verified_installer, actual_sha, err, sizeof(err)) ||
            !q_strieq(actual_sha, st->update_res.manifest.sha256)) {
            q_strlcpy(st->update_action_err, "SHA-256 verification failed before launch.", sizeof(st->update_action_err));
            st->update_verified_installer[0] = '\0';
            qstate_push_toast(st, CUI_TONE_DANGER, "Installer blocked (checksum mismatch)", st->update_action_err);
            return false;
        }
    }
    wchar_t wpath[1024];
    int n = MultiByteToWideChar(CP_UTF8, 0, st->update_verified_installer, -1, wpath, 1024);
    if (n <= 0) return false;
    HINSTANCE res = ShellExecuteW(NULL, L"open", wpath, NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)res <= 32) {
        snprintf(st->update_action_err, sizeof(st->update_action_err), "ShellExecuteW failed (%ld)", (long)(INT_PTR)res);
        qstate_push_toast(st, CUI_TONE_DANGER, "Failed to launch installer", st->update_action_err);
        return false;
    }
    qstate_push_toast(st, CUI_TONE_SUCCESS, "Installer launched", st->update_verified_installer);
    return true;
}

static void request_elevate_ex_cb(QAppState *st, bool auto_connect) {
    if (!st || !st->backend) return;
    QBackend *be = (QBackend *)st->backend;
    save_now_cb(st);
    qai_wfp_clear(&st->ai_wfp);
    qhotspot_cleanup_on_exit(&st->hotspot_st);
    {
        const char *ih = qarch_normalize_local_host(st->data.settings.inbound_host, st->data.settings.allow_lan);
        int mp = st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080;
        qsys_clear_qarch_system_proxy(ih, mp, NULL, 0);
        st->sys_proxy_active = qsys_is_system_proxy_active();
    }
    if (st->connected || st->local_proxy_active) {
        qcore_rpc_stop(be->core, NULL, 0);
        st->connected = false;
        st->local_proxy_active = false;
    }
    qcore_shutdown(be->core);
    be->core_active_mode_valid = false;

    /* Remove tray icon cleanly before spawning elevated instance so zero duplicate tray icons linger */
    if (be->tray) {
        qtray_destroy(be->tray);
        be->tray = NULL;
    }

    char args[768] = "";
    if (st->config_dir[0] && st->override_cfg_mode) {
        snprintf(args, sizeof(args), "--config-dir \"%s\"", st->config_dir);
    }
    if (auto_connect) {
        if (args[0]) q_strlcat(args, " ", sizeof(args));
        q_strlcat(args, "--auto-connect", sizeof(args));
    }

    char err[256] = "";
    q_strlcat(args, " --wait-restart", sizeof(args));
    if (qsys_relaunch_as_admin(args, err, sizeof(err))) {
        st->allow_quit = true;
        if (be->app) cui_app_quit(be->app);
    } else {
        qstate_push_toast(st, CUI_TONE_DANGER, "Elevation cancelled", err[0] ? err : "UAC prompt declined");
        if (be->hwnd && !be->tray) {
            QTrayCallbacks tray_cb = {
                .user = be,
                .fill_snapshot = tray_fill_snapshot_cb,
                .get_profiles = tray_get_profiles_cb,
                .on_command = tray_on_command_cb,
                .should_quit_on_close = tray_should_quit_on_close_cb,
                .on_system_endsession = tray_on_system_endsession_cb,
                .on_power_event = tray_on_power_event_cb
            };
            be->tray = qtray_create(be->hwnd, cui_app_ui(be->app), st->svg, &tray_cb);
        }
        if (be->core_exe_path[0]) {
            qcore_launch(be->core, be->core_exe_path, st->config_dir, st->data.settings.debug_core, NULL, 0);
            st->core_alive = qcore_is_alive(be->core);
            st->core_pid = qcore_pid(be->core);
        }
    }
}

static void request_elevate_cb(QAppState *st) {
    request_elevate_ex_cb(st, false);
}

static void request_elevate_tun_cb(QAppState *st, bool auto_connect) {
    request_elevate_ex_cb(st, auto_connect);
}

static bool apply_autostart_cb(QAppState *st, bool enable) {
    if (!st) return false;
    if (st->override_cfg_mode) {
        qstate_push_toast(st, CUI_TONE_WARNING, "Autostart disabled in sandbox mode",
                          "Windows startup task is untouched during --config-dir runs.");
        return false;
    }
    char err[256] = "";
    if (!qsys_set_elevated_autostart_task("QarchDesktop", "--minimized", enable, err, sizeof(err))) {
        qstate_push_toast(st, CUI_TONE_DANGER, "Autostart update failed", err[0] ? err : "Task Scheduler error");
        return false;
    }
    st->data.settings.start_with_system = enable;
    st->dirty_save = true;
    st->save_dirty_since = -1.0;
    return true;
}

static void restart_core_cb(QAppState *st) {
    if (!st || !st->backend) return;
    if (st->busy) {
        qstate_push_toast(st, CUI_TONE_WARNING, "Operation in progress", "Wait for the current task before restarting core.");
        return;
    }
    char reconn_id[48] = "";
    if (st->connected && st->data.settings.active_profile_id[0]) {
        q_strlcpy(reconn_id, st->data.settings.active_profile_id, sizeof(reconn_id));
    }
    dispatch_job_cb(st, QJOB_DISCONNECT, "__restart_core__", reconn_id, NULL, 0);
}

static void restart_program_cb(QAppState *st) {
    if (!st || !st->backend) return;
    QBackend *be = (QBackend *)st->backend;
    save_now_cb(st);
    qai_wfp_clear(&st->ai_wfp);
    qhotspot_cleanup_on_exit(&st->hotspot_st);
    {
        const char *ih = qarch_normalize_local_host(st->data.settings.inbound_host, st->data.settings.allow_lan);
        int mp = st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080;
        qsys_clear_qarch_system_proxy(ih, mp, NULL, 0);
        st->sys_proxy_active = qsys_is_system_proxy_active();
    }
    if (st->connected || st->local_proxy_active) {
        qcore_rpc_stop(be->core, NULL, 0);
        st->connected = false;
        st->local_proxy_active = false;
    }
    qcore_shutdown(be->core);
    be->core_active_mode_valid = false;

    if (be->tray) {
        qtray_destroy(be->tray);
        be->tray = NULL;
    }

    char args[600] = "";
    if (st->override_cfg_mode && st->config_dir[0]) {
        qsys_build_relaunch_args(st->config_dir, false, false, false, args, sizeof(args));
    }
    char err[256] = "";
    q_strlcat(args, " --wait-restart", sizeof(args));
    bool relaunched = qsys_relaunch_self(args, err, sizeof(err));
    if (!relaunched) {
        relaunched = qsys_relaunch_as_admin(args[0] ? args : NULL, err, sizeof(err));
    }
    if (relaunched) {
        st->allow_quit = true;
        if (be->app) cui_app_quit(be->app);
    } else {
        qstate_push_toast(st, CUI_TONE_DANGER, "Restart failed", err[0] ? err : "Unable to relaunch QarchDesktop");
        if (be->hwnd && !be->tray) {
            QTrayCallbacks tray_cb = {
                .user = be,
                .fill_snapshot = tray_fill_snapshot_cb,
                .get_profiles = tray_get_profiles_cb,
                .on_command = tray_on_command_cb,
                .should_quit_on_close = tray_should_quit_on_close_cb,
                .on_system_endsession = tray_on_system_endsession_cb,
                .on_power_event = tray_on_power_event_cb
            };
            be->tray = qtray_create(be->hwnd, cui_app_ui(be->app), st->svg, &tray_cb);
        }
        if (be->core_exe_path[0]) {
            qcore_launch(be->core, be->core_exe_path, st->config_dir, st->data.settings.debug_core, NULL, 0);
            st->core_alive = qcore_is_alive(be->core);
            st->core_pid = qcore_pid(be->core);
        }
    }
}

/* ---- Native System Tray Callbacks ---- */

static void sync_tray_indicator(QAppState *st, QBackend *be) {
    if (!st || !be || !be->tray) return;
    bool cur_conn = st->connected;
    qtray_set_status_color(be->tray,st->connected,st->connected && st->data.settings.conn_mode==QMODE_TUN,st->hotspot_st.active);
    bool cur_busy = st->busy;
    bool cur_err = st->conn_has_error;
    bool cur_lp = (!st->connected && st->local_proxy_active);
    int cur_lport = cur_lp ? (st->local_proxy_port > 0 ? st->local_proxy_port : 2080) : 0;
    QConnMode cur_mode = st->data.settings.conn_mode;
    const char *cur_id = st->data.settings.active_profile_id;
    char eff_note[96] = "";
    if (st->conn_status_note[0]) {
        q_strlcpy(eff_note, st->conn_status_note, sizeof(eff_note));
    } else if (cur_lp) {
        snprintf(eff_note, sizeof(eff_note), "Local Proxy :%d", cur_lport);
    }
    if (!be->tray_last_init ||
        be->tray_last_connected != cur_conn ||
        be->tray_last_busy != cur_busy ||
        be->tray_last_error != cur_err ||
        be->tray_last_local_proxy != cur_lp ||
        be->tray_last_local_port != cur_lport ||
        be->tray_last_mode != cur_mode ||
        !q_streq(be->tray_last_note, eff_note) ||
        !q_streq(be->tray_last_profile, cur_id)) {
        const QProfile *act = qappdata_find_profile(&st->data, cur_id);
        qtray_update_ex(be->tray, cur_conn, cur_busy, cur_err,
                        eff_note, qarch_mode_display_name(cur_mode), act ? act->name : NULL);
        be->tray_last_init = true;
        be->tray_last_connected = cur_conn;
        be->tray_last_busy = cur_busy;
        be->tray_last_error = cur_err;
        be->tray_last_local_proxy = cur_lp;
        be->tray_last_local_port = cur_lport;
        be->tray_last_mode = cur_mode;
        q_strlcpy(be->tray_last_note, eff_note, sizeof(be->tray_last_note));
        q_strlcpy(be->tray_last_profile, cur_id, sizeof(be->tray_last_profile));
    }
}

static void tray_fill_snapshot_cb(void *user, QTraySnapshot *out) {
    QBackend *be = (QBackend *)user;
    if (!be || !be->st_ptr || !out) return;
    QAppState *st = be->st_ptr;
    out->connected = st->connected;
    out->busy = st->busy;
    out->has_error = st->conn_has_error;
    out->local_proxy_active = st->local_proxy_active;
    out->local_proxy_port = st->local_proxy_port > 0 ? st->local_proxy_port : st->data.settings.mixed_port;
    q_strlcpy(out->status_note, st->conn_status_note, sizeof(out->status_note));
    out->conn_mode = st->data.settings.conn_mode;
    out->routing_mode = st->data.dns.routing_mode;
    out->start_with_system = st->data.settings.start_with_system;
    out->remember_last_profile = st->data.settings.remember_last_profile;
    out->allow_lan = st->data.settings.allow_lan;
    out->minimize_to_tray = st->data.settings.minimize_to_tray;
    q_strlcpy(out->active_profile_id, st->data.settings.active_profile_id, sizeof(out->active_profile_id));
    const QProfile *act = qappdata_find_profile(&st->data, st->data.settings.active_profile_id);
    if (act) q_strlcpy(out->active_profile_name, act->name, sizeof(out->active_profile_name));
}

static int tray_get_profiles_cb(void *user, QTrayProfileEntry *out_items, int max_items) {
    QBackend *be = (QBackend *)user;
    if (!be || !be->st_ptr || !out_items || max_items <= 0) return 0;
    QAppState *st = be->st_ptr;
    int cnt = 0;
    for (int i = 0; i < st->data.profile_count && cnt < max_items; i++) {
        const QProfile *p = &st->data.profiles[i];
        QTrayProfileEntry *dst = &out_items[cnt++];
        memset(dst, 0, sizeof(*dst));
        q_strlcpy(dst->id, p->id, sizeof(dst->id));
        const QGroup *g = qappdata_find_group(&st->data, p->group_id);
        q_strlcpy(dst->group_name, g && g->name[0] ? g->name : "Default", sizeof(dst->group_name));
        q_strlcpy(dst->name, p->name[0] ? p->name : p->server, sizeof(dst->name));
        dst->latency_ms = p->latency_ms;
        dst->active = q_streq(p->id, st->data.settings.active_profile_id);
    }
    return cnt;
}

static bool tray_should_quit_on_close_cb(void *user) {
    QBackend *be = (QBackend *)user;
    if (!be || !be->st_ptr) return true;
    return be->st_ptr->allow_quit || !be->st_ptr->data.settings.minimize_to_tray;
}

static void tray_on_system_endsession_cb(void *user) {
    QBackend *be = (QBackend *)user;
    if (!be || !be->st_ptr) return;
    QAppState *st = be->st_ptr;
    qai_wfp_clear(&st->ai_wfp);
    qhotspot_cleanup_on_exit(&st->hotspot_st);
    {
        const char *ih = qarch_normalize_local_host(st->data.settings.inbound_host, st->data.settings.allow_lan);
        int mp = st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080;
        qsys_clear_qarch_system_proxy(ih, mp, NULL, 0);
        st->sys_proxy_active = qsys_is_system_proxy_active();
    }
    if (st->connected || st->local_proxy_active) {
        qcore_rpc_stop(be->core, NULL, 0);
        st->connected = false;
        st->local_proxy_active = false;
    }
    be->core_active_mode_valid = false;
    save_now_cb(st);
}

static void tray_on_power_event_cb(void *user, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg != WM_POWERBROADCAST) return;
    QBackend *be = (QBackend *)user;
    if (!be || !be->st_ptr) return;
    QAppState *st = be->st_ptr;

    QPowerAction pact = qpower_handle_message(
        &st->power_mon, wp, lp, st->data.settings.keep_connected_on_sleep_lid, st->connected);
    if (pact == QPOWER_ACT_SUSPEND_TEARDOWN) {
        {
            const char *ih = qarch_normalize_local_host(st->data.settings.inbound_host, st->data.settings.allow_lan);
            int mp = st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080;
            qsys_clear_qarch_system_proxy(ih, mp, NULL, 0);
            st->sys_proxy_active = qsys_is_system_proxy_active();
        }
        if (st->connected || st->local_proxy_active) {
            qcore_rpc_stop(be->core, NULL, 0);
            st->connected = false;
            st->local_proxy_active = false;
        }
        be->core_active_mode_valid = false;
        q_strlcpy(st->conn_status_note, "Preparing for sleep", sizeof(st->conn_status_note));
        qstate_push_log(st, CUI_LOG_INFO, 0.0,
                        "Power suspend: tore down active tunnel cleanly prior to sleep.");
        sync_tray_indicator(st, be);
    } else if (pact == QPOWER_ACT_WAKE_RECONNECT) {
        st->conn_has_error = false;
        q_strlcpy(st->conn_status_note, "Reconnecting after wake", sizeof(st->conn_status_note));
        qstate_push_log(st, CUI_LOG_INFO, 0.0,
                        "Power resume: scheduling bounded tunnel recovery after wake.");
        sync_tray_indicator(st, be);
        if (be->app) {
            cui_ctx *ui = cui_app_ui(be->app);
            if (ui) cui_request_redraw(ui);
        }
    } else if (pact == QPOWER_ACT_DISPLAY_OFF || pact == QPOWER_ACT_DISPLAY_ON) {
        qstate_push_log(st, CUI_LOG_INFO, 0.0,
                        st->power_mon.status_detail[0] ? st->power_mon.status_detail : "Display power state changed.");
    }
}

static void tray_on_command_cb(void *user, QTrayCmd cmd, int arg_idx, const char *arg_str) {
    QBackend *be = (QBackend *)user;
    if (!be || !be->st_ptr) return;
    QAppState *st = be->st_ptr;

    switch (cmd) {
    case QTRAY_CMD_SHOW_WINDOW:
        qtray_show_window(be->tray);
        break;

    case QTRAY_CMD_TOGGLE_CONNECT:
        if (st->busy || st->connected) {
            dispatch_job_cb(st, QJOB_DISCONNECT, NULL, NULL, NULL, 0);
        } else if (st->data.settings.conn_mode == QMODE_TUN && !st->is_admin) {
            request_elevate_tun_cb(st, true);
        } else {
            dispatch_job_cb(st, QJOB_CONNECT, st->data.settings.active_profile_id, NULL, NULL, 0);
        }
        break;

    case QTRAY_CMD_SELECT_MODE:
        if (arg_idx >= (int)QMODE_PROXY && arg_idx <= (int)QMODE_DNS) {
            QConnMode m = (QConnMode)arg_idx;
            if (m != st->data.settings.conn_mode || (m == QMODE_TUN && !st->is_admin)) {
                bool was_connected = st->connected;
                qsettings_set_conn_mode(&st->data.settings, &st->data.dns, m);
                qstate_sync_settings_mirrors(st);
                qstate_rebuild_live_config(st);
                st->dirty_save = true;
                st->save_dirty_since = -1.0;
                save_now_cb(st);
                if (m == QMODE_TUN && !st->is_admin) {
                    request_elevate_tun_cb(st, was_connected);
                } else if (st->connected) {
                    dispatch_job_cb(st, QJOB_CONNECT, st->data.settings.active_profile_id, NULL, NULL, 0);
                }
            }
        }
        break;

    case QTRAY_CMD_SELECT_ROUTING:
        if (arg_idx >= (int)QROUTE_RULE && arg_idx <= (int)QROUTE_DIRECT) {
            QRoutingMode rm = (QRoutingMode)arg_idx;
            if (rm != st->data.dns.routing_mode) {
                st->data.dns.routing_mode = rm;
                qstate_sync_settings_mirrors(st);
                qstate_rebuild_live_config(st);
                st->dirty_save = true;
                st->save_dirty_since = -1.0;
                if (st->connected) {
                    dispatch_job_cb(st, QJOB_CONNECT, st->data.settings.active_profile_id, NULL, NULL, 0);
                } else if (st->data.settings.auto_local_proxy && st->data.settings.active_profile_id[0]) {
                    dispatch_job_cb(st, QJOB_LOCAL_PROXY_START, st->data.settings.active_profile_id, NULL, NULL, 0);
                }
            }
        }
        break;

    case QTRAY_CMD_SELECT_PROFILE:
        if (arg_str && arg_str[0] && qappdata_find_profile(&st->data, arg_str)) {
            q_strlcpy(st->data.settings.active_profile_id, arg_str, sizeof(st->data.settings.active_profile_id));
            q_strlcpy(st->selected_profile_id, arg_str, sizeof(st->selected_profile_id));
            qstate_rebuild_live_config(st);
            st->dirty_save = true;
            st->save_dirty_since = -1.0;
            if (st->connected) {
                dispatch_job_cb(st, QJOB_CONNECT, arg_str, NULL, NULL, 0);
            } else if (st->data.settings.auto_local_proxy) {
                dispatch_job_cb(st, QJOB_LOCAL_PROXY_START, arg_str, NULL, NULL, 0);
            }
        }
        break;

    case QTRAY_CMD_TOGGLE_AUTOSTART:
        apply_autostart_cb(st, !st->data.settings.start_with_system);
        break;

    case QTRAY_CMD_TOGGLE_REMEMBER_LAST:
        st->data.settings.remember_last_profile = !st->data.settings.remember_last_profile;
        st->dirty_save = true;
        st->save_dirty_since = -1.0;
        break;

    case QTRAY_CMD_TOGGLE_ALLOW_LAN:
        qsettings_set_allow_lan(&st->data.settings, !st->data.settings.allow_lan);
        qstate_sync_settings_mirrors(st);
        qstate_rebuild_live_config(st);
        st->dirty_save = true;
        st->save_dirty_since = -1.0;
        if (st->connected) {
            dispatch_job_cb(st, QJOB_CONNECT, st->data.settings.active_profile_id, NULL, NULL, 0);
        } else if (st->data.settings.auto_local_proxy && st->data.settings.active_profile_id[0]) {
            dispatch_job_cb(st, QJOB_LOCAL_PROXY_START, st->data.settings.active_profile_id, NULL, NULL, 0);
        }
        break;

    case QTRAY_CMD_RESTART_CORE:
        restart_core_cb(st);
        break;

    case QTRAY_CMD_RESTART_PROGRAM:
        restart_program_cb(st);
        break;

    case QTRAY_CMD_EXIT:
        st->allow_quit = true;
        if (be->app) cui_app_quit(be->app);
        break;

    default:
        break;
    }

    sync_tray_indicator(st, be);
    if (be->app) {
        cui_ctx *ui = cui_app_ui(be->app);
        if (ui) cui_request_redraw(ui);
    }
}

/* ---- Headless Smoke Screenshot Renderer ---- */

static int render_smoke_shot(
    const char *path,
    const char *exe_dir,
    QSvgAssets *svg,
    const char *emoji_path,
    QNavPage page,
    int subtab,
    int modal_kind, /* 0=none, 1=sub_mgr, 2=qr_dlg, 3=row_menu */
    bool connected_state,
    bool dark,
    float w,
    float h,
    float scale,
    int frames)
{
    cui_sw_renderer *sw = cui_sw_create();
    cui_ctx *ui = cui_create(&(cui_ctx_desc){
        .renderer = cui_sw_iface(sw),
        .theme = dark ? CUI_THEME_DARK : CUI_THEME_LIGHT,
        .accent = CUI_ACCENT_GREEN
    });
    if (!sw || !ui) {
        if (ui) cui_destroy(ui);
        if (sw) cui_sw_destroy(sw);
        return 1;
    }
    cui_set_viewport(ui, w, h, scale);
    qarch_load_app_fonts(ui, exe_dir, emoji_path);
    if (svg) {
        cui_set_flag_drawer(ui, qsvg_cui_flag_drawer, svg);
    }

    QAppState st;
    qstate_init(&st, "");
    qstate_populate_smoke_demo(&st);
    st.svg = svg;
    st.page = page;
    st.data.settings.mobile_layout = w < 600;
    if (page == QPAGE_LOGS_CORE) st.logs_subtab = subtab;
    if (page == QPAGE_ROUTING_DNS) st.routing_subtab = subtab;
    if (page == QPAGE_SETTINGS) st.settings_subtab = subtab;
    st.theme_idx = dark ? 0 : 1;
    st.data.settings.theme_mode = st.theme_idx;
    if (!connected_state) {
        st.connected = false;
        st.sys_proxy_active = false;
        qstate_reset_live_throughput(&st, true);
        qstate_clear_connections(&st);
        memset(&st.geo_exit, 0, sizeof(st.geo_exit));
    }
    if (modal_kind == 1) {
        st.sub_mgr_open = true;
    } else if (modal_kind == 2) {
        qstate_open_qr(&st, "\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA Frankfurt Core \xE2\x9A\xA1 Reality",
                       "vless://b831381d-6324-4d53-ad4f-8cda48b30811@fra-edge-01.qarch.example:443?security=reality&sni=www.cloudflare.com&fp=chrome#Frankfurt%20Core");
    } else if (modal_kind == 3) {
        st.smoke_open_first_row_menu = true;
    }

    cui_input_mouse_leave(ui);
    for (int f = 0; f < frames; f++) {
        cui_begin_frame(ui, 1.0f / 60.0f);
        qarch_ui_frame(ui, &st);
        cui_end_frame(ui);
    }

    const cui_draw_data *dd = cui_get_draw_data(ui);
    int pw = dd->width_px;
    int ph = dd->height_px;
    unsigned char *px = (unsigned char *)malloc((size_t)pw * (size_t)ph * 4);
    bool ok = false;
    if (px) {
        cui_sw_render(sw, dd, px, pw, ph, pw * 4, CUI_SW_RGBA);
        ok = cui_write_png(path, px, pw, ph, pw * 4);
        free(px);
    }

    qstate_drop_discovered_textures(&st, ui);
    if (st.qr_tex && st.qr_tex_ctx == ui) {
        cui_image_destroy(ui, st.qr_tex);
        st.qr_tex = 0;
        st.qr_tex_ctx = NULL;
    }
    if (st.logo_tex && st.logo_ctx == ui) {
        cui_image_destroy(ui, st.logo_tex);
        st.logo_tex = 0;
        st.logo_ctx = NULL;
    }
    if (svg) qsvg_drop_textures(svg, ui);
    qstate_free(&st);
    cui_destroy(ui);
    cui_sw_destroy(sw);
    return ok ? 0 : 1;
}

static int run_smoke_screenshots(const char *out_dir) {
    if (!qsys_ensure_dir(out_dir)) {
        fprintf(stderr, "Failed to create screenshot output directory: %s\n", out_dir);
        return 1;
    }

    char exe_dir[512] = "";
    qarch_exe_dir(exe_dir, sizeof(exe_dir));
    QSvgAssets *svg = qsvg_init(exe_dir);
    char emoji_path[1024] = "";
    qsvg_find_emoji_font_path(exe_dir, emoji_path, sizeof(emoji_path));

    static const struct {
        const char *filename;
        QNavPage page;
        int subtab;
        int modal_kind;
        bool connected_state;
        bool dark;
        float w;
        float h;
    } shots[] = {
        { "qarch-mode-mobile.png", QPAGE_DASHBOARD, 0, 0, false, true, 418.0f, 728.0f },
        { "qarch-mode-desktop.png", QPAGE_DASHBOARD, 0, 0, false, true, 1078.0f, 728.0f },
        { "qarch-profiles-mobile.png", QPAGE_PROFILES, 0, 0, true, true, 418.0f, 728.0f },
        { "qarch-settings-mobile.png", QPAGE_SETTINGS, 0, 0, true, true, 418.0f, 728.0f },
        { "qarch-dashboard-dark.png",     QPAGE_DASHBOARD,   0, 0, true,  true,  996.0f, 651.0f },
        { "qarch-dashboard-off-dark.png", QPAGE_DASHBOARD,   0, 0, false, true,  996.0f, 651.0f },
        { "qarch-dashboard-light.png",    QPAGE_DASHBOARD,   0, 0, true,  false, 996.0f, 651.0f },
        { "qarch-profiles-dark.png",      QPAGE_PROFILES,    0, 0, true,  true,  996.0f, 651.0f },
        { "qarch-profiles-900-dark.png",  QPAGE_PROFILES,    0, 0, true,  true,   900.0f, 560.0f },
        { "qarch-profiles-light.png",     QPAGE_PROFILES,    0, 0, true,  false, 996.0f, 651.0f },
        { "qarch-profiles-menu-dark.png", QPAGE_PROFILES,    0, 3, true,  true,  996.0f, 651.0f },
        { "qarch-subs-dark.png",          QPAGE_PROFILES,    0, 1, true,  true,  996.0f, 651.0f },
        { "qarch-qr-dark.png",            QPAGE_PROFILES,    0, 2, true,  true,  996.0f, 651.0f },
        { "qarch-connections-dark.png",   QPAGE_CONNECTIONS, 0, 0, true,  true,  996.0f, 651.0f },
        { "qarch-quick-shield-dark.png",  QPAGE_ROUTING_DNS, 0, 0, true,  true,  996.0f, 651.0f },
        { "qarch-quick-shield-light.png", QPAGE_ROUTING_DNS, 0, 0, true,  false, 996.0f, 651.0f },
        { "qarch-dns-dark.png",           QPAGE_ROUTING_DNS, 1, 0, true,  true,  996.0f, 651.0f },
        { "qarch-rules-dark.png",         QPAGE_ROUTING_DNS, 2, 0, true,  true,  996.0f, 651.0f },
        { "qarch-logs-dark.png",          QPAGE_LOGS_CORE,   0, 0, true,  true,  996.0f, 651.0f },
        { "qarch-configjson-dark.png",    QPAGE_LOGS_CORE,   1, 0, true,  true,  996.0f, 651.0f },
        { "qarch-settings-dark.png",      QPAGE_SETTINGS,    0, 0, true,  true,  996.0f, 651.0f },
        { "qarch-ai-proxy-dark.png",      QPAGE_SETTINGS,    1, 0, true,  true,  996.0f, 651.0f },
        { "qarch-hotspot-power-dark.png", QPAGE_SETTINGS,    2, 0, true,  true,  996.0f, 651.0f },
        { "qarch-updates-dark.png",       QPAGE_SETTINGS,    3, 0, true,  true,  996.0f, 651.0f }
    };

    int fails = 0;
    char full_path[1024];
    for (size_t i = 0; i < sizeof(shots) / sizeof(shots[0]); i++) {
        snprintf(full_path, sizeof(full_path), "%s/%s", out_dir, shots[i].filename);
        int rc = render_smoke_shot(full_path, exe_dir, svg, emoji_path, shots[i].page, shots[i].subtab, shots[i].modal_kind,
                                   shots[i].connected_state, shots[i].dark, shots[i].w, shots[i].h, 1.0f, 45);
        if (rc != 0) fails++;
        fprintf(stderr, "%s %s\n", rc == 0 ? "wrote" : "FAILED", full_path);
    }
    qsvg_shutdown(svg, NULL);
    return fails ? 1 : 0;
}

/* ---- Desktop Entry Point ---- */

#define INSTANCE_NAME L"Local\\Qarch.Desktop.SingleInstance"
#define WINDOW_MARK L"Qarch.Desktop.MainWindow"
static BOOL CALLBACK activate_existing(HWND w, LPARAM unused) {
    (void)unused;
    if (!GetPropW(w, WINDOW_MARK)) return TRUE;
    ShowWindowAsync(w, IsIconic(w) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(w);
    return FALSE;
}

int main(int argc, char **argv) {
    bool restarting = false;
    const char *override_cfg_dir = NULL;
    const char *smoke_out_dir = NULL;
    bool start_minimized = false;
    bool auto_connect_arg = false;
    bool elevated_attempt = false;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--wait-restart")) restarting = true;
        else if (strcmp(argv[i], "--config-dir") == 0 && i + 1 < argc) {
            override_cfg_dir = argv[++i];
        } else if (strcmp(argv[i], "--smoke-screenshot") == 0 && i + 1 < argc) {
            smoke_out_dir = argv[++i];
        } else if (strcmp(argv[i], "--minimized") == 0) {
            start_minimized = true;
        } else if (strcmp(argv[i], "--auto-connect") == 0) {
            auto_connect_arg = true;
        } else if (strcmp(argv[i], "--qarch-elevated-attempt") == 0) {
            elevated_attempt = true;
        }
    }

    if (smoke_out_dir && smoke_out_dir[0]) {
        return run_smoke_screenshots(smoke_out_dir);
    }

    if (!restarting) {
        HANDLE existing = OpenMutexW(SYNCHRONIZE, FALSE, INSTANCE_NAME);
        if (existing) {
            CloseHandle(existing);
            if (!start_minimized) EnumWindows(activate_existing, 0);
            return 0;
        }
    }
    char portable_dir[512] = "";
    char portable_marker[600] = "";
    qarch_exe_dir(portable_dir, sizeof(portable_dir));
    snprintf(portable_marker, sizeof(portable_marker), "%s\\portable.flag", portable_dir);
    if (!override_cfg_dir && GetFileAttributesA(portable_marker) != INVALID_FILE_ATTRIBUTES) {
        size_t used = strlen(portable_dir);
        snprintf(portable_dir + used, sizeof(portable_dir) - used, "\\data");
        override_cfg_dir = portable_dir;
    }

    /* App must only start with Administrator access: always request UAC if unelevated and refuse unelevated startup. */
    if (!qsys_is_elevated()) {
        char relaunch_args[768] = "";
        qsys_build_relaunch_args(override_cfg_dir, start_minimized, auto_connect_arg, true,
                                 relaunch_args, sizeof(relaunch_args));
        char elev_err[256] = "";
        if (!elevated_attempt &&
            qsys_relaunch_as_admin(relaunch_args[0] ? relaunch_args : NULL, elev_err, sizeof(elev_err))) {
            return 0;
        }
        MessageBoxW(
            NULL,
            L"Qarch can only start with Administrator access so TUN, DNS, WFP, and system network connections work reliably.\n\n"
            L"Please accept the Windows Administrator (UAC) prompt when starting the app.",
            L"Qarch - Administrator Access Required",
            MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
        return 1;
    }

    char cfg_dir[512] = "";
    /* Main thread owns the mutex through final proxy and core cleanup. */
    HANDLE instance = CreateMutexW(NULL, FALSE, INSTANCE_NAME);
    if (!instance) return 1;
    DWORD acquired = WaitForSingleObject(instance, restarting ? 60000 : 0);
    if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) {
        CloseHandle(instance);
        if (!start_minimized) EnumWindows(activate_existing, 0);
        return acquired == WAIT_TIMEOUT ? 0 : 1;
    }
    if (!qsys_get_app_data_dir(override_cfg_dir, cfg_dir, sizeof(cfg_dir))) {
        q_strlcpy(cfg_dir, ".", sizeof(cfg_dir));
    }

    char exe_dir[512] = "";
    qarch_exe_dir(exe_dir, sizeof(exe_dir));

    QAppState st;
    qstate_init(&st, cfg_dir);
    st.override_cfg_mode = (override_cfg_dir != NULL && override_cfg_dir[0] != '\0');
    st.svg = qsvg_init(exe_dir);

    char load_err[256] = "";
    if (!qstorage_load(cfg_dir, &st.data, load_err, sizeof(load_err)) && load_err[0]) {
        qstate_push_log(&st, CUI_LOG_WARN, 0.0, load_err);
        qstate_push_toast(&st, CUI_TONE_WARNING, "Loaded defaults", load_err);
    }

    /* Migrate legacy Split Tunneling rules into Quick Shield & disable legacy split block */
    if (st.data.split.enabled) {
        if (st.data.split.mode == QSPLIT_EXCLUSIVE) {
            for (int i = 0; i < st.data.split_app_count; i++) {
                const QSplitAppEntry *sa = &st.data.split_apps[i];
                if (!sa->enabled) continue;
                const char *tok = sa->exe_path[0] ? sa->exe_path : sa->exe_name;
                if (tok && tok[0]) {
                    q_token_list_add_unique(st.data.dns.bypass_apps, sizeof(st.data.dns.bypass_apps), tok, true);
                }
            }
            for (int i = 0; i < st.data.split_dest_count; i++) {
                const QSplitDestRule *dr = &st.data.split_dests[i];
                if (!dr->enabled || !dr->value[0]) continue;
                if (dr->kind == QDEST_IPV4 || dr->kind == QDEST_IPV6 || dr->kind == QDEST_CIDR) {
                    q_token_list_add_unique(st.data.dns.bypass_ips, sizeof(st.data.dns.bypass_ips), dr->value, false);
                } else {
                    q_token_list_add_unique(st.data.dns.bypass_domains, sizeof(st.data.dns.bypass_domains), dr->value, false);
                }
            }
        }
        st.data.split.enabled = false;
        st.dirty_save = true;
        st.save_dirty_since = -1.0;
    }

    qstate_sync_settings_mirrors(&st);
    qstate_rebuild_live_config(&st);

    /* Restore cached update info into visible state if present */
    if (st.data.settings.update_last_checked > 0) {
        st.update_res.checked = true;
        st.update_res.from_cache = true;
        st.update_res.checked_at = st.data.settings.update_last_checked;
        if (st.data.settings.update_cached_version[0]) {
            st.update_res.manifest.valid = true;
            q_strlcpy(st.update_res.manifest.version, st.data.settings.update_cached_version, sizeof(st.update_res.manifest.version));
            q_strlcpy(st.update_res.manifest.release_date, st.data.settings.update_cached_date, sizeof(st.update_res.manifest.release_date));
            q_strlcpy(st.update_res.manifest.sha256, st.data.settings.update_cached_sha256, sizeof(st.update_res.manifest.sha256));
            q_strlcpy(st.update_res.manifest.download_url, st.data.settings.update_cached_download_url, sizeof(st.update_res.manifest.download_url));
            q_strlcpy(st.update_res.manifest.notes, st.data.settings.update_cached_notes, sizeof(st.update_res.manifest.notes));
            st.update_res.update_available = qupdate_compare_semver(st.update_res.manifest.version, QARCH_APP_VERSION) > 0;
            snprintf(st.update_res.status_text, sizeof(st.update_res.status_text),
                     st.update_res.update_available ? "Update v%s available (cached)" : "Up to date (cached v%s)",
                     st.update_res.manifest.version);
        }
    }

    st.is_admin = qsys_is_elevated();
    st.sys_proxy_active = qsys_is_system_proxy_active();

    /* Startup hygiene & crash/exit safety: register proxy reset hooks and clear any orphaned Qarch proxy. */
    {
        int mport = st.data.settings.mixed_port > 0 ? st.data.settings.mixed_port : 2080;
        const char *ih = qarch_normalize_local_host(st.data.settings.inbound_host, st.data.settings.allow_lan);
        update_emergency_proxy_target(ih, mport);
        atexit(emergency_clear_proxy);
        SetConsoleCtrlHandler(qarch_console_ctrl_handler, TRUE);
        if (st.sys_proxy_active &&
            (qsys_is_system_proxy_matching(ih, mport) || qsys_is_system_proxy_matching("127.0.0.1", mport)) &&
            !qsys_is_tcp_port_listening("127.0.0.1", mport, 60)) {
            qsys_clear_qarch_system_proxy(ih, mport, NULL, 0);
            st.sys_proxy_active = qsys_is_system_proxy_active();
            qstate_push_log(&st, CUI_LOG_WARN, 0.0,
                            "Cleared orphaned system proxy left from an ungraceful previous exit.");
        }
    }

    /* Refresh elevated startup task path when autostart is active (only outside isolated --config-dir runs) */
    if (!st.override_cfg_mode && st.data.settings.start_with_system) {
        qsys_set_elevated_autostart_task("QarchDesktop", "--minimized", true, NULL, 0);
    }

    QBackend be;
    memset(&be, 0, sizeof(be));
    q_strlcpy(be.config_dir, cfg_dir, sizeof(be.config_dir));
    be.core = qcore_create();
    be.st_ptr = &st;
    InitializeCriticalSection(&be.lock);
    be.wake_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    be.last_poll_dispatch = qarch_now_sec();
    be.next_poll_time = be.last_poll_dispatch;
    be.last_sub_auto_check = be.last_poll_dispatch;
    be.last_resize_check = be.last_poll_dispatch;
    be.last_ai_eval = be.last_poll_dispatch;
    be.last_hotspot_poll = be.last_poll_dispatch;

    if (qcore_find_executable(be.core_exe_path, sizeof(be.core_exe_path))) {
        q_strlcpy(st.core_exe_path, be.core_exe_path, sizeof(st.core_exe_path));
        char launch_err[256] = "";
        if (qcore_launch(be.core, be.core_exe_path, cfg_dir, st.data.settings.debug_core, launch_err, sizeof(launch_err))) {
            st.core_alive = true;
            st.core_pid = qcore_pid(be.core);

            QPbIsPrivilegedResp priv;
            memset(&priv, 0, sizeof(priv));
            if (qcore_rpc_is_privileged(be.core, &priv, NULL, 0)) {
                if (priv.has_privilege) st.is_admin = true;
                qpb_is_privileged_resp_free(&priv);
            }

            QPbDefaultInterfaceResp iface;
            memset(&iface, 0, sizeof(iface));
            if (qcore_rpc_get_default_interface(be.core, &iface, NULL, 0)) {
                if (iface.name && iface.name[0]) q_strlcpy(st.default_iface, iface.name, sizeof(st.default_iface));
                qpb_default_interface_resp_free(&iface);
            }
        } else if (launch_err[0]) {
            qstate_push_log(&st, CUI_LOG_ERROR, 0.0, launch_err);
        }
    } else {
        qstate_push_log(&st, CUI_LOG_WARN, 0.0, "QarchCore.exe not found next to binary or in runtime/");
    }

    st.backend = &be;
    st.dispatch_job = dispatch_job_cb;
    st.request_elevate = request_elevate_cb;
    st.request_elevate_tun = request_elevate_tun_cb;
    st.save_now = save_now_cb;
    st.apply_window_size = apply_window_size_cb;
    st.window_action = window_action_cb;
    st.save_qr_png = save_qr_png_cb;
    st.apply_autostart = apply_autostart_cb;
    st.restart_core = restart_core_cb;
    st.restart_program = restart_program_cb;
    st.browse_exe = browse_exe_cb;
    st.refresh_ai_status = refresh_ai_status_cb;
    st.refresh_lid_policy = refresh_lid_policy_cb;
    st.apply_lid_do_nothing = apply_lid_do_nothing_cb;
    st.launch_verified_update = launch_verified_update_cb;

    be.worker_thread = CreateThread(NULL, 0, worker_proc, &be, 0, NULL);
    be.background_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (be.background_event) be.background_thread = CreateThread(NULL, 0, background_proc, &be, 0, NULL);

    /* One-shot startup public IP & country detection + installed app discovery */
    dispatch_job_cb(&st, QJOB_GEO_LOOKUP, "original", "direct://", NULL, 0);
    dispatch_job_cb(&st, QJOB_DISCOVER_APPS, NULL, NULL, NULL, 0);

    st.data.settings.mobile_layout = true;
    int init_w = 420;
    st.data.settings.window_width=init_w;
    st.data.settings.remember_window_size=true;
    int init_h = 760;
    st.data.settings.window_height=init_h;
    cui_app *app = cui_app_create(&(cui_app_desc){
        .title = "Qarch",
        .width = init_w,
        .height = init_h,
        .min_width = 418,
        .min_height = 628,
        .hidden = start_minimized,
        .theme = st.theme_idx == 0 ? CUI_THEME_DARK : CUI_THEME_LIGHT,
        .accent = CUI_ACCENT_GREEN
    });
    if (!app) {
        EnterCriticalSection(&be.lock);
        be.stop_requested = true;
        LeaveCriticalSection(&be.lock);
        stop_workers(&be);
        CloseHandle(be.wake_event);
        DeleteCriticalSection(&be.lock);
        qsvg_shutdown(st.svg, NULL);
        st.svg = NULL;
        qcore_destroy(be.core);
        qstate_free(&st);
        return 1;
    }

    cui_ctx *init_ui = cui_app_ui(app);
    if (init_ui) {
        qarch_load_app_fonts(init_ui, exe_dir, NULL);
        cui_set_flag_drawer(init_ui, qsvg_cui_flag_drawer, st.svg);
    }

    be.app = app;
    be.hwnd = (HWND)cui_app_native_window(app);
    SetPropW(be.hwnd, WINDOW_MARK, (HANDLE)1);
    if (be.hwnd) {
        HINSTANCE hi = GetModuleHandleW(NULL);
        HICON big_ico = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(QARCH_APP_ICON_ID), IMAGE_ICON,
                                          GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
        HICON sml_ico = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(QARCH_APP_ICON_ID), IMAGE_ICON,
                                          GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
        if (big_ico) SendMessageW(be.hwnd, WM_SETICON, ICON_BIG, (LPARAM)big_ico);
        if (sml_ico) SendMessageW(be.hwnd, WM_SETICON, ICON_SMALL, (LPARAM)sml_ico);

        be.titlebar_theme = (st.theme_idx == 0) ? 1 : 0;
        qwin_apply_titlebar_theme(be.hwnd, st.theme_idx == 0);
        LONG_PTR style=GetWindowLongPtrW(be.hwnd,GWL_STYLE);
        SetWindowLongPtrW(be.hwnd,GWL_STYLE,(style & ~(WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZEBOX)) | WS_POPUP);
        SetWindowPos(be.hwnd,NULL,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);
        qwin_apply_outer_logical(be.hwnd, init_w, init_h);
        HMENU system_menu=GetSystemMenu(be.hwnd,FALSE);
        if(system_menu) { EnableMenuItem(system_menu,SC_SIZE,MF_BYCOMMAND|MF_GRAYED); EnableMenuItem(system_menu,SC_MAXIMIZE,MF_BYCOMMAND|MF_GRAYED); }
        qwin_measure_outer_logical(be.hwnd, &be.last_win_w, &be.last_win_h);

        QTrayCallbacks tray_cb = {
            .user = &be,
            .fill_snapshot = tray_fill_snapshot_cb,
            .get_profiles = tray_get_profiles_cb,
            .on_command = tray_on_command_cb,
            .should_quit_on_close = tray_should_quit_on_close_cb,
            .on_system_endsession = tray_on_system_endsession_cb,
            .on_power_event = tray_on_power_event_cb
        };
        be.tray = qtray_create(be.hwnd, init_ui, st.svg, &tray_cb);
        qpower_register(&st.power_mon, be.hwnd);
        qpower_query_lid_policy(&st.lid_policy, NULL, 0);
        qhotspot_probe_capability(&st.hotspot_cap, st.is_admin);
        st.hotspot_probed = true;
        refresh_ai_status_cb(&st);
        sync_tray_indicator(&st, &be);
    }

    /* Auto-connect via --auto-connect (post-UAC elevation for TUN) or remember_last_profile;
     * otherwise auto-start standby NekoRay local HTTP/SOCKS listener on the active profile. */
    if ((auto_connect_arg || st.data.settings.remember_last_profile) &&
        st.data.settings.active_profile_id[0] &&
        qappdata_find_profile(&st.data, st.data.settings.active_profile_id)) {
        if (st.data.settings.conn_mode == QMODE_TUN && !st.is_admin) {
            qstate_push_toast(&st, CUI_TONE_WARNING, "Auto-connect skipped",
                              "Last mode was TUN, which requires Administrator privileges.");
            if (st.data.settings.auto_local_proxy) {
                dispatch_job_cb(&st, QJOB_LOCAL_PROXY_START, st.data.settings.active_profile_id, NULL, NULL, 0);
            }
        } else {
            const QProfile *act = qappdata_find_profile(&st.data, st.data.settings.active_profile_id);
            const char *gid = (act && act->group_id[0]) ? act->group_id : st.data.settings.active_group_id;
            if (!gid || !gid[0]) gid = st.data.group_count > 0 ? st.data.groups[0].id : NULL;
            if (!(st.data.settings.auto_connection && dispatch_auto_best_group(&st, gid))) {
                dispatch_job_cb(&st, QJOB_CONNECT, st.data.settings.active_profile_id, NULL, NULL, 0);
            }
        }
    } else if (st.data.settings.auto_local_proxy) {
        if ((!st.data.settings.active_profile_id[0] || !qappdata_find_profile(&st.data, st.data.settings.active_profile_id)) &&
            st.data.profile_count > 0) {
            q_strlcpy(st.data.settings.active_profile_id, st.data.profiles[0].id, sizeof(st.data.settings.active_profile_id));
            q_strlcpy(st.selected_profile_id, st.data.profiles[0].id, sizeof(st.selected_profile_id));
            st.dirty_save = true;
            if (st.save_dirty_since <= 0.0) st.save_dirty_since = -1.0;
        }
        if (st.data.settings.active_profile_id[0] &&
            qappdata_find_profile(&st.data, st.data.settings.active_profile_id)) {
            dispatch_job_cb(&st, QJOB_LOCAL_PROXY_START, st.data.settings.active_profile_id, NULL, NULL, 0);
        }
    }

    be.next_update_check = qarch_now_sec() + 10.0;
    while (cui_app_frame(app)) {
        cui_ctx *ui = cui_app_ui(app);

        int want_title_dark = (st.theme_idx == 0) ? 1 : 0;
        if (be.hwnd && be.titlebar_theme != want_title_dark) {
            be.titlebar_theme = want_title_dark;
            qwin_apply_titlebar_theme(be.hwnd, want_title_dark == 1);
        }

        /* Drain completed background RPC/HTTP results */
        QJobResult *res;
        while ((res = pop_result(&be)) != NULL) {
            apply_job_result(&st, &be, res);
            job_result_free(res);
        }

        /* Drain stdout/stderr log lines from QarchCore.exe */
        QCoreLogItem logs[64];
        int lcnt = qcore_drain_logs(be.core, logs, 64);
        for (int i = 0; i < lcnt; i++) {
            qstate_push_log(&st, (int)logs[i].level, logs[i].timestamp, logs[i].text);
        }
        qcore_free_log_items(logs, lcnt);

        /* Refresh core alive indicator cleanly */
        bool fresh = qcore_try_status(be.core, &st.core_alive, &st.core_pid);
        if (fresh && !st.busy && (st.connected || st.local_proxy_active) && !st.core_alive) {
            bool was_full = st.connected;
            st.connected = false;
            st.local_proxy_active = false;
            be.core_active_mode_valid = false;
            qstate_reset_live_throughput(&st, false);
            qstate_clear_connections(&st);
            if (was_full) {
                st.conn_has_error = true;
                q_strlcpy(st.conn_status_note, "Connection needs attention", sizeof(st.conn_status_note));
                dispatch_job_cb(&st, QJOB_LOCAL_PROXY_STOP, "__core_exit__", NULL, NULL, 0);
                if (st.hotspot_st.active && st.is_admin) {
                    qhotspot_set_fail_closed_block(true, true, NULL, 0);
                }
                refresh_ai_status_cb(&st);
                st.geo_exit_gen++;
                memset(&st.geo_exit, 0, sizeof(st.geo_exit));
                st.geo_exit_loading = false;
                dispatch_job_cb(&st, QJOB_GEO_LOOKUP, "original", "direct://", NULL, 0);
                qstate_push_log(&st, CUI_LOG_ERROR, 0.0, "QarchCore process exited unexpectedly; tunnel stopped.");
                qstate_push_toast(&st, CUI_TONE_DANGER, "Core exited unexpectedly", "Check Logs & Core for details.");
            } else {
                st.local_proxy_has_error = true;
                q_strlcpy(st.local_proxy_error, "QarchCore process exited unexpectedly.", sizeof(st.local_proxy_error));
                qstate_push_log(&st, CUI_LOG_WARN, 0.0, "QarchCore exited unexpectedly; standby local HTTP/SOCKS proxy stopped.");
            }
        }

        /* Sleep/wake bounded recovery state machine */
        if (st.power_mon.state == QPOWER_RECONNECTING && st.power_mon.desired_reconnect &&
            !st.connected && !st.busy) {
            ULONGLONG tick = GetTickCount64();
            if (tick >= st.power_mon.next_retry_tick) {
                char net_iface[64] = "";
                if (qpower_is_default_network_ready(net_iface, sizeof(net_iface)) &&
                    st.data.settings.active_profile_id[0] &&
                    qappdata_find_profile(&st.data, st.data.settings.active_profile_id)) {
                    q_strlcpy(st.conn_status_note, "Reconnecting after wake", sizeof(st.conn_status_note));
                    if (qpower_schedule_next_retry(&st.power_mon, tick)) {
                        dispatch_job_cb(&st, QJOB_CONNECT, st.data.settings.active_profile_id, NULL, NULL, 0);
                    } else {
                        st.conn_has_error = true;
                        q_strlcpy(st.conn_status_note, "Connection needs attention", sizeof(st.conn_status_note));
                        qstate_push_toast(&st, CUI_TONE_DANGER, "Wake reconnect failed",
                                          "Exceeded retry budget after wake. Click Connect to retry manually.");
                    }
                } else {
                    if (!qpower_schedule_next_retry(&st.power_mon, tick)) {
                        st.conn_has_error = true;
                        q_strlcpy(st.conn_status_note, "Connection needs attention", sizeof(st.conn_status_note));
                        qstate_push_toast(&st, CUI_TONE_DANGER, "Network unavailable after wake",
                                          "No active network adapter came online within recovery window.");
                    }
                }
            }
        }

        double now = qarch_now_sec();
        if (!st.update_checking && !st.update_downloading && now >= be.next_update_check) {
            be.next_update_check = now + QARCH_UPDATE_CACHE_TTL_SEC;
            dispatch_job_cb(&st, QJOB_CHECK_UPDATES, "auto", NULL, NULL, 0);
        }
        bool minimized = be.hwnd && (IsIconic(be.hwnd) || !IsWindowVisible(be.hwnd));
        bool core_streaming = (st.connected || st.local_proxy_active);
        if (!minimized && be.was_minimized && core_streaming && st.core_alive) {
            be.next_poll_time = now;
        }
        be.was_minimized = minimized;

        /* Periodic 0.5s (2 Hz) live stats/connections poll while connected or standby local proxy active & window visible */
        const double poll_interval = 0.5;
        if (!minimized && !st.busy && core_streaming && st.core_alive && now >= be.next_poll_time) {
            be.last_poll_dispatch = now;
            dispatch_job_cb(&st, QJOB_POLL_LIVE, NULL, NULL, NULL, 0);
            be.next_poll_time = now + poll_interval;
        }

        /* Periodic 3s AI Force Proxy process/leak check + WFP sync */
        if ((now - be.last_ai_eval) >= 3.0 &&
            (st.data.ai_target_count > 0 || (st.page == QPAGE_SETTINGS && st.settings_subtab == 1))) {
            be.last_ai_eval = now;
            refresh_ai_status_cb(&st);
        }

        /* Periodic 4s Wi-Fi Hotspot client ARP poll while active */
        if (st.hotspot_st.active && (now - be.last_hotspot_poll) >= 4.0) {
            be.last_hotspot_poll = now;
            dispatch_job_cb(&st, QJOB_HOTSPOT_REFRESH, NULL, NULL, NULL, 0);
        }

        /* Keep Hotspot capability & TUN status fresh on entry or every 3s while on Hotspot tab */
        bool on_hotspot_tab = (st.page == QPAGE_SETTINGS && st.settings_subtab == 2);
        bool entered_hotspot = on_hotspot_tab && !(be.last_ui_page == QPAGE_SETTINGS && be.last_settings_subtab == 2);
        if (on_hotspot_tab && !st.hotspot_busy &&
            (entered_hotspot || (now - be.last_hotspot_cap_refresh) >= 3.0)) {
            be.last_hotspot_cap_refresh = now;
            dispatch_job_cb(&st, QJOB_HOTSPOT_REFRESH, NULL, NULL, NULL, 0);
        }
        be.last_ui_page = st.page;
        be.last_settings_subtab = st.settings_subtab;

        /* Periodic 15s check for subscription auto-update intervals */
        if (!st.busy && st.sync_all_count == 0 && (now - be.last_sub_auto_check) >= 15.0) {
            be.last_sub_auto_check = now;
            int64_t now_epoch = (int64_t)time(NULL);
            for (int i = 0; i < st.data.group_count; i++) {
                QGroup *g = &st.data.groups[i];
                if (g->is_subscription && g->sub_url[0] && g->auto_update_minutes > 0 && g->last_updated > 0) {
                    if (now_epoch - g->last_updated >= (int64_t)g->auto_update_minutes * 60LL) {
                        g->last_updated = now_epoch;
                        dispatch_job_cb(&st, QJOB_SYNC_SUBSCRIPTION, g->id, g->sub_url, NULL, 0);
                        break;
                    }
                }
            }
        }

        /* Debounced persistent settings/profile flush (avoids synchronous disk churn on every toggle/keystroke) */
        if (st.dirty_save && st.save_dirty_since > 0.0 && (now - st.save_dirty_since) >= 0.8) {
            save_now_cb(&st);
            be.win_size_dirty = false;
        }

        /* Track user drag-resize in logical outer units (throttled while visible & unzoomed) */
        if (be.hwnd && !minimized && !IsZoomed(be.hwnd) && (now - be.last_resize_check) >= 0.4) {
            be.last_resize_check = now;
            int mw = 0, mh = 0;
            qwin_measure_outer_logical(be.hwnd, &mw, &mh);
            if (mw >= 420 && mh >= 660 &&
                (abs(mw - be.last_win_w) >= 2 || abs(mh - be.last_win_h) >= 2)) {
                be.last_win_w = mw;
                be.last_win_h = mh;
                if (st.data.settings.remember_window_size) {
                    st.data.settings.window_width = mw;
                    st.data.settings.window_height = mh;
                    st.win_w_num = (double)mw;
                    st.win_h_num = (double)mh;
                    be.win_size_dirty = true;
                    be.win_resize_time = now;
                }
            }
        }
        if (be.win_size_dirty && (now - be.win_resize_time) >= 0.8) {
            save_now_cb(&st);
            be.win_size_dirty = false;
        }

        sync_tray_indicator(&st, &be);

        qarch_ui_frame(ui, &st);

        if (st.dirty_save && st.save_dirty_since < 0.0) {
            st.save_dirty_since = now;
        }

        /* Compute minimum wakeup AFTER qarch_ui_frame (cui_begin_frame clears previous wakeup). */
        float wake_s = -1.0f;
        if (st.power_mon.state == QPOWER_RECONNECTING) {
            wake_s = 0.25f;
        } else if (st.busy || st.hotspot_busy) {
            wake_s = 0.1f;
        } else if ((st.connected || st.local_proxy_active) && !minimized) {
            double rem = be.next_poll_time - qarch_now_sec();
            if (rem < 0.02) rem = 0.02;
            if (rem > 0.5) rem = 0.5;
            wake_s = (float)rem + 0.002f;
        }
        if ((st.dirty_save && st.save_dirty_since > 0.0) || be.win_size_dirty) {
            if (wake_s < 0.0f || wake_s > 0.85f) wake_s = 0.85f;
        }
        double update_wake = be.next_update_check - qarch_now_sec();
        if (update_wake < 1.0) update_wake = 1.0;
        if (wake_s < 0.0f || update_wake < wake_s) wake_s = (float)update_wake;
        if (wake_s > 0.0f) {
            cui_request_wakeup(ui, wake_s);
        }
    }

    /* Clean shutdown */
    EnterCriticalSection(&be.lock);
    be.stop_requested = true;
    be.hwnd = NULL;
    LeaveCriticalSection(&be.lock);
    stop_workers(&be);
    if (be.hotspot_thread) {
        WaitForSingleObject(be.hotspot_thread, INFINITE);
        CloseHandle(be.hotspot_thread);
        be.hotspot_thread = NULL;
    }

    QJobResult *rem_res;
    while ((rem_res = pop_result(&be)) != NULL) job_result_free(rem_res);
    while (be.req_head) {
        QJobRequest *r = be.req_head;
        be.req_head = r->next;
        job_request_free(r);
    }

    qai_wfp_clear(&st.ai_wfp);
    qhotspot_cleanup_on_exit(&st.hotspot_st);
    qpower_unregister(&st.power_mon);

    {
        const char *ih = qarch_normalize_local_host(st.data.settings.inbound_host, st.data.settings.allow_lan);
        int mp = st.data.settings.mixed_port > 0 ? st.data.settings.mixed_port : 2080;
        qsys_clear_qarch_system_proxy(ih, mp, NULL, 0);
        st.sys_proxy_active = qsys_is_system_proxy_active();
    }
    if (st.connected || st.local_proxy_active) {
        qcore_rpc_stop(be.core, NULL, 0);
        st.connected = false;
        st.local_proxy_active = false;
    }

    save_now_cb(&st);

    qtray_destroy(be.tray);
    be.tray = NULL;

    qstate_drop_discovered_textures(&st, cui_app_ui(app));
    if (st.qr_tex && st.qr_tex_ctx) {
        cui_image_destroy(st.qr_tex_ctx, st.qr_tex);
        st.qr_tex = 0;
        st.qr_tex_ctx = NULL;
    }
    if (st.logo_tex && st.logo_ctx) {
        cui_image_destroy(st.logo_ctx, st.logo_tex);
        st.logo_tex = 0;
        st.logo_ctx = NULL;
    }
    qsvg_shutdown(st.svg, cui_app_ui(app));
    st.svg = NULL;
    cui_app_destroy(app);
    qcore_shutdown(be.core);
    qcore_destroy(be.core);
    CloseHandle(be.wake_event);
    DeleteCriticalSection(&be.lock);
    qstate_free(&st);

    return 0;
}
