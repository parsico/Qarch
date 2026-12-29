#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <wininet.h>
#include <ras.h>
#include <raserror.h>
#include <shellapi.h>
#include <shlobj.h>

#include "sys/win_sys.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct QProxySnapshot {
    bool captured;
    bool had_auto_detect;
    bool had_auto_config;
    bool had_manual_proxy;
    WCHAR *auto_config_url;
    WCHAR *manual_server;
    WCHAR *manual_bypass;
    bool applied_by_qarch;
    char applied_server[256];
} QProxySnapshot;

static QProxySnapshot g_proxy_snap = {0};

static void reset_proxy_snapshot(void) {
    free(g_proxy_snap.auto_config_url);
    free(g_proxy_snap.manual_server);
    free(g_proxy_snap.manual_bypass);
    memset(&g_proxy_snap, 0, sizeof(g_proxy_snap));
}

static WCHAR *dup_wstr_nonempty(const WCHAR *ws) {
    if (!ws || !ws[0]) return NULL;
    size_t len = wcslen(ws);
    WCHAR *out = (WCHAR *)malloc((len + 1) * sizeof(WCHAR));
    if (out) memcpy(out, ws, (len + 1) * sizeof(WCHAR));
    return out;
}

static WCHAR *utf8_to_wide(const char *s) {
    if (!s) return NULL;
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    WCHAR *w = (WCHAR *)malloc((size_t)n * sizeof(WCHAR));
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

static char *wide_to_utf8(const WCHAR *w) {
    if (!w) return NULL;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char *s = (char *)malloc((size_t)n);
    if (!s) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

bool qsys_ensure_dir(const char *dir_utf8) {
    if (!dir_utf8 || !dir_utf8[0]) return false;
    WCHAR *wpath = utf8_to_wide(dir_utf8);
    if (!wpath) return false;

    size_t len = wcslen(wpath);
    for (size_t i = 0; i < len; i++) {
        if (wpath[i] == L'/') wpath[i] = L'\\';
    }

    for (size_t i = 0; i < len; i++) {
        if (wpath[i] == L'\\') {
            if (i == 0 || (i == 2 && wpath[1] == L':')) continue;
            if (i >= 2 && wpath[0] == L'\\' && wpath[1] == L'\\') {
                /* Skip UNC \\server\share prefix */
                int slashes = 0;
                for (size_t j = 2; j <= i; j++) if (wpath[j] == L'\\') slashes++;
                if (slashes < 2) continue;
            }
            wpath[i] = L'\0';
            CreateDirectoryW(wpath, NULL);
            wpath[i] = L'\\';
        }
    }
    BOOL ok = CreateDirectoryW(wpath, NULL);
    DWORD err = ok ? ERROR_SUCCESS : GetLastError();
    free(wpath);
    return ok || err == ERROR_ALREADY_EXISTS;
}

bool qsys_get_app_data_dir(const char *override_dir, char *out_dir, size_t cap) {
    if (!out_dir || cap == 0) return false;
    if (override_dir && override_dir[0]) {
        q_strlcpy(out_dir, override_dir, cap);
        return qsys_ensure_dir(out_dir);
    }

    WCHAR wappdata[MAX_PATH] = L"";
    DWORD n = GetEnvironmentVariableW(L"APPDATA", wappdata, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        if (FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, wappdata))) {
            q_strlcpy(out_dir, ".", cap);
            return true;
        }
    }
    char *base = wide_to_utf8(wappdata);
    if (!base) return false;
    snprintf(out_dir, cap, "%s\\QarchDesktop", base);
    free(base);
    return qsys_ensure_dir(out_dir);
}

bool qsys_read_file(const char *path_utf8, char **out_buf, size_t *out_len) {
    if (out_buf) *out_buf = NULL;
    if (out_len) *out_len = 0;
    if (!path_utf8 || !out_buf) return false;

    WCHAR *wpath = utf8_to_wide(path_utf8);
    if (!wpath) return false;
    HANDLE h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(wpath);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > (128LL * 1024LL * 1024LL)) {
        CloseHandle(h);
        return false;
    }

    size_t size = (size_t)sz.QuadPart;
    char *buf = (char *)malloc(size + 1u);
    if (!buf) {
        CloseHandle(h);
        return false;
    }

    size_t off = 0;
    while (off < size) {
        DWORD chunk = (DWORD)((size - off) > 0x100000u ? 0x100000u : (size - off));
        DWORD got = 0;
        if (!ReadFile(h, buf + off, chunk, &got, NULL) || got == 0) {
            free(buf);
            CloseHandle(h);
            return false;
        }
        off += got;
    }
    buf[size] = 0;
    CloseHandle(h);
    *out_buf = buf;
    if (out_len) *out_len = size;
    return true;
}

bool qsys_write_file_atomic(const char *path_utf8, const void *data, size_t len) {
    if (!path_utf8 || (!data && len > 0)) return false;

    char tmp_path[MAX_PATH * 2];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path_utf8);

    WCHAR *wpath = utf8_to_wide(path_utf8);
    WCHAR *wtmp = utf8_to_wide(tmp_path);
    if (!wpath || !wtmp) {
        free(wpath);
        free(wtmp);
        return false;
    }

    HANDLE h = CreateFileW(wtmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        free(wpath);
        free(wtmp);
        return false;
    }

    const uint8_t *p = (const uint8_t *)data;
    size_t off = 0;
    bool ok = true;
    while (off < len) {
        DWORD chunk = (DWORD)((len - off) > 0x100000u ? 0x100000u : (len - off));
        DWORD put = 0;
        if (!WriteFile(h, p + off, chunk, &put, NULL) || put == 0) {
            ok = false;
            break;
        }
        off += put;
    }
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);

    if (ok) {
        ok = MoveFileExW(wtmp, wpath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    }
    if (!ok) {
        DeleteFileW(wtmp);
    }

    free(wpath);
    free(wtmp);
    return ok;
}

bool qsys_is_elevated(void) {
    HANDLE tok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        return false;
    }
    TOKEN_ELEVATION elev;
    DWORD cb = sizeof(elev);
    BOOL ok = GetTokenInformation(tok, TokenElevation, &elev, cb, &cb);
    CloseHandle(tok);
    return ok && elev.TokenIsElevated != 0;
}

bool qsys_relaunch_as_admin(const char *args_utf8, char *out_err, size_t err_cap) {
    WCHAR exe_path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "GetModuleFileNameW failed");
        return false;
    }
    WCHAR *wargs = args_utf8 ? utf8_to_wide(args_utf8) : NULL;

    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = exe_path;
    sei.lpParameters = wargs;
    sei.nShow = SW_SHOWNORMAL;

    BOOL ok = ShellExecuteExW(&sei);
    if (!ok && out_err && err_cap) {
        DWORD e = GetLastError();
        if (e == ERROR_CANCELLED) {
            snprintf(out_err, err_cap, "UAC elevation cancelled by user");
        } else {
            snprintf(out_err, err_cap, "ShellExecuteExW(runas) failed (%lu)", (unsigned long)e);
        }
    }
    free(wargs);
    return ok != FALSE;
}

bool qsys_relaunch_self(const char *args_utf8, char *out_err, size_t err_cap) {
    WCHAR exe_path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "GetModuleFileNameW failed");
        return false;
    }

    WCHAR *wargs = (args_utf8 && args_utf8[0]) ? utf8_to_wide(args_utf8) : NULL;
    size_t cmd_len = wcslen(exe_path) + (wargs ? wcslen(wargs) : 0) + 16;
    WCHAR *cmd = (WCHAR *)malloc(cmd_len * sizeof(WCHAR));
    if (!cmd) {
        free(wargs);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory");
        return false;
    }
    if (wargs) _snwprintf(cmd, cmd_len, L"\"%ls\" %ls", exe_path, wargs);
    else _snwprintf(cmd, cmd_len, L"\"%ls\"", exe_path);
    free(wargs);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    BOOL ok = CreateProcessW(exe_path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    free(cmd);
    if (!ok) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "CreateProcessW failed (%lu)", (unsigned long)GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool qsys_build_relaunch_args(
    const char *override_cfg_dir,
    bool start_minimized,
    bool auto_connect,
    bool elevated_attempt,
    char *out_args,
    size_t cap)
{
    if (!out_args || cap == 0) return false;
    out_args[0] = '\0';

    if (override_cfg_dir && override_cfg_dir[0]) {
        char buf[600];
        snprintf(buf, sizeof(buf), "--config-dir \"%s\"", override_cfg_dir);
        q_strlcat(out_args, buf, cap);
    }
    if (start_minimized) {
        if (out_args[0]) q_strlcat(out_args, " ", cap);
        q_strlcat(out_args, "--minimized", cap);
    }
    if (auto_connect) {
        if (out_args[0]) q_strlcat(out_args, " ", cap);
        q_strlcat(out_args, "--auto-connect", cap);
    }
    if (elevated_attempt) {
        if (out_args[0]) q_strlcat(out_args, " ", cap);
        q_strlcat(out_args, "--qarch-elevated-attempt", cap);
    }
    return true;
}

bool qsys_format_exe_command(const char *exe_path_utf8, const char *exe_args_utf8, char *out_cmd, size_t cap) {
    if (!exe_path_utf8 || !exe_path_utf8[0] || !out_cmd || cap < 8) return false;
    if (exe_args_utf8 && exe_args_utf8[0]) {
        int n = snprintf(out_cmd, cap, "\"%s\" %s", exe_path_utf8, exe_args_utf8);
        return n > 0 && (size_t)n < cap;
    }
    int n = snprintf(out_cmd, cap, "\"%s\"", exe_path_utf8);
    return n > 0 && (size_t)n < cap;
}

static bool run_schtasks_hidden(const WCHAR *args_w, DWORD *out_exit_code, char *out_err, size_t err_cap) {
    if (out_exit_code) *out_exit_code = (DWORD)-1;
    WCHAR sysdir[MAX_PATH] = L"";
    UINT sn = GetSystemDirectoryW(sysdir, MAX_PATH);
    if (sn == 0 || sn >= MAX_PATH) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "GetSystemDirectoryW failed");
        return false;
    }

    WCHAR schtasks_exe[MAX_PATH];
    _snwprintf(schtasks_exe, MAX_PATH, L"%ls\\schtasks.exe", sysdir);
    schtasks_exe[MAX_PATH - 1] = L'\0';

    size_t cmd_len = wcslen(schtasks_exe) + (args_w ? wcslen(args_w) : 0) + 16;
    WCHAR *cmd = (WCHAR *)malloc(cmd_len * sizeof(WCHAR));
    if (!cmd) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory");
        return false;
    }
    if (args_w && args_w[0]) {
        _snwprintf(cmd, cmd_len, L"\"%ls\" %ls", schtasks_exe, args_w);
    } else {
        _snwprintf(cmd, cmd_len, L"\"%ls\"", schtasks_exe);
    }

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE h_nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | (h_nul != INVALID_HANDLE_VALUE ? STARTF_USESTDHANDLES : 0);
    si.wShowWindow = SW_HIDE;
    if (h_nul != INVALID_HANDLE_VALUE) {
        si.hStdInput = h_nul;
        si.hStdOutput = h_nul;
        si.hStdError = h_nul;
    }

    BOOL ok = CreateProcessW(schtasks_exe, cmd, NULL, NULL,
                             h_nul != INVALID_HANDLE_VALUE ? TRUE : FALSE,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    DWORD ce = ok ? ERROR_SUCCESS : GetLastError();
    if (h_nul != INVALID_HANDLE_VALUE) CloseHandle(h_nul);
    free(cmd);

    if (!ok) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "schtasks CreateProcessW failed (%lu)", (unsigned long)ce);
        return false;
    }

    DWORD wr = WaitForSingleObject(pi.hProcess, 8000);
    if (wr == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (out_err && err_cap) snprintf(out_err, err_cap, "schtasks timed out");
        return false;
    }

    DWORD code = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (out_exit_code) *out_exit_code = code;
    return true;
}

bool qsys_set_elevated_autostart_task(const char *task_name, const char *exe_args, bool enable, char *out_err, size_t err_cap) {
    const char *tname = (task_name && task_name[0]) ? task_name : "QarchDesktop";
    WCHAR *wtname = utf8_to_wide(tname);
    if (!wtname) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory");
        return false;
    }

    bool ok = false;
    if (enable) {
        WCHAR exe_path[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "GetModuleFileNameW failed");
        } else {
            WCHAR *wargs = (exe_args && exe_args[0]) ? utf8_to_wide(exe_args) : NULL;
            size_t cap = wcslen(wtname) + wcslen(exe_path) + (wargs ? wcslen(wargs) : 0) + 128;
            WCHAR *sch_args = (WCHAR *)malloc(cap * sizeof(WCHAR));
            if (sch_args) {
                if (wargs) {
                    _snwprintf(sch_args, cap,
                               L"/Create /TN \"%ls\" /TR \"\\\"%ls\\\" %ls\" /SC ONLOGON /RL HIGHEST /F",
                               wtname, exe_path, wargs);
                } else {
                    _snwprintf(sch_args, cap,
                               L"/Create /TN \"%ls\" /TR \"\\\"%ls\\\"\" /SC ONLOGON /RL HIGHEST /F",
                               wtname, exe_path);
                }
                DWORD code = (DWORD)-1;
                if (run_schtasks_hidden(sch_args, &code, out_err, err_cap)) {
                    if (code == 0) {
                        /* Clear legacy HKCU Run entry because Explorer skips requireAdministrator binaries at logon */
                        qsys_set_start_with_system_key(tname, NULL, false, NULL, 0);
                        ok = true;
                    } else if (out_err && err_cap) {
                        snprintf(out_err, err_cap, "Task Scheduler registration failed (exit %lu)", (unsigned long)code);
                    }
                }
                free(sch_args);
            } else if (out_err && err_cap) {
                snprintf(out_err, err_cap, "Out of memory");
            }
            free(wargs);
        }
    } else {
        /* Clear both legacy HKCU Run entry and scheduled logon task if present */
        qsys_set_start_with_system_key(tname, NULL, false, NULL, 0);
        size_t cap = wcslen(wtname) + 64;
        WCHAR *sch_args = (WCHAR *)malloc(cap * sizeof(WCHAR));
        if (sch_args) {
            _snwprintf(sch_args, cap, L"/Query /TN \"%ls\"", wtname);
            DWORD qcode = (DWORD)-1;
            if (!run_schtasks_hidden(sch_args, &qcode, out_err, err_cap)) {
                ok = false;
            } else if (qcode != 0) {
                ok = true; /* Task does not exist */
            } else {
                _snwprintf(sch_args, cap, L"/Delete /TN \"%ls\" /F", wtname);
                DWORD dcode = (DWORD)-1;
                if (run_schtasks_hidden(sch_args, &dcode, out_err, err_cap)) {
                    ok = (dcode == 0);
                    if (!ok && out_err && err_cap) {
                        snprintf(out_err, err_cap, "Task Scheduler delete failed (exit %lu)", (unsigned long)dcode);
                    }
                }
            }
            free(sch_args);
        } else if (out_err && err_cap) {
            snprintf(out_err, err_cap, "Out of memory");
        }
    }

    free(wtname);
    return ok;
}

bool qsys_is_start_with_system_key(const char *value_name) {
    const char *vname = (value_name && value_name[0]) ? value_name : "QarchDesktop";
    WCHAR *wv = utf8_to_wide(vname);
    if (!wv) return false;
    HKEY hk = NULL;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_QUERY_VALUE, &hk);
    bool exists = false;
    if (rc == ERROR_SUCCESS) {
        DWORD type = 0, cb = 0;
        rc = RegQueryValueExW(hk, wv, NULL, &type, NULL, &cb);
        exists = (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > sizeof(WCHAR));
        RegCloseKey(hk);
    }
    free(wv);
    return exists;
}

bool qsys_set_start_with_system_key(const char *value_name, const char *exe_args, bool enable, char *out_err, size_t err_cap) {
    const char *vname = (value_name && value_name[0]) ? value_name : "QarchDesktop";
    WCHAR *wv = utf8_to_wide(vname);
    if (!wv) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory");
        return false;
    }

    HKEY hk = NULL;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                              0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_QUERY_VALUE, NULL, &hk, NULL);
    if (rc != ERROR_SUCCESS) {
        free(wv);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Registry open failed (%ld)", rc);
        return false;
    }

    bool ok = false;
    if (enable) {
        WCHAR exe_path[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "GetModuleFileNameW failed");
        } else {
            WCHAR *wargs = (exe_args && exe_args[0]) ? utf8_to_wide(exe_args) : NULL;
            size_t cap = wcslen(exe_path) + (wargs ? wcslen(wargs) : 0) + 16;
            WCHAR *val = (WCHAR *)malloc(cap * sizeof(WCHAR));
            if (val) {
                if (wargs) _snwprintf(val, cap, L"\"%ls\" %ls", exe_path, wargs);
                else _snwprintf(val, cap, L"\"%ls\"", exe_path);
                DWORD bytes = (DWORD)((wcslen(val) + 1) * sizeof(WCHAR));
                rc = RegSetValueExW(hk, wv, 0, REG_SZ, (const BYTE *)val, bytes);
                ok = (rc == ERROR_SUCCESS);
                if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "RegSetValueExW failed (%ld)", rc);
                free(val);
            } else if (out_err && err_cap) {
                snprintf(out_err, err_cap, "Out of memory");
            }
            free(wargs);
        }
    } else {
        rc = RegDeleteValueW(hk, wv);
        ok = (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND);
        if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "RegDeleteValueW failed (%ld)", rc);
    }

    RegCloseKey(hk);
    free(wv);
    return ok;
}

bool qsys_open_url(const char *url_utf8) {
    if (!url_utf8 || !url_utf8[0]) return false;
    WCHAR *wurl = utf8_to_wide(url_utf8);
    if (!wurl) return false;
    HINSTANCE res = ShellExecuteW(NULL, L"open", wurl, NULL, NULL, SW_SHOWNORMAL);
    free(wurl);
    return (INT_PTR)res > 32;
}

static bool open_clipboard_with_retry(void) {
    for(int attempt=0;attempt<8;attempt++) {
        if(OpenClipboard(GetActiveWindow())) return true;
        if(attempt<7) Sleep(10);
    }
    return false;
}

bool qsys_set_clipboard_utf8(const char *utf8) {
    if(!utf8) return false;
    WCHAR *w=utf8_to_wide(utf8);
    if(!w) return false;
    size_t bytes=(wcslen(w)+1)*sizeof(WCHAR);
    HGLOBAL mem=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if(!mem) { free(w); return false; }
    void *dst=GlobalLock(mem);
    if(!dst) { GlobalFree(mem); free(w); return false; }
    memcpy(dst,w,bytes); GlobalUnlock(mem); free(w);
    if(!open_clipboard_with_retry()) { GlobalFree(mem); return false; }
    bool ok=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,mem)!=NULL;
    if(!ok) GlobalFree(mem);
    CloseClipboard();
    return ok;
}

char *qsys_get_clipboard_utf8(void) {
    if (!open_clipboard_with_retry()) return NULL;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    char *res = NULL;
    if (h) {
        const WCHAR *w = (const WCHAR *)GlobalLock(h);
        if (w) {
            res = wide_to_utf8(w);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return res;
}

/* ---- System Proxy (WinINet + RAS) ---- */

static const char *normalize_local_connect_host(const char *host) {
    if (!host || !host[0] || q_streq(host, "0.0.0.0") || q_streq(host, "::") || q_streq(host, "::0")) {
        return "127.0.0.1";
    }
    return host;
}

static bool server_has_exact_hostport(const char *cur_server, const char *target_hp) {
    if (!cur_server || !cur_server[0] || !target_hp || !target_hp[0]) return false;
    char *copy = q_strdup(cur_server);
    if (!copy) return false;
    bool match = false;
    char *p = copy;
    while (*p) {
        while (*p == ';' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *semi = strchr(p, ';');
        if (semi) *semi = '\0';
        char *eq = strchr(p, '=');
        char *val = eq ? (eq + 1) : p;
        q_trim_inplace(val);
        if (q_strieq(val, target_hp)) {
            match = true;
            break;
        }
        if (!semi) break;
        p = semi + 1;
    }
    free(copy);
    return match;
}

bool qsys_server_matches_proxy(const char *cur_server, const char *applied_server, const char *host, int port) {
    if (!cur_server || !cur_server[0]) return false;
    if (applied_server && applied_server[0] && server_has_exact_hostport(cur_server, applied_server)) {
        return true;
    }
    if (port > 0) {
        char hp[256];
        const char *eff = normalize_local_connect_host(host);
        snprintf(hp, sizeof(hp), "%s:%d", eff, port);
        if (server_has_exact_hostport(cur_server, hp)) return true;
        if (!q_strieq(eff, "127.0.0.1")) {
            snprintf(hp, sizeof(hp), "127.0.0.1:%d", port);
            if (server_has_exact_hostport(cur_server, hp)) return true;
        }
        snprintf(hp, sizeof(hp), "localhost:%d", port);
        if (server_has_exact_hostport(cur_server, hp)) return true;
        snprintf(hp, sizeof(hp), "[::1]:%d", port);
        if (server_has_exact_hostport(cur_server, hp)) return true;
    }
    return false;
}

static void capture_lan_proxy_snapshot(const char *host, int port, const char *qarch_server) {
    if (g_proxy_snap.captured) return;

    INTERNET_PER_CONN_OPTIONW opts[4];
    opts[0].dwOption = INTERNET_PER_CONN_FLAGS_UI;
    opts[1].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
    opts[1].Value.pszValue = NULL;
    opts[2].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    opts[2].Value.pszValue = NULL;
    opts[3].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
    opts[3].Value.pszValue = NULL;

    INTERNET_PER_CONN_OPTION_LISTW list;
    list.dwSize = sizeof(list);
    list.pszConnection = NULL;
    list.dwOptionCount = 4;
    list.dwOptionError = 0;
    list.pOptions = opts;

    DWORD sz = sizeof(list);
    if (!InternetQueryOptionW(NULL, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &sz)) {
        opts[0].dwOption = INTERNET_PER_CONN_FLAGS;
        if (!InternetQueryOptionW(NULL, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &sz)) {
            if (opts[1].Value.pszValue) GlobalFree(opts[1].Value.pszValue);
            if (opts[2].Value.pszValue) GlobalFree(opts[2].Value.pszValue);
            if (opts[3].Value.pszValue) GlobalFree(opts[3].Value.pszValue);
            return;
        }
    }

    DWORD flags = opts[0].Value.dwValue;
    g_proxy_snap.captured = true;
    g_proxy_snap.had_auto_detect = (flags & PROXY_TYPE_AUTO_DETECT) != 0;
    g_proxy_snap.had_auto_config = (flags & PROXY_TYPE_AUTO_PROXY_URL) != 0;
    g_proxy_snap.had_manual_proxy = (flags & PROXY_TYPE_PROXY) != 0;

    free(g_proxy_snap.auto_config_url);
    free(g_proxy_snap.manual_server);
    free(g_proxy_snap.manual_bypass);
    g_proxy_snap.auto_config_url = dup_wstr_nonempty(opts[1].Value.pszValue);
    g_proxy_snap.manual_server = dup_wstr_nonempty(opts[2].Value.pszValue);
    g_proxy_snap.manual_bypass = dup_wstr_nonempty(opts[3].Value.pszValue);

    if (opts[1].Value.pszValue) GlobalFree(opts[1].Value.pszValue);
    if (opts[2].Value.pszValue) GlobalFree(opts[2].Value.pszValue);
    if (opts[3].Value.pszValue) GlobalFree(opts[3].Value.pszValue);

    /* Never snapshot Qarch's own leftover proxy (e.g. 127.0.0.1:2080) as user's baseline. */
    if (g_proxy_snap.had_manual_proxy) {
        char *srv_utf8 = wide_to_utf8(g_proxy_snap.manual_server);
        if (!srv_utf8 || !srv_utf8[0] || qsys_server_matches_proxy(srv_utf8, qarch_server, host, port)) {
            g_proxy_snap.had_manual_proxy = false;
            free(g_proxy_snap.manual_server);
            free(g_proxy_snap.manual_bypass);
            g_proxy_snap.manual_server = NULL;
            g_proxy_snap.manual_bypass = NULL;
        }
        free(srv_utf8);
    }
}

static void refresh_wininet_proxy(void) {
    InternetSetOptionW(NULL, INTERNET_OPTION_SETTINGS_CHANGED, NULL, 0);
    InternetSetOptionW(NULL, INTERNET_OPTION_PROXY_SETTINGS_CHANGED, NULL, 0);
    InternetSetOptionW(NULL, INTERNET_OPTION_REFRESH, NULL, 0);
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Internet Settings",
                        SMTO_ABORTIFHUNG | SMTO_NORMAL, 250, NULL);
}

static bool apply_proxy_on_conn(LPWSTR conn_name, bool enable, LPWSTR server, LPWSTR bypass) {
    INTERNET_PER_CONN_OPTIONW opts[4];
    DWORD count = 0;

    if (enable) {
        opts[0].dwOption = INTERNET_PER_CONN_FLAGS;
        opts[0].Value.dwValue = PROXY_TYPE_DIRECT | PROXY_TYPE_PROXY;
        opts[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
        opts[1].Value.pszValue = server;
        opts[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
        opts[2].Value.pszValue = bypass;
        count = 3;
    } else {
        DWORD restore_flags = PROXY_TYPE_DIRECT;
        LPWSTR restore_srv = L"";
        LPWSTR restore_bp = L"";
        if (!conn_name && g_proxy_snap.captured) {
            if (g_proxy_snap.had_auto_detect) restore_flags |= PROXY_TYPE_AUTO_DETECT;
            if (g_proxy_snap.had_auto_config && g_proxy_snap.auto_config_url) {
                restore_flags |= PROXY_TYPE_AUTO_PROXY_URL;
            }
            if (g_proxy_snap.had_manual_proxy && g_proxy_snap.manual_server) {
                restore_flags |= PROXY_TYPE_PROXY;
                restore_srv = g_proxy_snap.manual_server;
                if (g_proxy_snap.manual_bypass) restore_bp = g_proxy_snap.manual_bypass;
            }
        }
        opts[0].dwOption = INTERNET_PER_CONN_FLAGS;
        opts[0].Value.dwValue = restore_flags;
        opts[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
        opts[1].Value.pszValue = restore_srv;
        opts[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
        opts[2].Value.pszValue = restore_bp;
        count = 3;
        if (!conn_name && g_proxy_snap.captured && g_proxy_snap.had_auto_config && g_proxy_snap.auto_config_url) {
            opts[3].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
            opts[3].Value.pszValue = g_proxy_snap.auto_config_url;
            count = 4;
        }
    }

    INTERNET_PER_CONN_OPTION_LISTW list;
    list.dwSize = sizeof(list);
    list.pszConnection = conn_name;
    list.dwOptionCount = count;
    list.dwOptionError = 0;
    list.pOptions = opts;

    bool ok = InternetSetOptionW(NULL, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, sizeof(list)) != FALSE;
    if (!conn_name) {
        /* Keep FLAGS_UI synchronized on Windows 10/11 when toggling proxy state. */
        opts[0].dwOption = INTERNET_PER_CONN_FLAGS_UI;
        list.dwOptionCount = 1;
        InternetSetOptionW(NULL, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, sizeof(list));
    }
    return ok;
}

static void clear_registry_proxy_enable_fallback(void) {
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
                      0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        DWORD zero = 0;
        RegSetValueExW(hk, L"ProxyEnable", 0, REG_DWORD, (const BYTE *)&zero, sizeof(zero));
        RegDeleteValueW(hk, L"ProxyServer");
        RegCloseKey(hk);
    }
}

static bool apply_proxy_all_connections(bool enable, LPWSTR server, LPWSTR bypass, char *out_err, size_t err_cap) {
    bool ok = apply_proxy_on_conn(NULL, enable, server, bypass);
    if (!ok && out_err && err_cap) {
        snprintf(out_err, err_cap, "InternetSetOptionW(LAN) failed (%lu)", (unsigned long)GetLastError());
    }

    DWORD cb = 0;
    DWORD entries = 0;
    RASENTRYNAMEW dummy;
    dummy.dwSize = sizeof(RASENTRYNAMEW);
    DWORD rc = RasEnumEntriesW(NULL, NULL, &dummy, &cb, &entries);
    if (rc == ERROR_BUFFER_TOO_SMALL && cb > 0) {
        RASENTRYNAMEW *ras = (RASENTRYNAMEW *)malloc(cb);
        if (ras) {
            ras[0].dwSize = sizeof(RASENTRYNAMEW);
            if (RasEnumEntriesW(NULL, NULL, ras, &cb, &entries) == ERROR_SUCCESS) {
                for (DWORD i = 0; i < entries; i++) {
                    apply_proxy_on_conn(ras[i].szEntryName, enable, server, bypass);
                }
            }
            free(ras);
        }
    }

    refresh_wininet_proxy();
    return ok;
}

static const char *const k_safe_wininet_bypass =
    "<local>;localhost;127.*;10.*;172.16.*;172.17.*;172.18.*;172.19.*;172.20.*;172.21.*;172.22.*;172.23.*;172.24.*;172.25.*;172.26.*;172.27.*;172.28.*;172.29.*;172.30.*;172.31.*;192.168.*;[::1]";

static bool convert_ipv4_cidr_to_wininet(const char *tok, char *out, size_t cap) {
    unsigned a = 0, b = 0, c = 0, d = 0, prefix = 0;
    char extra = '\0';
    if (sscanf(tok, "%u.%u.%u.%u/%u%c", &a, &b, &c, &d, &prefix, &extra) != 5) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    if (prefix == 32) { snprintf(out, cap, "%u.%u.%u.%u", a, b, c, d); return true; }
    if (prefix == 24) { snprintf(out, cap, "%u.%u.%u.*", a, b, c); return true; }
    if (prefix == 16) { snprintf(out, cap, "%u.%u.*", a, b); return true; }
    if (prefix == 8)  { snprintf(out, cap, "%u.*", a); return true; }
    return false;
}

static bool has_ci_token(const char *list, const char *tok) {
    if (!list || !list[0] || !tok || !tok[0]) return false;
    size_t tlen = strlen(tok);
    const char *p = list;
    while (*p) {
        const char *semi = strchr(p, ';');
        size_t len = semi ? (size_t)(semi - p) : strlen(p);
        if (len == tlen && _strnicmp(p, tok, len) == 0) return true;
        if (!semi) break;
        p = semi + 1;
    }
    return false;
}

bool qsys_normalize_wininet_proxy_bypass(const char *raw, char *out, size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = '\0';
    if (!raw || !raw[0]) {
        q_strlcpy(out, k_safe_wininet_bypass, cap);
        return true;
    }

    char *copy = q_strdup(raw);
    if (!copy) {
        q_strlcpy(out, k_safe_wininet_bypass, cap);
        return false;
    }

    char *p = copy;
    while (*p) {
        while (*p == ';' || *p == ',' || *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        char *s = p;
        while (*p && *p != ';' && *p != ',' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
        if (*p) *p++ = '\0';

        char norm[160] = "";
        if (strchr(s, '/')) {
            if (!convert_ipv4_cidr_to_wininet(s, norm, sizeof(norm))) {
                continue; /* WinINet ProxyOverride rejects CIDR slash syntax with error 87 */
            }
        } else {
            int colons = 0;
            for (const char *q = s; *q; q++) if (*q == ':') colons++;
            if (colons >= 2 && s[0] != '[') {
                snprintf(norm, sizeof(norm), "[%s]", s); /* Bracket bare IPv6 literals like ::1 */
            } else {
                q_strlcpy(norm, s, sizeof(norm));
            }
        }

        if (!norm[0] || strlen(norm) >= 120) continue;
        if (has_ci_token(out, norm)) continue;

        size_t cur = strlen(out);
        size_t add = strlen(norm);
        if (cur + (cur > 0 ? 1u : 0u) + add + 1u > cap) continue;
        if (cur > 0) out[cur++] = ';';
        memcpy(out + cur, norm, add + 1u);
    }

    free(copy);
    if (!out[0]) {
        q_strlcpy(out, k_safe_wininet_bypass, cap);
    }
    return true;
}

static bool query_lan_proxy_state(bool *out_enabled, char *out_server, size_t srv_cap) {
    if (out_enabled) *out_enabled = false;
    if (out_server && srv_cap) out_server[0] = '\0';

    INTERNET_PER_CONN_OPTIONW opts[2];
    opts[0].dwOption = INTERNET_PER_CONN_FLAGS_UI;
    opts[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    opts[1].Value.pszValue = NULL;

    INTERNET_PER_CONN_OPTION_LISTW list;
    list.dwSize = sizeof(list);
    list.pszConnection = NULL;
    list.dwOptionCount = 2;
    list.dwOptionError = 0;
    list.pOptions = opts;

    DWORD sz = sizeof(list);
    if (!InternetQueryOptionW(NULL, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &sz)) {
        opts[0].dwOption = INTERNET_PER_CONN_FLAGS;
        if (!InternetQueryOptionW(NULL, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &sz)) {
            if (opts[1].Value.pszValue) GlobalFree(opts[1].Value.pszValue);
            return false;
        }
    }

    bool en = (opts[0].Value.dwValue & PROXY_TYPE_PROXY) != 0;
    if (opts[1].Value.pszValue) {
        char *srv = wide_to_utf8(opts[1].Value.pszValue);
        if (srv) {
            if (out_server && srv_cap) q_strlcpy(out_server, srv, srv_cap);
            if (!srv[0]) en = false;
            free(srv);
        } else {
            en = false;
        }
        GlobalFree(opts[1].Value.pszValue);
    } else {
        en = false;
    }

    if (out_enabled) *out_enabled = en;
    return true;
}

bool qsys_set_system_proxy(const char *host, int port, const char *bypass, char *out_err, size_t err_cap) {
    const char *eff_host = normalize_local_connect_host(host);
    char server_utf8[256];
    snprintf(server_utf8, sizeof(server_utf8), "%s:%d", eff_host, port);

    capture_lan_proxy_snapshot(eff_host, port, server_utf8);

    char bp_norm[4096];
    qsys_normalize_wininet_proxy_bypass((bypass && bypass[0]) ? bypass : k_safe_wininet_bypass,
                                        bp_norm, sizeof(bp_norm));

    WCHAR *wserver = utf8_to_wide(server_utf8);
    WCHAR *wbypass = utf8_to_wide(bp_norm);
    if (!wserver || !wbypass) {
        free(wserver);
        free(wbypass);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory");
        return false;
    }

    bool ok = apply_proxy_all_connections(true, wserver, wbypass, out_err, err_cap);
    if (!ok && !q_streq(bp_norm, k_safe_wininet_bypass)) {
        WCHAR *wfallback = utf8_to_wide(k_safe_wininet_bypass);
        if (wfallback) {
            if (apply_proxy_all_connections(true, wserver, wfallback, out_err, err_cap)) {
                ok = true;
            }
            free(wfallback);
        }
    }
    if (ok) {
        g_proxy_snap.applied_by_qarch = true;
        q_strlcpy(g_proxy_snap.applied_server, server_utf8, sizeof(g_proxy_snap.applied_server));
    }
    free(wserver);
    free(wbypass);
    return ok;
}

bool qsys_clear_system_proxy(char *out_err, size_t err_cap) {
    bool expect_manual = g_proxy_snap.captured && g_proxy_snap.had_manual_proxy && g_proxy_snap.manual_server;
    bool ok = apply_proxy_all_connections(false, NULL, NULL, out_err, err_cap);
    if (!expect_manual && qsys_is_system_proxy_active()) {
        clear_registry_proxy_enable_fallback();
        apply_proxy_all_connections(false, NULL, NULL, out_err, err_cap);
    }
    if (ok) {
        reset_proxy_snapshot();
    }
    return ok;
}

bool qsys_clear_qarch_system_proxy(const char *host, int port, char *out_err, size_t err_cap) {
    bool cur_en = false;
    char cur_srv[512] = "";
    bool queried = query_lan_proxy_state(&cur_en, cur_srv, sizeof(cur_srv));
    if (queried && cur_en && cur_srv[0]) {
        bool ours = qsys_server_matches_proxy(
            cur_srv,
            g_proxy_snap.applied_by_qarch ? g_proxy_snap.applied_server : NULL,
            host,
            port);
        if (!ours) {
            /* Preserve user's or third-party application's active system proxy without conflict. */
            reset_proxy_snapshot();
            return true;
        }
        return qsys_clear_system_proxy(out_err, err_cap);
    }
    if (g_proxy_snap.applied_by_qarch) {
        return qsys_clear_system_proxy(out_err, err_cap);
    }
    return true;
}

bool qsys_is_system_proxy_active(void) {
    bool en = false;
    return query_lan_proxy_state(&en, NULL, 0) && en;
}

bool qsys_is_system_proxy_matching(const char *host, int port) {
    bool en = false;
    char srv[512] = "";
    if (!query_lan_proxy_state(&en, srv, sizeof(srv)) || !en || !srv[0]) return false;
    return qsys_server_matches_proxy(srv, NULL, host, port);
}

/* ---- Active Mode Verification Probes ---- */

bool qsys_is_tcp_port_listening(const char *host, int port, int timeout_ms) {
    if (port <= 0 || port > 65535) return false;
    const char *eff_host = normalize_local_connect_host(host);
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    if (getaddrinfo(eff_host, port_str, &hints, &res) != 0 || !res) {
        WSACleanup();
        return false;
    }

    bool listening = false;
    ULONGLONG start = GetTickCount64();
    int total_ms = timeout_ms > 0 ? timeout_ms : 200;

    for (;;) {
        for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
            SOCKET s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (s == INVALID_SOCKET) continue;
            u_long nb = 1;
            ioctlsocket(s, FIONBIO, &nb);

            int rc = connect(s, ai->ai_addr, (int)ai->ai_addrlen);
            if (rc == 0) {
                listening = true;
                closesocket(s);
                break;
            }
            int werr = WSAGetLastError();
            if (werr == WSAEWOULDBLOCK || werr == WSAEINPROGRESS) {
                ULONGLONG now = GetTickCount64();
                int rem = total_ms - (int)(now - start);
                int slice = rem > 250 ? 250 : (rem > 10 ? rem : 10);
                fd_set wfds, efds;
                FD_ZERO(&wfds);
                FD_ZERO(&efds);
                FD_SET(s, &wfds);
                FD_SET(s, &efds);
                struct timeval tv;
                tv.tv_sec = slice / 1000;
                tv.tv_usec = (slice % 1000) * 1000;
                int sel = select(0, NULL, &wfds, &efds, &tv);
                if (sel > 0 && FD_ISSET(s, &wfds)) {
                    int so_err = 0;
                    int len = (int)sizeof(so_err);
                    if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&so_err, &len) == 0 && so_err == 0) {
                        listening = true;
                        closesocket(s);
                        break;
                    }
                }
            }
            closesocket(s);
        }
        if (listening) break;
        if ((int)(GetTickCount64() - start) >= total_ms) break;
        Sleep(35);
    }

    freeaddrinfo(res);
    WSACleanup();
    return listening;
}

static size_t build_dns_a_query_pkt(uint16_t txid, const char *qname, uint8_t *out, size_t cap) {
    if (!qname || !qname[0] || cap < 32) return 0;
    memset(out, 0, 12);
    out[0] = (uint8_t)(txid >> 8);
    out[1] = (uint8_t)(txid & 0xFF);
    out[2] = 0x01; /* RD = 1 */
    out[5] = 0x01; /* QDCOUNT = 1 */

    size_t pos = 12;
    const char *p = qname;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t llen = dot ? (size_t)(dot - p) : strlen(p);
        if (llen == 0) {
            if (dot) { p = dot + 1; continue; }
            break;
        }
        if (llen > 63 || pos + 1 + llen + 5 >= cap) return 0;
        out[pos++] = (uint8_t)llen;
        memcpy(out + pos, p, llen);
        pos += llen;
        p = dot ? (dot + 1) : (p + llen);
    }
    if (pos + 5 > cap) return 0;
    out[pos++] = 0; /* root */
    out[pos++] = 0; out[pos++] = 1; /* QTYPE = A */
    out[pos++] = 0; out[pos++] = 1; /* QCLASS = IN */
    return pos;
}

bool qsys_probe_dns_udp(const char *host, int port, const char *qname, int timeout_ms, uint8_t *out_rcode) {
    if (out_rcode) *out_rcode = 0xFF;
    if (port <= 0 || port > 65535) return false;
    const char *eff_host = normalize_local_connect_host(host);
    const char *eff_name = (qname && qname[0]) ? qname : "example.com";

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    if (getaddrinfo(eff_host, port_str, &hints, &res) != 0 || !res) {
        WSACleanup();
        return false;
    }

    uint16_t txid = (uint16_t)(GetTickCount64() ^ 0x51A7u);
    uint8_t pkt[300];
    size_t plen = build_dns_a_query_pkt(txid, eff_name, pkt, sizeof(pkt));
    if (plen == 0) {
        freeaddrinfo(res);
        WSACleanup();
        return false;
    }

    bool ok = false;
    SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s != INVALID_SOCKET) {
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        int sent = sendto(s, (const char *)pkt, (int)plen, 0, res->ai_addr, (int)res->ai_addrlen);
        if (sent == (int)plen) {
            ULONGLONG start = GetTickCount64();
            int total_ms = timeout_ms > 0 ? timeout_ms : 1500;
            for (;;) {
                int elapsed = (int)(GetTickCount64() - start);
                int rem = total_ms - elapsed;
                if (rem <= 0) break;
                int slice = rem > 250 ? 250 : rem;
                fd_set rfds;
                FD_ZERO(&rfds);
                FD_SET(s, &rfds);
                struct timeval tv;
                tv.tv_sec = slice / 1000;
                tv.tv_usec = (slice % 1000) * 1000;
                int sel = select(0, &rfds, NULL, NULL, &tv);
                if (sel > 0 && FD_ISSET(s, &rfds)) {
                    uint8_t resp[512];
                    int got = recvfrom(s, (char *)resp, (int)sizeof(resp), 0, NULL, NULL);
                    if (got >= 12 &&
                        resp[0] == pkt[0] && resp[1] == pkt[1] &&
                        (resp[2] & 0x80) != 0) {
                        uint8_t rcode = (uint8_t)(resp[3] & 0x0F);
                        if (out_rcode) *out_rcode = rcode;
                        ok = true;
                        break;
                    }
                }
            }
        }
        closesocket(s);
    }

    freeaddrinfo(res);
    WSACleanup();
    return ok;
}

bool qsys_is_tun_adapter_up(const char *if_name) {
    const char *target = (if_name && if_name[0]) ? if_name : "qarch-tun";
    WCHAR *wtarget = utf8_to_wide(target);
    if (!wtarget) return false;

    ULONG sz = 32768;
    IP_ADAPTER_ADDRESSES *buf = (IP_ADAPTER_ADDRESSES *)malloc(sz);
    if (!buf) {
        free(wtarget);
        return false;
    }

    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC, flags, NULL, buf, &sz);
    if (rc == ERROR_BUFFER_TOO_SMALL) {
        IP_ADAPTER_ADDRESSES *nb = (IP_ADAPTER_ADDRESSES *)realloc(buf, sz);
        if (!nb) {
            free(buf);
            free(wtarget);
            return false;
        }
        buf = nb;
        rc = GetAdaptersAddresses(AF_UNSPEC, flags, NULL, buf, &sz);
    }

    bool up = false;
    if (rc == NO_ERROR) {
        for (IP_ADAPTER_ADDRESSES *aa = buf; aa != NULL; aa = aa->Next) {
            bool match = false;
            if (aa->FriendlyName && _wcsicmp(aa->FriendlyName, wtarget) == 0) match = true;
            else if (aa->AdapterName && q_strieq(aa->AdapterName, target)) match = true;
            if (match && aa->OperStatus == IfOperStatusUp) {
                up = true;
                break;
            }
        }
    }

    free(buf);
    free(wtarget);
    return up;
}

static uint32_t mask_to_prefix_len(uint32_t host_mask) {
    uint32_t p = 0;
    while (p < 32 && (host_mask & (0x80000000u >> p))) {
        p++;
    }
    return p;
}

bool qsys_parse_ipv4_cidr(const char *cidr, uint32_t *out_ip_host, int *out_prefix) {
    if (!cidr || !cidr[0]) return false;
    char buf[64];
    q_strlcpy(buf, cidr, sizeof(buf));
    q_trim_inplace(buf);

    char *slash = strchr(buf, '/');
    if (!slash || slash == buf || slash[1] == '\0') return false;
    *slash = '\0';
    const char *ip_str = buf;
    const char *pfx_str = slash + 1;

    uint32_t octets[4] = {0, 0, 0, 0};
    int oi = 0;
    const char *p = ip_str;
    while (*p) {
        if (oi >= 4 || *p < '0' || *p > '9') return false;
        uint32_t val = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            val = val * 10u + (uint32_t)(*p - '0');
            if (val > 255u) return false;
            digits++;
            p++;
        }
        if (digits == 0) return false;
        octets[oi++] = val;
        if (*p == '.') {
            p++;
            if (!*p) return false;
        } else if (*p != '\0') {
            return false;
        }
    }
    if (oi != 4) return false;

    int pfx = 0;
    for (const char *q = pfx_str; *q; q++) {
        if (*q < '0' || *q > '9') return false;
        pfx = pfx * 10 + (*q - '0');
        if (pfx > 32) return false;
    }
    if (pfx < 1 || pfx > 32) return false;

    if (out_ip_host) {
        *out_ip_host = (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
    }
    if (out_prefix) {
        *out_prefix = pfx;
    }
    return true;
}

bool qsys_ipv4_cidrs_overlap(uint32_t ip1_host, int p1, uint32_t ip2_host, int p2) {
    if (p1 <= 0 || p1 > 32 || p2 <= 0 || p2 > 32) return false;
    int min_p = p1 < p2 ? p1 : p2;
    uint32_t mask = (min_p == 32) ? 0xFFFFFFFFu : (~0u << (32 - min_p));
    return (ip1_host & mask) == (ip2_host & mask);
}

typedef struct QHostIpv4Entry {
    uint32_t ip;
    int prefix;
    char iface[96];
} QHostIpv4Entry;

static void add_host_ipv4_entry(QHostIpv4Entry *entries, int *count, int cap, uint32_t ip_host, int pfx, const char *iface) {
    if (!entries || !count || *count >= cap || ip_host == 0 || pfx <= 0 || pfx > 32) return;
    for (int i = 0; i < *count; i++) {
        if (entries[i].ip == ip_host && entries[i].prefix == pfx) {
            if (!entries[i].iface[0] && iface && iface[0]) {
                q_strlcpy(entries[i].iface, iface, sizeof(entries[i].iface));
            }
            return;
        }
    }
    QHostIpv4Entry *e = &entries[(*count)++];
    e->ip = ip_host;
    e->prefix = pfx;
    q_strlcpy(e->iface, (iface && iface[0]) ? iface : "", sizeof(e->iface));
}

static bool cand_is_free(
    uint32_t ip_host,
    int pfx,
    const QHostIpv4Entry *entries,
    int entry_count,
    bool has_ex,
    uint32_t ex_ip,
    int ex_pfx,
    const QHostIpv4Entry **out_hit)
{
    if (out_hit) *out_hit = NULL;
    if (has_ex && qsys_ipv4_cidrs_overlap(ip_host, pfx, ex_ip, ex_pfx)) {
        return false;
    }
    for (int i = 0; i < entry_count; i++) {
        if (qsys_ipv4_cidrs_overlap(ip_host, pfx, entries[i].ip, entries[i].prefix)) {
            if (out_hit) *out_hit = &entries[i];
            return false;
        }
    }
    return true;
}

static void format_ipv4_cidr(uint32_t ip_host, int pfx, char *out, size_t cap) {
    snprintf(out, cap, "%u.%u.%u.%u/%d",
             (unsigned)((ip_host >> 24) & 0xFFu),
             (unsigned)((ip_host >> 16) & 0xFFu),
             (unsigned)((ip_host >> 8) & 0xFFu),
             (unsigned)(ip_host & 0xFFu),
             pfx);
}

bool qsys_pick_available_tun_cidr(
    const char *preferred_cidr,
    const char *exclude_cidr,
    char *out_cidr,
    size_t cap,
    char *out_conflict_desc,
    size_t desc_cap)
{
    if (!out_cidr || cap < 16) return false;
    out_cidr[0] = '\0';
    if (out_conflict_desc && desc_cap) out_conflict_desc[0] = '\0';

    QHostIpv4Entry entries[256];
    int entry_count = 0;

    /* 1. Enumerate adapters via GetAdaptersAddresses (captures active/up adapters & friendly names) */
    ULONG sz = 32768;
    IP_ADAPTER_ADDRESSES *buf = (IP_ADAPTER_ADDRESSES *)malloc(sz);
    if (buf) {
        ULONG flags = GAA_FLAG_INCLUDE_PREFIX | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
        ULONG rc = GetAdaptersAddresses(AF_INET, flags, NULL, buf, &sz);
        if (rc == ERROR_BUFFER_TOO_SMALL) {
            IP_ADAPTER_ADDRESSES *nb = (IP_ADAPTER_ADDRESSES *)realloc(buf, sz);
            if (nb) {
                buf = nb;
                rc = GetAdaptersAddresses(AF_INET, flags, NULL, buf, &sz);
            }
        }
        if (rc == NO_ERROR) {
            for (IP_ADAPTER_ADDRESSES *aa = buf; aa != NULL; aa = aa->Next) {
                char *fname = aa->FriendlyName ? wide_to_utf8(aa->FriendlyName) : NULL;
                const char *if_label = (fname && fname[0]) ? fname : (aa->AdapterName ? aa->AdapterName : "");
                for (IP_ADAPTER_UNICAST_ADDRESS *ua = aa->FirstUnicastAddress; ua != NULL; ua = ua->Next) {
                    if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
                    const struct sockaddr_in *sin = (const struct sockaddr_in *)ua->Address.lpSockaddr;
                    uint32_t ip_host = ntohl(sin->sin_addr.s_addr);
                    int pfx = (int)ua->OnLinkPrefixLength;
                    if (pfx <= 0 || pfx > 32) pfx = 32;
                    add_host_ipv4_entry(entries, &entry_count, 256, ip_host, pfx, if_label);
                }
                free(fname);
            }
        }
        free(buf);
    }

    /* 2. Sweep GetIpAddrTable so any remaining down/residual Windows IPv4 bindings are included */
    ULONG tsz = 0;
    if (GetIpAddrTable(NULL, &tsz, FALSE) == ERROR_INSUFFICIENT_BUFFER && tsz > 0) {
        MIB_IPADDRTABLE *tbl = (MIB_IPADDRTABLE *)malloc(tsz);
        if (tbl) {
            if (GetIpAddrTable(tbl, &tsz, FALSE) == NO_ERROR) {
                for (DWORD i = 0; i < tbl->dwNumEntries; i++) {
                    uint32_t ip_host = ntohl(tbl->table[i].dwAddr);
                    uint32_t mask_host = ntohl(tbl->table[i].dwMask);
                    int pfx = (int)mask_to_prefix_len(mask_host);
                    if (ip_host != 0 && pfx > 0) {
                        add_host_ipv4_entry(entries, &entry_count, 256, ip_host, pfx, "");
                    }
                }
            }
            free(tbl);
        }
    }

    uint32_t ex_ip = 0;
    int ex_pfx = 0;
    bool has_ex = (exclude_cidr && exclude_cidr[0]) ? qsys_parse_ipv4_cidr(exclude_cidr, &ex_ip, &ex_pfx) : false;

    const char *pref = (preferred_cidr && preferred_cidr[0]) ? preferred_cidr : "172.29.10.1/30";
    uint32_t pref_ip = 0;
    int pref_pfx = 0;
    if (qsys_parse_ipv4_cidr(pref, &pref_ip, &pref_pfx) && pref_pfx >= 8 && pref_pfx <= 30) {
        const QHostIpv4Entry *hit = NULL;
        if (cand_is_free(pref_ip, pref_pfx, entries, entry_count, has_ex, ex_ip, ex_pfx, &hit)) {
            q_strlcpy(out_cidr, pref, cap);
            return true;
        }
        if (hit && out_conflict_desc && desc_cap) {
            char hit_cidr[48];
            format_ipv4_cidr(hit->ip, hit->prefix, hit_cidr, sizeof(hit_cidr));
            if (hit->iface[0]) {
                snprintf(out_conflict_desc, desc_cap, "'%s' (%s)", hit->iface, hit_cidr);
            } else {
                q_strlcpy(out_conflict_desc, hit_cidr, desc_cap);
            }
        }
    }

    /* Probe conflict-free /30 point-to-point TUN subnets across safe private/benchmark ranges */
    static const uint16_t blocks[][2] = {
        { 172, 29 },
        { 172, 30 },
        { 198, 18 },
        { 10, 253 }
    };
    static const uint8_t preferred_octs[] = { 10, 20, 30, 40, 50, 100, 150, 200 };

    for (size_t b = 0; b < sizeof(blocks) / sizeof(blocks[0]); b++) {
        for (size_t k = 0; k < sizeof(preferred_octs) / sizeof(preferred_octs[0]); k++) {
            uint32_t cand = ((uint32_t)blocks[b][0] << 24) | ((uint32_t)blocks[b][1] << 16) |
                            ((uint32_t)preferred_octs[k] << 8) | 1u;
            if (cand_is_free(cand, 30, entries, entry_count, has_ex, ex_ip, ex_pfx, NULL)) {
                format_ipv4_cidr(cand, 30, out_cidr, cap);
                return true;
            }
        }
        for (uint32_t t = 1; t <= 254; t++) {
            uint32_t cand = ((uint32_t)blocks[b][0] << 24) | ((uint32_t)blocks[b][1] << 16) | (t << 8) | 1u;
            if (cand_is_free(cand, 30, entries, entry_count, has_ex, ex_ip, ex_pfx, NULL)) {
                format_ipv4_cidr(cand, 30, out_cidr, cap);
                return true;
            }
        }
    }

    q_strlcpy(out_cidr, pref, cap);
    return false;
}

bool qsys_is_light_taskbar(void) {
    HKEY hk = NULL;
    DWORD val = 0;
    DWORD sz = sizeof(val);
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hk) == ERROR_SUCCESS) {
        DWORD type = 0;
        if (RegQueryValueExW(hk, L"SystemUsesLightTheme", NULL, &type, (LPBYTE)&val, &sz) == ERROR_SUCCESS &&
            type == REG_DWORD) {
            RegCloseKey(hk);
            return val != 0;
        }
        RegCloseKey(hk);
    }
    return false;
}

