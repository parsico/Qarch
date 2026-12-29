#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ipc/named_pipe_win.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QPIPE_MAX_SLOTS 128
#define QPIPE_MAX_FRAME_SIZE (64u * 1024u * 1024u)

typedef struct QPipeSlot {
    bool in_use;
    bool completed;
    bool transport_err;
    uint32_t req_id;
    uint8_t status;
    uint8_t *data;
    size_t data_len;
    HANDLE evt;
} QPipeSlot;

struct QNamedPipe {
    HANDLE pipe;
    HANDLE stop_evt;
    HANDLE write_evt;
    HANDLE reader_thread;
    CRITICAL_SECTION write_cs;
    CRITICAL_SECTION slots_cs;
    QPipeSlot slots[QPIPE_MAX_SLOTS];
    uint32_t next_req_id;
    volatile LONG closed;
    volatile LONG connected;
    volatile LONG refs;
    char pipe_name[128];
};

static void put_u16_le(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_u32_le(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get_u32_le(const uint8_t *src) {
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

static bool pipe_read_exact(QNamedPipe *p, HANDLE ov_evt, uint8_t *buf, size_t n) {
    size_t done = 0;
    while (done < n) {
        if (InterlockedCompareExchange(&p->closed, 0, 0) != 0) return false;
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = ov_evt;
        ResetEvent(ov_evt);

        DWORD chunk = (DWORD)((n - done) > 0x100000u ? 0x100000u : (n - done));
        DWORD got = 0;
        BOOL ok = ReadFile(p->pipe, buf + done, chunk, &got, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { ov_evt, p->stop_evt };
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wr != WAIT_OBJECT_0) {
                    CancelIoEx(p->pipe, &ov);
                    DWORD dummy = 0;
                    GetOverlappedResult(p->pipe, &ov, &dummy, TRUE);
                    return false;
                }
                if (!GetOverlappedResult(p->pipe, &ov, &got, FALSE)) {
                    return false;
                }
            } else {
                return false;
            }
        }
        if (got == 0) return false;
        done += got;
    }
    return true;
}

static bool pipe_write_all(QNamedPipe *p, const uint8_t *buf, size_t n) {
    size_t sent = 0;
    while (sent < n) {
        if (InterlockedCompareExchange(&p->closed, 0, 0) != 0) return false;
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = p->write_evt;
        ResetEvent(p->write_evt);

        DWORD chunk = (DWORD)((n - sent) > 0x100000u ? 0x100000u : (n - sent));
        DWORD put = 0;
        BOOL ok = WriteFile(p->pipe, buf + sent, chunk, &put, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { p->write_evt, p->stop_evt };
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wr != WAIT_OBJECT_0) {
                    CancelIoEx(p->pipe, &ov);
                    DWORD dummy = 0;
                    GetOverlappedResult(p->pipe, &ov, &dummy, TRUE);
                    return false;
                }
                if (!GetOverlappedResult(p->pipe, &ov, &put, FALSE)) {
                    return false;
                }
            } else {
                return false;
            }
        }
        if (put == 0) return false;
        sent += put;
    }
    return true;
}

static DWORD WINAPI qpipe_reader_proc(LPVOID param) {
    QNamedPipe *p = (QNamedPipe *)param;
    HANDLE rd_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!rd_evt) return 1;

    uint8_t hdr[9];
    while (InterlockedCompareExchange(&p->closed, 0, 0) == 0) {
        if (!pipe_read_exact(p, rd_evt, hdr, 9)) break;

        uint32_t req_id = get_u32_le(hdr);
        uint8_t status = hdr[4];
        uint32_t data_len = get_u32_le(hdr + 5);

        if (data_len > QPIPE_MAX_FRAME_SIZE) {
            break;
        }

        uint8_t *payload = NULL;
        if (data_len > 0) {
            payload = (uint8_t *)malloc(data_len + 1u);
            if (!payload) break;
            if (!pipe_read_exact(p, rd_evt, payload, data_len)) {
                free(payload);
                break;
            }
            payload[data_len] = 0;
        } else {
            payload = (uint8_t *)calloc(1, 1);
            if (!payload) break;
        }

        bool delivered = false;
        EnterCriticalSection(&p->slots_cs);
        for (int i = 0; i < QPIPE_MAX_SLOTS; i++) {
            if (p->slots[i].in_use && p->slots[i].req_id == req_id) {
                p->slots[i].status = status;
                p->slots[i].data = payload;
                p->slots[i].data_len = data_len;
                p->slots[i].completed = true;
                SetEvent(p->slots[i].evt);
                delivered = true;
                break;
            }
        }
        LeaveCriticalSection(&p->slots_cs);

        if (!delivered) {
            free(payload);
        }
    }

    InterlockedExchange(&p->closed, 1);
    InterlockedExchange(&p->connected, 0);

    EnterCriticalSection(&p->slots_cs);
    for (int i = 0; i < QPIPE_MAX_SLOTS; i++) {
        if (p->slots[i].in_use && !p->slots[i].completed) {
            p->slots[i].transport_err = true;
            p->slots[i].completed = true;
            SetEvent(p->slots[i].evt);
        }
    }
    LeaveCriticalSection(&p->slots_cs);

    CloseHandle(rd_evt);
    return 0;
}

QNamedPipe *qpipe_create(char *out_err, size_t err_cap) {
    QNamedPipe *p = (QNamedPipe *)calloc(1, sizeof(QNamedPipe));
    if (!p) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory");
        return NULL;
    }

    char uuid[48];
    q_gen_uuid(uuid, sizeof(uuid));
    snprintf(p->pipe_name, sizeof(p->pipe_name), "\\\\.\\pipe\\qarchIPC-%s", uuid);

    WCHAR wname[160];
    MultiByteToWideChar(CP_UTF8, 0, p->pipe_name, -1, wname, 160);

    p->pipe = CreateNamedPipeW(
        wname,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        1,
        256 * 1024,
        256 * 1024,
        0,
        NULL);
    if (p->pipe == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (out_err && err_cap) snprintf(out_err, err_cap, "CreateNamedPipeW failed (%lu)", (unsigned long)e);
        free(p);
        return NULL;
    }

    p->stop_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    p->write_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!p->stop_evt || !p->write_evt) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "CreateEventW failed");
        if (p->stop_evt) CloseHandle(p->stop_evt);
        if (p->write_evt) CloseHandle(p->write_evt);
        CloseHandle(p->pipe);
        free(p);
        return NULL;
    }

    InitializeCriticalSection(&p->write_cs);
    InitializeCriticalSection(&p->slots_cs);
    for (int i = 0; i < QPIPE_MAX_SLOTS; i++) {
        p->slots[i].evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    }
    p->next_req_id = 1;
    p->refs = 1;
    return p;
}

const char *qpipe_name(const QNamedPipe *p) {
    return p ? p->pipe_name : "";
}

bool qpipe_accept(QNamedPipe *p, void *wait_proc_handle, uint32_t timeout_ms, char *out_err, size_t err_cap) {
    if (!p || p->pipe == INVALID_HANDLE_VALUE) return false;
    HANDLE conn_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!conn_evt) return false;

    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = conn_evt;

    BOOL immediate = ConnectNamedPipe(p->pipe, &ov);
    bool conn_ok = false;
    if (immediate) {
        conn_ok = true;
    } else {
        DWORD err = GetLastError();
        if (err == ERROR_PIPE_CONNECTED) {
            conn_ok = true;
        } else if (err == ERROR_IO_PENDING) {
            HANDLE waits[3];
            DWORD nwaits = 0;
            waits[nwaits++] = conn_evt;
            waits[nwaits++] = p->stop_evt;
            if (wait_proc_handle) waits[nwaits++] = (HANDLE)wait_proc_handle;

            DWORD wr = WaitForMultipleObjects(nwaits, waits, FALSE, timeout_ms ? timeout_ms : INFINITE);
            if (wr == WAIT_OBJECT_0) {
                DWORD dummy = 0;
                if (GetOverlappedResult(p->pipe, &ov, &dummy, FALSE)) {
                    conn_ok = true;
                } else if (out_err && err_cap) {
                    snprintf(out_err, err_cap, "Pipe connect failed (%lu)", (unsigned long)GetLastError());
                }
            } else {
                CancelIoEx(p->pipe, &ov);
                DWORD dummy = 0;
                GetOverlappedResult(p->pipe, &ov, &dummy, TRUE);
                if (out_err && err_cap) {
                    if (wait_proc_handle && wr == WAIT_OBJECT_0 + 2) {
                        snprintf(out_err, err_cap, "Core process exited before connecting to IPC pipe");
                    } else if (wr == WAIT_TIMEOUT) {
                        snprintf(out_err, err_cap, "Timed out waiting for QarchCore.exe IPC handshake");
                    } else {
                        snprintf(out_err, err_cap, "Pipe accept aborted");
                    }
                }
            }
        } else if (out_err && err_cap) {
            snprintf(out_err, err_cap, "ConnectNamedPipe failed (%lu)", (unsigned long)err);
        }
    }

    CloseHandle(conn_evt);
    if (!conn_ok) return false;

    InterlockedExchange(&p->connected, 1);
    p->reader_thread = CreateThread(NULL, 0, qpipe_reader_proc, p, 0, NULL);
    if (!p->reader_thread) {
        InterlockedExchange(&p->connected, 0);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to start pipe reader thread");
        return false;
    }
    return true;
}

bool qpipe_is_connected(const QNamedPipe *p) {
    return p && InterlockedCompareExchange((LONG *)&p->connected, 0, 0) != 0 &&
           InterlockedCompareExchange((LONG *)&p->closed, 0, 0) == 0;
}

bool qpipe_call(
    QNamedPipe *p,
    const char *method,
    const uint8_t *req_pb,
    size_t req_len,
    uint32_t timeout_ms,
    uint8_t *status_out,
    uint8_t **resp_out,
    size_t *resp_len_out,
    char *out_err,
    size_t err_cap)
{
    if (status_out) *status_out = 1;
    if (resp_out) *resp_out = NULL;
    if (resp_len_out) *resp_len_out = 0;

    if (!p || !qpipe_is_connected(p) || !method) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Core IPC pipe is not connected");
        return false;
    }

    size_t mlen = strlen(method);
    if (mlen > 65535u) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "RPC method name too long");
        return false;
    }

    size_t frame_len = 4u + 2u + mlen + 4u + req_len;
    uint8_t *frame = (uint8_t *)malloc(frame_len);
    if (!frame) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory");
        return false;
    }

    int slot_idx = -1;
    uint32_t req_id = 0;
    HANDLE slot_evt = NULL;

    EnterCriticalSection(&p->slots_cs);
    for (int i = 0; i < QPIPE_MAX_SLOTS; i++) {
        if (!p->slots[i].in_use) {
            slot_idx = i;
            req_id = p->next_req_id++;
            if (p->next_req_id == 0) p->next_req_id = 1;
            p->slots[i].in_use = true;
            p->slots[i].completed = false;
            p->slots[i].transport_err = false;
            p->slots[i].req_id = req_id;
            p->slots[i].status = 1;
            p->slots[i].data = NULL;
            p->slots[i].data_len = 0;
            slot_evt = p->slots[i].evt;
            ResetEvent(slot_evt);
            break;
        }
    }
    LeaveCriticalSection(&p->slots_cs);

    if (slot_idx < 0 || !slot_evt) {
        free(frame);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Too many concurrent core RPC requests");
        return false;
    }

    put_u32_le(frame, req_id);
    put_u16_le(frame + 4, (uint16_t)mlen);
    memcpy(frame + 6, method, mlen);
    put_u32_le(frame + 6 + mlen, (uint32_t)req_len);
    if (req_len > 0 && req_pb) {
        memcpy(frame + 10 + mlen, req_pb, req_len);
    }

    EnterCriticalSection(&p->write_cs);
    bool wrote = pipe_write_all(p, frame, frame_len);
    LeaveCriticalSection(&p->write_cs);
    free(frame);

    if (!wrote) {
        EnterCriticalSection(&p->slots_cs);
        uint8_t *stale = p->slots[slot_idx].data;
        p->slots[slot_idx].in_use = false;
        p->slots[slot_idx].data = NULL;
        LeaveCriticalSection(&p->slots_cs);
        free(stale);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed writing IPC frame for %s", method);
        return false;
    }

    HANDLE waits[2] = { slot_evt, p->stop_evt };
    DWORD wr = WaitForMultipleObjects(2, waits, FALSE, timeout_ms ? timeout_ms : INFINITE);

    bool ok = false;
    EnterCriticalSection(&p->slots_cs);
    QPipeSlot *s = &p->slots[slot_idx];
    if (wr == WAIT_OBJECT_0 && s->completed && !s->transport_err) {
        if (status_out) *status_out = s->status;
        if (resp_out) {
            *resp_out = s->data;
            s->data = NULL;
        } else {
            free(s->data);
            s->data = NULL;
        }
        if (resp_len_out) *resp_len_out = s->data_len;
        ok = true;
    } else {
        free(s->data);
        s->data = NULL;
        if (out_err && err_cap) {
            if (wr == WAIT_TIMEOUT) {
                snprintf(out_err, err_cap, "RPC %s timed out", method);
            } else if (s->transport_err || InterlockedCompareExchange(&p->closed, 0, 0) != 0) {
                snprintf(out_err, err_cap, "Core IPC pipe disconnected during %s", method);
            } else {
                snprintf(out_err, err_cap, "RPC %s cancelled", method);
            }
        }
    }
    s->in_use = false;
    LeaveCriticalSection(&p->slots_cs);

    return ok;
}

void qpipe_retain(QNamedPipe *p) {
    if (p) InterlockedIncrement(&p->refs);
}

static void qpipe_destroy_final(QNamedPipe *p) {
    for (int i = 0; i < QPIPE_MAX_SLOTS; i++) {
        free(p->slots[i].data);
        if (p->slots[i].evt) CloseHandle(p->slots[i].evt);
    }
    if (p->stop_evt) CloseHandle(p->stop_evt);
    if (p->write_evt) CloseHandle(p->write_evt);
    DeleteCriticalSection(&p->write_cs);
    DeleteCriticalSection(&p->slots_cs);
    free(p);
}

void qpipe_release(QNamedPipe *p) {
    if (!p) return;
    if (InterlockedDecrement(&p->refs) == 0) {
        qpipe_destroy_final(p);
    }
}

void qpipe_close(QNamedPipe *p) {
    if (!p) return;
    InterlockedExchange(&p->closed, 1);
    InterlockedExchange(&p->connected, 0);
    if (p->stop_evt) SetEvent(p->stop_evt);

    EnterCriticalSection(&p->slots_cs);
    for (int i = 0; i < QPIPE_MAX_SLOTS; i++) {
        if (p->slots[i].in_use && !p->slots[i].completed) {
            p->slots[i].transport_err = true;
            p->slots[i].completed = true;
            SetEvent(p->slots[i].evt);
        }
    }
    LeaveCriticalSection(&p->slots_cs);

    if (p->pipe != INVALID_HANDLE_VALUE) {
        CancelIoEx(p->pipe, NULL);
        DisconnectNamedPipe(p->pipe);
        CloseHandle(p->pipe);
        p->pipe = INVALID_HANDLE_VALUE;
    }

    if (p->reader_thread) {
        WaitForSingleObject(p->reader_thread, 3000);
        CloseHandle(p->reader_thread);
        p->reader_thread = NULL;
    }

    qpipe_release(p);
}
