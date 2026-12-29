#ifndef QARCH_CORE_MANAGER_H
#define QARCH_CORE_MANAGER_H

#include "ipc/libcore_pb.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum QCoreLogLevel {
    QLOG_TRACE = 0,
    QLOG_DEBUG = 1,
    QLOG_INFO  = 2,
    QLOG_WARN  = 3,
    QLOG_ERROR = 4
} QCoreLogLevel;

typedef struct QCoreLogItem {
    QCoreLogLevel level;
    double timestamp;
    char *text;
} QCoreLogItem;

typedef struct QCoreManager QCoreManager;

QCoreManager *qcore_create(void);
void qcore_destroy(QCoreManager *mgr);

/* Locate QarchCore.exe relative to current executable or cwd. */
bool qcore_find_executable(char *out_path, size_t cap);

/* Spawn QarchCore.exe inside a Job Object and wait for Named Pipe handshake. */
bool qcore_launch(
    QCoreManager *mgr,
    const char *core_exe_path,
    const char *work_dir,
    bool debug,
    char *out_err,
    size_t err_cap);

void qcore_shutdown(QCoreManager *mgr);
bool qcore_is_alive(QCoreManager *mgr);
bool qcore_try_status(QCoreManager *mgr, bool *alive, uint32_t *pid);
uint32_t qcore_pid(QCoreManager *mgr);
const char *qcore_exe_path(const QCoreManager *mgr);

/* Push a synthetic client log line or drain captured core/client logs. */
void qcore_log(QCoreManager *mgr, QCoreLogLevel level, const char *fmt, ...);
int qcore_drain_logs(QCoreManager *mgr, QCoreLogItem *out_items, int max_items);
void qcore_free_log_items(QCoreLogItem *items, int count);

/* RPC Wrappers */
bool qcore_rpc_start_ex(
    QCoreManager *mgr,
    const char *config_json,
    bool disable_stats,
    const char *tun_cidr,
    bool need_xray,
    const char *xray_config,
    const char *xray_dns_strategy,
    char *out_err,
    size_t err_cap);
bool qcore_rpc_start(QCoreManager *mgr, const char *config_json, bool disable_stats, const char *tun_cidr, char *out_err, size_t err_cap);
bool qcore_rpc_stop(QCoreManager *mgr, char *out_err, size_t err_cap);
bool qcore_rpc_check_config_ex(
    QCoreManager *mgr,
    const char *config_json,
    bool need_xray,
    const char *xray_config,
    const char *xray_dns_strategy,
    char *out_err,
    size_t err_cap);
bool qcore_rpc_check_config(QCoreManager *mgr, const char *config_json, char *out_err, size_t err_cap);

bool qcore_rpc_query_stats(QCoreManager *mgr, QPbStatsResp *out, char *out_err, size_t err_cap);
bool qcore_rpc_query_connections(QCoreManager *mgr, QPbConnectionsResp *out, char *out_err, size_t err_cap);
bool qcore_rpc_close_connections(QCoreManager *mgr, const char *const *ids, int count, QPbCloseConnectionsResp *out, char *out_err, size_t err_cap);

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
    size_t err_cap);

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
    size_t err_cap);

bool qcore_rpc_stop_test(QCoreManager *mgr, char *out_err, size_t err_cap);
bool qcore_rpc_query_url_test(QCoreManager *mgr, QPbURLTestResp *out, char *out_err, size_t err_cap);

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
    size_t err_cap);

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
    size_t err_cap);

bool qcore_rpc_query_ip_test(QCoreManager *mgr, QPbIPTestResp *out, char *out_err, size_t err_cap);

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
    size_t err_cap);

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
    size_t err_cap);

bool qcore_rpc_query_speed_test(QCoreManager *mgr, QPbQuerySpeedTestResp *out, char *out_err, size_t err_cap);
bool qcore_rpc_is_privileged(QCoreManager *mgr, QPbIsPrivilegedResp *out, char *out_err, size_t err_cap);
bool qcore_rpc_get_default_interface(QCoreManager *mgr, QPbDefaultInterfaceResp *out, char *out_err, size_t err_cap);
bool qcore_rpc_gen_wg_keypair(QCoreManager *mgr, QPbWgKeyPairResp *out, char *out_err, size_t err_cap);

bool qcore_rpc_warp_register(
    QCoreManager *mgr,
    const char *tunnel_type,
    const char *proxy,
    const char *const *api_hosts,
    int api_host_count,
    QPbWarpRegisterResp *out,
    char *out_err,
    size_t err_cap);

bool qcore_rpc_update_rule_sets(QCoreManager *mgr, QPbUpdateRuleSetsResp *out, char *out_err, size_t err_cap);
bool qcore_rpc_resolve_domains(
    QCoreManager *mgr,
    const char *const *domains,
    int domain_count,
    const char *config_json,
    QPbResolveDomainsResp *out,
    char *out_err,
    size_t err_cap);

#endif
