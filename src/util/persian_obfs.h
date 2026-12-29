#ifndef QARCH_PERSIAN_OBFS_H
#define QARCH_PERSIAN_OBFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define QARCH_PERSIAN_PREFIX "قارچ:"

/**
 * Encodes any input string (e.g. vless://..., vmess://..., or JSON) into a natural,
 * censorship-resilient sequence of Persian words joined by spaces or underscores.
 * Designed specifically for SMS sending in Iran where foreign/base64 links are blocked.
 * Includes a CRC16 checksum for transmission validation.
 *
 * @param src The original proxy link or text.
 * @param out_buf Buffer to receive the Persian text.
 * @param out_cap Capacity of out_buf (recommended at least strlen(src)*8 + 64).
 * @return true on success, false on truncation or error.
 */
bool qpersian_obfs_encode(const char *src, char *out_buf, size_t out_cap);

/**
 * Checks whether the given string is in Persian obfuscated format.
 */
bool qpersian_is_obfuscated(const char *str);

/**
 * Decodes a Persian obfuscated text back into the original proxy URL or payload.
 *
 * @param obfs_str The obfuscated text (starting with "قارچ:" or pure Persian word sequence).
 * @param out_buf Buffer to receive the decoded URL.
 * @param out_cap Capacity of out_buf.
 * @param out_err Optional error message buffer.
 * @param err_cap Capacity of out_err.
 * @return true on success, false if corrupted, checksum mismatch, or invalid words.
 */
bool qpersian_obfs_decode(const char *obfs_str, char *out_buf, size_t out_cap, char *out_err, size_t err_cap);

/**
 * Deep-link builders & parsers:
 * qarch://import?data=<payload>
 */
bool qarch_build_deep_link(const char *data, char *out_url, size_t out_cap);
bool qarch_parse_deep_link(const char *deep_url, char *out_data, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* QARCH_PERSIAN_OBFS_H */
