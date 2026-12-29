#ifndef QARCH_TRAY_WIN_H
#define QARCH_TRAY_WIN_H

#include "core/models.h"
#include "cui/cui.h"
#include "ui/svg_assets.h"

#include <stdbool.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

typedef enum QTrayCmd {
    QTRAY_CMD_NONE = 0,
    QTRAY_CMD_SHOW_WINDOW,
    QTRAY_CMD_TOGGLE_CONNECT,
    QTRAY_CMD_SELECT_MODE,     /* arg_idx = QConnMode (0=Proxy, 1=TUN, 2=DNS) */
    QTRAY_CMD_SELECT_ROUTING,  /* arg_idx = QRoutingMode (0=Rule, 1=Global, 2=Direct) */
    QTRAY_CMD_SELECT_PROFILE,  /* arg_str = profile_id */
    QTRAY_CMD_TOGGLE_AUTOSTART,
    QTRAY_CMD_TOGGLE_REMEMBER_LAST,
    QTRAY_CMD_TOGGLE_ALLOW_LAN,
    QTRAY_CMD_RESTART_CORE,
    QTRAY_CMD_RESTART_PROGRAM,
    QTRAY_CMD_EXIT
} QTrayCmd;

typedef struct QTrayProfileEntry {
    char id[48];
    char group_name[64];
    char name[96];
    int latency_ms;
    bool active;
} QTrayProfileEntry;

typedef struct QTraySnapshot {
    bool connected;
    bool busy;
    bool has_error;
    bool local_proxy_active;
    int local_proxy_port;
    char status_note[96];
    QConnMode conn_mode;
    QRoutingMode routing_mode;
    bool start_with_system;
    bool remember_last_profile;
    bool allow_lan;
    bool minimize_to_tray;
    char active_profile_id[48];
    char active_profile_name[128];
} QTraySnapshot;

typedef struct QTrayCallbacks {
    void *user;
    void (*fill_snapshot)(void *user, QTraySnapshot *out);
    int  (*get_profiles)(void *user, QTrayProfileEntry *out_items, int max_items);
    void (*on_command)(void *user, QTrayCmd cmd, int arg_idx, const char *arg_str);
    bool (*should_quit_on_close)(void *user);
    void (*on_system_endsession)(void *user);
    void (*on_power_event)(void *user, UINT msg, WPARAM wp, LPARAM lp);
} QTrayCallbacks;

typedef struct QTray QTray;

#ifdef _WIN32
QTray *qtray_create(HWND hwnd, cui_ctx *ui, const QSvgAssets *svg, const QTrayCallbacks *cb);
void   qtray_destroy(QTray *t);
void   qtray_update(QTray *t, bool connected, bool busy, const char *mode_label, const char *profile_name);
void   qtray_update_ex(QTray *t, bool connected, bool busy, bool has_error, const char *status_note, const char *mode_label, const char *profile_name);
void   qtray_set_status_color(QTray *t, bool connected, bool tun, bool hotspot);
void   qtray_reload_icons(QTray *t);
void   qtray_show_window(QTray *t);
void   qtray_hide_to_tray(QTray *t);
#endif

#endif
