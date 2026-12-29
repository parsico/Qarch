#include "util/qr.h"

#include <stdlib.h>
#include <string.h>

/* ISO/IEC 18004 block tables for ECC-L (index 0) and ECC-M (index 1), Versions 1..40. */
typedef struct QQrEcSpec {
    uint8_t ec_per_block;
    uint8_t g1_blocks;
    uint8_t g1_data_cw;
    uint8_t g2_blocks;
    uint8_t g2_data_cw;
} QQrEcSpec;

static const QQrEcSpec k_qr_ec[2][41] = {
    /* 0 = ECC-L */
    {
        {0, 0, 0, 0, 0},
        { 7,  1,  19,  0,   0}, /* v1  */
        {10,  1,  34,  0,   0}, /* v2  */
        {15,  1,  55,  0,   0}, /* v3  */
        {20,  1,  80,  0,   0}, /* v4  */
        {26,  1, 108,  0,   0}, /* v5  */
        {18,  2,  68,  0,   0}, /* v6  */
        {20,  2,  78,  0,   0}, /* v7  */
        {24,  2,  97,  0,   0}, /* v8  */
        {30,  2, 116,  0,   0}, /* v9  */
        {18,  2,  68,  2,  69}, /* v10 */
        {20,  4,  81,  0,   0}, /* v11 */
        {24,  2,  92,  2,  93}, /* v12 */
        {26,  4, 107,  0,   0}, /* v13 */
        {30,  3, 115,  1, 116}, /* v14 */
        {22,  5,  87,  1,  88}, /* v15 */
        {24,  5,  98,  1,  99}, /* v16 */
        {28,  1, 107,  5, 108}, /* v17 */
        {30,  5, 120,  1, 121}, /* v18 */
        {28,  3, 113,  4, 114}, /* v19 */
        {28,  3, 107,  5, 108}, /* v20 */
        {28,  4, 116,  4, 117}, /* v21 */
        {28,  2, 111,  7, 112}, /* v22 */
        {30,  4, 121,  5, 122}, /* v23 */
        {30,  6, 117,  4, 118}, /* v24 */
        {26,  8, 106,  4, 107}, /* v25 */
        {28, 10, 114,  2, 115}, /* v26 */
        {30,  8, 122,  4, 123}, /* v27 */
        {30,  3, 117, 10, 118}, /* v28 */
        {30,  7, 116,  7, 117}, /* v29 */
        {30,  5, 115, 10, 116}, /* v30 */
        {30, 13, 115,  3, 116}, /* v31 */
        {30, 17, 115,  0,   0}, /* v32 */
        {30, 17, 115,  1, 116}, /* v33 */
        {30, 13, 115,  6, 116}, /* v34 */
        {30, 12, 121,  7, 122}, /* v35 */
        {30,  6, 121, 14, 122}, /* v36 */
        {30, 17, 122,  4, 123}, /* v37 */
        {30,  4, 122, 18, 123}, /* v38 */
        {30, 20, 117,  4, 118}, /* v39 */
        {30, 19, 118,  6, 119}  /* v40 */
    },
    /* 1 = ECC-M */
    {
        {0, 0, 0, 0, 0},
        {10,  1, 16,  0,  0}, /* v1  */
        {16,  1, 28,  0,  0}, /* v2  */
        {26,  1, 44,  0,  0}, /* v3  */
        {18,  2, 32,  0,  0}, /* v4  */
        {24,  2, 43,  0,  0}, /* v5  */
        {16,  4, 27,  0,  0}, /* v6  */
        {18,  4, 31,  0,  0}, /* v7  */
        {22,  2, 38,  2, 39}, /* v8  */
        {22,  3, 36,  2, 37}, /* v9  */
        {26,  4, 43,  1, 44}, /* v10 */
        {30,  1, 50,  4, 51}, /* v11 */
        {22,  6, 36,  2, 37}, /* v12 */
        {22,  8, 37,  1, 38}, /* v13 */
        {24,  4, 40,  5, 41}, /* v14 */
        {24,  5, 41,  5, 42}, /* v15 */
        {28,  7, 45,  3, 46}, /* v16 */
        {28, 10, 46,  1, 47}, /* v17 */
        {26,  9, 43,  4, 44}, /* v18 */
        {26,  3, 44, 11, 45}, /* v19 */
        {26,  3, 41, 13, 42}, /* v20 */
        {26, 17, 42,  0,  0}, /* v21 */
        {28, 17, 46,  0,  0}, /* v22 */
        {28,  4, 47, 14, 48}, /* v23 */
        {28,  6, 45, 14, 46}, /* v24 */
        {28,  8, 47, 13, 48}, /* v25 */
        {28, 19, 46,  4, 47}, /* v26 */
        {28, 22, 45,  3, 46}, /* v27 */
        {28,  3, 45, 23, 46}, /* v28 */
        {28, 21, 45,  7, 46}, /* v29 */
        {28, 19, 47, 10, 48}, /* v30 */
        {28,  2, 46, 29, 47}, /* v31 */
        {28, 10, 46, 23, 47}, /* v32 */
        {28, 14, 46, 21, 47}, /* v33 */
        {28, 14, 46, 23, 47}, /* v34 */
        {28, 12, 47, 26, 48}, /* v35 */
        {28,  6, 47, 34, 48}, /* v36 */
        {28, 29, 46, 14, 47}, /* v37 */
        {28, 13, 46, 32, 47}, /* v38 */
        {28, 40, 47,  7, 48}, /* v39 */
        {28, 18, 47, 31, 48}  /* v40 */
    }
};

static int alignment_coords(int version, int out_coords[7]) {
    if (version <= 1) return 0;
    int num = version / 7 + 2;
    int step = (version == 32) ? 26 : ((version * 4 + num * 2 + 1) / (num * 2 - 2)) * 2;
    out_coords[0] = 6;
    int pos = version * 4 + 10;
    for (int i = num - 1; i >= 1; i--) {
        out_coords[i] = pos;
        pos -= step;
    }
    return num;
}

static int total_raw_codewords(int version) {
    int size = 17 + 4 * version;
    int coords[7];
    int n_align = alignment_coords(version, coords);
    int mods = size * size - 3 * 64 - 2 * (size - 16) - 31;
    if (n_align > 0) {
        mods -= (n_align * n_align - 3) * 25 - (n_align - 2) * 10;
    }
    if (version >= 7) mods -= 36;
    return mods / 8;
}

bool qqr_self_check_tables(void) {
    for (int ec = 0; ec < 2; ec++) {
        for (int v = 1; v <= 40; v++) {
            const QQrEcSpec *s = &k_qr_ec[ec][v];
            int total = (int)s->g1_blocks * ((int)s->g1_data_cw + (int)s->ec_per_block) +
                        (int)s->g2_blocks * ((int)s->g2_data_cw + (int)s->ec_per_block);
            if (total != total_raw_codewords(v)) return false;
            if (s->g2_blocks > 0 && s->g2_data_cw != s->g1_data_cw + 1) return false;
        }
    }
    return true;
}

static uint8_t k_gf_exp[512];
static uint8_t k_gf_log[256];
static bool k_gf_ready = false;

static void gf_init(void) {
    if (k_gf_ready) return;
    int x = 1;
    for (int i = 0; i < 255; i++) {
        k_gf_exp[i] = (uint8_t)x;
        k_gf_log[x] = (uint8_t)i;
        x <<= 1;
        if (x & 0x100) x ^= 0x11D;
    }
    for (int i = 255; i < 512; i++) {
        k_gf_exp[i] = k_gf_exp[i - 255];
    }
    k_gf_ready = true;
}

static uint8_t gf_mul(uint8_t a, uint8_t b) {
    if (a == 0 || b == 0) return 0;
    return k_gf_exp[(int)k_gf_log[a] + (int)k_gf_log[b]];
}

static void rs_compute(const uint8_t *data, int data_len, int ec_len, uint8_t *out_ec) {
    gf_init();
    uint8_t gen[32];
    memset(gen, 0, sizeof(gen));
    gen[0] = 1;
    for (int i = 0; i < ec_len; i++) {
        uint8_t root = k_gf_exp[i];
        for (int j = i + 1; j >= 1; j--) {
            gen[j] = (uint8_t)(gen[j] ^ gf_mul(gen[j - 1], root));
        }
    }

    uint8_t rem[32];
    memset(rem, 0, sizeof(rem));
    for (int i = 0; i < data_len; i++) {
        uint8_t factor = (uint8_t)(data[i] ^ rem[0]);
        memmove(rem, rem + 1, (size_t)(ec_len - 1));
        rem[ec_len - 1] = 0;
        if (factor) {
            for (int j = 0; j < ec_len; j++) {
                rem[j] = (uint8_t)(rem[j] ^ gf_mul(gen[j + 1], factor));
            }
        }
    }
    memcpy(out_ec, rem, (size_t)ec_len);
}

typedef struct QQrCanvas {
    int size;
    uint8_t modules[QQR_MAX_MODULES * QQR_MAX_MODULES];
    uint8_t is_func[QQR_MAX_MODULES * QQR_MAX_MODULES];
} QQrCanvas;

static void qr_set_func(QQrCanvas *c, int x, int y, bool dark) {
    if (x < 0 || x >= c->size || y < 0 || y >= c->size) return;
    int idx = y * c->size + x;
    c->modules[idx] = dark ? 1 : 0;
    c->is_func[idx] = 1;
}

static void draw_finder(QQrCanvas *c, int cx, int cy) {
    for (int dy = -4; dy <= 4; dy++) {
        for (int dx = -4; dx <= 4; dx++) {
            int dist = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
            bool dark = (dist != 2 && dist != 4);
            qr_set_func(c, cx + dx, cy + dy, dark);
        }
    }
}

static void draw_alignment(QQrCanvas *c, int cx, int cy) {
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            int dist = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
            qr_set_func(c, cx + dx, cy + dy, dist != 1);
        }
    }
}

static void draw_format_bits(QQrCanvas *c, int ec_level, int mask) {
    int ec_bits = (ec_level == 0) ? 1 : 0; /* L=01, M=00 */
    int data = (ec_bits << 3) | (mask & 7);
    int rem = data;
    for (int i = 0; i < 10; i++) {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    }
    int bits = ((data << 10) | rem) ^ 0x5412;

    for (int i = 0; i <= 5; i++) qr_set_func(c, 8, i, ((bits >> i) & 1) != 0);
    qr_set_func(c, 8, 7, ((bits >> 6) & 1) != 0);
    qr_set_func(c, 8, 8, ((bits >> 7) & 1) != 0);
    qr_set_func(c, 7, 8, ((bits >> 8) & 1) != 0);
    for (int i = 9; i < 15; i++) qr_set_func(c, 14 - i, 8, ((bits >> i) & 1) != 0);

    for (int i = 0; i < 8; i++) qr_set_func(c, c->size - 1 - i, 8, ((bits >> i) & 1) != 0);
    for (int i = 8; i < 15; i++) qr_set_func(c, 8, c->size - 15 + i, ((bits >> i) & 1) != 0);
    qr_set_func(c, 8, c->size - 8, true);
}

static void draw_version_bits(QQrCanvas *c, int version) {
    if (version < 7) return;
    int rem = version;
    for (int i = 0; i < 12; i++) {
        rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    }
    long bits = ((long)version << 12) | rem;
    for (int i = 0; i < 18; i++) {
        bool dark = ((bits >> i) & 1) != 0;
        int a = c->size - 11 + (i % 3);
        int b = i / 3;
        qr_set_func(c, a, b, dark);
        qr_set_func(c, b, a, dark);
    }
}

static void draw_function_patterns(QQrCanvas *c, int version) {
    for (int i = 0; i < c->size; i++) {
        qr_set_func(c, 6, i, (i % 2) == 0);
        qr_set_func(c, i, 6, (i % 2) == 0);
    }

    draw_finder(c, 3, 3);
    draw_finder(c, c->size - 4, 3);
    draw_finder(c, 3, c->size - 4);

    int coords[7];
    int n_align = alignment_coords(version, coords);
    for (int i = 0; i < n_align; i++) {
        for (int j = 0; j < n_align; j++) {
            if ((i == 0 && j == 0) ||
                (i == 0 && j == n_align - 1) ||
                (i == n_align - 1 && j == 0)) {
                continue;
            }
            draw_alignment(c, coords[i], coords[j]);
        }
    }

    draw_format_bits(c, 0, 0);
    draw_version_bits(c, version);
}

static bool mask_predicate(int mask, int x, int y) {
    switch (mask) {
    case 0: return ((x + y) & 1) == 0;
    case 1: return (y & 1) == 0;
    case 2: return (x % 3) == 0;
    case 3: return ((x + y) % 3) == 0;
    case 4: return (((x / 3) + (y / 2)) & 1) == 0;
    case 5: return ((x * y) % 2 + (x * y) % 3) == 0;
    case 6: return (((x * y) % 2 + (x * y) % 3) & 1) == 0;
    case 7: return ((((x + y) & 1) + (x * y) % 3) & 1) == 0;
    default: return false;
    }
}

static void apply_mask(QQrCanvas *c, int mask) {
    int n = c->size;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            int idx = y * n + x;
            if (!c->is_func[idx] && mask_predicate(mask, x, y)) {
                c->modules[idx] ^= 1;
            }
        }
    }
}

static int finder_penalty_count_patterns(const int hist[7], int size) {
    (void)size;
    int n = hist[1];
    bool core = (n > 0 && hist[2] == n && hist[3] == n * 3 && hist[4] == n && hist[5] == n);
    if (!core) return 0;
    int a = (hist[0] >= n * 4 && hist[6] >= n) ? 1 : 0;
    int b = (hist[6] >= n * 4 && hist[0] >= n) ? 1 : 0;
    return (a + b) * 40;
}

static int eval_penalty(const QQrCanvas *c) {
    int n = c->size;
    int penalty = 0;

    /* N1 + N3 horizontal */
    for (int y = 0; y < n; y++) {
        int run_color = c->modules[y * n];
        int run_len = 1;
        int hist[7] = {0};
        for (int x = 1; x < n; x++) {
            int col = c->modules[y * n + x];
            if (col != run_color) {
                if (run_len >= 5) penalty += 3 + (run_len - 5);
                memmove(hist + 1, hist, 6 * sizeof(int));
                hist[0] = run_len;
                if (run_color == 0) penalty += finder_penalty_count_patterns(hist, n);
                run_color = col;
                run_len = 1;
            } else {
                run_len++;
            }
        }
        if (run_len >= 5) penalty += 3 + (run_len - 5);
        if (run_color == 1) {
            memmove(hist + 1, hist, 6 * sizeof(int));
            hist[0] = run_len;
            run_len = 0;
        }
        memmove(hist + 1, hist, 6 * sizeof(int));
        hist[0] = run_len;
        penalty += finder_penalty_count_patterns(hist, n);
    }

    /* N1 + N3 vertical */
    for (int x = 0; x < n; x++) {
        int run_color = c->modules[x];
        int run_len = 1;
        int hist[7] = {0};
        for (int y = 1; y < n; y++) {
            int col = c->modules[y * n + x];
            if (col != run_color) {
                if (run_len >= 5) penalty += 3 + (run_len - 5);
                memmove(hist + 1, hist, 6 * sizeof(int));
                hist[0] = run_len;
                if (run_color == 0) penalty += finder_penalty_count_patterns(hist, n);
                run_color = col;
                run_len = 1;
            } else {
                run_len++;
            }
        }
        if (run_len >= 5) penalty += 3 + (run_len - 5);
        if (run_color == 1) {
            memmove(hist + 1, hist, 6 * sizeof(int));
            hist[0] = run_len;
            run_len = 0;
        }
        memmove(hist + 1, hist, 6 * sizeof(int));
        hist[0] = run_len;
        penalty += finder_penalty_count_patterns(hist, n);
    }

    /* N2: 2x2 blocks */
    for (int y = 0; y < n - 1; y++) {
        for (int x = 0; x < n - 1; x++) {
            int v = c->modules[y * n + x];
            if (v == c->modules[y * n + x + 1] &&
                v == c->modules[(y + 1) * n + x] &&
                v == c->modules[(y + 1) * n + x + 1]) {
                penalty += 3;
            }
        }
    }

    /* N4: dark ratio balance */
    int dark = 0;
    for (int i = 0; i < n * n; i++) dark += c->modules[i] ? 1 : 0;
    int total = n * n;
    int k = abs(dark * 20 - total * 10) / total;
    penalty += k * 10;
    return penalty;
}

typedef struct BitWriter {
    uint8_t *buf;
    int bit_len;
    int byte_cap;
} BitWriter;

static void bw_append(BitWriter *bw, uint32_t val, int nbits) {
    for (int i = nbits - 1; i >= 0; i--) {
        if ((bw->bit_len >> 3) < bw->byte_cap) {
            if ((val >> i) & 1) {
                bw->buf[bw->bit_len >> 3] |= (uint8_t)(1u << (7 - (bw->bit_len & 7)));
            }
            bw->bit_len++;
        }
    }
}

bool qqr_encode_bytes(const uint8_t *data, size_t len, int ec_level, QQrCode *out) {
    if (!out || (!data && len > 0)) return false;
    memset(out, 0, sizeof(*out));
    if (len > 2953) return false;

    int chosen_ec = ec_level;
    int chosen_ver = 0;

    if (chosen_ec < 0) {
        /* Try ECC-M up to v8 (152 byte-mode payload), then choose smallest version across ECC-L up to v40. */
        chosen_ec = 1;
        for (int v = 1; v <= 8; v++) {
            const QQrEcSpec *s = &k_qr_ec[1][v];
            int total_data_cw = (int)s->g1_blocks * s->g1_data_cw + (int)s->g2_blocks * s->g2_data_cw;
            int header_bits = (v <= 9) ? 12 : 20;
            if ((int)len * 8 + header_bits <= total_data_cw * 8) {
                chosen_ver = v;
                break;
            }
        }
        if (chosen_ver == 0) {
            chosen_ec = 0;
        }
    }

    if (chosen_ver == 0) {
        for (int v = 1; v <= 40; v++) {
            const QQrEcSpec *s = &k_qr_ec[chosen_ec][v];
            int total_data_cw = (int)s->g1_blocks * s->g1_data_cw + (int)s->g2_blocks * s->g2_data_cw;
            int header_bits = (v <= 9) ? 12 : 20;
            if ((int)len * 8 + header_bits <= total_data_cw * 8) {
                chosen_ver = v;
                break;
            }
        }
    }
    if (chosen_ver == 0) return false;

    const QQrEcSpec *spec = &k_qr_ec[chosen_ec][chosen_ver];
    int total_data_cw = (int)spec->g1_blocks * spec->g1_data_cw + (int)spec->g2_blocks * spec->g2_data_cw;
    int total_blocks = (int)spec->g1_blocks + (int)spec->g2_blocks;
    int ec_len = (int)spec->ec_per_block;
    int total_cw = total_data_cw + total_blocks * ec_len;

    uint8_t *data_cw = (uint8_t *)calloc((size_t)total_data_cw, 1);
    uint8_t *all_cw = (uint8_t *)calloc((size_t)total_cw, 1);
    if (!data_cw || !all_cw) {
        free(data_cw);
        free(all_cw);
        return false;
    }

    /* Byte mode header + payload */
    BitWriter bw = { data_cw, 0, total_data_cw };
    bw_append(&bw, 0x4u, 4);
    bw_append(&bw, (uint32_t)len, (chosen_ver <= 9) ? 8 : 16);
    for (size_t i = 0; i < len; i++) bw_append(&bw, data[i], 8);

    int cap_bits = total_data_cw * 8;
    int rem_bits = cap_bits - bw.bit_len;
    if (rem_bits > 0) bw_append(&bw, 0, rem_bits < 4 ? rem_bits : 4);
    if (bw.bit_len & 7) bw_append(&bw, 0, 8 - (bw.bit_len & 7));

    int cur_byte = bw.bit_len >> 3;
    const uint8_t pad[2] = { 0xEC, 0x11 };
    int pi = 0;
    while (cur_byte < total_data_cw) {
        data_cw[cur_byte++] = pad[pi];
        pi ^= 1;
    }

    /* Compute ECC blocks & interleave into all_cw */
    uint8_t *ec_blocks = (uint8_t *)calloc((size_t)total_blocks * (size_t)ec_len, 1);
    int *blk_off = (int *)calloc((size_t)total_blocks, sizeof(int));
    int *blk_len = (int *)calloc((size_t)total_blocks, sizeof(int));
    if (!ec_blocks || !blk_off || !blk_len) {
        free(ec_blocks); free(blk_off); free(blk_len);
        free(data_cw); free(all_cw);
        return false;
    }

    int off = 0;
    int max_data_blk = 0;
    for (int b = 0; b < total_blocks; b++) {
        int dlen = (b < spec->g1_blocks) ? spec->g1_data_cw : spec->g2_data_cw;
        blk_off[b] = off;
        blk_len[b] = dlen;
        if (dlen > max_data_blk) max_data_blk = dlen;
        rs_compute(data_cw + off, dlen, ec_len, ec_blocks + (size_t)b * (size_t)ec_len);
        off += dlen;
    }

    int out_pos = 0;
    for (int col = 0; col < max_data_blk; col++) {
        for (int b = 0; b < total_blocks; b++) {
            if (col < blk_len[b]) {
                all_cw[out_pos++] = data_cw[blk_off[b] + col];
            }
        }
    }
    for (int col = 0; col < ec_len; col++) {
        for (int b = 0; b < total_blocks; b++) {
            all_cw[out_pos++] = ec_blocks[(size_t)b * (size_t)ec_len + (size_t)col];
        }
    }

    free(ec_blocks);
    free(blk_off);
    free(blk_len);
    free(data_cw);

    QQrCanvas *canvas = (QQrCanvas *)calloc(1, sizeof(QQrCanvas));
    if (!canvas) {
        free(all_cw);
        return false;
    }
    canvas->size = 17 + 4 * chosen_ver;
    draw_function_patterns(canvas, chosen_ver);

    /* Zigzag placement of interleaved codewords */
    int bit_idx = 0;
    int total_bits = total_cw * 8;
    int size = canvas->size;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < size; vert++) {
            for (int j = 0; j < 2; j++) {
                int x = right - j;
                bool upward = (((right + 1) & 2) == 0);
                int y = upward ? (size - 1 - vert) : vert;
                int m = y * size + x;
                if (!canvas->is_func[m] && bit_idx < total_bits) {
                    int b = (all_cw[bit_idx >> 3] >> (7 - (bit_idx & 7))) & 1;
                    canvas->modules[m] = (uint8_t)b;
                    bit_idx++;
                }
            }
        }
    }
    free(all_cw);

    int best_mask = 0;
    int best_pen = 0x7fffffff;
    for (int mask = 0; mask < 8; mask++) {
        apply_mask(canvas, mask);
        draw_format_bits(canvas, chosen_ec, mask);
        int pen = eval_penalty(canvas);
        if (pen < best_pen) {
            best_pen = pen;
            best_mask = mask;
        }
        apply_mask(canvas, mask);
    }

    apply_mask(canvas, best_mask);
    draw_format_bits(canvas, chosen_ec, best_mask);

    out->version = chosen_ver;
    out->size = canvas->size;
    out->ec_level = chosen_ec;
    memcpy(out->modules, canvas->modules, (size_t)canvas->size * (size_t)canvas->size);
    free(canvas);
    return true;
}

bool qqr_encode_text(const char *text, QQrCode *out) {
    if (!text) return false;
    return qqr_encode_bytes((const uint8_t *)text, strlen(text), -1, out);
}

uint8_t *qqr_render_rgba(const QQrCode *qr, int target_px, int *out_w, int *out_h) {
    if (!qr || qr->size <= 0) return NULL;
    const int qz = 4;
    int total_mod = qr->size + qz * 2;
    int scale = target_px > 0 ? (target_px / total_mod) : 6;
    if (scale < 2) scale = 2;
    int img_px = total_mod * scale;

    uint8_t *rgba = (uint8_t *)malloc((size_t)img_px * (size_t)img_px * 4u);
    if (!rgba) return NULL;
    memset(rgba, 0xFF, (size_t)img_px * (size_t)img_px * 4u);

    for (int my = 0; my < qr->size; my++) {
        for (int mx = 0; mx < qr->size; mx++) {
            if (!qr->modules[my * qr->size + mx]) continue;
            int px0 = (mx + qz) * scale;
            int py0 = (my + qz) * scale;
            for (int sy = 0; sy < scale; sy++) {
                uint8_t *row = rgba + ((size_t)(py0 + sy) * (size_t)img_px + (size_t)px0) * 4u;
                for (int sx = 0; sx < scale; sx++) {
                    row[sx * 4 + 0] = 0x00;
                    row[sx * 4 + 1] = 0x00;
                    row[sx * 4 + 2] = 0x00;
                    row[sx * 4 + 3] = 0xFF;
                }
            }
        }
    }

    if (out_w) *out_w = img_px;
    if (out_h) *out_h = img_px;
    return rgba;
}
