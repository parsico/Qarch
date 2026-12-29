#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <tlhelp32.h>

#include "sys/ai_enforcer_win.h"
#include "util/str_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Minimal Win32 WFP ABI definitions for dynamic loading from fwpuclnt.dll ---- */
#define Q_RPC_C_AUTHN_WINNT 10
#define Q_FWP_ACTION_BLOCK  0x00000001u
#define Q_FWP_ACTION_PERMIT 0x00000002u

typedef enum Q_FWP_DATA_TYPE {
    Q_FWP_EMPTY = 0,
    Q_FWP_UINT8 = 1,
    Q_FWP_UINT32 = 3,
    Q_FWP_BYTE_BLOB_TYPE = 11,
    Q_FWP_V4_ADDR_MASK = 16,
    Q_FWP_V6_ADDR_MASK = 17
} Q_FWP_DATA_TYPE;

typedef enum Q_FWP_MATCH_TYPE {
    Q_FWP_MATCH_EQUAL = 0,
    Q_FWP_MATCH_NOT_EQUAL = 5
} Q_FWP_MATCH_TYPE;

typedef struct Q_FWP_BYTE_BLOB {
    UINT32 size;
    UINT8 *data;
} Q_FWP_BYTE_BLOB;

typedef struct Q_FWP_V4_ADDR_AND_MASK {
    UINT32 addr;
    UINT32 mask;
} Q_FWP_V4_ADDR_AND_MASK;

typedef struct Q_FWP_V6_ADDR_AND_MASK {
    UINT8 addr[16];
    UINT8 prefixLength;
} Q_FWP_V6_ADDR_AND_MASK;

typedef struct Q_FWP_VALUE0 {
    Q_FWP_DATA_TYPE type;
    union {
        UINT8 uint8;
        UINT32 uint32;
        Q_FWP_BYTE_BLOB *byteBlob;
    } u;
} Q_FWP_VALUE0;

typedef struct Q_FWP_CONDITION_VALUE0 {
    Q_FWP_DATA_TYPE type;
    union {
        UINT8 uint8;
        UINT32 uint32;
        Q_FWP_BYTE_BLOB *byteBlob;
        Q_FWP_V4_ADDR_AND_MASK *v4AddrMask;
        Q_FWP_V6_ADDR_AND_MASK *v6AddrMask;
    } u;
} Q_FWP_CONDITION_VALUE0;

typedef struct Q_FWPM_DISPLAY_DATA0 {
    wchar_t *name;
    wchar_t *description;
} Q_FWPM_DISPLAY_DATA0;

typedef struct Q_FWPM_SUBLAYER0 {
    GUID subLayerKey;
    Q_FWPM_DISPLAY_DATA0 displayData;
    UINT16 flags;
    GUID *providerKey;
    Q_FWP_BYTE_BLOB providerData;
    UINT16 weight;
} Q_FWPM_SUBLAYER0;

typedef struct Q_FWPM_FILTER_CONDITION0 {
    GUID fieldKey;
    Q_FWP_MATCH_TYPE matchType;
    Q_FWP_CONDITION_VALUE0 conditionValue;
} Q_FWPM_FILTER_CONDITION0;

typedef struct Q_FWPM_ACTION0 {
    UINT32 type;
    GUID filterType;
} Q_FWPM_ACTION0;

typedef struct Q_FWPM_FILTER0 {
    GUID filterKey;
    Q_FWPM_DISPLAY_DATA0 displayData;
    UINT32 flags;
    GUID *providerKey;
    Q_FWP_BYTE_BLOB providerData;
    GUID layerKey;
    GUID subLayerKey;
    Q_FWP_VALUE0 weight;
    UINT32 numFilterConditions;
    Q_FWPM_FILTER_CONDITION0 *filterCondition;
    Q_FWPM_ACTION0 action;
    union {
        UINT64 rawContext;
        GUID providerContextKey;
    } u;
    GUID *reserved;
    UINT64 filterId;
    Q_FWP_VALUE0 effectiveWeight;
} Q_FWPM_FILTER0;

/* Dedicated Qarch AI Fail-Closed sublayer & layer/condition GUIDs */
static const GUID QARCH_AI_SUBLAYER_GUID =
    { 0x8a4d2c19, 0x3b71, 0x4e52, { 0x91, 0x22, 0x5c, 0x41, 0x77, 0x10, 0x99, 0x01 } };
static const GUID Q_FWPM_LAYER_ALE_AUTH_CONNECT_V4 =
    { 0xc38d57d1, 0x05a7, 0x4c33, { 0x90, 0x4f, 0x7f, 0xbc, 0xee, 0xe6, 0x0e, 0x82 } };
static const GUID Q_FWPM_LAYER_ALE_AUTH_CONNECT_V6 =
    { 0x4a72393b, 0x319f, 0x44bc, { 0x84, 0xc3, 0xba, 0x54, 0xdc, 0xb3, 0xb6, 0xb4 } };
static const GUID Q_FWPM_CONDITION_ALE_APP_ID =
    { 0xd78e1e87, 0x8644, 0x4ea5, { 0x94, 0x37, 0xd8, 0x09, 0xec, 0xef, 0xc9, 0x71 } };
static const GUID Q_FWPM_CONDITION_IP_REMOTE_ADDRESS =
    { 0xb235ae9a, 0x1d64, 0x49b8, { 0xa4, 0x4c, 0x5f, 0xf3, 0xd9, 0x09, 0x50, 0x45 } };

typedef DWORD (WINAPI *PFN_FwpmEngineOpen0)(const wchar_t *, UINT32, void *, void *, HANDLE *);
typedef DWORD (WINAPI *PFN_FwpmEngineClose0)(HANDLE);
typedef DWORD (WINAPI *PFN_FwpmSubLayerAdd0)(HANDLE, const Q_FWPM_SUBLAYER0 *, void *);
typedef DWORD (WINAPI *PFN_FwpmSubLayerDeleteByKey0)(HANDLE, const GUID *);
typedef DWORD (WINAPI *PFN_FwpmFilterAdd0)(HANDLE, const Q_FWPM_FILTER0 *, void *, UINT64 *);
typedef DWORD (WINAPI *PFN_FwpmFilterDeleteById0)(HANDLE, UINT64);
typedef DWORD (WINAPI *PFN_FwpmGetAppIdFromFileName0)(const wchar_t *, Q_FWP_BYTE_BLOB **);
typedef void  (WINAPI *PFN_FwpmFreeMemory0)(void **);

const char *qai_state_label(QAiEnforceState st) {
    switch (st) {
    case QAI_STATE_ROUTED:            return "Routed through VPN";
    case QAI_STATE_PARTIAL:           return "Partially protected";
    case QAI_STATE_COULD_NOT_ENFORCE: return "Could not enforce";
    default:                          return "Not detected";
    }
}

static bool token_matches_list(const char *csv, const char *exe_name) {
    if (!csv || !csv[0] || !exe_name || !exe_name[0]) return false;
    const char *p = csv;
    while (*p) {
        while (*p == ';' || *p == ',' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *end = p;
        while (*end && *end != ';' && *end != ',') end++;
        size_t len = (size_t)(end - p);
        while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
        if (len > 0 && strlen(exe_name) == len && _strnicmp(p, exe_name, len) == 0) {
            return true;
        }
        p = (*end) ? end + 1 : end;
    }
    return false;
}

static bool probe_common_install_path(const char *target_id, const char *explicit_path, char *out_path, size_t cap) {
    if (explicit_path && explicit_path[0]) {
        wchar_t wp[512];
        if (MultiByteToWideChar(CP_UTF8, 0, explicit_path, -1, wp, 512) > 0) {
            DWORD attr = GetFileAttributesW(wp);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                q_strlcpy(out_path, explicit_path, cap);
                return true;
            }
        }
    }

    char local[MAX_PATH] = "", pf[MAX_PATH] = "", appdata[MAX_PATH] = "";
    GetEnvironmentVariableA("LOCALAPPDATA", local, sizeof(local));
    GetEnvironmentVariableA("ProgramFiles", pf, sizeof(pf));
    GetEnvironmentVariableA("APPDATA", appdata, sizeof(appdata));

    char cands[6][512];
    int ccnt = 0;
    if (q_streq(target_id, "antigravity") || q_streq(target_id, "antigravity_ide")) {
        if (local[0]) snprintf(cands[ccnt++], 512, "%s\\Programs\\Antigravity\\Antigravity.exe", local);
        if (pf[0]) snprintf(cands[ccnt++], 512, "%s\\Antigravity\\Antigravity.exe", pf);
    } else if (q_streq(target_id, "vscode")) {
        if (local[0]) snprintf(cands[ccnt++], 512, "%s\\Programs\\Microsoft VS Code\\Code.exe", local);
        if (pf[0]) snprintf(cands[ccnt++], 512, "%s\\Microsoft VS Code\\Code.exe", pf);
    } else if (q_streq(target_id, "claude")) {
        if (local[0]) snprintf(cands[ccnt++], 512, "%s\\AnthropicClaude\\Claude.exe", local);
        if (local[0]) snprintf(cands[ccnt++], 512, "%s\\Programs\\Claude\\Claude.exe", local);
    } else if (q_streq(target_id, "codex")) {
        if (appdata[0]) snprintf(cands[ccnt++], 512, "%s\\npm\\codex.cmd", appdata);
        if (local[0]) snprintf(cands[ccnt++], 512, "%s\\Programs\\Codex\\codex.exe", local);
    }

    for (int i = 0; i < ccnt; i++) {
        wchar_t wp[512];
        if (MultiByteToWideChar(CP_UTF8, 0, cands[i], -1, wp, 512) > 0) {
            DWORD attr = GetFileAttributesW(wp);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                q_strlcpy(out_path, cands[i], cap);
                return true;
            }
        }
    }
    return false;
}

void qai_evaluate_targets(
    const QAppData *app,
    bool vpn_connected,
    bool is_admin,
    const QPbConnMeta *active_conns,
    int active_conn_count,
    const QAiWfpSession *wfp,
    QAiTargetStatus *out_statuses,
    int max_statuses,
    QAiLeakReport *out_leak)
{
    if (out_leak) memset(out_leak, 0, sizeof(*out_leak));
    if (!app) return;

    int count = app->ai_target_count;
    if (count > max_statuses) count = max_statuses;
    for (int i = 0; i < count; i++) {
        memset(&out_statuses[i], 0, sizeof(out_statuses[i]));
        q_strlcpy(out_statuses[i].id, app->ai_targets[i].id, sizeof(out_statuses[i].id));
        if (app->ai_targets[i].exe_path[0]) {
            q_strlcpy(out_statuses[i].resolved_path, app->ai_targets[i].exe_path, sizeof(out_statuses[i].resolved_path));
        }
    }

    /* 1. Snapshot running processes once for all AI targets */
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe;
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                char ename[128] = "";
                WideCharToMultiByte(CP_UTF8, 0, pe.szExeFile, -1, ename, sizeof(ename), NULL, NULL);
                if (!ename[0]) continue;

                char epath[512] = "";
                for (int i = 0; i < count; i++) {
                    const QAiAppTarget *t = &app->ai_targets[i];
                    if (token_matches_list(t->exe_names, ename) ||
                        (t->exe_path[0] && q_contains_ci(t->exe_path, ename))) {
                        if (!epath[0]) {
                            HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                            if (hp) {
                                wchar_t wfull[512];
                                DWORD sz = 512;
                                if (QueryFullProcessImageNameW(hp, 0, wfull, &sz)) {
                                    WideCharToMultiByte(CP_UTF8, 0, wfull, -1, epath, sizeof(epath), NULL, NULL);
                                }
                                CloseHandle(hp);
                            }
                        }
                        out_statuses[i].detected = true;
                        out_statuses[i].running = true;
                        if (epath[0] && !out_statuses[i].resolved_path[0]) {
                            q_strlcpy(out_statuses[i].resolved_path, epath, sizeof(out_statuses[i].resolved_path));
                        }
                    }
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    bool tun_mode = (app->settings.conn_mode == QMODE_TUN);
    bool dns_ok = app->dns.enable_dns && app->dns.dns_routing;
    bool ipv6_ok = app->dns.disable_ipv6;
    bool quic_ok = app->dns.block_quic;

    for (int i = 0; i < count; i++) {
        const QAiAppTarget *t = &app->ai_targets[i];
        QAiTargetStatus *st = &out_statuses[i];
        if (!st->detected && probe_common_install_path(t->id, t->exe_path, st->resolved_path, sizeof(st->resolved_path))) {
            st->detected = true;
        }
        if (!t->enabled) {
            st->state = st->detected ? QAI_STATE_NOT_DETECTED : QAI_STATE_NOT_DETECTED;
            q_strlcpy(st->reason, st->running ? "Running (Force Proxy disabled)" :
                      (st->detected ? "Installed (Force Proxy disabled)" : "Not detected"),
                      sizeof(st->reason));
            continue;
        }

        if (app->dns.routing_mode == QROUTE_DIRECT) {
            st->state = QAI_STATE_COULD_NOT_ENFORCE;
            q_strlcpy(st->reason, "Routing mode is Direct; AI traffic will not use VPN", sizeof(st->reason));
            continue;
        }

        if (vpn_connected) {
            bool saw_direct_conn = false;
            if (active_conns && active_conn_count > 0) {
                for (int c = 0; c < active_conn_count; c++) {
                    if (active_conns[c].process && token_matches_list(t->exe_names, active_conns[c].process)) {
                        if (active_conns[c].outbound && q_contains_ci(active_conns[c].outbound, "direct")) {
                            saw_direct_conn = true;
                        }
                    }
                }
            }
            if (saw_direct_conn) {
                st->state = QAI_STATE_PARTIAL;
                q_strlcpy(st->reason, "Active direct connection observed outside proxy", sizeof(st->reason));
            } else if (!st->detected) {
                st->state = QAI_STATE_NOT_DETECTED;
                q_strlcpy(st->reason, "Rule armed in sing-box; executable not found yet", sizeof(st->reason));
            } else if (!tun_mode) {
                st->state = QAI_STATE_PARTIAL;
                q_strlcpy(st->reason, "Proxy Mode only covers proxy-aware apps; use TUN Mode for OS-level enforcement", sizeof(st->reason));
            } else if (!dns_ok || !ipv6_ok || !quic_ok) {
                st->state = QAI_STATE_PARTIAL;
                q_strlcpy(st->reason, "TUN active, but DNS/IPv6/QUIC leak hardening incomplete", sizeof(st->reason));
            } else {
                st->state = QAI_STATE_ROUTED;
                q_strlcpy(st->reason, st->running ? "Running; TCP/UDP/DNS forced via TUN proxy" : "Installed; TUN rule active", sizeof(st->reason));
            }
        } else {
            if (t->fail_closed) {
                if (wfp && wfp->active && st->resolved_path[0]) {
                    st->wfp_blocked = true;
                    st->state = QAI_STATE_COULD_NOT_ENFORCE;
                    q_strlcpy(st->reason, "VPN disconnected; WFP fail-closed block preventing direct traffic", sizeof(st->reason));
                } else if (!is_admin) {
                    st->state = QAI_STATE_COULD_NOT_ENFORCE;
                    q_strlcpy(st->reason, "VPN disconnected; Admin required for WFP fail-closed block", sizeof(st->reason));
                } else {
                    st->state = QAI_STATE_COULD_NOT_ENFORCE;
                    q_strlcpy(st->reason, "VPN disconnected; path unresolved for WFP rule", sizeof(st->reason));
                }
            } else {
                st->state = st->detected ? QAI_STATE_PARTIAL : QAI_STATE_NOT_DETECTED;
                q_strlcpy(st->reason, "VPN disconnected; direct fallback allowed (fail-closed off)", sizeof(st->reason));
            }
        }
    }

    if (out_leak) {
        out_leak->tun_active = vpn_connected && tun_mode;
        out_leak->dns_protected = vpn_connected && dns_ok;
        out_leak->ipv6_mitigated = ipv6_ok;
        out_leak->quic_mitigated = quic_ok;
        out_leak->wfp_fail_closed_active = (wfp && wfp->active);
        for (int i = 0; i < count; i++) {
            if (app->ai_targets[i].enabled) out_leak->enabled_count++;
        }

        if (!vpn_connected && out_leak->enabled_count > 0) {
            snprintf(out_leak->warnings[out_leak->warning_count++], 160,
                     "VPN is disconnected. Non-WFP-blocked traffic may reach direct ISP.");
        }
        if (vpn_connected && !tun_mode && out_leak->enabled_count > 0 && out_leak->warning_count < 5) {
            snprintf(out_leak->warnings[out_leak->warning_count++], 160,
                     "Proxy Mode active: CLI/Electron helpers ignoring WinINet proxy bypass tunnel. Switch to TUN Mode.");
        }
        if (!quic_ok && out_leak->warning_count < 5) {
            snprintf(out_leak->warnings[out_leak->warning_count++], 160,
                     "QUIC/UDP 443 not blocked: UDP-based AI API calls may use direct QUIC paths.");
        }
        if (!ipv6_ok && out_leak->warning_count < 5) {
            snprintf(out_leak->warnings[out_leak->warning_count++], 160,
                     "IPv6 AAAA DNS suppression off: dual-stack networks may prefer direct IPv6.");
        }
        if (!dns_ok && out_leak->warning_count < 5) {
            snprintf(out_leak->warnings[out_leak->warning_count++], 160,
                     "sing-box DNS routing disabled: local OS resolver may expose AI hostnames.");
        }

        if (out_leak->enabled_count == 0) {
            q_strlcpy(out_leak->summary, "No AI Force Proxy targets enabled.", sizeof(out_leak->summary));
        } else if (out_leak->warning_count == 0 && vpn_connected && tun_mode) {
            q_strlcpy(out_leak->summary, "TUN Mode + DNS + IPv6 + QUIC rules active for enabled AI targets (cannot guarantee zero kernel-level bypass).", sizeof(out_leak->summary));
        } else {
            snprintf(out_leak->summary, sizeof(out_leak->summary), "%d warning(s) detected across enabled AI targets.", out_leak->warning_count);
        }
    }
}

void qai_wfp_init(QAiWfpSession *s) {
    if (!s) return;
    memset(s, 0, sizeof(*s));
}

static bool add_block_filter_for_app(
    HANDLE eng,
    PFN_FwpmFilterAdd0 pAdd,
    PFN_FwpmGetAppIdFromFileName0 pAppId,
    PFN_FwpmFreeMemory0 pFree,
    const wchar_t *app_path,
    bool ipv6,
    uint64_t *out_id)
{
    Q_FWP_BYTE_BLOB *blob = NULL;
    if (pAppId(app_path, &blob) != 0 || !blob) return false;

    Q_FWPM_FILTER_CONDITION0 conds[2];
    memset(conds, 0, sizeof(conds));
    conds[0].fieldKey = Q_FWPM_CONDITION_ALE_APP_ID;
    conds[0].matchType = Q_FWP_MATCH_EQUAL;
    conds[0].conditionValue.type = Q_FWP_BYTE_BLOB_TYPE;
    conds[0].conditionValue.u.byteBlob = blob;

    Q_FWP_V4_ADDR_AND_MASK v4lb = { 0x7f000000u, 0xff000000u };
    Q_FWP_V6_ADDR_AND_MASK v6lb;
    memset(&v6lb, 0, sizeof(v6lb));
    v6lb.addr[15] = 1;
    v6lb.prefixLength = 128;

    conds[1].fieldKey = Q_FWPM_CONDITION_IP_REMOTE_ADDRESS;
    conds[1].matchType = Q_FWP_MATCH_NOT_EQUAL;
    if (ipv6) {
        conds[1].conditionValue.type = Q_FWP_V6_ADDR_MASK;
        conds[1].conditionValue.u.v6AddrMask = &v6lb;
    } else {
        conds[1].conditionValue.type = Q_FWP_V4_ADDR_MASK;
        conds[1].conditionValue.u.v4AddrMask = &v4lb;
    }

    Q_FWPM_FILTER0 f;
    memset(&f, 0, sizeof(f));
    f.displayData.name = L"Qarch AI Fail-Closed Block";
    f.layerKey = ipv6 ? Q_FWPM_LAYER_ALE_AUTH_CONNECT_V6 : Q_FWPM_LAYER_ALE_AUTH_CONNECT_V4;
    f.subLayerKey = QARCH_AI_SUBLAYER_GUID;
    f.weight.type = Q_FWP_EMPTY;
    f.numFilterConditions = 2;
    f.filterCondition = conds;
    f.action.type = Q_FWP_ACTION_BLOCK;

    UINT64 fid = 0;
    DWORD rc = pAdd(eng, &f, NULL, &fid);
    pFree((void **)&blob);
    if (rc != 0) return false;
    *out_id = fid;
    return true;
}

void qai_wfp_clear(QAiWfpSession *s) {
    if (!s) return;
    if (s->engine_handle) {
        HMODULE dll = LoadLibraryW(L"fwpuclnt.dll");
        if (dll) {
            PFN_FwpmFilterDeleteById0 pDelF = (PFN_FwpmFilterDeleteById0)(void *)GetProcAddress(dll, "FwpmFilterDeleteById0");
            PFN_FwpmSubLayerDeleteByKey0 pDelS = (PFN_FwpmSubLayerDeleteByKey0)(void *)GetProcAddress(dll, "FwpmSubLayerDeleteByKey0");
            PFN_FwpmEngineClose0 pClose = (PFN_FwpmEngineClose0)(void *)GetProcAddress(dll, "FwpmEngineClose0");
            if (pDelF && s->filter_ids) {
                for (int i = 0; i < s->filter_count; i++) {
                    pDelF((HANDLE)s->engine_handle, s->filter_ids[i]);
                }
            }
            if (pDelS) pDelS((HANDLE)s->engine_handle, &QARCH_AI_SUBLAYER_GUID);
            if (pClose) pClose((HANDLE)s->engine_handle);
            FreeLibrary(dll);
        }
    }
    free(s->filter_ids);
    s->engine_handle = NULL;
    s->filter_ids = NULL;
    s->filter_count = 0;
    s->filter_cap = 0;
    s->active = false;
}

bool qai_wfp_sync(
    QAiWfpSession *s,
    const QAppData *app,
    const QAiTargetStatus *statuses,
    int status_count,
    bool vpn_connected,
    bool is_admin)
{
    if (!s || !app) return false;
    s->last_error[0] = '\0';

    bool need_block = false;
    if (!vpn_connected) {
        for (int i = 0; i < app->ai_target_count && i < status_count; i++) {
            if (app->ai_targets[i].enabled && app->ai_targets[i].fail_closed &&
                statuses[i].resolved_path[0] && q_ends_with_ci(statuses[i].resolved_path, ".exe")) {
                need_block = true;
                break;
            }
        }
    }

    if (!need_block) {
        qai_wfp_clear(s);
        return true;
    }
    if (!is_admin) {
        qai_wfp_clear(s);
        q_strlcpy(s->last_error, "Administrator privileges required for WFP fail-closed enforcement.", sizeof(s->last_error));
        return false;
    }

    /* Rebuild dynamic Qarch-scoped filters cleanly inside our sublayer */
    qai_wfp_clear(s);

    HMODULE dll = LoadLibraryW(L"fwpuclnt.dll");
    if (!dll) {
        q_strlcpy(s->last_error, "fwpuclnt.dll unavailable on this OS.", sizeof(s->last_error));
        return false;
    }
    PFN_FwpmEngineOpen0 pOpen = (PFN_FwpmEngineOpen0)(void *)GetProcAddress(dll, "FwpmEngineOpen0");
    PFN_FwpmEngineClose0 pClose = (PFN_FwpmEngineClose0)(void *)GetProcAddress(dll, "FwpmEngineClose0");
    PFN_FwpmSubLayerAdd0 pSubAdd = (PFN_FwpmSubLayerAdd0)(void *)GetProcAddress(dll, "FwpmSubLayerAdd0");
    PFN_FwpmFilterAdd0 pAdd = (PFN_FwpmFilterAdd0)(void *)GetProcAddress(dll, "FwpmFilterAdd0");
    PFN_FwpmGetAppIdFromFileName0 pAppId = (PFN_FwpmGetAppIdFromFileName0)(void *)GetProcAddress(dll, "FwpmGetAppIdFromFileName0");
    PFN_FwpmFreeMemory0 pFree = (PFN_FwpmFreeMemory0)(void *)GetProcAddress(dll, "FwpmFreeMemory0");

    if (!pOpen || !pClose || !pSubAdd || !pAdd || !pAppId || !pFree) {
        FreeLibrary(dll);
        q_strlcpy(s->last_error, "WFP API entry points missing.", sizeof(s->last_error));
        return false;
    }

    HANDLE eng = NULL;
    DWORD rc = pOpen(NULL, Q_RPC_C_AUTHN_WINNT, NULL, NULL, &eng);
    if (rc != 0 || !eng) {
        FreeLibrary(dll);
        snprintf(s->last_error, sizeof(s->last_error), "FwpmEngineOpen0 failed (0x%08lx).", (unsigned long)rc);
        return false;
    }

    Q_FWPM_SUBLAYER0 sl;
    memset(&sl, 0, sizeof(sl));
    sl.subLayerKey = QARCH_AI_SUBLAYER_GUID;
    sl.displayData.name = L"Qarch AI Fail-Closed Sublayer";
    sl.displayData.description = L"Qarch Desktop scoped fail-closed filters for selected AI tools";
    sl.weight = 0x100;
    pSubAdd(eng, &sl, NULL); /* Ignore already-exists */

    s->engine_handle = eng;
    for (int i = 0; i < app->ai_target_count && i < status_count; i++) {
        if (!app->ai_targets[i].enabled || !app->ai_targets[i].fail_closed || !statuses[i].resolved_path[0]) continue;
        if (!q_ends_with_ci(statuses[i].resolved_path, ".exe")) continue;
        wchar_t wpath[512];
        if (MultiByteToWideChar(CP_UTF8, 0, statuses[i].resolved_path, -1, wpath, 512) <= 0) continue;

        uint64_t fids[2] = { 0, 0 };
        bool ok4 = add_block_filter_for_app(eng, pAdd, pAppId, pFree, wpath, false, &fids[0]);
        bool ok6 = add_block_filter_for_app(eng, pAdd, pAppId, pFree, wpath, true, &fids[1]);
        for (int k = 0; k < 2; k++) {
            if ((k == 0 ? ok4 : ok6) && fids[k] != 0) {
                if (s->filter_count == s->filter_cap) {
                    int ncap = s->filter_cap ? s->filter_cap * 2 : 16;
                    uint64_t *arr = (uint64_t *)realloc(s->filter_ids, (size_t)ncap * sizeof(uint64_t));
                    if (arr) {
                        s->filter_ids = arr;
                        s->filter_cap = ncap;
                    }
                }
                if (s->filter_count < s->filter_cap) {
                    s->filter_ids[s->filter_count++] = fids[k];
                }
            }
        }
    }

    FreeLibrary(dll);
    s->active = (s->filter_count > 0);
    return s->active;
}
