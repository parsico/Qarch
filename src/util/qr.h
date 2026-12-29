#ifndef QARCH_QR_H
#define QARCH_QR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define QQR_MAX_MODULES 177 /* ISO 18004 Version 40 (17 + 4*40) */

typedef struct QQrCode {
    int version;                                 /* 1..40 */
    int size;                                    /* 21..177 modules per side */
    int ec_level;                                /* 0=L, 1=M */
    uint8_t modules[QQR_MAX_MODULES * QQR_MAX_MODULES]; /* 1 = dark, 0 = light */
} QQrCode;

/* Encode arbitrary UTF-8/byte string into QR code (Versions 1..40, ECC-M/L).
 * Automatically chooses ECC-M up to Version 8 (~152 bytes) and ECC-L above Version 8
 * (up to 2,953 bytes) for high scan legibility at high density. */
bool qqr_encode_text(const char *text, QQrCode *out);

/* Same as qqr_encode_text but allows forcing explicit ec_level (0=L, 1=M) or -1 auto. */
bool qqr_encode_bytes(const uint8_t *data, size_t len, int ec_level, QQrCode *out);

/* Render QR code into newly malloc()'d top-down RGBA8888 buffer (caller frees with free()).
 * Includes a 4-module white quiet zone and integer pixel module scaling so every module is crisp. */
uint8_t *qqr_render_rgba(const QQrCode *qr, int target_px, int *out_w, int *out_h);

/* Self-check helper used by unit tests to validate all v1..v40 capacity/block tables. */
bool qqr_self_check_tables(void);

#endif
