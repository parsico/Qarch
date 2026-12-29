#ifndef QARCH_NAMED_PIPE_WIN_H
#define QARCH_NAMED_PIPE_WIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct QNamedPipe QNamedPipe;

QNamedPipe *qpipe_create(char *out_err, size_t err_cap);
const char *qpipe_name(const QNamedPipe *p);

/* Wait for child process to connect; aborts immediately if wait_proc exits. */
bool qpipe_accept(QNamedPipe *p, void *wait_proc_handle, uint32_t timeout_ms, char *out_err, size_t err_cap);

bool qpipe_is_connected(const QNamedPipe *p);

/* Multiplexed async-safe RPC call over the duplex pipe.
 * status_out receives 0 (OK) or 1 (core returned UTF-8 error string).
 * Caller frees *resp_out with free(). */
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
    size_t err_cap);

void qpipe_close(QNamedPipe *p);
void qpipe_retain(QNamedPipe *p);
void qpipe_release(QNamedPipe *p);

#endif
