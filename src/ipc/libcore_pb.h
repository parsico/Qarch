#ifndef QARCH_LIBCORE_PB_H
#define QARCH_LIBCORE_PB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct QPbStatEntry {
    char *tag;
    int64_t bytes;
} QPbStatEntry;

typedef struct QPbStatsResp {
    QPbStatEntry *ups;
    int up_count;
    QPbStatEntry *downs;
    int down_count;
} QPbStatsResp;

typedef struct QPbConnMeta {
    char *id;
    int64_t created_at;
    int64_t upload;
    int64_t download;
    char *outbound;
    char *network;
    char *dest;
    char *protocol;
    char *domain;
    char *process;
    char *process_path;
    int64_t closed_at;
    char *source;
    char *rule;
    char *rule_item;
} QPbConnMeta;

typedef struct QPbConnectionsResp {
    QPbConnMeta *active;
    int active_count;
    QPbConnMeta *closed;
    int closed_count;
} QPbConnectionsResp;

typedef struct QPbURLTestResult {
    char *outbound_tag;
    int32_t latency_ms;
    char *error;
} QPbURLTestResult;

typedef struct QPbURLTestResp {
    QPbURLTestResult *results;
    int count;
} QPbURLTestResp;

typedef struct QPbIPTestResult {
    char *outbound_tag;
    char *ip;
    char *country_code;
    char *error;
} QPbIPTestResult;

typedef struct QPbIPTestResp {
    QPbIPTestResult *results;
    int count;
} QPbIPTestResp;

typedef struct QPbSpeedTestResult {
    char *dl_speed;
    char *ul_speed;
    int32_t latency;
    char *outbound_tag;
    char *error;
    char *server_name;
    char *server_country;
    bool cancelled;
    int64_t dl_bytes;
    int64_t ul_bytes;
} QPbSpeedTestResult;

typedef struct QPbSpeedTestResp {
    QPbSpeedTestResult *results;
    int count;
} QPbSpeedTestResp;

typedef struct QPbQuerySpeedTestResp {
    bool has_result;
    QPbSpeedTestResult result;
    bool is_running;
} QPbQuerySpeedTestResp;

typedef struct QPbIsPrivilegedResp {
    bool has_privilege;
    bool tun_device;
    bool net_admin;
    bool kill_switch_privilege;
    char *detail;
    int32_t core_pid;
} QPbIsPrivilegedResp;

typedef struct QPbDefaultInterfaceResp {
    char *name;
    int32_t index;
} QPbDefaultInterfaceResp;

typedef struct QPbWgKeyPairResp {
    char *private_key;
    char *public_key;
    char *error;
} QPbWgKeyPairResp;

typedef struct QPbWarpRegisterResp {
    char *error;
    char *device_id;
    char *token;
    char *license;
    char *ipv4;
    char *ipv6;
    char *private_key;
    char *peer_public_key;
    char *endpoint;
    int32_t reserved[8];
    int reserved_count;
} QPbWarpRegisterResp;

typedef struct QPbResolvedDomain {
    char *domain;
    char **addresses;
    int address_count;
    char *error;
} QPbResolvedDomain;

typedef struct QPbResolveDomainsResp {
    QPbResolvedDomain *results;
    int count;
} QPbResolveDomainsResp;

typedef struct QPbUpdateRuleSetsResp {
    int32_t updated;
    char *error;
} QPbUpdateRuleSetsResp;

typedef struct QPbCloseConnectionsResp {
    int32_t closed;
    char *error;
} QPbCloseConnectionsResp;

/* Request encoders (caller frees returned *out_buf with free()). */
bool qpb_encode_load_config_req_ex(
    const char *core_config,
    bool disable_stats,
    const char *tun_ipv4_cidr,
    bool need_xray,
    const char *xray_config,
    const char *xray_outbound_dns_strategy,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_load_config_req(
    const char *core_config,
    bool disable_stats,
    const char *tun_ipv4_cidr,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_test_req_ex(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    const char *url,
    bool test_current,
    int32_t max_concurrency,
    int32_t test_timeout_ms,
    bool need_xray,
    const char *xray_config,
    const char *xray_outbound_dns_strategy,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_test_req(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    const char *url,
    bool test_current,
    int32_t max_concurrency,
    int32_t test_timeout_ms,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_ip_test_req_ex(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    int32_t max_concurrency,
    int32_t test_timeout_ms,
    bool need_xray,
    const char *xray_config,
    const char *xray_outbound_dns_strategy,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_ip_test_req(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    int32_t max_concurrency,
    int32_t test_timeout_ms,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_speed_test_req_ex(
    const char *config,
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
    const char *xray_outbound_dns_strategy,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_speed_test_req(
    const char *config,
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
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_close_connections_req(
    const char *const *ids,
    int id_count,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_warp_register_req(
    const char *tunnel_type,
    const char *proxy,
    const char *const *api_hosts,
    int api_host_count,
    uint8_t **out_buf,
    size_t *out_len);

bool qpb_encode_resolve_domains_req(
    const char *const *domains,
    int domain_count,
    const char *config,
    uint8_t **out_buf,
    size_t *out_len);

/* Response decoders and cleanup functions. */
bool qpb_decode_error_resp(const uint8_t *buf, size_t len, char **out_error);
bool qpb_decode_stats_resp(const uint8_t *buf, size_t len, QPbStatsResp *out);
void qpb_stats_resp_free(QPbStatsResp *r);

bool qpb_decode_connections_resp(const uint8_t *buf, size_t len, QPbConnectionsResp *out);
void qpb_connections_resp_free(QPbConnectionsResp *r);

bool qpb_decode_url_test_resp(const uint8_t *buf, size_t len, QPbURLTestResp *out);
void qpb_url_test_resp_free(QPbURLTestResp *r);

bool qpb_decode_ip_test_resp(const uint8_t *buf, size_t len, QPbIPTestResp *out);
void qpb_ip_test_resp_free(QPbIPTestResp *r);

bool qpb_decode_speed_test_resp(const uint8_t *buf, size_t len, QPbSpeedTestResp *out);
void qpb_speed_test_resp_free(QPbSpeedTestResp *r);

bool qpb_decode_query_speed_test_resp(const uint8_t *buf, size_t len, QPbQuerySpeedTestResp *out);
void qpb_query_speed_test_resp_free(QPbQuerySpeedTestResp *r);

bool qpb_decode_is_privileged_resp(const uint8_t *buf, size_t len, QPbIsPrivilegedResp *out);
void qpb_is_privileged_resp_free(QPbIsPrivilegedResp *r);

bool qpb_decode_default_interface_resp(const uint8_t *buf, size_t len, QPbDefaultInterfaceResp *out);
void qpb_default_interface_resp_free(QPbDefaultInterfaceResp *r);

bool qpb_decode_wg_keypair_resp(const uint8_t *buf, size_t len, QPbWgKeyPairResp *out);
void qpb_wg_keypair_resp_free(QPbWgKeyPairResp *r);

bool qpb_decode_warp_register_resp(const uint8_t *buf, size_t len, QPbWarpRegisterResp *out);
void qpb_warp_register_resp_free(QPbWarpRegisterResp *r);

bool qpb_decode_resolve_domains_resp(const uint8_t *buf, size_t len, QPbResolveDomainsResp *out);
void qpb_resolve_domains_resp_free(QPbResolveDomainsResp *r);

bool qpb_decode_update_rule_sets_resp(const uint8_t *buf, size_t len, QPbUpdateRuleSetsResp *out);
void qpb_update_rule_sets_resp_free(QPbUpdateRuleSetsResp *r);

bool qpb_decode_close_connections_resp(const uint8_t *buf, size_t len, QPbCloseConnectionsResp *out);
void qpb_close_connections_resp_free(QPbCloseConnectionsResp *r);

#endif
