#ifndef QARCH_CONFIG_GEN_H
#define QARCH_CONFIG_GEN_H

#include "core/models.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct QGeneratedConfig {
    char *core_json;
    char *xray_json;
    bool need_xray;
    char xray_dns_strategy[32];
} QGeneratedConfig;

void qconfig_generated_free(QGeneratedConfig *g);

/* Generate runtime or check-config sing-box v1.15+ (plus optional Xray sidecar) JSON for one active profile. */
bool qconfig_build_run_ex(
    const QAppData *app,
    const QProfile *active,
    bool for_check,
    QGeneratedConfig *out_cfg,
    char *out_err,
    size_t err_cap);

/* Same as qconfig_build_run_ex, allowing an explicit connection mode override (e.g. standby local mixed proxy). */
bool qconfig_build_run_mode_ex(
    const QAppData *app,
    const QProfile *active,
    QConnMode mode_override,
    bool for_check,
    QGeneratedConfig *out_cfg,
    char *out_err,
    size_t err_cap);

/* Legacy wrapper returning only sing-box core_json. Caller frees *out_json with free(). */
bool qconfig_build_run(
    const QAppData *app,
    const QProfile *active,
    bool for_check,
    char **out_json,
    char *out_err,
    size_t err_cap);

/* Generate ephemeral test box JSON (+ optional Xray sidecar) containing profiles tagged "p-0" .. "p-(N-1)". */
bool qconfig_build_batch_test_ex(
    const QAppData *app,
    const QProfile *const *profiles,
    int count,
    char ***out_tags,
    int *out_tag_count,
    QGeneratedConfig *out_cfg,
    char *out_err,
    size_t err_cap);

/* Legacy wrapper returning only sing-box core_json. */
bool qconfig_build_batch_test(
    const QAppData *app,
    const QProfile *const *profiles,
    int count,
    char ***out_tags,
    int *out_tag_count,
    char **out_json,
    char *out_err,
    size_t err_cap);

/* Minimal sing-box config providing dns-direct for ResolveDomains when core is idle. */
bool qconfig_build_dns_probe(const QAppData *app, char **out_json);

/* Format a single profile's outbound/endpoint JSON (caller frees with free()). */
char *qconfig_build_xray_json(const QProfile *p);
char *qconfig_build_profile_outbound_json(const QProfile *p);

/* Rewrite the TUN inbound's IPv4 address array inside generated sing-box JSON (caller frees *out_json). */
bool qconfig_override_tun_cidr(const char *config_json, const char *new_cidr, char **out_json);

#endif
