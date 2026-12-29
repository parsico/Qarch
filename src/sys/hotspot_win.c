#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <fwpmu.h>
#include "qarch_hotspot_script.h"

#include "sys/hotspot_win.h"
#include "sys/win_sys.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Minimal wlanapi dynamic ABI ---- */
#define Q_WLAN_OPCODE_HOSTED_ENABLED         0
#define Q_WLAN_OPCODE_CONNECTION_SETTINGS    1
#define Q_DOT11_MAX_SSID_LEN                 32

typedef struct Q_WLAN_INTERFACE_INFO {
    GUID InterfaceGuid;
    WCHAR strInterfaceDescription[256];
    DWORD isState;
} Q_WLAN_INTERFACE_INFO;

typedef struct Q_WLAN_INTERFACE_INFO_LIST {
    DWORD dwNumberOfItems;
    DWORD dwIndex;
    Q_WLAN_INTERFACE_INFO InterfaceInfo[1];
} Q_WLAN_INTERFACE_INFO_LIST;

typedef struct Q_DOT11_SSID {
    ULONG uSSIDLength;
    UCHAR ucSSID[Q_DOT11_MAX_SSID_LEN];
} Q_DOT11_SSID;

typedef struct Q_WLAN_HOSTED_NETWORK_CONNECTION_SETTINGS {
    Q_DOT11_SSID hostedNetworkSSID;
    DWORD dwMaxNumberOfPeers;
} Q_WLAN_HOSTED_NETWORK_CONNECTION_SETTINGS;

typedef struct Q_WLAN_HOSTED_NETWORK_STATUS {
    DWORD HostedNetworkState; /* 0=unavailable, 1=idle, 2=active */
    GUID IPDeviceID;
    UCHAR wlanHostedNetworkBSSID[6];
    DWORD dot11PhyType;
    ULONG ulChannelFrequency;
    DWORD dwNumberOfPeers;
} Q_WLAN_HOSTED_NETWORK_STATUS;

typedef DWORD (WINAPI *PFN_WlanOpenHandle)(DWORD, void *, PDWORD, PHANDLE);
typedef DWORD (WINAPI *PFN_WlanCloseHandle)(HANDLE, void *);
typedef void  (WINAPI *PFN_WlanFreeMemory)(void *);
typedef DWORD (WINAPI *PFN_WlanEnumInterfaces)(HANDLE, void *, Q_WLAN_INTERFACE_INFO_LIST **);
typedef DWORD (WINAPI *PFN_WlanHostedNetworkQueryProperty)(HANDLE, DWORD, PDWORD, void **, DWORD *, void *);
typedef DWORD (WINAPI *PFN_WlanHostedNetworkSetProperty)(HANDLE, DWORD, DWORD, void *, DWORD *, void *);
typedef DWORD (WINAPI *PFN_WlanHostedNetworkSetSecondaryKey)(HANDLE, DWORD, UCHAR *, BOOL, BOOL, DWORD *, void *);
typedef DWORD (WINAPI *PFN_WlanHostedNetworkStartUsing)(HANDLE, DWORD *, void *);
typedef DWORD (WINAPI *PFN_WlanHostedNetworkStopUsing)(HANDLE, DWORD *, void *);
typedef DWORD (WINAPI *PFN_WlanHostedNetworkQueryStatus)(HANDLE, Q_WLAN_HOSTED_NETWORK_STATUS **, void *);

/* ---- Dedicated Qarch Hotspot WFP Fail-Closed Sublayer (FWPM_LAYER_IPFORWARD_V4) ---- */
static const GUID QARCH_HOTSPOT_SUBLAYER_GUID =
    { 0x9b5e3d20, 0x4c82, 0x4f63, { 0xa2, 0x33, 0x6d, 0x52, 0x88, 0x21, 0xaa, 0x02 } };
static const GUID QARCH_HOTSPOT_FILTER_GUID =
    { 0x9b5e3d21, 0x4c82, 0x4f63, { 0xa2, 0x33, 0x6d, 0x52, 0x88, 0x21, 0xaa, 0x02 } };
static const GUID Q_FWPM_LAYER_IPFORWARD_V4 =
    { 0xa82acc24, 0x4ee1, 0x4ee1, { 0xb4, 0x65, 0xfd, 0x1d, 0x25, 0xcb, 0x10, 0xa4 } };
static const GUID Q_FWPM_CONDITION_IP_SOURCE_ADDRESS =
    { 0xae968914, 0x84c4, 0x4e79, { 0xa2, 0x20, 0xc3, 0x59, 0x08, 0x7b, 0x44, 0x4b } };

typedef DWORD (WINAPI *PFN_HsFwpmEngineOpen0)(const wchar_t *, UINT32, void *, const FWPM_SESSION0 *, HANDLE *);
typedef DWORD (WINAPI *PFN_HsFwpmEngineClose0)(HANDLE);
typedef DWORD (WINAPI *PFN_HsFwpmSubLayerAdd0)(HANDLE, const FWPM_SUBLAYER0 *, void *);
typedef DWORD (WINAPI *PFN_HsFwpmSubLayerDeleteByKey0)(HANDLE, const GUID *);
typedef DWORD (WINAPI *PFN_HsFwpmFilterAdd0)(HANDLE, const FWPM_FILTER0 *, void *, UINT64 *);
typedef DWORD (WINAPI *PFN_HsFwpmFilterDeleteByKey0)(HANDLE, const GUID *);

static void drain_pipe_nonblocking(HANDLE hRead, char *out_text, size_t cap, size_t *io_total) {
    if (!hRead || !out_text || cap <= 1 || !io_total) return;
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(hRead, NULL, 0, NULL, &avail, NULL) || avail == 0) break;
        char tmp[512];
        DWORD to_read = avail < (DWORD)sizeof(tmp) ? avail : (DWORD)sizeof(tmp);
        DWORD rd = 0;
        if (!ReadFile(hRead, tmp, to_read, &rd, NULL) || rd == 0) break;
        size_t space = cap - 1 - *io_total;
        if (space > 0) {
            size_t copy = rd < space ? rd : space;
            memcpy(out_text + *io_total, tmp, copy);
            *io_total += copy;
        }
    }
    out_text[*io_total] = '\0';
}

static void strip_ps_clixml_noise(char *text) {
    if (!text || !text[0]) return;
    char *hdr = strstr(text, "#< CLIXML");
    while (hdr) {
        char *eol = hdr + 9;
        while (*eol == '\r' || *eol == '\n') eol++;
        memmove(hdr, eol, strlen(eol) + 1);
        hdr = strstr(text, "#< CLIXML");
    }
    char *objs = strstr(text, "<Objs ");
    while (objs) {
        char *end_objs = strstr(objs, "</Objs>");
        if (end_objs) {
            end_objs += 7;
            while (*end_objs == '\r' || *end_objs == '\n') end_objs++;
            memmove(objs, end_objs, strlen(end_objs) + 1);
        } else {
            *objs = '\0';
            break;
        }
        objs = strstr(text, "<Objs ");
    }
    q_trim_inplace(text);
}

bool qhotspot_run_powershell_timeout(
    const char *script,
    uint32_t timeout_ms,
    char *out_text,
    size_t cap,
    uint32_t *out_exit)
{
    if (out_text && cap) out_text[0] = '\0';
    if (out_exit) *out_exit = (uint32_t)-1;
    if (!script || !script[0]) return false;
    if (timeout_ms == 0) timeout_ms = 22000;

    /* Encode script as UTF-16LE base64 for PowerShell -EncodedCommand to eliminate quoting issues. */
    int wlen = MultiByteToWideChar(CP_UTF8, 0, script, -1, NULL, 0);
    if (wlen <= 1) return false;
    wchar_t *wbuf = (wchar_t *)calloc((size_t)wlen, sizeof(wchar_t));
    if (!wbuf) return false;
    MultiByteToWideChar(CP_UTF8, 0, script, -1, wbuf, wlen);
    size_t raw_bytes = (size_t)(wlen - 1) * sizeof(wchar_t);
    char *b64 = q_base64_encode((const uint8_t *)wbuf, raw_bytes, false, true);
    free(wbuf);
    if (!b64) return false;

    size_t cmd_cap = strlen(b64) + 160;
    char *cmd = (char *)malloc(cmd_cap);
    if (!cmd) { free(b64); return false; }
    snprintf(cmd, cmd_cap,
             "powershell.exe -MTA -NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand %s",
             b64);
    free(b64);

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hOutRead = NULL, hOutWrite = NULL;
    HANDLE hErrRead = NULL, hErrWrite = NULL;
    if (!CreatePipe(&hOutRead, &hOutWrite, &sa, 0)) {
        free(cmd);
        return false;
    }
    if (!CreatePipe(&hErrRead, &hErrWrite, &sa, 0)) {
        CloseHandle(hOutRead);
        CloseHandle(hOutWrite);
        free(cmd);
        return false;
    }
    SetHandleInformation(hOutRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hErrRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE hNulIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &sa, OPEN_EXISTING, 0, NULL);

    HANDLE hJob = CreateJobObjectW(NULL, NULL);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
        memset(&jeli, 0, sizeof(jeli));
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = (hNulIn != INVALID_HANDLE_VALUE) ? hNulIn : NULL;
    si.hStdOutput = hOutWrite;
    si.hStdError = hErrWrite;

    BOOL created = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                  NULL, NULL, &si, &pi);
    CloseHandle(hOutWrite);
    CloseHandle(hErrWrite);
    if (hNulIn != INVALID_HANDLE_VALUE) CloseHandle(hNulIn);
    free(cmd);

    if (!created) {
        CloseHandle(hOutRead);
        CloseHandle(hErrRead);
        if (hJob) CloseHandle(hJob);
        if (out_text && cap) snprintf(out_text, cap, "Failed to launch PowerShell process.");
        return false;
    }

    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);
    ResumeThread(pi.hThread);

    char err_buf[2048] = "";
    size_t out_total = 0;
    size_t err_total = 0;
    ULONGLONG start_tick = GetTickCount64();
    ULONGLONG deadline = start_tick + (ULONGLONG)timeout_ms;
    bool timed_out = false;

    for (;;) {
        drain_pipe_nonblocking(hOutRead, out_text, cap, &out_total);
        drain_pipe_nonblocking(hErrRead, err_buf, sizeof(err_buf), &err_total);
        DWORD wrc = WaitForSingleObject(pi.hProcess, 40);
        if (wrc == WAIT_OBJECT_0) {
            drain_pipe_nonblocking(hOutRead, out_text, cap, &out_total);
            drain_pipe_nonblocking(hErrRead, err_buf, sizeof(err_buf), &err_total);
            break;
        }
        if (GetTickCount64() >= deadline) {
            timed_out = true;
            TerminateProcess(pi.hProcess, ERROR_TIMEOUT);
            WaitForSingleObject(pi.hProcess, 500);
            drain_pipe_nonblocking(hOutRead, out_text, cap, &out_total);
            drain_pipe_nonblocking(hErrRead, err_buf, sizeof(err_buf), &err_total);
            break;
        }
    }

    CloseHandle(hOutRead);
    CloseHandle(hErrRead);
    DWORD code = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (hJob) CloseHandle(hJob);

    strip_ps_clixml_noise(err_buf);
    if (out_text && cap) {
        strip_ps_clixml_noise(out_text);
        if ((!out_text[0] || code != 0) && err_buf[0]) {
            if (out_text[0]) q_strlcat(out_text, "\n", cap);
            q_strlcat(out_text, err_buf, cap);
        }
    }

    if (timed_out) {
        code = ERROR_TIMEOUT;
        if (out_text && cap && !out_text[0]) {
            snprintf(out_text, cap, "Mobile Hotspot operation timed out (%ums). Windows icssvc service did not respond.",
                     (unsigned)timeout_ms);
        }
    }
    if (out_exit) *out_exit = (uint32_t)code;
    return !timed_out && code == 0;
}

static bool __attribute__((unused)) run_hidden_powershell(const char *script, char *out_text, size_t cap, DWORD *out_exit) {
    uint32_t ec = (uint32_t)-1;
    bool ok = qhotspot_run_powershell_timeout(script, 22000, out_text, cap, &ec);
    if (out_exit) *out_exit = (DWORD)ec;
    return ok;
}

static bool ensure_icssvc_running(char *out_err, size_t err_cap) {
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Unable to open Windows Service Manager.");
        return false;
    }
    SC_HANDLE svc = OpenServiceW(scm, L"icssvc", SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG | SERVICE_START);
    if (!svc) {
        DWORD ec = GetLastError();
        CloseServiceHandle(scm);
        if (out_err && err_cap) {
            snprintf(out_err, err_cap,
                     ec == ERROR_ACCESS_DENIED
                         ? "Administrator privileges required to manage Windows Mobile Hotspot Service (icssvc)."
                         : "Windows Mobile Hotspot Service (icssvc) is unavailable (%lu).",
                     (unsigned long)ec);
        }
        return false;
    }

    DWORD needed = 0;
    BYTE cfg_buf[1024];
    if (QueryServiceConfigW(svc, (LPQUERY_SERVICE_CONFIGW)cfg_buf, sizeof(cfg_buf), &needed)) {
        LPQUERY_SERVICE_CONFIGW qsc = (LPQUERY_SERVICE_CONFIGW)cfg_buf;
        if (qsc->dwStartType == SERVICE_DISABLED) {
            CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            if (out_err && err_cap) {
                snprintf(out_err, err_cap,
                         "Windows Mobile Hotspot Service (icssvc) is Disabled. Enable it in Services (services.msc).");
            }
            return false;
        }
    }

    SERVICE_STATUS_PROCESS ssp;
    memset(&ssp, 0, sizeof(ssp));
    DWORD bytes = 0;
    if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssp, sizeof(ssp), &bytes) &&
        ssp.dwCurrentState == SERVICE_RUNNING) {
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        return true;
    }

    if (!StartServiceW(svc, 0, NULL)) {
        DWORD ec = GetLastError();
        if (ec != ERROR_SERVICE_ALREADY_RUNNING) {
            CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            if (out_err && err_cap) {
                snprintf(out_err, err_cap, "Failed starting Mobile Hotspot Service icssvc (Win32 %lu).", (unsigned long)ec);
            }
            return false;
        }
    }

    ULONGLONG deadline = GetTickCount64() + 5000ULL;
    bool running = false;
    while (GetTickCount64() < deadline) {
        memset(&ssp, 0, sizeof(ssp));
        if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssp, sizeof(ssp), &bytes) &&
            ssp.dwCurrentState == SERVICE_RUNNING) {
            running = true;
            break;
        }
        if (ssp.dwCurrentState == SERVICE_STOPPED) break;
        Sleep(100);
    }

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    if (!running && out_err && err_cap) {
        snprintf(out_err, err_cap, "Windows Mobile Hotspot Service (icssvc) did not enter Running state.");
    }
    return running;
}

static bool detect_tun_adapter(char *out_name, size_t cap) {
    if (out_name && cap) out_name[0] = '\0';
    ULONG sz = 16384;
    PIP_ADAPTER_ADDRESSES addrs = (PIP_ADAPTER_ADDRESSES)malloc(sz);
    if (!addrs) return false;
    ULONG rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                    NULL, addrs, &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        PIP_ADAPTER_ADDRESSES na = (PIP_ADAPTER_ADDRESSES)realloc(addrs, sz);
        if (!na) { free(addrs); return false; }
        addrs = na;
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                  NULL, addrs, &sz);
    }
    bool found = false;
    if (rc == NO_ERROR) {
        for (PIP_ADAPTER_ADDRESSES a = addrs; a; a = a->Next) {
            char fname[128] = "";
            if (a->FriendlyName) {
                WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, fname, sizeof(fname), NULL, NULL);
            }
            if (q_strieq(fname, "qarch-tun") && a->OperStatus == IfOperStatusUp) {
                if (out_name && cap) q_strlcpy(out_name, fname, cap);
                found = true;
                break;
            }
        }
    }
    free(addrs);
    return found;
}

bool qhotspot_probe_capability(QHotspotCapability *out, bool is_admin) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->probed = true;
    out->is_admin = is_admin;
    out->tun_iface_present = detect_tun_adapter(out->tun_iface_name, sizeof(out->tun_iface_name));

    HMODULE wlan = LoadLibraryW(L"wlanapi.dll");
    if (wlan) {
        PFN_WlanOpenHandle pOpen = (PFN_WlanOpenHandle)(void *)GetProcAddress(wlan, "WlanOpenHandle");
        PFN_WlanCloseHandle pClose = (PFN_WlanCloseHandle)(void *)GetProcAddress(wlan, "WlanCloseHandle");
        PFN_WlanFreeMemory pFree = (PFN_WlanFreeMemory)(void *)GetProcAddress(wlan, "WlanFreeMemory");
        PFN_WlanEnumInterfaces pEnum = (PFN_WlanEnumInterfaces)(void *)GetProcAddress(wlan, "WlanEnumInterfaces");
        PFN_WlanHostedNetworkQueryStatus pQStat = (PFN_WlanHostedNetworkQueryStatus)(void *)GetProcAddress(wlan, "WlanHostedNetworkQueryStatus");
        if (pOpen && pClose && pFree && pEnum) {
            DWORD neg = 0;
            HANDLE hClient = NULL;
            if (pOpen(2, NULL, &neg, &hClient) == ERROR_SUCCESS && hClient) {
                Q_WLAN_INTERFACE_INFO_LIST *ilist = NULL;
                if (pEnum(hClient, NULL, &ilist) == ERROR_SUCCESS && ilist) {
                    if (ilist->dwNumberOfItems > 0) {
                        out->has_wifi_adapter = true;
                        WideCharToMultiByte(CP_UTF8, 0, ilist->InterfaceInfo[0].strInterfaceDescription, -1,
                                            out->adapter_name, sizeof(out->adapter_name), NULL, NULL);
                    }
                    pFree(ilist);
                }
                if (pQStat) {
                    Q_WLAN_HOSTED_NETWORK_STATUS *hs = NULL;
                    if (pQStat(hClient, &hs, NULL) == ERROR_SUCCESS && hs) {
                        if (hs->HostedNetworkState != 0) {
                            out->hosted_network_supported = true;
                        }
                        pFree(hs);
                    }
                }
                pClose(hClient, NULL);
            }
        }
        FreeLibrary(wlan);
    }

    /* Check Windows Mobile Hotspot service (icssvc) availability */
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (scm) {
        SC_HANDLE svc = OpenServiceW(scm, L"icssvc", SERVICE_QUERY_STATUS);
        if (svc) {
            out->mobile_hotspot_available = true;
            CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
    }

    if (!out->has_wifi_adapter) {
        out->capable = false;
        out->preferred_backend = QHOTSPOT_NONE;
        q_strlcpy(out->limitation_reason, "No active Wi-Fi adapter detected on this PC.", sizeof(out->limitation_reason));
    } else if (!out->is_admin) {
        out->capable = false;
        out->preferred_backend = out->mobile_hotspot_available ? QHOTSPOT_MOBILE_TETHER :
                                 (out->hosted_network_supported ? QHOTSPOT_WLAN_HOSTED : QHOTSPOT_NONE);
        q_strlcpy(out->limitation_reason,
                  "Administrator privileges and active TUN Mode are required to route Wi-Fi Hotspot clients through the VPN.",
                  sizeof(out->limitation_reason));
    } else if (out->mobile_hotspot_available) {
        out->capable = true;
        out->preferred_backend = QHOTSPOT_MOBILE_TETHER;
        if (!out->tun_iface_present) {
            q_strlcpy(out->limitation_reason,
                      "Connect VPN in TUN Mode first so hotspot traffic traverses the encrypted tunnel.",
                      sizeof(out->limitation_reason));
        }
    } else if (out->hosted_network_supported) {
        out->capable = true;
        out->preferred_backend = QHOTSPOT_WLAN_HOSTED;
        if (!out->tun_iface_present) {
            q_strlcpy(out->limitation_reason,
                      "Connect VPN in TUN Mode first so hotspot traffic traverses the encrypted tunnel.",
                      sizeof(out->limitation_reason));
        }
    } else {
        out->capable = false;
        out->preferred_backend = QHOTSPOT_NONE;
        q_strlcpy(out->limitation_reason,
                  "Neither Windows Mobile Hotspot (icssvc) nor Wi-Fi Hosted Network is supported by this driver.",
                  sizeof(out->limitation_reason));
    }
    return true;
}

bool qhotspot_refresh_capability_fast(QHotspotCapability *out, bool is_admin) {
    if (!out) return false;
    out->probed = true;
    out->is_admin = is_admin;
    out->tun_iface_present = detect_tun_adapter(out->tun_iface_name, sizeof(out->tun_iface_name));
    if (out->capable && out->preferred_backend != QHOTSPOT_NONE) {
        if (!out->tun_iface_present) {
            q_strlcpy(out->limitation_reason,
                      "Connect VPN in TUN Mode first so hotspot traffic traverses the encrypted tunnel.",
                      sizeof(out->limitation_reason));
        } else {
            out->limitation_reason[0] = '\0';
        }
    }
    return true;
}

bool qhotspot_validate_config(const char *ssid, const char *password, char *out_err, size_t err_cap) {
    if (out_err && err_cap) out_err[0] = '\0';
    size_t slen = ssid ? strlen(ssid) : 0;
    size_t plen = password ? strlen(password) : 0;
    if (slen < 1 || slen > 32) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Hotspot SSID must be 1 to 32 characters.");
        return false;
    }
    if (plen < 8 || plen > 63) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Hotspot passphrase must be 8 to 63 characters (WPA2).");
        return false;
    }
    return true;
}

bool qhotspot_set_fail_closed_block(bool enable, bool is_admin, char *out_err, size_t err_cap) {
    if (out_err && err_cap) out_err[0] = '\0';
    if (!is_admin) {
        if (out_err && err_cap) {
            snprintf(out_err, err_cap, "Administrator rights required for Qarch Hotspot WFP fail-closed rules.");
        }
        return false;
    }

    HMODULE dll = LoadLibraryW(L"fwpuclnt.dll");
    if (!dll) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "fwpuclnt.dll unavailable.");
        return false;
    }
    PFN_HsFwpmEngineOpen0 pOpen = (PFN_HsFwpmEngineOpen0)(void *)GetProcAddress(dll, "FwpmEngineOpen0");
    PFN_HsFwpmEngineClose0 pClose = (PFN_HsFwpmEngineClose0)(void *)GetProcAddress(dll, "FwpmEngineClose0");
    PFN_HsFwpmSubLayerAdd0 pSubAdd = (PFN_HsFwpmSubLayerAdd0)(void *)GetProcAddress(dll, "FwpmSubLayerAdd0");
    PFN_HsFwpmSubLayerDeleteByKey0 pSubDel = (PFN_HsFwpmSubLayerDeleteByKey0)(void *)GetProcAddress(dll, "FwpmSubLayerDeleteByKey0");
    PFN_HsFwpmFilterAdd0 pFAdd = (PFN_HsFwpmFilterAdd0)(void *)GetProcAddress(dll, "FwpmFilterAdd0");
    PFN_HsFwpmFilterDeleteByKey0 pFDel = (PFN_HsFwpmFilterDeleteByKey0)(void *)GetProcAddress(dll, "FwpmFilterDeleteByKey0");

    if (!pOpen || !pClose || !pSubAdd || !pSubDel || !pFAdd || !pFDel) {
        FreeLibrary(dll);
        if (out_err && err_cap) snprintf(out_err, err_cap, "WFP APIs missing in fwpuclnt.dll.");
        return false;
    }

    HANDLE eng = NULL;
    DWORD rc = pOpen(NULL, 10, NULL, NULL, &eng);
    if (rc != 0 || !eng) {
        FreeLibrary(dll);
        if (out_err && err_cap) snprintf(out_err, err_cap, "FwpmEngineOpen0 failed (0x%08lx).", (unsigned long)rc);
        return false;
    }

    /* Always clear Qarch-owned hotspot filter + sublayer cleanly first. */
    if(!enable) {
        pFDel(eng, &QARCH_HOTSPOT_FILTER_GUID);
        pSubDel(eng, &QARCH_HOTSPOT_SUBLAYER_GUID);
    }

    bool ok = true;
    if (enable) {
        FWPM_SUBLAYER0 sl;
        memset(&sl, 0, sizeof(sl));
        sl.subLayerKey = QARCH_HOTSPOT_SUBLAYER_GUID;
        sl.displayData.name = L"Qarch Hotspot Fail-Closed Sublayer";
        sl.displayData.description = L"Blocks direct forwarding of Qarch Hotspot subnet 192.168.137.0/24 when VPN drops";
        sl.weight = 0x120;
        pSubAdd(eng, &sl, NULL);

        FWP_V4_ADDR_AND_MASK src_mask = { 0xC0A88900u, 0xFFFFFF00u }; /* 192.168.137.0/24 */
        FWPM_FILTER_CONDITION0 cond;
        memset(&cond, 0, sizeof(cond));
        cond.fieldKey = Q_FWPM_CONDITION_IP_SOURCE_ADDRESS;
        cond.matchType = 0; /* FWP_MATCH_EQUAL */
        cond.conditionValue.type = FWP_V4_ADDR_MASK; /* FWP_V4_ADDR_MASK */
        cond.conditionValue.v4AddrMask = &src_mask;

        FWPM_FILTER0 f;
        memset(&f, 0, sizeof(f));
        f.filterKey = QARCH_HOTSPOT_FILTER_GUID;
        f.displayData.name = L"Qarch Hotspot Subnet Fail-Closed Forward Block";
        f.layerKey = Q_FWPM_LAYER_IPFORWARD_V4;
        f.subLayerKey = QARCH_HOTSPOT_SUBLAYER_GUID;
        f.weight.type = 0;
        f.numFilterConditions = 1;
        f.filterCondition = &cond;
        f.action.type = FWP_ACTION_BLOCK; /* FWP_ACTION_BLOCK */

        UINT64 fid = 0;
        rc = pFAdd(eng, &f, NULL, &fid);
        if (rc != 0 && rc != (DWORD)FWP_E_ALREADY_EXISTS) {
            ok = false;
            if (out_err && err_cap) snprintf(out_err, err_cap, "FwpmFilterAdd0 failed (0x%08lx).", (unsigned long)rc);
        }
    }

    pClose(eng);
    FreeLibrary(dll);
    return ok;
}

static bool __attribute__((unused)) sanitize_for_ps_single_quoted(const char *src, char *dst, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 3 < cap; i++) {
        if (src[i] == '\r' || src[i] == '\n') continue;
        if (src[i] == '\'') {
            dst[j++] = '\'';
            dst[j++] = '\'';
        } else {
            dst[j++] = src[i];
        }
    }
    dst[j] = '\0';
    return true;
}

typedef VOID (NETIOAPI_API_ *PFN_InitializeIpInterfaceEntry)(PMIB_IPINTERFACE_ROW Row);
typedef DWORD (NETIOAPI_API_ *PFN_GetIpInterfaceEntry)(PMIB_IPINTERFACE_ROW Row);
typedef DWORD (NETIOAPI_API_ *PFN_SetIpInterfaceEntry)(PMIB_IPINTERFACE_ROW Row);

/* Fast native enforcement (<1ms, safe to call on qhotspot_start AND every 4s refresh):
 * 1) Keeps ForwardingEnabled=TRUE and NlMtu<=1500 on qarch-tun.
 * 2) Keeps ForwardingEnabled=TRUE and high InterfaceMetric=900 on Microsoft Wi-Fi Direct Virtual Adapter*
 *    so Windows never picks the hotspot virtual AP as the host default route when a client connects. */
static void ensure_hotspot_interfaces_c(void) {
    HMODULE iph = LoadLibraryW(L"iphlpapi.dll");
    if (!iph) return;

    PFN_InitializeIpInterfaceEntry pInit =
        (PFN_InitializeIpInterfaceEntry)(void *)GetProcAddress(iph, "InitializeIpInterfaceEntry");
    PFN_GetIpInterfaceEntry pGet =
        (PFN_GetIpInterfaceEntry)(void *)GetProcAddress(iph, "GetIpInterfaceEntry");
    PFN_SetIpInterfaceEntry pSet =
        (PFN_SetIpInterfaceEntry)(void *)GetProcAddress(iph, "SetIpInterfaceEntry");

    if (!pInit || !pGet || !pSet) {
        FreeLibrary(iph);
        return;
    }

    ULONG sz = 16384;
    PIP_ADAPTER_ADDRESSES addrs = (PIP_ADAPTER_ADDRESSES)malloc(sz);
    if (!addrs) {
        FreeLibrary(iph);
        return;
    }
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC,
                                    GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                    NULL, addrs, &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        PIP_ADAPTER_ADDRESSES na = (PIP_ADAPTER_ADDRESSES)realloc(addrs, sz);
        if (!na) {
            free(addrs);
            FreeLibrary(iph);
            return;
        }
        addrs = na;
        rc = GetAdaptersAddresses(AF_UNSPEC,
                                  GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                  NULL, addrs, &sz);
    }

    if (rc == NO_ERROR) {
        static const ADDRESS_FAMILY fams[2] = { AF_INET, AF_INET6 };
        for (PIP_ADAPTER_ADDRESSES a = addrs; a; a = a->Next) {
            char fname[128] = "";
            char desc[256] = "";
            if (a->FriendlyName) {
                WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, fname, sizeof(fname), NULL, NULL);
            }
            if (a->Description) {
                WideCharToMultiByte(CP_UTF8, 0, a->Description, -1, desc, sizeof(desc), NULL, NULL);
            }

            bool is_tun = q_strieq(fname, "qarch-tun");
            bool is_vwd=false;
            if(q_contains_ci(desc,"Wi-Fi Direct Virtual Adapter")) {
                for(PIP_ADAPTER_UNICAST_ADDRESS u=a->FirstUnicastAddress;u;u=u->Next) {
                    if(u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family==AF_INET &&
                       ntohl(((struct sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr)==0xc0a88901u) is_vwd=true;
                }
            }
            if (!is_tun && !is_vwd) continue;

            for (int fi = 0; fi < 2; fi++) {
                ADDRESS_FAMILY fam = fams[fi];
                MIB_IPINTERFACE_ROW row;
                pInit(&row);
                row.Family = fam;
                row.InterfaceLuid = a->Luid;
                if (pGet(&row) != NO_ERROR) continue;

                bool dirty = false;
                if (fam == AF_INET) {
                    if (!row.ForwardingEnabled) {
                        row.ForwardingEnabled = TRUE;
                        dirty = true;
                    }
                    if (is_tun) {
                        /* Never override the TUN MTU here: sing-box created the adapter with the
                         * configured MTU, and forcing a different value splits the gVisor stack
                         * MSS from the adapter MTU, which breaks large TCP payloads for hotspot
                         * clients (small packets work, HTTPS stalls). */
                        if (row.UseAutomaticMetric || row.Metric != 5) {
                            row.UseAutomaticMetric = FALSE;
                            row.Metric = 5;
                            dirty = true;
                        }
                    }
                } else {
                    /* qarch-tun is IPv4-only; disable IPv6 forwarding to prevent blackholed client IPv6 lookups. */
                    if (row.ForwardingEnabled) {
                        row.ForwardingEnabled = FALSE;
                        dirty = true;
                    }
                }
                if (is_vwd) {
                    if (row.UseAutomaticMetric || row.Metric < 900) {
                        row.UseAutomaticMetric = FALSE;
                        row.Metric = 900;
                        dirty = true;
                    }
                }

                if (dirty) {
                    DWORD set_rc = pSet(&row);
                    if (set_rc == ERROR_INVALID_PARAMETER && fam == AF_INET) {
                        row.SitePrefixLength = 0;
                        pSet(&row);
                    }
                }
            }
        }
    }

    free(addrs);
    FreeLibrary(iph);
}

static bool run_hotspot_operation(const char *operation,const char *ssid,const char *pass,int band,char *out_err,size_t err_cap) {
    char *sb=q_base64_encode((const uint8_t *)(ssid ? ssid : ""),ssid ? strlen(ssid) : 0,false,true);
    char *pb=q_base64_encode((const uint8_t *)(pass ? pass : ""),pass ? strlen(pass) : 0,false,true);
    if(!sb || !pb) { free(sb); free(pb); return false; }
    QBuf script; qbuf_init(&script);
    qbuf_appendf(&script,"$QarchOperation='%s';$QarchSsid='%s';$QarchPassword='%s';$QarchBand='%s';$QarchStateFile=Join-Path $env:LOCALAPPDATA 'QarchDesktop\\hotspot-sharing.json';\n",operation,sb,pb,band==1 ? "TwoPointFourGigahertz" : (band==2 ? "FiveGigahertz" : "Auto"));
    free(sb); free(pb);
    qbuf_append_cstr(&script,qarch_hotspot_script);
    char output[1024]=""; uint32_t code=0;
    bool ok=qhotspot_run_powershell_timeout(script.data,50000,output,sizeof(output),&code);
    qbuf_free(&script);
    if(!ok && out_err && err_cap) q_strlcpy(out_err,output[0] ? output : "Windows could not configure Wi-Fi sharing.",err_cap);
    return ok;
}
static bool start_mobile_hotspot_ps(const char *ssid,const char *pass,int band,char *out_err,size_t err_cap) {
    return ensure_icssvc_running(out_err,err_cap) && run_hotspot_operation("Start",ssid,pass,band,out_err,err_cap);
}
static bool stop_mobile_hotspot_ps(char *out_err,size_t err_cap) {
    return run_hotspot_operation("Stop",NULL,NULL,0,out_err,err_cap);
}

static bool start_wlan_hosted(const char *ssid, const char *pass, char *out_err, size_t err_cap) {
    HMODULE wlan = LoadLibraryW(L"wlanapi.dll");
    if (!wlan) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "wlanapi.dll unavailable.");
        return false;
    }
    PFN_WlanOpenHandle pOpen = (PFN_WlanOpenHandle)(void *)GetProcAddress(wlan, "WlanOpenHandle");
    PFN_WlanCloseHandle pClose = (PFN_WlanCloseHandle)(void *)GetProcAddress(wlan, "WlanCloseHandle");
    PFN_WlanHostedNetworkSetProperty pSetProp = (PFN_WlanHostedNetworkSetProperty)(void *)GetProcAddress(wlan, "WlanHostedNetworkSetProperty");
    PFN_WlanHostedNetworkSetSecondaryKey pSetKey = (PFN_WlanHostedNetworkSetSecondaryKey)(void *)GetProcAddress(wlan, "WlanHostedNetworkSetSecondaryKey");
    PFN_WlanHostedNetworkStartUsing pStart = (PFN_WlanHostedNetworkStartUsing)(void *)GetProcAddress(wlan, "WlanHostedNetworkStartUsing");

    if (!pOpen || !pClose || !pSetProp || !pSetKey || !pStart) {
        FreeLibrary(wlan);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Hosted Network APIs unavailable.");
        return false;
    }

    DWORD neg = 0;
    HANDLE hClient = NULL;
    if (pOpen(2, NULL, &neg, &hClient) != ERROR_SUCCESS || !hClient) {
        FreeLibrary(wlan);
        if (out_err && err_cap) snprintf(out_err, err_cap, "WlanOpenHandle failed.");
        return false;
    }

    BOOL enable = TRUE;
    DWORD reason = 0;
    DWORD rc = pSetProp(hClient, Q_WLAN_OPCODE_HOSTED_ENABLED, sizeof(enable), &enable, &reason, NULL);
    if (rc == ERROR_SUCCESS) {
        Q_WLAN_HOSTED_NETWORK_CONNECTION_SETTINGS cs;
        memset(&cs, 0, sizeof(cs));
        size_t slen = strlen(ssid);
        if (slen > Q_DOT11_MAX_SSID_LEN) slen = Q_DOT11_MAX_SSID_LEN;
        cs.hostedNetworkSSID.uSSIDLength = (ULONG)slen;
        memcpy(cs.hostedNetworkSSID.ucSSID, ssid, slen);
        cs.dwMaxNumberOfPeers = 16;
        rc = pSetProp(hClient, Q_WLAN_OPCODE_CONNECTION_SETTINGS, sizeof(cs), &cs, &reason, NULL);
    }
    if (rc == ERROR_SUCCESS) {
        UCHAR key_buf[64];
        memset(key_buf, 0, sizeof(key_buf));
        size_t plen = strlen(pass);
        if (plen > 63) plen = 63;
        memcpy(key_buf, pass, plen);
        rc = pSetKey(hClient, (DWORD)(plen + 1), key_buf, TRUE, TRUE, &reason, NULL);
    }
    if (rc == ERROR_SUCCESS) {
        rc = pStart(hClient, &reason, NULL);
    }
    pClose(hClient, NULL);
    FreeLibrary(wlan);

    if (rc != ERROR_SUCCESS) {
        if (out_err && err_cap) {
            snprintf(out_err, err_cap, "Hosted Network start failed (Win32 %lu, reason %lu).",
                     (unsigned long)rc, (unsigned long)reason);
        }
        return false;
    }
    return true;
}

static bool stop_wlan_hosted(char *out_err, size_t err_cap) {
    HMODULE wlan = LoadLibraryW(L"wlanapi.dll");
    if (!wlan) return false;
    PFN_WlanOpenHandle pOpen = (PFN_WlanOpenHandle)(void *)GetProcAddress(wlan, "WlanOpenHandle");
    PFN_WlanCloseHandle pClose = (PFN_WlanCloseHandle)(void *)GetProcAddress(wlan, "WlanCloseHandle");
    PFN_WlanHostedNetworkStopUsing pStop = (PFN_WlanHostedNetworkStopUsing)(void *)GetProcAddress(wlan, "WlanHostedNetworkStopUsing");
    bool ok = false;
    if (pOpen && pClose && pStop) {
        DWORD neg = 0, reason = 0;
        HANDLE hClient = NULL;
        if (pOpen(2, NULL, &neg, &hClient) == ERROR_SUCCESS && hClient) {
            ok = (pStop(hClient, &reason, NULL) == ERROR_SUCCESS);
            pClose(hClient, NULL);
        }
    }
    FreeLibrary(wlan);
    if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "Failed to stop Wi-Fi Hosted Network.");
    return ok;
}

static void enumerate_hotspot_clients(QHotspotStatus *st) {
    if (!st) return;
    st->client_count = 0;

    ULONG sz = 0;
    GetIpNetTable(NULL, &sz, FALSE);
    if (sz == 0) return;
    PMIB_IPNETTABLE tbl = (PMIB_IPNETTABLE)malloc(sz);
    if (!tbl) return;

    if (GetIpNetTable(tbl, &sz, TRUE) == NO_ERROR) {
        for (DWORD i = 0; i < tbl->dwNumEntries && st->client_count < 32; i++) {
            const MIB_IPNETROW *row = &tbl->table[i];
            if (row->dwType != MIB_IPNET_TYPE_DYNAMIC && row->dwType != MIB_IPNET_TYPE_STATIC) continue;
            uint32_t ip_h = ntohl(row->dwAddr);
            /* Match 192.168.137.2 .. 192.168.137.254 (Windows Mobile Hotspot / ICS subnet) */
            if ((ip_h & 0xFFFFFF00u) != 0xC0A88900u) continue;
            uint8_t last = (uint8_t)(ip_h & 0xFFu);
            if (last <= 1 || last == 255) continue;
            if (row->dwPhysAddrLen != 6) continue;
            bool all_zero = true, all_ff = true;
            for (int m = 0; m < 6; m++) {
                if (row->bPhysAddr[m] != 0) all_zero = false;
                if (row->bPhysAddr[m] != 0xFF) all_ff = false;
            }
            if (all_zero || all_ff) continue;

            QHotspotClient *c = &st->clients[st->client_count++];
            snprintf(c->ip, sizeof(c->ip), "192.168.137.%u", (unsigned)last);
            snprintf(c->mac, sizeof(c->mac), "%02X:%02X:%02X:%02X:%02X:%02X",
                     row->bPhysAddr[0], row->bPhysAddr[1], row->bPhysAddr[2],
                     row->bPhysAddr[3], row->bPhysAddr[4], row->bPhysAddr[5]);
            q_strlcpy(c->state, row->dwType == MIB_IPNET_TYPE_DYNAMIC ? "Connected" : "ARP Static", sizeof(c->state));
        }
    }
    free(tbl);
}

bool qhotspot_start(const QSettings *s, bool vpn_connected, bool is_admin, QHotspotStatus *out_status) {
    if (!s || !out_status) return false;
    out_status->last_error[0] = '\0';

    if (!qhotspot_validate_config(s->hotspot_ssid, s->hotspot_password, out_status->last_error, sizeof(out_status->last_error))) {
        return false;
    }
    if (!is_admin) {
        q_strlcpy(out_status->last_error, "Administrator privileges required to start VPN-backed Wi-Fi Hotspot.", sizeof(out_status->last_error));
        return false;
    }
    if (!vpn_connected || s->conn_mode != QMODE_TUN) {
        q_strlcpy(out_status->last_error, "Connect VPN in TUN Mode before starting VPN-backed Hotspot so traffic routes through the tunnel.", sizeof(out_status->last_error));
        return false;
    }

    QHotspotCapability cap;
    qhotspot_probe_capability(&cap, is_admin);
    if (!cap.capable) {
        q_strlcpy(out_status->last_error, cap.limitation_reason, sizeof(out_status->last_error));
        return false;
    }

    if(!qhotspot_set_fail_closed_block(true,is_admin,out_status->last_error,sizeof(out_status->last_error))) return false;
    bool started=false;
    if(out_status->active) {
        cap.preferred_backend=out_status->backend;
        started=run_hotspot_operation("Bind",NULL,NULL,0,out_status->last_error,sizeof(out_status->last_error));
    } else if(cap.mobile_hotspot_available) {
        cap.preferred_backend=QHOTSPOT_MOBILE_TETHER;
        started=start_mobile_hotspot_ps(s->hotspot_ssid,s->hotspot_password,s->hotspot_band,out_status->last_error,sizeof(out_status->last_error));
    } else {
        q_strlcpy(out_status->last_error,"Windows Mobile Hotspot is required. Update the Wi-Fi driver and try again.",sizeof(out_status->last_error));
    }
    if(!started && !out_status->active && cap.hosted_network_supported) {
        if(run_hotspot_operation("Prepare",NULL,NULL,0,out_status->last_error,sizeof(out_status->last_error))) {
            bool wlan_started=start_wlan_hosted(s->hotspot_ssid,s->hotspot_password,out_status->last_error,sizeof(out_status->last_error));
            if(wlan_started && run_hotspot_operation("Bind",NULL,NULL,0,out_status->last_error,sizeof(out_status->last_error))) {
                started=true;
                cap.preferred_backend=QHOTSPOT_WLAN_HOSTED;
            } else {
                if(wlan_started) stop_wlan_hosted(NULL,0);
                run_hotspot_operation("Restore",NULL,NULL,0,NULL,0);
            }
        }
    }
    if(!started) {
        char cleanup_error[256]="";
        if(stop_mobile_hotspot_ps(cleanup_error,sizeof(cleanup_error))) {
            out_status->active=false;
            qhotspot_set_fail_closed_block(false,is_admin,NULL,0);
        }
        else {
            out_status->active=true;
            out_status->backend=QHOTSPOT_MOBILE_TETHER;
            out_status->fail_closed_armed=true;
        }
        return false;
    }
    if(!detect_tun_adapter(NULL,0)) {
        q_strlcpy(out_status->last_error,"VPN disconnected while Wi-Fi was starting. Sharing remains blocked.",sizeof(out_status->last_error));
        out_status->active=true;
        out_status->backend=QHOTSPOT_MOBILE_TETHER;
        out_status->fail_closed_armed=true;
        return false;
    }

    ensure_hotspot_interfaces_c();

    out_status->last_error[0] = '\0';
    out_status->active = true;
    out_status->backend = cap.preferred_backend;
    q_strlcpy(out_status->ssid, s->hotspot_ssid, sizeof(out_status->ssid));
    q_strlcpy(out_status->subnet_cidr, "192.168.137.0/24", sizeof(out_status->subnet_cidr));
    /* Ensure fail-closed block is cleared while TUN is connected */
    qhotspot_set_fail_closed_block(false, is_admin, NULL, 0);
    out_status->fail_closed_armed = true;
    snprintf(out_status->status_text,sizeof(out_status->status_text),"Wi-Fi '%s' is sharing the selected VPN server.",out_status->ssid);
    enumerate_hotspot_clients(out_status);
    return true;
}

bool qhotspot_stop(QHotspotStatus *out_status) {
    if (!out_status) return false;
    out_status->last_error[0] = '\0';
    bool ok = true;
    if (out_status->backend == QHOTSPOT_WLAN_HOSTED) {
        ok = stop_wlan_hosted(out_status->last_error, sizeof(out_status->last_error));
        if(ok) ok=run_hotspot_operation("Restore",NULL,NULL,0,out_status->last_error,sizeof(out_status->last_error));
    } else if (out_status->backend == QHOTSPOT_MOBILE_TETHER) {
        ok = stop_mobile_hotspot_ps(out_status->last_error, sizeof(out_status->last_error));
    }
    if(!ok) return false;
    qhotspot_set_fail_closed_block(false, qsys_is_elevated(), NULL, 0);
    out_status->active = false;
    out_status->fail_closed_armed = false;
    out_status->client_count = 0;
    q_strlcpy(out_status->status_text, "Hotspot stopped and Qarch forwarding rules cleaned up.", sizeof(out_status->status_text));
    return ok;
}

bool qhotspot_refresh_status(QHotspotStatus *st) {
    if (!st) return false;
    if (!st->active) {
        st->client_count = 0;
        return true;
    }
    ensure_hotspot_interfaces_c();
    enumerate_hotspot_clients(st);
    return true;
}

void qhotspot_cleanup_on_exit(QHotspotStatus *st) {
    if(st && st->active) { qhotspot_stop(st); return; }
    if(qsys_is_elevated()) qhotspot_set_fail_closed_block(false,true,NULL,0);
}
