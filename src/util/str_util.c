#include "str_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

void qbuf_init(QBuf *b) {
    if (!b) return;
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void qbuf_free(QBuf *b) {
    if (!b) return;
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void qbuf_clear(QBuf *b) {
    if (!b) return;
    b->len = 0;
    if (b->data) b->data[0] = '\0';
}

bool qbuf_reserve(QBuf *b, size_t extra) {
    if (!b) return false;
    size_t needed = b->len + extra + 1;
    if (needed <= b->cap) return true;
    size_t new_cap = b->cap ? b->cap : 64;
    while (new_cap < needed) {
        if (new_cap > (SIZE_MAX / 2)) {
            new_cap = needed;
            break;
        }
        new_cap *= 2;
    }
    char *p = (char *)realloc(b->data, new_cap);
    if (!p) return false;
    b->data = p;
    b->cap = new_cap;
    return true;
}

bool qbuf_append(QBuf *b, const void *data, size_t len) {
    if (!b) return false;
    if (len == 0) {
        if (!b->data && !qbuf_reserve(b, 0)) return false;
        b->data[b->len] = '\0';
        return true;
    }
    if (!data) return false;
    if (!qbuf_reserve(b, len)) return false;
    memcpy(b->data + b->len, data, len);
    b->len += len;
    b->data[b->len] = '\0';
    return true;
}

bool qbuf_append_byte(QBuf *b, uint8_t byte) {
    return qbuf_append(b, &byte, 1);
}

bool qbuf_append_cstr(QBuf *b, const char *s) {
    if (!s) return true;
    return qbuf_append(b, s, strlen(s));
}

bool qbuf_appendf(QBuf *b, const char *fmt, ...) {
    if (!b || !fmt) return false;
    va_list ap, ap_copy;
    va_start(ap, fmt);
    va_copy(ap_copy, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap_copy);
        return false;
    }
    if (!qbuf_reserve(b, (size_t)n)) {
        va_end(ap_copy);
        return false;
    }
    vsnprintf(b->data + b->len, (size_t)n + 1, fmt, ap_copy);
    va_end(ap_copy);
    b->len += (size_t)n;
    return true;
}

char *qbuf_detach(QBuf *b, size_t *out_len) {
    if (!b) return NULL;
    if (!b->data) {
        b->data = (char *)calloc(1, 1);
        b->cap = b->data ? 1 : 0;
        b->len = 0;
    }
    if (out_len) *out_len = b->len;
    char *res = b->data;
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    return res;
}

char *q_strdup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len + 1);
    return copy;
}

char *q_strndup(const char *s, size_t n) {
    if (!s) return NULL;
    size_t len = 0;
    while (len < n && s[len]) len++;
    char *copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len);
    copy[len] = '\0';
    return copy;
}

void q_strlcpy(char *dst, const char *src, size_t dst_size) {
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (i + 1 < dst_size && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void q_strlcat(char *dst, const char *src, size_t dst_size) {
    if (!dst || dst_size == 0 || !src) return;
    size_t dlen = 0;
    while (dlen < dst_size && dst[dlen]) dlen++;
    if (dlen >= dst_size) {
        dst[dst_size - 1] = '\0';
        return;
    }
    size_t i = 0;
    while (dlen + i + 1 < dst_size && src[i]) {
        dst[dlen + i] = src[i];
        i++;
    }
    dst[dlen + i] = '\0';
}

bool q_streq(const char *a, const char *b) {
    if (!a || !b) return a == b;
    return strcmp(a, b) == 0;
}

bool q_strieq(const char *a, const char *b) {
    if (!a || !b) return a == b;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == *b;
}

bool q_starts_with(const char *s, const char *prefix) {
    if (!s || !prefix) return false;
    size_t plen = strlen(prefix);
    return strncmp(s, prefix, plen) == 0;
}

bool q_starts_with_ci(const char *s, const char *prefix) {
    if (!s || !prefix) return false;
    while (*prefix) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return false;
        s++;
        prefix++;
    }
    return true;
}

bool q_ends_with_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t slen = strlen(s);
    size_t xlen = strlen(suffix);
    if (xlen > slen) return false;
    const char *tail = s + (slen - xlen);
    for (size_t i = 0; i < xlen; i++) {
        if (tolower((unsigned char)tail[i]) != tolower((unsigned char)suffix[i])) return false;
    }
    return true;
}

bool q_contains_ci(const char *haystack, const char *needle) {
    if (!haystack || !needle) return false;
    if (!*needle) return true;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return true;
    }
    return false;
}

char *q_trim_inplace(char *s) {
    if (!s) return NULL;
    char *start = s;
    while (*start && isspace((unsigned char)*start)) start++;
    size_t len = strlen(start);
    while (len > 0 && isspace((unsigned char)start[len - 1])) len--;
    if (start != s && len > 0) memmove(s, start, len);
    s[len] = '\0';
    return s;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

char *q_url_decode(const char *s, size_t len) {
    if (!s) return q_strdup("");
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t oi = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '%' && i + 2 < len) {
            int hi = hex_val(s[i + 1]);
            int lo = hex_val(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out[oi++] = (char)((hi << 4) | lo);
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            out[oi++] = ' ';
            continue;
        }
        out[oi++] = s[i];
    }
    out[oi] = '\0';
    return out;
}

char *q_url_encode(const char *s) {
    if (!s) return q_strdup("");
    QBuf b;
    qbuf_init(&b);
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            qbuf_append_byte(&b, c);
        } else {
            char esc[3] = { '%', hex[(c >> 4) & 0xF], hex[c & 0xF] };
            qbuf_append(&b, esc, 3);
        }
    }
    return qbuf_detach(&b, NULL);
}

static int b64_val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

bool q_base64_decode(const char *in, size_t in_len, uint8_t **out, size_t *out_len) {
    if (!out || !out_len) return false;
    *out = NULL;
    *out_len = 0;
    if (!in) return false;

    uint32_t acc = 0;
    int bits = 0;
    QBuf b;
    qbuf_init(&b);
    for (size_t i = 0; i < in_len; i++) {
        unsigned char c = (unsigned char)in[i];
        if (isspace(c) || c == '=') continue;
        int v = b64_val(c);
        if (v < 0) {
            qbuf_free(&b);
            return false;
        }
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            qbuf_append_byte(&b, (uint8_t)((acc >> bits) & 0xFF));
        }
    }
    size_t len = 0;
    char *raw = qbuf_detach(&b, &len);
    *out = (uint8_t *)raw;
    *out_len = len;
    return raw != NULL;
}

char *q_base64_encode(const uint8_t *in, size_t in_len, bool url_safe, bool pad) {
    static const char std_tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static const char url_tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    const char *tbl = url_safe ? url_tbl : std_tbl;
    QBuf b;
    qbuf_init(&b);
    qbuf_reserve(&b, ((in_len + 2) / 3) * 4 + 1);
    for (size_t i = 0; i < in_len; i += 3) {
        uint32_t a = in[i];
        uint32_t bb = (i + 1 < in_len) ? in[i + 1] : 0;
        uint32_t c = (i + 2 < in_len) ? in[i + 2] : 0;
        uint32_t triple = (a << 16) | (bb << 8) | c;
        qbuf_append_byte(&b, (uint8_t)tbl[(triple >> 18) & 0x3F]);
        qbuf_append_byte(&b, (uint8_t)tbl[(triple >> 12) & 0x3F]);
        if (i + 1 < in_len) {
            qbuf_append_byte(&b, (uint8_t)tbl[(triple >> 6) & 0x3F]);
        } else if (pad) {
            qbuf_append_byte(&b, '=');
        }
        if (i + 2 < in_len) {
            qbuf_append_byte(&b, (uint8_t)tbl[triple & 0x3F]);
        } else if (pad) {
            qbuf_append_byte(&b, '=');
        }
    }
    return qbuf_detach(&b, NULL);
}

void q_format_bytes(int64_t bytes, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    if (bytes < 0) bytes = 0;
    const double d = (double)bytes;
    if (bytes < 1024) {
        snprintf(out, out_size, "%lld B", (long long)bytes);
    } else if (d < 1024.0 * 1024.0) {
        snprintf(out, out_size, "%.1f KiB", d / 1024.0);
    } else if (d < 1024.0 * 1024.0 * 1024.0) {
        snprintf(out, out_size, "%.2f MiB", d / (1024.0 * 1024.0));
    } else {
        snprintf(out, out_size, "%.2f GiB", d / (1024.0 * 1024.0 * 1024.0));
    }
}

void q_format_speed(int64_t bytes_per_sec, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    char tmp[48];
    q_format_bytes(bytes_per_sec, tmp, sizeof(tmp));
    snprintf(out, out_size, "%s/s", tmp);
}

void q_gen_uuid(char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    uint8_t bytes[16] = {0};
#ifdef _WIN32
    if (BCryptGenRandom(NULL, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        static uint64_t seq = 0;
        uint64_t t = (uint64_t)GetTickCount64() ^ (++seq * 0x9E3779B97F4A7C15ULL);
        for (int i = 0; i < 16; i++) {
            t = t * 6364136223846793005ULL + 1442695040888963407ULL;
            bytes[i] = (uint8_t)(t >> 56);
        }
    }
#else
    uint64_t t = (uint64_t)time(NULL);
    for (int i = 0; i < 16; i++) {
        t = t * 6364136223846793005ULL + 1442695040888963407ULL;
        bytes[i] = (uint8_t)(t >> 56);
    }
#endif
    bytes[6] = (uint8_t)((bytes[6] & 0x0F) | 0x40);
    bytes[8] = (uint8_t)((bytes[8] & 0x3F) | 0x80);
    snprintf(out, out_size,
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             bytes[0], bytes[1], bytes[2], bytes[3],
             bytes[4], bytes[5], bytes[6], bytes[7],
             bytes[8], bytes[9], bytes[10], bytes[11],
             bytes[12], bytes[13], bytes[14], bytes[15]);
}

void q_gen_user_id(char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    char u[48];
    q_gen_uuid(u, sizeof(u));
    char p1[5] = {0}, p2[5] = {0};
    for (int i = 0; i < 4; i++) {
        p1[i] = (char)toupper((unsigned char)u[i]);
        p2[i] = (char)toupper((unsigned char)u[4 + i]);
    }
    snprintf(out, out_size, "QRCH-%s-%s", p1, p2);
}

static const char *skip_json_block(const char *p) {
    if (!p || (*p != '{' && *p != '[')) return NULL;
    char open_ch = *p;
    char close_ch = (open_ch == '{') ? '}' : ']';
    int depth = 0;
    bool in_str = false;
    bool esc = false;
    for (; *p; p++) {
        char c = *p;
        if (in_str) {
            if (esc) {
                esc = false;
            } else if (c == '\\') {
                esc = true;
            } else if (c == '"') {
                in_str = false;
            }
            continue;
        }
        if (c == '"') {
            in_str = true;
        } else if (c == open_ch) {
            depth++;
        } else if (c == close_ch) {
            depth--;
            if (depth == 0) return p + 1;
        }
    }
    return NULL;
}

void q_extract_core_error(const char *raw, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!raw || !raw[0]) return;

    QBuf cleaned;
    qbuf_init(&cleaned);
    const char *src = raw;
    const char *marker = "decode config at ";
    bool truncated = false;

    while (*src) {
        const char *found = strstr(src, marker);
        if (!found) {
            qbuf_append_cstr(&cleaned, src);
            break;
        }
        if (found > src) {
            qbuf_append(&cleaned, src, (size_t)(found - src));
        }
        const char *json_start = found + strlen(marker);
        while (*json_start && isspace((unsigned char)*json_start)) json_start++;
        const char *after = skip_json_block(json_start);
        if (after) {
            while (*after && (isspace((unsigned char)*after) || *after == ':')) after++;
            if (*after && cleaned.len > 0 && cleaned.data[cleaned.len - 1] != ' ') {
                qbuf_append_byte(&cleaned, ' ');
            }
            src = after;
            continue;
        }
        const char *last_close = strrchr(json_start, '}');
        if (last_close && last_close[1] == ':') {
            const char *after_close = last_close + 2;
            while (*after_close && isspace((unsigned char)*after_close)) after_close++;
            if (*after_close && cleaned.len > 0 && cleaned.data[cleaned.len - 1] != ' ') {
                qbuf_append_byte(&cleaned, ' ');
            }
            src = after_close;
            continue;
        }
        truncated = true;
        break;
    }

    const char *text = cleaned.data ? cleaned.data : "";
    size_t oi = 0;
    bool prev_space = true;
    for (const char *p = text; *p && oi + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!prev_space && oi + 1 < cap) {
                out[oi++] = ' ';
                prev_space = true;
            }
        } else if (c >= 0x20 || c >= 0x80) {
            out[oi++] = (char)c;
            prev_space = false;
        }
    }
    while (oi > 0 && out[oi - 1] == ' ') oi--;
    if (truncated && oi > 0 && out[oi - 1] == ':') {
        oi--;
        while (oi > 0 && out[oi - 1] == ' ') oi--;
    }
    out[oi] = '\0';
    qbuf_free(&cleaned);
}

static const char *tok_basename_ptr(const char *s) {
    if (!s) return "";
    const char *sl = strrchr(s, '\\');
    const char *fsl = strrchr(s, '/');
    if (fsl && (!sl || fsl > sl)) sl = fsl;
    return sl ? sl + 1 : s;
}

static bool tok_has_dir_sep(const char *s) {
    return s && (strchr(s, '\\') != NULL || strchr(s, '/') != NULL);
}

static bool tok_path_eq_ci(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = (*a == '/') ? '\\' : (char)tolower((unsigned char)*a);
        char cb = (*b == '/') ? '\\' : (char)tolower((unsigned char)*b);
        if (ca != cb) return false;
        a++;
        b++;
    }
    return *a == *b;
}

int q_token_list_parse(const char *src, char out_tokens[][512], int max_tokens) {
    if (!src || !src[0] || !out_tokens || max_tokens <= 0) return 0;
    char *copy = q_strdup(src);
    if (!copy) return 0;
    int count = 0;
    char *p = copy;
    while (*p && count < max_tokens) {
        while (*p == ',' || *p == ';' || *p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *s = p;
        while (*p && *p != ',' && *p != ';' && *p != '\r' && *p != '\n') p++;
        char *e = p;
        if (*p) *p++ = '\0';
        while (e > s && (e[-1] == ' ' || e[-1] == '\t')) *--e = '\0';
        if (s[0]) {
            q_strlcpy(out_tokens[count++], s, 512);
        }
    }
    free(copy);
    return count;
}

static void tok_list_write(char *dst, size_t cap, char tokens[][512], int count) {
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    for (int i = 0; i < count; i++) {
        if (!tokens[i][0]) continue;
        if (dst[0]) q_strlcat(dst, ", ", cap);
        q_strlcat(dst, tokens[i], cap);
    }
}

bool q_token_list_add_unique(char *dst, size_t cap, const char *tok, bool replace_bare_match) {
    if (!dst || cap == 0 || !tok) return false;
    char clean[512];
    q_strlcpy(clean, tok, sizeof(clean));
    q_trim_inplace(clean);
    if (!clean[0]) return false;

    enum { Q_MAX_TOKS = 128 };
    char (*items)[512] = (char (*)[512])calloc(Q_MAX_TOKS, 512);
    if (!items) return false;
    int cnt = q_token_list_parse(dst, items, Q_MAX_TOKS);

    bool new_has_sep = tok_has_dir_sep(clean);
    const char *new_base = tok_basename_ptr(clean);
    bool changed = false;

    for (int i = 0; i < cnt; i++) {
        if (tok_path_eq_ci(items[i], clean)) {
            free(items);
            return false;
        }
        if (replace_bare_match) {
            bool ex_has_sep = tok_has_dir_sep(items[i]);
            const char *ex_base = tok_basename_ptr(items[i]);
            if (new_has_sep && !ex_has_sep && q_strieq(ex_base, new_base)) {
                q_strlcpy(items[i], clean, 512);
                tok_list_write(dst, cap, items, cnt);
                free(items);
                return true;
            }
            if (!new_has_sep && ex_has_sep && q_strieq(ex_base, new_base)) {
                free(items);
                return false;
            }
        }
    }

    if (cnt < Q_MAX_TOKS) {
        q_strlcpy(items[cnt++], clean, 512);
        tok_list_write(dst, cap, items, cnt);
        changed = true;
    }
    free(items);
    return changed;
}

bool q_token_list_remove_at(char *dst, size_t cap, int index) {
    if (!dst || cap == 0 || index < 0) return false;
    enum { Q_MAX_TOKS = 128 };
    char (*items)[512] = (char (*)[512])calloc(Q_MAX_TOKS, 512);
    if (!items) return false;
    int cnt = q_token_list_parse(dst, items, Q_MAX_TOKS);
    if (index >= cnt) {
        free(items);
        return false;
    }
    for (int i = index; i + 1 < cnt; i++) {
        q_strlcpy(items[i], items[i + 1], 512);
    }
    cnt--;
    tok_list_write(dst, cap, items, cnt);
    free(items);
    return true;
}
