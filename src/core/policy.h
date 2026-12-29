#ifndef QARCH_POLICY_H
#define QARCH_POLICY_H

#include "core/models.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum QPolicyAction {
    QPOL_DEFAULT = 0,
    QPOL_PROXY,
    QPOL_DIRECT,
    QPOL_BLOCK
} QPolicyAction;

typedef struct QDestImportLine {
    int line_no;
    char raw[256];
    bool valid;
    bool duplicate;
    QSplitDestRule rule;
    char error[96];
} QDestImportLine;

typedef struct QDestImportPreview {
    QDestImportLine *lines;
    int count;
    int valid_new_count;
    int dup_count;
    int invalid_count;
} QDestImportPreview;

typedef struct QPolicyConflictReport {
    bool has_warnings;
    char summary[512];
} QPolicyConflictReport;

/* Normalize an application executable path or basename into a stable canonical ID. */
void qpolicy_canonical_app_id(const char *exe_path, const char *exe_name, char *out_id, size_t cap);

/* Validate and canonically normalize an IPv4, IPv6, CIDR, or hostname rule. */
bool qpolicy_parse_dest_rule(const char *raw, QSplitDestRule *out_rule, char *out_err, size_t err_cap);
const char *qpolicy_dest_kind_label(QSplitDestKind kind);

/* One-rule-per-line bulk import parser & preview (validates and detects duplicates against app->split_dests). */
bool qpolicy_preview_bulk_dest_import(const QAppData *app, const char *text, QDestImportPreview *out);
void qpolicy_free_bulk_dest_preview(QDestImportPreview *p);
int  qpolicy_commit_bulk_dest_import(QAppData *app, const QDestImportPreview *p);

/* Single-authority evaluation for diagnostics & unit tests (mirrors generated sing-box precedence). */
QPolicyAction qpolicy_evaluate(
    const QAppData *app,
    const char *exe_path,
    const char *exe_name,
    const char *dest_host_or_ip,
    bool from_hotspot_client);

/* Detect conflicting toggles/overlaps across AI Force Proxy, Split Tunneling, & TUN Strict Route. */
void qpolicy_check_conflicts(const QAppData *app, QPolicyConflictReport *out);

#endif
