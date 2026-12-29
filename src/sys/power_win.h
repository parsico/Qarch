#ifndef QARCH_POWER_WIN_H
#define QARCH_POWER_WIN_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum QPowerConnState {
    QPOWER_IDLE = 0,
    QPOWER_CONNECTING,
    QPOWER_CONNECTED,
    QPOWER_SLEEPING,
    QPOWER_RECONNECTING,
    QPOWER_NEEDS_ATTENTION
} QPowerConnState;

typedef enum QPowerAction {
    QPOWER_ACT_NONE = 0,
    QPOWER_ACT_SUSPEND_TEARDOWN,
    QPOWER_ACT_WAKE_RECONNECT,
    QPOWER_ACT_DISPLAY_OFF,
    QPOWER_ACT_DISPLAY_ON
} QPowerAction;

typedef struct QPowerLidPolicy {
    bool queried;
    DWORD ac_action; /* 0=Do nothing, 1=Sleep, 2=Hibernate, 3=Shut down */
    DWORD dc_action;
    char ac_label[32];
    char dc_label[32];
} QPowerLidPolicy;

typedef struct QPowerMonitor {
    HPOWERNOTIFY h_display;
    HPOWERNOTIFY h_lid;
    HPOWERNOTIFY h_session_disp;
    QPowerConnState state;
    bool display_off;
    bool lid_closed;
    bool suspended;
    bool desired_reconnect;
    int retry_attempt;
    int max_retries;
    ULONGLONG next_retry_tick;
    char status_detail[160];
} QPowerMonitor;

const char *qpower_state_label(QPowerConnState s);
void qpower_init(QPowerMonitor *pm);
void qpower_register(QPowerMonitor *pm, HWND hwnd);
void qpower_unregister(QPowerMonitor *pm);

/* Handle WM_POWERBROADCAST; updates monitor state & indicates requested recovery action. */
QPowerAction qpower_handle_message(
    QPowerMonitor *pm,
    WPARAM wparam,
    LPARAM lparam,
    bool keep_connected,
    bool currently_connected);

/* Bounded exponential backoff retry schedule (max 5 attempts). */
int qpower_next_backoff_ms(int attempt);
bool qpower_schedule_next_retry(QPowerMonitor *pm, ULONGLONG now_tick);
void qpower_mark_recovered(QPowerMonitor *pm);

/* Returns true if a non-loopback non-tunnel Windows adapter currently has IfOperStatusUp. */
bool qpower_is_default_network_ready(char *out_iface, size_t iface_cap);

/* Inspect and (with explicit consent + elevation) update Windows lid-close power policy. */
bool qpower_query_lid_policy(QPowerLidPolicy *out, char *out_err, size_t err_cap);
bool qpower_set_lid_do_nothing(bool apply_ac, bool apply_dc, char *out_err, size_t err_cap);

#endif
