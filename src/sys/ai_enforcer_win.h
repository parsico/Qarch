#ifndef QARCH_AI_ENFORCER_WIN_H
#define QARCH_AI_ENFORCER_WIN_H

#include "core/models.h"
#include "ipc/libcore_pb.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum QAiEnforceState {
    QAI_STATE_NOT_DETECTED = 0,
    QAI_STATE_ROUTED,
    QAI_STATE_PARTIAL,
    QAI_STATE_COULD_NOT_ENFORCE
} QAiEnforceState;

typedef struct QAiTargetStatus {
    char id[64];
    bool detected;
    bool running;
    bool wfp_blocked;
    QAiEnforceState state;
    char resolved_path[512];
    char reason[160];
} QAiTargetStatus;

typedef struct QAiLeakReport {
    bool tun_active;
    bool dns_protected;
    bool ipv6_mitigated;
    bool quic_mitigated;
    bool wfp_fail_closed_active;
    int enabled_count;
    int warning_count;
    char warnings[5][160];
    char summary[512];
} QAiLeakReport;

typedef struct QAiWfpSession {
    void *engine_handle; /* HANDLE returned by FwpmEngineOpen0 */
    uint64_t *filter_ids;
    int filter_count;
    int filter_cap;
    bool active;
    char last_error[192];
} QAiWfpSession;

const char *qai_state_label(QAiEnforceState st);

/* Scan running processes & common install directories for AI targets + evaluate routing state. */
void qai_evaluate_targets(
    const QAppData *app,
    bool vpn_connected,
    bool is_admin,
    const QPbConnMeta *active_conns,
    int active_conn_count,
    const QAiWfpSession *wfp,
    QAiTargetStatus *out_statuses,
    int max_statuses,
    QAiLeakReport *out_leak);

/* Dynamic Qarch-scoped WFP fail-closed blocker (strictly targets enabled fail_closed AI exes). */
void qai_wfp_init(QAiWfpSession *s);
bool qai_wfp_sync(QAiWfpSession *s, const QAppData *app, const QAiTargetStatus *statuses, int status_count, bool vpn_connected, bool is_admin);
void qai_wfp_clear(QAiWfpSession *s);

#endif
