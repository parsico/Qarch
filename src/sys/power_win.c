#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include "sys/power_win.h"
#include "sys/win_sys.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const GUID Q_GUID_CONSOLE_DISPLAY_STATE =
    { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
static const GUID Q_GUID_LIDSWITCH_STATE_CHANGE =
    { 0xba3e0f4d, 0xb817, 0x4094, { 0xa2, 0xd1, 0xd5, 0x63, 0x79, 0xe6, 0xa0, 0xf3 } };
static const GUID Q_GUID_SESSION_DISPLAY_STATUS =
    { 0x2b84c20e, 0xad23, 0x4ddf, { 0x93, 0xdb, 0x05, 0xff, 0xbd, 0x7e, 0xfc, 0xa5 } };

static const GUID Q_GUID_SYSTEM_BUTTON_SUBGROUP =
    { 0x4f971e89, 0xeebd, 0x4455, { 0xa8, 0xde, 0x9e, 0x59, 0x04, 0x0e, 0x73, 0x47 } };
static const GUID Q_GUID_LIDCLOSE_ACTION =
    { 0x5ca83367, 0x6e45, 0x459f, { 0xa2, 0x7b, 0x47, 0x6b, 0x1d, 0x01, 0xc9, 0x36 } };

const char *qpower_state_label(QPowerConnState s) {
    switch (s) {
    case QPOWER_CONNECTING:      return "Connecting";
    case QPOWER_CONNECTED:       return "Connected";
    case QPOWER_SLEEPING:        return "Preparing for sleep";
    case QPOWER_RECONNECTING:    return "Reconnecting after wake";
    case QPOWER_NEEDS_ATTENTION: return "Connection needs attention";
    default:                     return "Disconnected";
    }
}

void qpower_init(QPowerMonitor *pm) {
    if (!pm) return;
    memset(pm, 0, sizeof(*pm));
    pm->max_retries = 5;
}

typedef HPOWERNOTIFY (WINAPI *PFN_RegPower)(HANDLE, LPCGUID, DWORD);
typedef BOOL (WINAPI *PFN_UnregPower)(HPOWERNOTIFY);

void qpower_register(QPowerMonitor *pm, HWND hwnd) {
    if (!pm || !hwnd) return;
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (!u32) return;
    PFN_RegPower reg = (PFN_RegPower)(void *)GetProcAddress(u32, "RegisterPowerSettingNotification");
    if (!reg) return;
    if (!pm->h_display) pm->h_display = reg((HANDLE)hwnd, &Q_GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!pm->h_lid) pm->h_lid = reg((HANDLE)hwnd, &Q_GUID_LIDSWITCH_STATE_CHANGE, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!pm->h_session_disp) pm->h_session_disp = reg((HANDLE)hwnd, &Q_GUID_SESSION_DISPLAY_STATUS, DEVICE_NOTIFY_WINDOW_HANDLE);
}

void qpower_unregister(QPowerMonitor *pm) {
    if (!pm) return;
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    PFN_UnregPower unreg = u32 ? (PFN_UnregPower)(void *)GetProcAddress(u32, "UnregisterPowerSettingNotification") : NULL;
    if (unreg) {
        if (pm->h_display) unreg(pm->h_display);
        if (pm->h_lid) unreg(pm->h_lid);
        if (pm->h_session_disp) unreg(pm->h_session_disp);
    }
    pm->h_display = NULL;
    pm->h_lid = NULL;
    pm->h_session_disp = NULL;
}

int qpower_next_backoff_ms(int attempt) {
    static const int schedule[5] = { 1200, 2500, 5000, 9000, 15000 };
    if (attempt < 0) attempt = 0;
    if (attempt >= 5) return schedule[4];
    return schedule[attempt];
}

QPowerAction qpower_handle_message(
    QPowerMonitor *pm,
    WPARAM wparam,
    LPARAM lparam,
    bool keep_connected,
    bool currently_connected)
{
    if (!pm) return QPOWER_ACT_NONE;

    if (wparam == PBT_APMSUSPEND) {
        pm->suspended = true;
        if (keep_connected && (currently_connected || pm->desired_reconnect)) {
            pm->desired_reconnect = true;
            pm->retry_attempt = 0;
            pm->state = QPOWER_SLEEPING;
            q_strlcpy(pm->status_detail, "Preparing for sleep: closing stale tunnel cleanly.", sizeof(pm->status_detail));
            return QPOWER_ACT_SUSPEND_TEARDOWN;
        }
        return QPOWER_ACT_NONE;
    }

    if (wparam == PBT_APMRESUMESUSPEND || wparam == PBT_APMRESUMEAUTOMATIC) {
        pm->suspended = false;
        if (keep_connected && pm->desired_reconnect) {
            pm->state = QPOWER_RECONNECTING;
            pm->retry_attempt = 0;
            pm->next_retry_tick = GetTickCount64() + 1000;
            q_strlcpy(pm->status_detail, "Resumed from sleep: awaiting network adapter & reconnecting.", sizeof(pm->status_detail));
            return QPOWER_ACT_WAKE_RECONNECT;
        }
        return QPOWER_ACT_NONE;
    }

    if (wparam == PBT_POWERSETTINGCHANGE && lparam) {
        const POWERBROADCAST_SETTING *ps = (const POWERBROADCAST_SETTING *)lparam;
        if (memcmp(&ps->PowerSetting, &Q_GUID_CONSOLE_DISPLAY_STATE, sizeof(GUID)) == 0 && ps->DataLength >= sizeof(DWORD)) {
            DWORD val = *(const DWORD *)ps->Data;
            pm->display_off = (val == 0);
            if (val == 0) {
                if (keep_connected && currently_connected) {
                    pm->desired_reconnect = true;
                }
                return QPOWER_ACT_DISPLAY_OFF;
            }
            if (val == 1 && keep_connected && pm->desired_reconnect && !currently_connected) {
                pm->state = QPOWER_RECONNECTING;
                pm->retry_attempt = 0;
                pm->next_retry_tick = GetTickCount64() + 600;
                q_strlcpy(pm->status_detail, "Display awake: verifying & recovering VPN connection.", sizeof(pm->status_detail));
                return QPOWER_ACT_WAKE_RECONNECT;
            }
            return QPOWER_ACT_DISPLAY_ON;
        }
        if (memcmp(&ps->PowerSetting, &Q_GUID_LIDSWITCH_STATE_CHANGE, sizeof(GUID)) == 0 && ps->DataLength >= sizeof(DWORD)) {
            DWORD val = *(const DWORD *)ps->Data;
            pm->lid_closed = (val == 0);
            if (val == 1 && keep_connected && pm->desired_reconnect && !currently_connected) {
                pm->state = QPOWER_RECONNECTING;
                pm->retry_attempt = 0;
                pm->next_retry_tick = GetTickCount64() + 800;
                q_strlcpy(pm->status_detail, "Lid opened: verifying & recovering VPN connection.", sizeof(pm->status_detail));
                return QPOWER_ACT_WAKE_RECONNECT;
            }
        }
    }
    return QPOWER_ACT_NONE;
}

bool qpower_schedule_next_retry(QPowerMonitor *pm, ULONGLONG now_tick) {
    if (!pm) return false;
    int max_r = pm->max_retries > 0 ? pm->max_retries : 5;
    if (pm->retry_attempt >= max_r) {
        pm->state = QPOWER_NEEDS_ATTENTION;
        pm->desired_reconnect = false;
        snprintf(pm->status_detail, sizeof(pm->status_detail),
                 "Connection needs attention: recovery failed after %d attempts.", max_r);
        return false;
    }
    int delay_ms = qpower_next_backoff_ms(pm->retry_attempt);
    pm->retry_attempt++;
    pm->next_retry_tick = now_tick + (ULONGLONG)delay_ms;
    pm->state = QPOWER_RECONNECTING;
    snprintf(pm->status_detail, sizeof(pm->status_detail),
             "Reconnecting after wake (attempt %d/%d in %.1fs)...",
             pm->retry_attempt, max_r, delay_ms / 1000.0);
    return true;
}

void qpower_mark_recovered(QPowerMonitor *pm) {
    if (!pm) return;
    pm->desired_reconnect = false;
    pm->retry_attempt = 0;
    pm->next_retry_tick = 0;
    pm->state = QPOWER_CONNECTED;
    q_strlcpy(pm->status_detail, "VPN tunnel connected and verified.", sizeof(pm->status_detail));
}

bool qpower_is_default_network_ready(char *out_iface, size_t iface_cap) {
    if (out_iface && iface_cap) out_iface[0] = '\0';
    ULONG sz = 16384;
    PIP_ADAPTER_ADDRESSES addrs = (PIP_ADAPTER_ADDRESSES)malloc(sz);
    if (!addrs) return false;
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
        NULL, addrs, &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        PIP_ADAPTER_ADDRESSES na = (PIP_ADAPTER_ADDRESSES)realloc(addrs, sz);
        if (!na) { free(addrs); return false; }
        addrs = na;
        rc = GetAdaptersAddresses(AF_UNSPEC,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            NULL, addrs, &sz);
    }
    bool ready = false;
    if (rc == NO_ERROR) {
        for (PIP_ADAPTER_ADDRESSES a = addrs; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp) continue;
            if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL) continue;
            if (!a->FirstUnicastAddress) continue;
            if (out_iface && iface_cap && a->FriendlyName) {
                WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, out_iface, (int)iface_cap, NULL, NULL);
            }
            ready = true;
            break;
        }
    }
    free(addrs);
    return ready;
}

static const char *lid_action_label(DWORD v) {
    switch (v) {
    case 0: return "Do nothing";
    case 1: return "Sleep";
    case 2: return "Hibernate";
    case 3: return "Shut down";
    default: return "Unknown";
    }
}

typedef DWORD (WINAPI *PFN_PowerGetActiveScheme)(HKEY, GUID **);
typedef DWORD (WINAPI *PFN_PowerReadIndex)(HKEY, const GUID *, const GUID *, const GUID *, LPDWORD);
typedef DWORD (WINAPI *PFN_PowerWriteIndex)(HKEY, const GUID *, const GUID *, const GUID *, DWORD);
typedef DWORD (WINAPI *PFN_PowerSetActiveScheme)(HKEY, const GUID *);

bool qpower_query_lid_policy(QPowerLidPolicy *out, char *out_err, size_t err_cap) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (out_err && err_cap) out_err[0] = '\0';

    HMODULE pp = LoadLibraryW(L"powrprof.dll");
    if (!pp) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "powrprof.dll unavailable");
        return false;
    }
    PFN_PowerGetActiveScheme pGet = (PFN_PowerGetActiveScheme)(void *)GetProcAddress(pp, "PowerGetActiveScheme");
    PFN_PowerReadIndex pReadAC = (PFN_PowerReadIndex)(void *)GetProcAddress(pp, "PowerReadACValueIndex");
    PFN_PowerReadIndex pReadDC = (PFN_PowerReadIndex)(void *)GetProcAddress(pp, "PowerReadDCValueIndex");
    if (!pGet || !pReadAC || !pReadDC) {
        FreeLibrary(pp);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Power scheme APIs unavailable");
        return false;
    }

    GUID *scheme = NULL;
    if (pGet(NULL, &scheme) != ERROR_SUCCESS || !scheme) {
        FreeLibrary(pp);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to read active power scheme");
        return false;
    }
    DWORD ac = 1, dc = 1;
    pReadAC(NULL, scheme, &Q_GUID_SYSTEM_BUTTON_SUBGROUP, &Q_GUID_LIDCLOSE_ACTION, &ac);
    pReadDC(NULL, scheme, &Q_GUID_SYSTEM_BUTTON_SUBGROUP, &Q_GUID_LIDCLOSE_ACTION, &dc);
    LocalFree(scheme);
    FreeLibrary(pp);

    out->queried = true;
    out->ac_action = ac;
    out->dc_action = dc;
    q_strlcpy(out->ac_label, lid_action_label(ac), sizeof(out->ac_label));
    q_strlcpy(out->dc_label, lid_action_label(dc), sizeof(out->dc_label));
    return true;
}

bool qpower_set_lid_do_nothing(bool apply_ac, bool apply_dc, char *out_err, size_t err_cap) {
    if (out_err && err_cap) out_err[0] = '\0';
    if (!apply_ac && !apply_dc) return true;
    if (!qsys_is_elevated()) {
        if (out_err && err_cap) {
            snprintf(out_err, err_cap, "Administrator privileges required to modify Windows lid-close power policy.");
        }
        return false;
    }
    HMODULE pp = LoadLibraryW(L"powrprof.dll");
    if (!pp) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "powrprof.dll unavailable");
        return false;
    }
    PFN_PowerGetActiveScheme pGet = (PFN_PowerGetActiveScheme)(void *)GetProcAddress(pp, "PowerGetActiveScheme");
    PFN_PowerWriteIndex pWriteAC = (PFN_PowerWriteIndex)(void *)GetProcAddress(pp, "PowerWriteACValueIndex");
    PFN_PowerWriteIndex pWriteDC = (PFN_PowerWriteIndex)(void *)GetProcAddress(pp, "PowerWriteDCValueIndex");
    PFN_PowerSetActiveScheme pSet = (PFN_PowerSetActiveScheme)(void *)GetProcAddress(pp, "PowerSetActiveScheme");
    if (!pGet || !pWriteAC || !pWriteDC || !pSet) {
        FreeLibrary(pp);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Power scheme write APIs unavailable");
        return false;
    }
    GUID *scheme = NULL;
    if (pGet(NULL, &scheme) != ERROR_SUCCESS || !scheme) {
        FreeLibrary(pp);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to resolve active power scheme");
        return false;
    }
    DWORD rc = ERROR_SUCCESS;
    if (apply_ac) rc = pWriteAC(NULL, scheme, &Q_GUID_SYSTEM_BUTTON_SUBGROUP, &Q_GUID_LIDCLOSE_ACTION, 0);
    if (rc == ERROR_SUCCESS && apply_dc) {
        rc = pWriteDC(NULL, scheme, &Q_GUID_SYSTEM_BUTTON_SUBGROUP, &Q_GUID_LIDCLOSE_ACTION, 0);
    }
    if (rc == ERROR_SUCCESS) rc = pSet(NULL, scheme);
    LocalFree(scheme);
    FreeLibrary(pp);

    if (rc != ERROR_SUCCESS) {
        if (out_err && err_cap) {
            snprintf(out_err, err_cap, "Windows rejected lid-close policy update (error %lu).", (unsigned long)rc);
        }
        return false;
    }
    return true;
}
