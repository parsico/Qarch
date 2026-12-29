#ifndef QARCH_STR_UTIL_H
#define QARCH_STR_UTIL_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct QBuf {
    char *data;
    size_t len;
    size_t cap;
} QBuf;

void qbuf_init(QBuf *b);
void qbuf_free(QBuf *b);
void qbuf_clear(QBuf *b);
bool qbuf_reserve(QBuf *b, size_t extra);
bool qbuf_append(QBuf *b, const void *data, size_t len);
bool qbuf_append_byte(QBuf *b, uint8_t byte);
bool qbuf_append_cstr(QBuf *b, const char *s);
bool qbuf_appendf(QBuf *b, const char *fmt, ...);
char *qbuf_detach(QBuf *b, size_t *out_len);

char *q_strdup(const char *s);
char *q_strndup(const char *s, size_t n);
void q_strlcpy(char *dst, const char *src, size_t dst_size);
void q_strlcat(char *dst, const char *src, size_t dst_size);
bool q_streq(const char *a, const char *b);
bool q_strieq(const char *a, const char *b);
bool q_starts_with(const char *s, const char *prefix);
bool q_starts_with_ci(const char *s, const char *prefix);
bool q_ends_with_ci(const char *s, const char *suffix);
bool q_contains_ci(const char *haystack, const char *needle);
char *q_trim_inplace(char *s);

char *q_url_decode(const char *s, size_t len);
char *q_url_encode(const char *s);

bool q_base64_decode(const char *in, size_t in_len, uint8_t **out, size_t *out_len);
char *q_base64_encode(const uint8_t *in, size_t in_len, bool url_safe, bool pad);

void q_format_bytes(int64_t bytes, char *out, size_t out_size);
void q_format_speed(int64_t bytes_per_sec, char *out, size_t out_size);
void q_gen_uuid(char *out, size_t out_size);
void q_gen_user_id(char *out, size_t out_size);
void q_extract_core_error(const char *raw, char *out, size_t cap);

int q_token_list_parse(const char *src, char out_tokens[][512], int max_tokens);
bool q_token_list_add_unique(char *dst, size_t cap, const char *tok, bool replace_bare_match);
bool q_token_list_remove_at(char *dst, size_t cap, int index);

#endif
