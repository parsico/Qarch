#ifndef QARCH_LINK_PARSER_H
#define QARCH_LINK_PARSER_H

#include "core/models.h"

#include <stdbool.h>
#include <stddef.h>

/* Detect a standalone HTTP(S) subscription URL; authenticated proxy URLs stay configs. */
bool qlink_subscription_url(const char *text, char *out_url, size_t cap);

/* Parse a single URI link (vless://, vmess://, trojan://, ss://, hy2://, tuic://,
 * socks://, http(s)://, anytls://, wg://) into *out. */
bool qlink_parse_single(const char *uri, QProfile *out, char *out_err, size_t err_cap);

/* Parse clipboard / subscription text (handles raw URI list, Base64-encoded list,
 * WireGuard INI [Interface]/[Peer], or sing-box JSON config/outbounds).
 * Appends parsed profiles into *out_arr (caller frees each element + array). */
int qlink_parse_batch(
    const char *text,
    const char *group_id,
    QProfile **out_arr,
    int *out_count,
    char *out_err,
    size_t err_cap);

/* Export a profile back to a share URI (caller frees returned string with free()). */
char *qprofile_export_link(const QProfile *p);

#endif
