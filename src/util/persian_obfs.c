#include "util/persian_obfs.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 64 beautiful Persian words representing 6-bit values (0..63) */
static const char *const g_persian_words[64] = {
    "بهار",     "دریا",     "آسمان",    "ستاره",    "خورشید",  "باران",    "نسیم",     "امید",
    "روشنایی",  "پرواز",    "گلستان",   "نیلوفر",   "ارغوان",   "سرو",      "سپیده",    "الماس",
    "ماه",      "طلوع",     "آفتاب",    "پردیس",    "یاس",      "لاله",     "فیروزه",   "نسرین",
    "آلاله",    "شقایق",    "رویا",     "سایه",     "نوید",     "آرامش",    "پگاه",     "افق",
    "سحر",      "بلور",     "آذر",      "آبان",     "دی",       "بهمن",     "اسفند",    "فروردین",
    "اردیبهشت", "خرداد",    "تیر",      "مرداد",    "شهریور",   "مهر",      "زاگرس",    "البرز",
    "سهند",     "سبلان",    "کارون",    "اروند",    "هامون",    "خزر",      "کوشش",     "پویا",
    "سیمرغ",    "ققنوس",    "آناهیتا",  "کیهان",    "اختر",     "پرتو",     "مژده",     "شادمان"
};

static uint16_t calc_crc16(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int j = 0; j < 8; j++) {
            if (crc & 0x8000) crc = (crc << 1) ^ 0x1021;
            else crc <<= 1;
        }
    }
    return crc;
}

static int find_word_index(const char *word, size_t len) {
    if (!word || len == 0) return -1;
    for (int i = 0; i < 64; i++) {
        if (strncmp(g_persian_words[i], word, len) == 0 && g_persian_words[i][len] == '\0') {
            return i;
        }
    }
    return -1;
}

bool qpersian_obfs_encode(const char *src, char *out_buf, size_t out_cap) {
    if (!src || !out_buf || out_cap < 32) return false;
    size_t in_len = strlen(src);
    if (in_len == 0) {
        snprintf(out_buf, out_cap, "%s", QARCH_PERSIAN_PREFIX);
        return true;
    }

    uint16_t crc = calc_crc16((const uint8_t *)src, in_len);

    /* Stream bits: [2 bytes in_len] + [src bytes] + [2 bytes crc] */
    size_t payload_len = 2 + in_len + 2;
    uint8_t *payload = (uint8_t *)malloc(payload_len);
    if (!payload) return false;

    payload[0] = (uint8_t)((in_len >> 8) & 0xFF);
    payload[1] = (uint8_t)(in_len & 0xFF);
    memcpy(payload + 2, src, in_len);
    payload[2 + in_len] = (uint8_t)((crc >> 8) & 0xFF);
    payload[2 + in_len + 1] = (uint8_t)(crc & 0xFF);

    size_t out_pos = 0;
    const char *pfx = QARCH_PERSIAN_PREFIX;
    size_t pfx_len = strlen(pfx);
    if (pfx_len >= out_cap) { free(payload); return false; }
    memcpy(out_buf, pfx, pfx_len);
    out_pos += pfx_len;

    /* Read 6-bit symbols */
    uint32_t bit_buf = 0;
    int bits_in_buf = 0;
    bool first_word = true;

    for (size_t i = 0; i < payload_len; i++) {
        bit_buf = (bit_buf << 8) | payload[i];
        bits_in_buf += 8;

        while (bits_in_buf >= 6) {
            bits_in_buf -= 6;
            int idx = (int)((bit_buf >> bits_in_buf) & 0x3F);
            const char *w = g_persian_words[idx];
            size_t wlen = strlen(w);

            size_t need = wlen + (first_word ? 0 : 1) + 1;
            if (out_pos + need >= out_cap) {
                free(payload);
                return false;
            }

            if (!first_word) {
                out_buf[out_pos++] = '_';
            }
            memcpy(out_buf + out_pos, w, wlen);
            out_pos += wlen;
            first_word = false;
        }
    }

    /* Trailing bits if any */
    if (bits_in_buf > 0) {
        int idx = (int)((bit_buf << (6 - bits_in_buf)) & 0x3F);
        const char *w = g_persian_words[idx];
        size_t wlen = strlen(w);
        size_t need = wlen + (first_word ? 0 : 1) + 1;
        if (out_pos + need >= out_cap) {
            free(payload);
            return false;
        }
        if (!first_word) out_buf[out_pos++] = '_';
        memcpy(out_buf + out_pos, w, wlen);
        out_pos += wlen;
    }

    out_buf[out_pos] = '\0';
    free(payload);
    return true;
}

bool qpersian_is_obfuscated(const char *str) {
    if (!str) return false;
    while (*str == ' ' || *str == '\t' || *str == '\r' || *str == '\n') str++;
    if (strncmp(str, QARCH_PERSIAN_PREFIX, strlen(QARCH_PERSIAN_PREFIX)) == 0) return true;
    if (strncmp(str, "قارچ", strlen("قارچ")) == 0) return true;
    return false;
}

bool qpersian_obfs_decode(const char *obfs_str, char *out_buf, size_t out_cap, char *out_err, size_t err_cap) {
    if (!obfs_str || !out_buf || out_cap == 0) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid arguments");
        return false;
    }

    const char *p = obfs_str;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;

    const char *pfx = QARCH_PERSIAN_PREFIX;
    size_t pfx_len = strlen(pfx);
    if (strncmp(p, pfx, pfx_len) == 0) {
        p += pfx_len;
    } else {
        const char *alt_pfx = "قارچ";
        size_t alt_len = strlen(alt_pfx);
        if (strncmp(p, alt_pfx, alt_len) == 0) {
            p += alt_len;
            if (*p == ':' || *p == '_' || *p == ' ') p++;
        }
    }

    /* Accumulate 6-bit symbols into byte stream */
    size_t byte_cap = 4096;
    uint8_t *bytes = (uint8_t *)malloc(byte_cap);
    if (!bytes) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory");
        return false;
    }
    size_t byte_len = 0;

    uint32_t bit_buf = 0;
    int bits_in_buf = 0;

    while (*p) {
        while (*p == '_' || *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;

        const char *word_start = p;
        while (*p && *p != '_' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
        size_t wlen = (size_t)(p - word_start);

        int sym = find_word_index(word_start, wlen);
        if (sym < 0) {
            if (out_err && err_cap) snprintf(out_err, err_cap, "Unrecognized Persian token in obfuscated message");
            free(bytes);
            return false;
        }

        bit_buf = (bit_buf << 6) | (uint32_t)sym;
        bits_in_buf += 6;

        while (bits_in_buf >= 8) {
            bits_in_buf -= 8;
            uint8_t b = (uint8_t)((bit_buf >> bits_in_buf) & 0xFF);
            if (byte_len >= byte_cap) {
                byte_cap *= 2;
                uint8_t *nb = (uint8_t *)realloc(bytes, byte_cap);
                if (!nb) {
                    free(bytes);
                    if (out_err && err_cap) snprintf(out_err, err_cap, "Payload exceeded capacity");
                    return false;
                }
                bytes = nb;
            }
            bytes[byte_len++] = b;
        }
    }

    if (byte_len < 4) {
        free(bytes);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Incomplete obfuscated payload (too short)");
        return false;
    }

    size_t expected_len = ((size_t)bytes[0] << 8) | (size_t)bytes[1];
    if (expected_len + 4 > byte_len) {
        free(bytes);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Payload length mismatch or truncated message");
        return false;
    }

    const uint8_t *src_bytes = bytes + 2;
    uint16_t stored_crc = ((uint16_t)bytes[2 + expected_len] << 8) | (uint16_t)bytes[2 + expected_len + 1];
    uint16_t actual_crc = calc_crc16(src_bytes, expected_len);

    if (stored_crc != actual_crc) {
        free(bytes);
        if (out_err && err_cap) snprintf(out_err, err_cap, "CRC16 checksum failed (corrupted SMS transmission)");
        return false;
    }

    if (expected_len + 1 > out_cap) {
        free(bytes);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Output buffer too small for decoded URL");
        return false;
    }

    memcpy(out_buf, src_bytes, expected_len);
    out_buf[expected_len] = '\0';
    free(bytes);
    return true;
}

bool qarch_build_deep_link(const char *data, char *out_url, size_t out_cap) {
    if (!data || !out_url || out_cap < 32) return false;
    char *enc = q_url_encode(data);
    if (!enc) return false;
    int n = snprintf(out_url, out_cap, "qarch://import?data=%s", enc);
    free(enc);
    return (n > 0 && (size_t)n < out_cap);
}

bool qarch_parse_deep_link(const char *deep_url, char *out_data, size_t out_cap) {
    if (!deep_url || !out_data || out_cap == 0) return false;
    if (_strnicmp(deep_url, "qarch://", 8) != 0) return false;

    const char *p = deep_url + 8;
    if (_strnicmp(p, "import?data=", 12) == 0) {
        p += 12;
    } else if (strncmp(p, "?data=", 6) == 0) {
        p += 6;
    } else {
        /* Generic qarch://<payload> */
    }

    char *dec = q_url_decode(p, strlen(p));
    if (!dec) return false;
    q_strlcpy(out_data, dec, out_cap);
    free(dec);
    return true;
}
