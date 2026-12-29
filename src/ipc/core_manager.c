#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ipc/core_manager.h"
#include "ipc/named_pipe_win.h"
#include "util/str_util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QLOG_RING_CAP 2048

struct QCoreManager {
    CRITICAL_SECTION lock;
    CRITICAL_SECTION log_lock;
    QNamedPipe *pipe;
    HANDLE job;
    HANDLE proc;
    HANDLE stdout_rd;
    HANDLE log_thread;
    DWORD pid;
    double start_time;
    char exe_path[MAX_PATH * 2];

    QCoreLogItem logs[QLOG_RING_CAP];
    int log_head;
    int log_count;
};

static double now_seconds(QCoreManager *mgr) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER cnt;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&cnt);
    double t = (double)cnt.QuadPart / (double)freq.QuadPart;
    return mgr ? (t - mgr->start_time) : t;
}

static void push_log_raw(QCoreManager *mgr, QCoreLogLevel lvl, const char *text) {
    if (!mgr || !text || !text[0]) return;
    EnterCriticalSection(&mgr->log_lock);
    int idx;
    if (mgr->log_count < QLOG_RING_CAP) {
        idx = (mgr->log_head + mgr->log_count) % QLOG_RING_CAP;
        mgr->log_count++;
    } else {
        idx = mgr->log_head;
        free(mgr->logs[idx].text);
        mgr->log_head = (mgr->log_head + 1) % QLOG_RING_CAP;
    }
    mgr->logs[idx].level = lvl;
    mgr->logs[idx].timestamp = now_seconds(mgr);
    mgr->logs[idx].text = q_strdup(text);
    LeaveCriticalSection(&mgr->log_lock);
}

void qcore_log(QCoreManager *mgr, QCoreLogLevel level, const char *fmt, ...) {
    if (!mgr || !fmt) return;
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    push_log_raw(mgr, level, buf);
}

int qcore_drain_logs(QCoreManager *mgr, QCoreLogItem *out_items, int max_items) {
    if (!mgr || !out_items || max_items <= 0) return 0;
    int n = 0;
    EnterCriticalSection(&mgr->log_lock);
    while (mgr->log_count > 0 && n < max_items) {
        out_items[n++] = mgr->logs[mgr->log_head];
        mgr->logs[mgr->log_head].text = NULL;
        mgr->log_head = (mgr->log_head + 1) % QLOG_RING_CAP;
        mgr->log_count--;
    }
    LeaveCriticalSection(&mgr->log_lock);
    return n;
}

void qcore_free_log_items(QCoreLogItem *items, int count) {
    if (!items) return;
    for (int i = 0; i < count; i++) free(items[i].text);
}

static QCoreLogLevel infer_log_level(const char *line) {
    if (!line) return QLOG_INFO;
    if (q_contains_ci(line, "FATAL") || q_contains_ci(line, "ERROR") || q_contains_ci(line, "panic:")) return QLOG_ERROR;
    if (q_contains_ci(line, "WARN")) return QLOG_WARN;
    if (q_contains_ci(line, "DEBUG")) return QLOG_DEBUG;
    if (q_contains_ci(line, "TRACE")) return QLOG_TRACE;
    return QLOG_INFO;
}

static DWORD WINAPI stdout_reader_proc(LPVOID param) {
    QCoreManager *mgr = (QCoreManager *)param;
    char buf[4096];
    QBuf line;
    qbuf_init(&line);

    for (;;) {
        DWORD got = 0;
        BOOL ok = ReadFile(mgr->stdout_rd, buf, sizeof(buf), &got, NULL);
        if (!ok || got == 0) break;
        for (DWORD i = 0; i < got; i++) {
            char c = buf[i];
            if (c == '\r') continue;
            if (c == '\n') {
                if (line.len > 0) {
                    qbuf_append_byte(&line, 0);
                    push_log_raw(mgr, infer_log_level(line.data), line.data);
                    qbuf_clear(&line);
                }
            } else {
                qbuf_append_byte(&line, (uint8_t)c);
                if (line.len >= 4000) {
                    qbuf_append_byte(&line, 0);
                    push_log_raw(mgr, infer_log_level(line.data), line.data);
                    qbuf_clear(&line);
                }
            }
        }
    }
    if (line.len > 0) {
        qbuf_append_byte(&line, 0);
        push_log_raw(mgr, infer_log_level(line.data), line.data);
    }
    qbuf_free(&line);
    return 0;
}

QCoreManager *qcore_create(void) {
    QCoreManager *mgr = (QCoreManager *)calloc(1, sizeof(QCoreManager));
    if (!mgr) return NULL;
    InitializeCriticalSection(&mgr->lock);
    InitializeCriticalSection(&mgr->log_lock);
    mgr->start_time = now_seconds(NULL);
    return mgr;
}

void qcore_destroy(QCoreManager *mgr) {
    if (!mgr) return;
    qcore_shutdown(mgr);
    EnterCriticalSection(&mgr->log_lock);
    for (int i = 0; i < mgr->log_count; i++) {
        int idx = (mgr->log_head + i) % QLOG_RING_CAP;
        free(mgr->logs[idx].text);
    }
    mgr->log_count = 0;
    LeaveCriticalSection(&mgr->log_lock);
    DeleteCriticalSection(&mgr->lock);
    DeleteCriticalSection(&mgr->log_lock);
    free(mgr);
}

static bool file_exists_utf8(const char *path) {
    if (!path || !path[0]) return false;
    WCHAR wpath[MAX_PATH * 2];
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, MAX_PATH * 2);
    if (n <= 0) return false;
    DWORD attr = GetFileAttributesW(wpath);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool qcore_find_executable(char *out_path, size_t cap) {
    if (!out_path || cap == 0) return false;
    WCHAR wexe[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, wexe, MAX_PATH);
    char exe_dir[MAX_PATH * 2] = "";
    if (n > 0 && n < MAX_PATH) {
        WideCharToMultiByte(CP_UTF8, 0, wexe, -1, exe_dir, sizeof(exe_dir), NULL, NULL);
        char *slash = strrchr(exe_dir, '\\');
        if (!slash) slash = strrchr(exe_dir, '/');
        if (slash) *slash = 0;
    }

    const char *rels[] = {
        "QarchCore.exe",
        "runtime\\QarchCore.exe",
        "..\\runtime\\QarchCore.exe",
        "..\\..\\runtime\\QarchCore.exe",
    };

    char cand[MAX_PATH * 2];
    if (exe_dir[0]) {
        for (size_t i = 0; i < sizeof(rels) / sizeof(rels[0]); i++) {
            snprintf(cand, sizeof(cand), "%s\\%s", exe_dir, rels[i]);
            if (file_exists_utf8(cand)) {
                q_strlcpy(out_path, cand, cap);
                return true;
            }
        }
    }

    const char *cwd_cands[] = {
        "QarchCore.exe",
        "runtime\\QarchCore.exe",
        "e:\\Qarch Desktop\\runtime\\QarchCore.exe"
    };
    for (size_t i = 0; i < sizeof(cwd_cands) / sizeof(cwd_cands[0]); i++) {
        if (file_exists_utf8(cwd_cands[i])) {
            q_strlcpy(out_path, cwd_cands[i], cap);
            return true;
        }
    }
    return false;
}

static bool wcs_starts_with_ci(const WCHAR *s, const WCHAR *prefix) {
    size_t n = wcslen(prefix);
    return _wcsnicmp(s, prefix, n) == 0;
}

static WCHAR *build_core_env_block(const char *socket_name, const char *core_dir, bool debug) {
    LPWCH base_env = GetEnvironmentStringsW();
    if (!base_env) return NULL;

    size_t cap = 4096;
    size_t len = 0;
    WCHAR *buf = (WCHAR *)malloc(cap * sizeof(WCHAR));
    if (!buf) {
        FreeEnvironmentStringsW(base_env);
        return NULL;
    }

    WCHAR wcore_dir[MAX_PATH] = L"";
    MultiByteToWideChar(CP_UTF8, 0, core_dir, -1, wcore_dir, MAX_PATH);
    bool updated_path = false;

    const WCHAR *cur = base_env;
    while (*cur) {
        size_t slen = wcslen(cur);
        if (wcs_starts_with_ci(cur, L"THRONE_CORE_SOCKET=") ||
            wcs_starts_with_ci(cur, L"THRONE_CORE_DEBUG=") ||
            wcs_starts_with_ci(cur, L"GOTRACEBACK=") ||
            wcs_starts_with_ci(cur, L"XRAY_LOCATION_ASSET=")) {
            cur += slen + 1;
            continue;
        }

        WCHAR *tmp = NULL;
        size_t item_len = slen;
        const WCHAR *src = cur;
        if (wcs_starts_with_ci(cur, L"PATH=") && wcore_dir[0]) {
            size_t tmp_cap = slen + wcslen(wcore_dir) + 8;
            tmp = (WCHAR *)malloc(tmp_cap * sizeof(WCHAR));
            if (tmp) {
                swprintf(tmp, tmp_cap, L"PATH=%s;%s", wcore_dir, cur + 5);
                src = tmp;
                item_len = wcslen(tmp);
                updated_path = true;
            }
        }

        if (len + item_len + 256 >= cap) {
            cap = (cap * 2) + item_len + 512;
            WCHAR *nb = (WCHAR *)realloc(buf, cap * sizeof(WCHAR));
            if (!nb) {
                free(tmp);
                free(buf);
                FreeEnvironmentStringsW(base_env);
                return NULL;
            }
            buf = nb;
        }
        memcpy(buf + len, src, (item_len + 1) * sizeof(WCHAR));
        len += item_len + 1;
        free(tmp);
        cur += slen + 1;
    }
    FreeEnvironmentStringsW(base_env);

    WCHAR wsocket[256];
    MultiByteToWideChar(CP_UTF8, 0, socket_name, -1, wsocket, 256);

    WCHAR extra[4][512];
    int extra_n = 0;
    swprintf(extra[extra_n++], 512, L"THRONE_CORE_SOCKET=%s", wsocket);
    swprintf(extra[extra_n++], 512, L"THRONE_CORE_DEBUG=%s", debug ? L"1" : L"0");
    swprintf(extra[extra_n++], 512, L"GOTRACEBACK=crash");
    swprintf(extra[extra_n++], 512, L"XRAY_LOCATION_ASSET=%s", wcore_dir);

    if (!updated_path && wcore_dir[0]) {
        WCHAR pbuf[MAX_PATH + 16];
        swprintf(pbuf, MAX_PATH + 16, L"PATH=%s", wcore_dir);
        size_t ilen = wcslen(pbuf);
        if (len + ilen + 1024 >= cap) {
            cap = len + ilen + 2048;
            WCHAR *nb = (WCHAR *)realloc(buf, cap * sizeof(WCHAR));
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        memcpy(buf + len, pbuf, (ilen + 1) * sizeof(WCHAR));
        len += ilen + 1;
    }

    for (int i = 0; i < extra_n; i++) {
        size_t ilen = wcslen(extra[i]);
        if (len + ilen + 4 >= cap) {
            cap = len + ilen + 512;
            WCHAR *nb = (WCHAR *)realloc(buf, cap * sizeof(WCHAR));
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        memcpy(buf + len, extra[i], (ilen + 1) * sizeof(WCHAR));
        len += ilen + 1;
    }

    buf[len++] = L'\0';
    return buf;
}

static void shutdown_locked(QCoreManager *mgr) {
    if (mgr->pipe) {
        qpipe_close(mgr->pipe);
        mgr->pipe = NULL;
    }
    if (mgr->proc) {
        if (WaitForSingleObject(mgr->proc, 800) != WAIT_OBJECT_0) {
            TerminateProcess(mgr->proc, 0);
            WaitForSingleObject(mgr->proc, 1000);
        }
        CloseHandle(mgr->proc);
        mgr->proc = NULL;
    }
    if (mgr->job) {
        CloseHandle(mgr->job);
        mgr->job = NULL;
    }
    if (mgr->stdout_rd) {
        CloseHandle(mgr->stdout_rd);
        mgr->stdout_rd = NULL;
    }
    if (mgr->log_thread) {
        WaitForSingleObject(mgr->log_thread, 1500);
        CloseHandle(mgr->log_thread);
        mgr->log_thread = NULL;
    }
    mgr->pid = 0;
}

bool qcore_launch(
    QCoreManager *mgr,
    const char *core_exe_path,
    const char *work_dir,
    bool debug,
    char *out_err,
    size_t err_cap)
{
    if (!mgr) return false;

    char resolved_exe[MAX_PATH * 2];
    if (core_exe_path && core_exe_path[0]) {
        q_strlcpy(resolved_exe, core_exe_path, sizeof(resolved_exe));
    } else if (!qcore_find_executable(resolved_exe, sizeof(resolved_exe))) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Unable to locate QarchCore.exe");
        return false;
    }

    char core_dir[MAX_PATH * 2];
    q_strlcpy(core_dir, resolved_exe, sizeof(core_dir));
    char *slash = strrchr(core_dir, '\\');
    if (!slash) slash = strrchr(core_dir, '/');
    if (slash) *slash = 0; else q_strlcpy(core_dir, ".", sizeof(core_dir));

    EnterCriticalSection(&mgr->lock);
    shutdown_locked(mgr);
    q_strlcpy(mgr->exe_path, resolved_exe, sizeof(mgr->exe_path));

    mgr->pipe = qpipe_create(out_err, err_cap);
    if (!mgr->pipe) {
        LeaveCriticalSection(&mgr->lock);
        return false;
    }

    mgr->job = CreateJobObjectW(NULL, NULL);
    if (mgr->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
        memset(&jeli, 0, sizeof(jeli));
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(mgr->job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 64 * 1024)) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "CreatePipe for core stdout failed");
        shutdown_locked(mgr);
        LeaveCriticalSection(&mgr->lock);
        return false;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    mgr->stdout_rd = rd;
    mgr->log_thread = CreateThread(NULL, 0, stdout_reader_proc, mgr, 0, NULL);

    WCHAR *env_block = build_core_env_block(qpipe_name(mgr->pipe), core_dir, debug);

    WCHAR wexe[MAX_PATH * 2];
    MultiByteToWideChar(CP_UTF8, 0, resolved_exe, -1, wexe, MAX_PATH * 2);

    WCHAR wcmd[MAX_PATH * 2 + 16];
    swprintf(wcmd, MAX_PATH * 2 + 16, L"\"%s\"", wexe);

    WCHAR wwork[MAX_PATH * 2];
    const char *wd = (work_dir && work_dir[0]) ? work_dir : core_dir;
    MultiByteToWideChar(CP_UTF8, 0, wd, -1, wwork, MAX_PATH * 2);

    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = NULL;

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));

    BOOL ok = CreateProcessW(
        wexe,
        wcmd,
        NULL,
        NULL,
        TRUE,
        CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
        env_block,
        wwork,
        &si,
        &pi);

    CloseHandle(wr);
    free(env_block);

    if (!ok) {
        DWORD e = GetLastError();
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to launch QarchCore.exe (%lu)", (unsigned long)e);
        shutdown_locked(mgr);
        LeaveCriticalSection(&mgr->lock);
        return false;
    }

    if (mgr->job) {
        AssignProcessToJobObject(mgr->job, pi.hProcess);
    }
    mgr->proc = pi.hProcess;
    mgr->pid = pi.dwProcessId;
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    if (!qpipe_accept(mgr->pipe, mgr->proc, 10000, out_err, err_cap)) {
        shutdown_locked(mgr);
        LeaveCriticalSection(&mgr->lock);
        return false;
    }

    qcore_log(mgr, QLOG_INFO, "Connected to QarchCore (PID %lu) via %s", (unsigned long)mgr->pid, qpipe_name(mgr->pipe));
    LeaveCriticalSection(&mgr->lock);
    return true;
}

void qcore_shutdown(QCoreManager *mgr) {
    if (!mgr) return;
    EnterCriticalSection(&mgr->lock);
    if (mgr->pipe && qpipe_is_connected(mgr->pipe)) {
        uint8_t st = 1;
        uint8_t *resp = NULL;
        size_t rlen = 0;
        qpipe_call(mgr->pipe, "Stop", NULL, 0, 1500, &st, &resp, &rlen, NULL, 0);
        free(resp);
    }
    shutdown_locked(mgr);
    LeaveCriticalSection(&mgr->lock);
}

bool qcore_is_alive(QCoreManager *mgr) {
    if (!mgr) return false;
    EnterCriticalSection(&mgr->lock);
    bool alive = mgr->proc && WaitForSingleObject(mgr->proc, 0) == WAIT_TIMEOUT && qpipe_is_connected(mgr->pipe);
    LeaveCriticalSection(&mgr->lock);
    return alive;
}

bool qcore_try_status(QCoreManager *mgr, bool *alive, uint32_t *pid) {
    if (!mgr || !TryEnterCriticalSection(&mgr->lock)) return false;
    *alive = mgr->proc && WaitForSingleObject(mgr->proc, 0) == WAIT_TIMEOUT && qpipe_is_connected(mgr->pipe);
    *pid = (uint32_t)mgr->pid;
    LeaveCriticalSection(&mgr->lock);
    return true;
}

uint32_t qcore_pid(QCoreManager *mgr) {
    if (!mgr) return 0;
    EnterCriticalSection(&mgr->lock);
    uint32_t pid = (uint32_t)mgr->pid;
    LeaveCriticalSection(&mgr->lock);
    return pid;
}

const char *qcore_exe_path(const QCoreManager *mgr) {
    return mgr ? mgr->exe_path : "";
}

static bool rpc_call(
    QCoreManager *mgr,
    const char *method,
    const uint8_t *req_pb,
    size_t req_len,
    uint32_t timeout_ms,
    uint8_t **resp_out,
    size_t *resp_len_out,
    char *out_err,
    size_t err_cap)
{
    if (!mgr) return false;
    EnterCriticalSection(&mgr->lock);
    QNamedPipe *pipe = mgr->pipe;
    if (!pipe || !qpipe_is_connected(pipe)) {
        LeaveCriticalSection(&mgr->lock);
        if (out_err && err_cap) snprintf(out_err, err_cap, "QarchCore is not running");
        return false;
    }
    qpipe_retain(pipe);
    LeaveCriticalSection(&mgr->lock);

    uint8_t st = 1;
    uint8_t *resp = NULL;
    size_t rlen = 0;
    bool ok = qpipe_call(pipe, method, req_pb, req_len, timeout_ms, &st, &resp, &rlen, out_err, err_cap);
    qpipe_release(pipe);
    if (!ok) {
        free(resp);
        return false;
    }
    if (st != 0) {
        if (out_err && err_cap) {
            if (resp && rlen > 0) snprintf(out_err, err_cap, "%.*s", (int)rlen, (const char *)resp);
            else snprintf(out_err, err_cap, "Core error in %s", method);
        }
        free(resp);
        return false;
    }
    if (resp_out) *resp_out = resp;
    else free(resp);
    if (resp_len_out) *resp_len_out = rlen;
    return true;
}

static bool handle_error_resp(const uint8_t *resp, size_t rlen, char *out_err, size_t err_cap) {
    char *err_str = NULL;
    if (!qpb_decode_error_resp(resp, rlen, &err_str)) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid ErrorResp protobuf");
        return false;
    }
    bool ok = !(err_str && err_str[0]);
    if (!ok && out_err && err_cap) {
        q_strlcpy(out_err, err_str, err_cap);
    }
    free(err_str);
    return ok;
}

bool qcore_rpc_start_ex(
    QCoreManager *mgr,
    const char *config_json,
    bool disable_stats,
    const char *tun_cidr,
    bool need_xray,
    const char *xray_config,
    const char *xray_dns_strategy,
    char *out_err,
    size_t err_cap)
{
    uint8_t *req = NULL; size_t req_len = 0;
    if (!qpb_encode_load_config_req_ex(config_json, disable_stats, tun_cidr,
                                       need_xray, xray_config, xray_dns_strategy,
                                       &req, &req_len)) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to encode Start request");
        return false;
    }
    uint8_t *resp = NULL; size_t rlen = 0;
    bool ok = rpc_call(mgr, "Start", req, req_len, 15000, &resp, &rlen, out_err, err_cap);
    free(req);
    if (!ok) return false;
    ok = handle_error_resp(resp, rlen, out_err, err_cap);
    free(resp);
    return ok;
}

bool qcore_rpc_start(QCoreManager *mgr, const char *config_json, bool disable_stats, const char *tun_cidr, char *out_err, size_t err_cap) {
    return qcore_rpc_start_ex(mgr, config_json, disable_stats, tun_cidr, false, "", "", out_err, err_cap);
}

bool qcore_rpc_stop(QCoreManager *mgr, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "Stop", NULL, 0, 10000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = handle_error_resp(resp, rlen, out_err, err_cap);
    free(resp);
    return ok;
}

bool qcore_rpc_check_config_ex(
    QCoreManager *mgr,
    const char *config_json,
    bool need_xray,
    const char *xray_config,
    const char *xray_dns_strategy,
    char *out_err,
    size_t err_cap)
{
    if (need_xray) {
        uint8_t *xreq = NULL; size_t xlen = 0;
        if (!qpb_encode_load_config_req_ex(config_json ? config_json : "{}", false, "",
                                           true, xray_config ? xray_config : "{}",
                                           xray_dns_strategy ? xray_dns_strategy : "UseIP",
                                           &xreq, &xlen)) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to encode Xray CheckConfig request");
            return false;
        }
        uint8_t *xresp = NULL; size_t xrlen = 0;
        bool xok = rpc_call(mgr, "CheckConfig", xreq, xlen, 10000, &xresp, &xrlen, out_err, err_cap);
        free(xreq);
        if (!xok) return false;
        xok = handle_error_resp(xresp, xrlen, out_err, err_cap);
        free(xresp);
        if (!xok) return false;
    }

    uint8_t *req = NULL; size_t req_len = 0;
    if (!qpb_encode_load_config_req_ex(config_json ? config_json : "{}", false, "",
                                       false, "", "", &req, &req_len)) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to encode CheckConfig request");
        return false;
    }
    uint8_t *resp = NULL; size_t rlen = 0;
    bool ok = rpc_call(mgr, "CheckConfig", req, req_len, 10000, &resp, &rlen, out_err, err_cap);
    free(req);
    if (!ok) return false;
    ok = handle_error_resp(resp, rlen, out_err, err_cap);
    free(resp);
    return ok;
}

bool qcore_rpc_check_config(QCoreManager *mgr, const char *config_json, char *out_err, size_t err_cap) {
    return qcore_rpc_check_config_ex(mgr, config_json, false, "", "", out_err, err_cap);
}

bool qcore_rpc_query_stats(QCoreManager *mgr, QPbStatsResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "QueryStats", NULL, 0, 3000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_stats_resp(resp, rlen, out);
    if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "Failed to decode QueryStatsResp");
    free(resp);
    return ok;
}

bool qcore_rpc_query_connections(QCoreManager *mgr, QPbConnectionsResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "QueryConnections", NULL, 0, 4000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_connections_resp(resp, rlen, out);
    if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "Failed to decode QueryConnectionsResp");
    free(resp);
    return ok;
}

bool qcore_rpc_close_connections(QCoreManager *mgr, const char *const *ids, int count, QPbCloseConnectionsResp *out, char *out_err, size_t err_cap) {
    uint8_t *req = NULL; size_t req_len = 0;
    if (!qpb_encode_close_connections_req(ids, count, &req, &req_len)) return false;
    uint8_t *resp = NULL; size_t rlen = 0;
    bool ok = rpc_call(mgr, "CloseConnections", req, req_len, 5000, &resp, &rlen, out_err, err_cap);
    free(req);
    if (!ok) return false;
    ok = qpb_decode_close_connections_resp(resp, rlen, out);
    if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "Failed to decode CloseConnectionsResponse");
    free(resp);
    return ok;
}

bool qcore_rpc_test_ex(
    QCoreManager *mgr,
    const char *config_json,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    const char *url,
    bool test_current,
    int32_t max_concurrency,
    int32_t timeout_ms,
    bool need_xray,
    const char *xray_config,
    const char *xray_dns_strategy,
    QPbURLTestResp *out,
    char *out_err,
    size_t err_cap)
{
    uint8_t *req = NULL; size_t req_len = 0;
    if (!qpb_encode_test_req_ex(config_json, outbound_tags, tag_count, use_default_outbound,
                                url, test_current, max_concurrency, timeout_ms,
                                need_xray, xray_config, xray_dns_strategy,
                                &req, &req_len)) return false;
    uint8_t *resp = NULL; size_t rlen = 0;
    uint32_t rpc_timeout = (uint32_t)(timeout_ms > 0 ? timeout_ms + 30000 : 60000);
    bool ok = rpc_call(mgr, "Test", req, req_len, rpc_timeout, &resp, &rlen, out_err, err_cap);
    free(req);
    if (!ok) return false;
    ok = qpb_decode_url_test_resp(resp, rlen, out);
    if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "Failed to decode TestResp");
    free(resp);
    return ok;
}

bool qcore_rpc_test(
    QCoreManager *mgr,
    const char *config_json,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    const char *url,
    bool test_current,
    int32_t max_concurrency,
    int32_t timeout_ms,
    QPbURLTestResp *out,
    char *out_err,
    size_t err_cap)
{
    return qcore_rpc_test_ex(mgr, config_json, outbound_tags, tag_count, use_default_outbound,
                             url, test_current, max_concurrency, timeout_ms,
                             false, "", "", out, out_err, err_cap);
}

bool qcore_rpc_stop_test(QCoreManager *mgr, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    bool ok = rpc_call(mgr, "StopTest", NULL, 0, 5000, &resp, &rlen, out_err, err_cap);
    free(resp);
    return ok;
}

bool qcore_rpc_query_url_test(QCoreManager *mgr, QPbURLTestResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "QueryURLTest", NULL, 0, 3000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_url_test_resp(resp, rlen, out);
    free(resp);
    return ok;
}

bool qcore_rpc_ip_test_ex(
    QCoreManager *mgr,
    const char *config_json,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    int32_t max_concurrency,
    int32_t timeout_ms,
    bool need_xray,
    const char *xray_config,
    const char *xray_dns_strategy,
    QPbIPTestResp *out,
    char *out_err,
    size_t err_cap)
{
    uint8_t *req = NULL; size_t req_len = 0;
    if (!qpb_encode_ip_test_req_ex(config_json, outbound_tags, tag_count, use_default_outbound,
                                   max_concurrency, timeout_ms,
                                   need_xray, xray_config, xray_dns_strategy,
                                   &req, &req_len)) return false;
    uint8_t *resp = NULL; size_t rlen = 0;
    uint32_t rpc_timeout = (uint32_t)(timeout_ms > 0 ? timeout_ms + 30000 : 60000);
    bool ok = rpc_call(mgr, "IPTest", req, req_len, rpc_timeout, &resp, &rlen, out_err, err_cap);
    free(req);
    if (!ok) return false;
    ok = qpb_decode_ip_test_resp(resp, rlen, out);
    free(resp);
    return ok;
}

bool qcore_rpc_ip_test(
    QCoreManager *mgr,
    const char *config_json,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    int32_t max_concurrency,
    int32_t timeout_ms,
    QPbIPTestResp *out,
    char *out_err,
    size_t err_cap)
{
    return qcore_rpc_ip_test_ex(mgr, config_json, outbound_tags, tag_count, use_default_outbound,
                                max_concurrency, timeout_ms, false, "", "", out, out_err, err_cap);
}

bool qcore_rpc_query_ip_test(QCoreManager *mgr, QPbIPTestResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "QueryIPTest", NULL, 0, 3000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_ip_test_resp(resp, rlen, out);
    free(resp);
    return ok;
}

bool qcore_rpc_speed_test_ex(
    QCoreManager *mgr,
    const char *config_json,
    const char *const *outbound_tags,
    int tag_count,
    bool test_current,
    bool use_default_outbound,
    bool test_download,
    bool test_upload,
    bool simple_download,
    const char *simple_download_addr,
    int32_t timeout_ms,
    bool only_country,
    int32_t country_concurrency,
    bool need_xray,
    const char *xray_config,
    const char *xray_dns_strategy,
    QPbSpeedTestResp *out,
    char *out_err,
    size_t err_cap)
{
    uint8_t *req = NULL; size_t req_len = 0;
    if (!qpb_encode_speed_test_req_ex(config_json, outbound_tags, tag_count, test_current,
                                      use_default_outbound, test_download, test_upload,
                                      simple_download, simple_download_addr, timeout_ms,
                                      only_country, country_concurrency,
                                      need_xray, xray_config, xray_dns_strategy,
                                      &req, &req_len)) return false;
    uint8_t *resp = NULL; size_t rlen = 0;
    bool ok = rpc_call(mgr, "SpeedTest", req, req_len, 180000, &resp, &rlen, out_err, err_cap);
    free(req);
    if (!ok) return false;
    ok = qpb_decode_speed_test_resp(resp, rlen, out);
    free(resp);
    return ok;
}

bool qcore_rpc_speed_test(
    QCoreManager *mgr,
    const char *config_json,
    const char *const *outbound_tags,
    int tag_count,
    bool test_current,
    bool use_default_outbound,
    bool test_download,
    bool test_upload,
    bool simple_download,
    const char *simple_download_addr,
    int32_t timeout_ms,
    bool only_country,
    int32_t country_concurrency,
    QPbSpeedTestResp *out,
    char *out_err,
    size_t err_cap)
{
    return qcore_rpc_speed_test_ex(mgr, config_json, outbound_tags, tag_count, test_current,
                                      use_default_outbound, test_download, test_upload,
                                      simple_download, simple_download_addr, timeout_ms,
                                      only_country, country_concurrency,
                                      false, "", "", out, out_err, err_cap);
}

bool qcore_rpc_query_speed_test(QCoreManager *mgr, QPbQuerySpeedTestResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "QuerySpeedTest", NULL, 0, 3000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_query_speed_test_resp(resp, rlen, out);
    free(resp);
    return ok;
}

bool qcore_rpc_is_privileged(QCoreManager *mgr, QPbIsPrivilegedResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "IsPrivileged", NULL, 0, 5000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_is_privileged_resp(resp, rlen, out);
    if (!ok && out_err && err_cap) snprintf(out_err, err_cap, "Failed to decode IsPrivilegedResponse");
    free(resp);
    return ok;
}

bool qcore_rpc_get_default_interface(QCoreManager *mgr, QPbDefaultInterfaceResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "GetDefaultInterface", NULL, 0, 5000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_default_interface_resp(resp, rlen, out);
    free(resp);
    return ok;
}

bool qcore_rpc_gen_wg_keypair(QCoreManager *mgr, QPbWgKeyPairResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "GenWgKeyPair", NULL, 0, 5000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_wg_keypair_resp(resp, rlen, out);
    if (ok && out->error && out->error[0]) {
        if (out_err && err_cap) q_strlcpy(out_err, out->error, err_cap);
        qpb_wg_keypair_resp_free(out);
        ok = false;
    }
    free(resp);
    return ok;
}

bool qcore_rpc_warp_register(
    QCoreManager *mgr,
    const char *tunnel_type,
    const char *proxy,
    const char *const *api_hosts,
    int api_host_count,
    QPbWarpRegisterResp *out,
    char *out_err,
    size_t err_cap)
{
    uint8_t *req = NULL; size_t req_len = 0;
    if (!qpb_encode_warp_register_req(tunnel_type, proxy, api_hosts, api_host_count, &req, &req_len)) return false;
    uint8_t *resp = NULL; size_t rlen = 0;
    bool ok = rpc_call(mgr, "WarpRegister", req, req_len, 30000, &resp, &rlen, out_err, err_cap);
    free(req);
    if (!ok) return false;
    ok = qpb_decode_warp_register_resp(resp, rlen, out);
    if (ok && out->error && out->error[0]) {
        if (out_err && err_cap) q_strlcpy(out_err, out->error, err_cap);
        qpb_warp_register_resp_free(out);
        ok = false;
    }
    free(resp);
    return ok;
}

bool qcore_rpc_update_rule_sets(QCoreManager *mgr, QPbUpdateRuleSetsResp *out, char *out_err, size_t err_cap) {
    uint8_t *resp = NULL; size_t rlen = 0;
    if (!rpc_call(mgr, "UpdateRuleSets", NULL, 0, 30000, &resp, &rlen, out_err, err_cap)) return false;
    bool ok = qpb_decode_update_rule_sets_resp(resp, rlen, out);
    if (ok && out->error && out->error[0]) {
        if (out_err && err_cap) q_strlcpy(out_err, out->error, err_cap);
        qpb_update_rule_sets_resp_free(out);
        ok = false;
    }
    free(resp);
    return ok;
}

bool qcore_rpc_resolve_domains(
    QCoreManager *mgr,
    const char *const *domains,
    int domain_count,
    const char *config_json,
    QPbResolveDomainsResp *out,
    char *out_err,
    size_t err_cap)
{
    uint8_t *req = NULL; size_t req_len = 0;
    if (!qpb_encode_resolve_domains_req(domains, domain_count, config_json, &req, &req_len)) return false;
    uint8_t *resp = NULL; size_t rlen = 0;
    bool ok = rpc_call(mgr, "ResolveDomains", req, req_len, 15000, &resp, &rlen, out_err, err_cap);
    free(req);
    if (!ok) return false;
    ok = qpb_decode_resolve_domains_resp(resp, rlen, out);
    free(resp);
    return ok;
}
