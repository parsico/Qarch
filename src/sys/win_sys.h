#ifndef QARCH_WIN_SYS_H
#define QARCH_WIN_SYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct QHttpResponse {
    int status_code;
    char *body;
    size_t body_len;
    char *profile_title;
    int64_t sub_upload;
    int64_t sub_download;
    int64_t sub_total;
    int64_t sub_expire;
    bool has_sub_info;
} QHttpResponse;

/* Directory and UTF-8 file helpers. */
bool qsys_ensure_dir(const char *dir_utf8);
bool qsys_get_app_data_dir(const char *override_dir, char *out_dir, size_t cap);
bool qsys_read_file(const char *path_utf8, char **out_buf, size_t *out_len);
bool qsys_write_file_atomic(const char *path_utf8, const void *data, size_t len);

/* Privilege, Startup & Elevation helpers. */
bool qsys_is_elevated(void);
bool qsys_relaunch_as_admin(const char *args_utf8, char *out_err, size_t err_cap);
bool qsys_relaunch_self(const char *args_utf8, char *out_err, size_t err_cap);
bool qsys_build_relaunch_args(const char *override_cfg_dir, bool start_minimized, bool auto_connect, bool elevated_attempt, char *out_args, size_t cap);
bool qsys_format_exe_command(const char *exe_path_utf8, const char *exe_args_utf8, char *out_cmd, size_t cap);
bool qsys_open_url(const char *url_utf8);
bool qsys_is_start_with_system_key(const char *value_name);
bool qsys_set_start_with_system_key(const char *value_name, const char *exe_args, bool enable, char *out_err, size_t err_cap);
bool qsys_set_elevated_autostart_task(const char *task_name, const char *exe_args, bool enable, char *out_err, size_t err_cap);

/* Clipboard helpers (caller frees qsys_get_clipboard_utf8 with free()). */
bool qsys_set_clipboard_utf8(const char *utf8);
char *qsys_get_clipboard_utf8(void);

/* Windows system proxy management across LAN + RAS connectoids (WinINet + RasApi32). */
bool qsys_normalize_wininet_proxy_bypass(const char *raw, char *out, size_t cap);
bool qsys_server_matches_proxy(const char *cur_server, const char *applied_server, const char *host, int port);
bool qsys_set_system_proxy(const char *host, int port, const char *bypass, char *out_err, size_t err_cap);
bool qsys_clear_system_proxy(char *out_err, size_t err_cap);
bool qsys_clear_qarch_system_proxy(const char *host, int port, char *out_err, size_t err_cap);
bool qsys_is_system_proxy_active(void);
bool qsys_is_system_proxy_matching(const char *host, int port);
bool qsys_is_light_taskbar(void);

/* Active connection/mode verification probes (real socket, DNS wire, and Wintun adapter checks). */
bool qsys_is_tcp_port_listening(const char *host, int port, int timeout_ms);
bool qsys_probe_dns_udp(const char *host, int port, const char *qname, int timeout_ms, uint8_t *out_rcode);
bool qsys_is_tun_adapter_up(const char *if_name);
bool qsys_parse_ipv4_cidr(const char *cidr, uint32_t *out_ip_host, int *out_prefix);
bool qsys_ipv4_cidrs_overlap(uint32_t ip1_host, int p1, uint32_t ip2_host, int p2);
bool qsys_pick_available_tun_cidr(
    const char *preferred_cidr,
    const char *exclude_cidr,
    char *out_cidr,
    size_t cap,
    char *out_conflict_desc,
    size_t desc_cap);

/* WinHTTP subscription fetcher (supports http/https and optional HTTP proxy). */
bool qsys_http_get(
    const char *url_utf8,
    const char *user_agent,
    const char *proxy_server,
    uint32_t timeout_ms,
    QHttpResponse *out_resp,
    char *out_err,
    size_t err_cap);

bool qsys_http_post(
    const char *url_utf8,
    const char *user_agent,
    const char *post_data,
    size_t post_data_len,
    const char *content_type,
    uint32_t timeout_ms,
    QHttpResponse *out_resp,
    char *out_err,
    size_t err_cap);

void qsys_http_response_free(QHttpResponse *r);

#endif
