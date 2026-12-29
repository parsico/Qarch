#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ui/svg_assets.h"
#include "sys/win_sys.h"
#include "util/str_util.h"

#include <plutosvg.h>

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QSVG_PAK_MAGIC "QFLAGS1"
#define QSVG_TEX_CACHE_MAX 64

typedef struct QFlagEntry {
    char code[8];
    uint32_t offset;
    uint32_t comp_size;
    uint32_t orig_size;
} QFlagEntry;

typedef enum QSvgTexKind {
    QSVG_KIND_FLAG = 0,
    QSVG_KIND_CONNECTED = 1,
    QSVG_KIND_DISCONNECTED = 2,
    QSVG_KIND_BRAND = 3,
    /* Iconsax cache kinds occupy 4..13. */
    QSVG_KIND_BRAND_MASK = 14,
    QSVG_KIND_GLOBE = 15, QSVG_KIND_WORLD = 16, QSVG_KIND_GLASS_GLOBE = 17
} QSvgTexKind;

typedef struct QSvgTexSlot {
    bool used;
    QSvgTexKind kind;
    char code[8];
    int w_px;
    int h_px;
    cui_ctx *ui;
    cui_texture tex;
    uint64_t last_used;
} QSvgTexSlot;

struct QSvgAssets {
    uint8_t *pak_data;
    size_t pak_size;
    QFlagEntry *entries;
    int entry_count;

    plutosvg_document_t *doc_connected;
    plutosvg_document_t *doc_disconnected;
    plutosvg_document_t *doc_brand;
    plutosvg_document_t *iconsax[10];
    plutosvg_document_t *globe, *world;

    QSvgTexSlot cache[QSVG_TEX_CACHE_MAX];
    uint64_t lru_clock;
};

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool file_exists_utf8(const char *path) {
    if (!path || !path[0]) return false;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    if (wlen <= 0 || wlen > 2048) return false;
    wchar_t wpath[2048];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, wlen);
    DWORD attr = GetFileAttributesW(wpath);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static bool probe_asset_path(const char *exe_dir, const char *rel, char *out_path, size_t cap) {
    if (!rel || !rel[0] || !out_path || cap == 0) return false;
    char cand[1024];
    if (exe_dir && exe_dir[0]) {
        snprintf(cand, sizeof(cand), "%s/%s", exe_dir, rel);
        if (file_exists_utf8(cand)) { q_strlcpy(out_path, cand, cap); return true; }
        snprintf(cand, sizeof(cand), "%s/../%s", exe_dir, rel);
        if (file_exists_utf8(cand)) { q_strlcpy(out_path, cand, cap); return true; }
        snprintf(cand, sizeof(cand), "%s/../../%s", exe_dir, rel);
        if (file_exists_utf8(cand)) { q_strlcpy(out_path, cand, cap); return true; }
    }
    if (file_exists_utf8(rel)) { q_strlcpy(out_path, rel, cap); return true; }
    snprintf(cand, sizeof(cand), "../%s", rel);
    if (file_exists_utf8(cand)) { q_strlcpy(out_path, cand, cap); return true; }
    snprintf(cand, sizeof(cand), "../../%s", rel);
    if (file_exists_utf8(cand)) { q_strlcpy(out_path, cand, cap); return true; }
#ifdef QARCH_SOURCE_DIR
    snprintf(cand, sizeof(cand), "%s/%s", QARCH_SOURCE_DIR, rel);
    if (file_exists_utf8(cand)) { q_strlcpy(out_path, cand, cap); return true; }
#endif
    return false;
}

static bool read_asset_bytes(const char *exe_dir, const char *rel, char **out_buf, size_t *out_len) {
    char path[1024];
    if (!probe_asset_path(exe_dir, rel, path, sizeof(path))) return false;
    return qsys_read_file(path, out_buf, out_len);
}

static plutosvg_document_t *load_svg_asset(const char *exe_dir, const char *rel) {
    char *buf = NULL;
    size_t len = 0;
    if (!read_asset_bytes(exe_dir, rel, &buf, &len) || !buf || len == 0) {
        free(buf);
        return NULL;
    }
    /* PlutoSVG takes ownership via `free` and frees `buf` when the document is destroyed. */
    return plutosvg_document_load_from_data(buf, (int)len, -1.0f, -1.0f, free, buf);
}

static void normalize_code_lower(const char *src, char dst[8]) {
    memset(dst, 0, 8);
    if (!src) return;
    size_t n = 0;
    while (src[n] && n < 7) {
        dst[n] = (char)tolower((unsigned char)src[n]);
        n++;
    }
    dst[n] = '\0';
}

static const QFlagEntry *find_flag_entry(const QSvgAssets *a, const char *code) {
    if (!a || !a->entries || a->entry_count <= 0 || !code || !code[0]) return NULL;
    char key[8];
    normalize_code_lower(code, key);
    if (strcmp(key, "uk") == 0) q_strlcpy(key, "gb", sizeof(key));

    int lo = 0, hi = a->entry_count - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        int cmp = strcmp(a->entries[mid].code, key);
        if (cmp == 0) return &a->entries[mid];
        if (cmp < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

static bool render_doc_rgba(const plutosvg_document_t *doc, int w, int h, uint8_t **out_rgba) {
    if (!doc || w <= 0 || h <= 0 || !out_rgba) return false;
    plutovg_surface_t *surf = plutosvg_document_render_to_surface(doc, NULL, w, h, NULL, NULL, NULL);
    if (!surf) return false;
    int sw = plutovg_surface_get_width(surf);
    int sh = plutovg_surface_get_height(surf);
    int stride = plutovg_surface_get_stride(surf);
    unsigned char *sdata = plutovg_surface_get_data(surf);
    if (sw != w || sh != h || !sdata) {
        plutovg_surface_destroy(surf);
        return false;
    }
    uint8_t *rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
    if (!rgba) {
        plutovg_surface_destroy(surf);
        return false;
    }
    plutovg_convert_argb_to_rgba(rgba, sdata, w, h, stride);
    plutovg_surface_destroy(surf);
    *out_rgba = rgba;
    return true;
}

QSvgAssets *qsvg_init(const char *exe_dir) {
    QSvgAssets *a = (QSvgAssets *)calloc(1, sizeof(QSvgAssets));
    if (!a) return NULL;

    char exe_buf[512] = "";
    if (!exe_dir || !exe_dir[0]) {
        wchar_t wexe[512];
        DWORD n = GetModuleFileNameW(NULL, wexe, 512);
        if (n > 0 && n < 512) {
            WideCharToMultiByte(CP_UTF8, 0, wexe, -1, exe_buf, (int)sizeof(exe_buf), NULL, NULL);
            for (size_t i = strlen(exe_buf); i > 0; i--) {
                if (exe_buf[i - 1] == '\\' || exe_buf[i - 1] == '/') {
                    exe_buf[i - 1] = '\0';
                    break;
                }
            }
            exe_dir = exe_buf;
        }
    }

    char *pak_buf = NULL;
    size_t pak_len = 0;
    if (read_asset_bytes(exe_dir, "assets/qarch_flags.pak", &pak_buf, &pak_len) &&
        pak_buf && pak_len >= 16 && memcmp(pak_buf, QSVG_PAK_MAGIC, 8) == 0) {
        uint32_t count = read_le32((const uint8_t *)pak_buf + 8);
        if (count > 0 && count <= 1024 && (size_t)16 + (size_t)count * 20u <= pak_len) {
            QFlagEntry *ents = (QFlagEntry *)calloc(count, sizeof(QFlagEntry));
            if (ents) {
                bool ok = true;
                for (uint32_t i = 0; i < count; i++) {
                    const uint8_t *rec = (const uint8_t *)pak_buf + 16 + (size_t)i * 20u;
                    memcpy(ents[i].code, rec, 8);
                    ents[i].code[7] = '\0';
                    ents[i].offset = read_le32(rec + 8);
                    ents[i].comp_size = read_le32(rec + 12);
                    ents[i].orig_size = read_le32(rec + 16);
                    if ((size_t)ents[i].offset + (size_t)ents[i].comp_size > pak_len ||
                        ents[i].orig_size == 0 || ents[i].orig_size > (4u << 20)) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    a->pak_data = (uint8_t *)pak_buf;
                    a->pak_size = pak_len;
                    a->entries = ents;
                    a->entry_count = (int)count;
                    pak_buf = NULL;
                } else {
                    free(ents);
                }
            }
        }
    }
    free(pak_buf);

    a->doc_connected = load_svg_asset(exe_dir, "resources/qarch_connected.svg");
    a->doc_disconnected = load_svg_asset(exe_dir, "resources/qarch_disconnected.svg");
    a->doc_brand = load_svg_asset(exe_dir, "resources/qarch_brand.svg");
    a->globe=load_svg_asset(exe_dir,"resources/qarch_globe.svg");
    a->world=load_svg_asset(exe_dir,"resources/qarch_world.svg");
    static const char *names[]={"category","document-text","arrow-swap-horizontal","routing","global","wifi","setting-2","add","arrow-down-2","logout"};
    for(int i=0;i<10;i++) { char path[128]; snprintf(path,sizeof(path),"assets/iconsax/%s.svg",names[i]); a->iconsax[i]=load_svg_asset(exe_dir,path); }
    return a;
}

void qsvg_drop_textures(QSvgAssets *a, cui_ctx *ui) {
    if (!a) return;
    for (int i = 0; i < QSVG_TEX_CACHE_MAX; i++) {
        QSvgTexSlot *s = &a->cache[i];
        if (!s->used) continue;
        if (ui && s->ui != ui) continue;
        if (s->tex && s->ui) {
            cui_image_destroy(s->ui, s->tex);
        }
        memset(s, 0, sizeof(*s));
    }
}

void qsvg_shutdown(QSvgAssets *a, cui_ctx *ui) {
    if (!a) return;
    qsvg_drop_textures(a, ui);
    if (!ui) {
        for (int i = 0; i < QSVG_TEX_CACHE_MAX; i++) {
            a->cache[i].tex = 0;
            a->cache[i].ui = NULL;
            a->cache[i].used = false;
        }
    }
    if (a->doc_connected) plutosvg_document_destroy(a->doc_connected);
    if (a->doc_disconnected) plutosvg_document_destroy(a->doc_disconnected);
    if (a->doc_brand) plutosvg_document_destroy(a->doc_brand);
    if(a->globe) plutosvg_document_destroy(a->globe);
    if(a->world) plutosvg_document_destroy(a->world);
    for(int i=0;i<10;i++) if(a->iconsax[i]) plutosvg_document_destroy(a->iconsax[i]);
    free(a->entries);
    free(a->pak_data);
    free(a);
}

bool qsvg_render_flag_rgba(const QSvgAssets *a, const char *code, int w, int h, uint8_t **out_rgba) {
    const QFlagEntry *e = find_flag_entry(a, code);
    if (!e || !out_rgba || w <= 0 || h <= 0) return false;
    char *svg_buf = (char *)malloc((size_t)e->orig_size + 1u);
    if (!svg_buf) return false;
    size_t got = cui_inflate_raw(a->pak_data + e->offset, e->comp_size, svg_buf, e->orig_size);
    if (got != e->orig_size) {
        free(svg_buf);
        return false;
    }
    svg_buf[got] = '\0';
    plutosvg_document_t *doc = plutosvg_document_load_from_data(svg_buf, (int)got, -1.0f, -1.0f, free, svg_buf);
    if (!doc) return false;
    bool ok = render_doc_rgba(doc, w, h, out_rgba);
    plutosvg_document_destroy(doc);
    return ok;
}

bool qsvg_render_connect_rgba(const QSvgAssets *a, bool connected, int side, uint8_t **out_rgba) {
    if (!a || side <= 0 || !out_rgba) return false;
    const plutosvg_document_t *doc = connected ? a->doc_connected : a->doc_disconnected;
    return render_doc_rgba(doc, side, side, out_rgba);
}

bool qsvg_render_brand_rgba(const QSvgAssets *a, int side, uint8_t **out_rgba) {
    if (!a || side <= 0 || !out_rgba) return false;
    return render_doc_rgba(a->doc_brand, side, side, out_rgba);
}

#include "svg_blur.inc"

static cui_texture get_or_create_tex(QSvgAssets *a, cui_ctx *ui, QSvgTexKind kind, const char *code, int w_px, int h_px) {
    if (!a || !ui || w_px <= 0 || h_px <= 0) return 0;
    char norm[8];
    normalize_code_lower(code ? code : "", norm);
    if (kind == QSVG_KIND_FLAG && strcmp(norm, "uk") == 0) q_strlcpy(norm, "gb", sizeof(norm));

    int free_idx = -1;
    int lru_idx = 0;
    for (int i = 0; i < QSVG_TEX_CACHE_MAX; i++) {
        QSvgTexSlot *s = &a->cache[i];
        if (s->used) {
            if (s->kind == kind && s->ui == ui && s->w_px == w_px && s->h_px == h_px && strcmp(s->code, norm) == 0) {
                s->last_used = ++a->lru_clock;
                return s->tex;
            }
            if (s->last_used < a->cache[lru_idx].last_used) lru_idx = i;
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }

    uint8_t *rgba = NULL;
    bool ok = false;
    if (kind == QSVG_KIND_FLAG) ok = qsvg_render_flag_rgba(a, norm, w_px, h_px, &rgba);
    else if (kind == QSVG_KIND_BRAND || kind==QSVG_KIND_BRAND_MASK) ok = qsvg_render_brand_rgba(a, w_px, &rgba);
    else if(kind==QSVG_KIND_GLASS_GLOBE) {
        ok=render_doc_rgba(a->globe,w_px,h_px,&rgba);
        if(ok && rgba) ok=blur_scene_rgba(rgba,w_px,h_px);
    }
    else if(kind==QSVG_KIND_GLOBE || kind==QSVG_KIND_WORLD) ok=render_doc_rgba(kind==QSVG_KIND_GLOBE ? a->globe : a->world,w_px,h_px,&rgba);
    else if ((int)kind>=4 && (int)kind<14) ok=render_doc_rgba(a->iconsax[(int)kind-4],w_px,h_px,&rgba);
    else ok = qsvg_render_connect_rgba(a, kind == QSVG_KIND_CONNECTED, w_px, &rgba);
    if (!ok || !rgba) {
        free(rgba);
        return 0;
    }

    /* Cache an alpha mask once; state animation only changes its draw tint. */
    if(kind==QSVG_KIND_BRAND_MASK) for(size_t i=0;i<(size_t)w_px*h_px;i++) rgba[i*4]=rgba[i*4+1]=rgba[i*4+2]=255;
    cui_texture tex = cui_image_create(ui, w_px, h_px, rgba);
    free(rgba);
    if (!tex) return 0;

    int dst_idx = free_idx >= 0 ? free_idx : lru_idx;
    QSvgTexSlot *dst = &a->cache[dst_idx];
    if (dst->used && dst->tex && dst->ui) {
        cui_image_destroy(dst->ui, dst->tex);
    }
    memset(dst, 0, sizeof(*dst));
    dst->used = true;
    dst->kind = kind;
    q_strlcpy(dst->code, norm, sizeof(dst->code));
    dst->w_px = w_px;
    dst->h_px = h_px;
    dst->ui = ui;
    dst->tex = tex;
    dst->last_used = ++a->lru_clock;
    return tex;
}

bool qsvg_draw_flag(cui_ctx *ui, QSvgAssets *a, const char *code, cui_rect r, float rounding, float alpha) {
    if (!ui || !a || !code || !code[0] || r.w <= 0.0f || r.h <= 0.0f) return false;
    if (alpha <= 0.001f) return true;
    if (alpha > 1.0f) alpha = 1.0f;
    float s = cui_dpi_scale(ui);
    if (s < 1.0f) s = 1.0f;
    int w_px = (int)ceilf(r.w * s);
    int h_px = (int)ceilf(r.h * s);
    if (w_px < 12) w_px = 12;
    if (h_px < 9) h_px = 9;
    cui_texture tex = get_or_create_tex(a, ui, QSVG_KIND_FLAG, code, w_px, h_px);
    if (!tex) return false;
    uint8_t a8 = (uint8_t)(alpha * 255.0f + 0.5f);
    if (a8 == 0) return true;
    cui_rect uv = { 0.0f, 0.0f, 1.0f, 1.0f };
    cui_corners rad = { rounding, rounding, rounding, rounding };
    cui_color tint = { 255, 255, 255, a8 };
    cui_draw_image(ui, tex, r, uv, rad, tint);
    return true;
}

bool qsvg_draw_connect_icon(cui_ctx *ui, QSvgAssets *a, bool connected, cui_rect r, float alpha) {
    if (!ui || !a || r.w <= 0.0f || r.h <= 0.0f) return false;
    if (alpha <= 0.001f) return true;
    if (alpha > 1.0f) alpha = 1.0f;
    float side = r.w < r.h ? r.w : r.h;
    float s = cui_dpi_scale(ui);
    if (s < 1.0f) s = 1.0f;
    int px = (int)ceilf(side * s);
    if (px < 16) px = 16;
    cui_texture tex = get_or_create_tex(a, ui, connected ? QSVG_KIND_CONNECTED : QSVG_KIND_DISCONNECTED,
                                        connected ? "conn" : "disc", px, px);
    if (!tex) return false;
    uint8_t a8 = (uint8_t)(alpha * 255.0f + 0.5f);
    if (a8 == 0) return true;
    cui_rect d = { r.x + (r.w - side) * 0.5f, r.y + (r.h - side) * 0.5f, side, side };
    cui_rect uv = { 0.0f, 0.0f, 1.0f, 1.0f };
    cui_corners rad = { 0.0f, 0.0f, 0.0f, 0.0f };
    cui_color tint = { 255, 255, 255, a8 };
    cui_draw_image(ui, tex, d, uv, rad, tint);
    return true;
}

bool qsvg_draw_brand_logo(cui_ctx *ui, QSvgAssets *a, cui_rect r, float alpha) {
    if (!ui || !a || r.w <= 0.0f || r.h <= 0.0f) return false;
    if (alpha <= 0.001f) return true;
    if (alpha > 1.0f) alpha = 1.0f;
    float side = r.w < r.h ? r.w : r.h;
    float s = cui_dpi_scale(ui);
    if (s < 1.0f) s = 1.0f;
    int px = (int)ceilf(side * s);
    if (px < 16) px = 16;
    cui_texture tex = get_or_create_tex(a, ui, QSVG_KIND_BRAND, "brand", px, px);
    if (!tex) return qsvg_draw_connect_icon(ui, a, true, r, alpha);
    uint8_t a8 = (uint8_t)(alpha * 255.0f + 0.5f);
    if (a8 == 0) return true;
    cui_rect d = { r.x + (r.w - side) * 0.5f, r.y + (r.h - side) * 0.5f, side, side };
    cui_rect uv = { 0.0f, 0.0f, 1.0f, 1.0f };
    cui_corners rad = { 0.0f, 0.0f, 0.0f, 0.0f };
    cui_color tint = { 255, 255, 255, a8 };
    cui_draw_image(ui, tex, d, uv, rad, tint);
    return true;
}

bool qsvg_cui_flag_drawer(cui_ctx *ui, const char *code, cui_rect r, float alpha, void *user) {
    QSvgAssets *a = (QSvgAssets *)user;
    return qsvg_draw_flag(ui, a, code, r, 2.0f, alpha);
}

static int decode_utf8_cp(const char *s, uint32_t *cp) {
    const unsigned char *u = (const unsigned char *)s;
    if (!u || !u[0]) { *cp = 0; return 0; }
    if (u[0] < 0x80) { *cp = u[0]; return 1; }
    if ((u[0] & 0xE0) == 0xC0 && (u[1] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(u[0] & 0x1F) << 6) | (u[1] & 0x3F);
        return 2;
    }
    if ((u[0] & 0xF0) == 0xE0 && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(u[0] & 0x0F) << 12) | ((uint32_t)(u[1] & 0x3F) << 6) | (u[2] & 0x3F);
        return 3;
    }
    if ((u[0] & 0xF8) == 0xF0 && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80 && (u[3] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(u[0] & 0x07) << 18) | ((uint32_t)(u[1] & 0x3F) << 12) |
              ((uint32_t)(u[2] & 0x3F) << 6) | (u[3] & 0x3F);
        return 4;
    }
    *cp = 0xFFFD;
    return 1;
}

bool qsvg_flag_code_from_utf8(const char *s, char out_code[8]) {
    if (!s || !out_code) return false;
    uint32_t cp1 = 0, cp2 = 0;
    int n1 = decode_utf8_cp(s, &cp1);
    if (n1 <= 0 || cp1 < 0x1F1E6 || cp1 > 0x1F1FF) return false;
    int n2 = decode_utf8_cp(s + n1, &cp2);
    if (n2 <= 0 || cp2 < 0x1F1E6 || cp2 > 0x1F1FF) return false;
    out_code[0] = (char)('a' + (cp1 - 0x1F1E6));
    out_code[1] = (char)('a' + (cp2 - 0x1F1E6));
    out_code[2] = '\0';
    return true;
}

static bool has_flag_or_valid(const QSvgAssets *a, const char *code) {
    if (!code || !code[0]) return false;
    if (a && a->entry_count > 0) return find_flag_entry(a, code) != NULL;
    return strlen(code) == 2 && isalpha((unsigned char)code[0]) && isalpha((unsigned char)code[1]);
}

static bool contains_ci_word(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t k = 0;
        while (k < nl && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)needle[k])) k++;
        if (k == nl) {
            bool left_ok = (p == hay) || !isalpha((unsigned char)p[-1]);
            bool right_ok = !p[nl] || !isalpha((unsigned char)p[nl]);
            if (left_ok && right_ok) return true;
        }
    }
    return false;
}

bool qsvg_extract_country_code(const QSvgAssets *a, const char *text, char out_code[8]) {
    if (!text || !text[0] || !out_code) return false;
    out_code[0] = '\0';

    /* 1. Direct 2-letter ISO code (e.g. "US", "de", "UK"). */
    size_t len = strlen(text);
    if (len == 2 && isalpha((unsigned char)text[0]) && isalpha((unsigned char)text[1])) {
        char cand[8];
        normalize_code_lower(text, cand);
        if (strcmp(cand, "uk") == 0) q_strlcpy(cand, "gb", sizeof(cand));
        if (has_flag_or_valid(a, cand)) {
            q_strlcpy(out_code, cand, 8);
            return true;
        }
    }

    /* 2. Scan for any Regional Indicator emoji pair in UTF-8. */
    for (size_t i = 0; text[i]; ) {
        char cand[8];
        if (qsvg_flag_code_from_utf8(text + i, cand) && has_flag_or_valid(a, cand)) {
            q_strlcpy(out_code, cand, 8);
            return true;
        }
        uint32_t cp = 0;
        int n = decode_utf8_cp(text + i, &cp);
        i += (size_t)(n > 0 ? n : 1);
    }

    /* 3. Known unambiguous country & gateway city keywords. */
    static const struct { const char *kw; const char *cc; } kws[] = {
        { "united states", "us" }, { "ashburn", "us" }, { "dallas", "us" }, { "chicago", "us" },
        { "los angeles", "us" }, { "new york", "us" }, { "miami", "us" }, { "seattle", "us" },
        { "silicon valley", "us" },
        { "united kingdom", "gb" }, { "britain", "gb" }, { "london", "gb" }, { "manchester", "gb" },
        { "germany", "de" }, { "deutschland", "de" }, { "frankfurt", "de" }, { "falkenstein", "de" },
        { "nuremberg", "de" }, { "berlin", "de" }, { "munich", "de" },
        { "netherlands", "nl" }, { "holland", "nl" }, { "amsterdam", "nl" },
        { "france", "fr" }, { "paris", "fr" }, { "marseille", "fr" },
        { "japan", "jp" }, { "tokyo", "jp" }, { "osaka", "jp" },
        { "singapore", "sg" },
        { "finland", "fi" }, { "helsinki", "fi" },
        { "turkey", "tr" }, { "t\xc3\xbcrkiye", "tr" }, { "turkiye", "tr" }, { "istanbul", "tr" }, { "ankara", "tr" },
        { "iran", "ir" }, { "tehran", "ir" },
        { "canada", "ca" }, { "toronto", "ca" }, { "montreal", "ca" }, { "vancouver", "ca" },
        { "hong kong", "hk" },
        { "taiwan", "tw" }, { "taipei", "tw" },
        { "south korea", "kr" }, { "korea", "kr" }, { "seoul", "kr" },
        { "switzerland", "ch" }, { "zurich", "ch" }, { "geneva", "ch" },
        { "sweden", "se" }, { "stockholm", "se" },
        { "poland", "pl" }, { "warsaw", "pl" },
        { "russia", "ru" }, { "moscow", "ru" }, { "saint petersburg", "ru" },
        { "ukraine", "ua" }, { "kyiv", "ua" },
        { "united arab emirates", "ae" }, { "dubai", "ae" }, { "emirates", "ae" },
        { "australia", "au" }, { "sydney", "au" }, { "melbourne", "au" },
        { "india", "in" }, { "mumbai", "in" }, { "bangalore", "in" },
        { "indonesia", "id" }, { "jakarta", "id" },
        { "brazil", "br" }, { "sao paulo", "br" },
        { "spain", "es" }, { "madrid", "es" }, { "barcelona", "es" },
        { "italy", "it" }, { "milan", "it" }, { "rome", "it" },
        { "norway", "no" }, { "oslo", "no" },
        { "austria", "at" }, { "vienna", "at" },
        { "ireland", "ie" }, { "dublin", "ie" },
        { "portugal", "pt" }, { "lisbon", "pt" },
        { "romania", "ro" }, { "bucharest", "ro" },
        { "bulgaria", "bg" }, { "sofia", "bg" },
        { "czechia", "cz" }, { "czech", "cz" }, { "prague", "cz" },
        { "greece", "gr" }, { "athens", "gr" },
        { "hungary", "hu" }, { "budapest", "hu" },
        { "luxembourg", "lu" },
        { "belgium", "be" }, { "brussels", "be" },
        { "denmark", "dk" }, { "copenhagen", "dk" },
        { "iceland", "is" }, { "reykjavik", "is" },
        { "latvia", "lv" }, { "riga", "lv" },
        { "estonia", "ee" }, { "tallinn", "ee" },
        { "lithuania", "lt" }, { "vilnius", "lt" },
        { "moldova", "md" }, { "chisinau", "md" },
        { "georgia", "ge" }, { "tbilisi", "ge" },
        { "armenia", "am" }, { "yerevan", "am" },
        { "kazakhstan", "kz" }, { "almaty", "kz" },
        { "europe", "eu" }
    };
    for (size_t k = 0; k < sizeof(kws) / sizeof(kws[0]); k++) {
        if (contains_ci_word(text, kws[k].kw) && has_flag_or_valid(a, kws[k].cc)) {
            q_strlcpy(out_code, kws[k].cc, 8);
            return true;
        }
    }

    /* 4. Delimited ALL-CAPS 2-letter tokens (e.g. "US-01", "[DE]", "(JP)", "NL Edge"),
     *    excluding common networking/protocol tokens like IP/WS/ID/SS/TV/AI/OK. */
    static const char *const skip_tokens[] = {
        "IP", "WS", "SS", "ID", "IO", "TV", "AI", "OK", "TO", "IN", "AT", "BY", "DO", "GO", "IS", "NO", "SO", "OR", "ME", "AM", "BE", "QA", "V2"
    };
    for (size_t i = 0; i + 1 < len; i++) {
        bool left_bound = (i == 0) || !isalnum((unsigned char)text[i - 1]);
        bool right_bound = (i + 2 >= len) || !isalnum((unsigned char)text[i + 2]);
        if (!left_bound || !right_bound) continue;
        unsigned char c0 = (unsigned char)text[i];
        unsigned char c1 = (unsigned char)text[i + 1];
        if (c0 < 'A' || c0 > 'Z' || c1 < 'A' || c1 > 'Z') continue;
        char upper[3] = { (char)c0, (char)c1, '\0' };
        bool bracketed = (i > 0 && (text[i - 1] == '[' || text[i - 1] == '(')) &&
                         (i + 2 < len && (text[i + 2] == ']' || text[i + 2] == ')'));
        bool skip = false;
        if (!bracketed) {
            for (size_t s = 0; s < sizeof(skip_tokens) / sizeof(skip_tokens[0]); s++) {
                if (strcmp(upper, skip_tokens[s]) == 0) { skip = true; break; }
            }
        }
        if (skip) continue;
        char cand[8];
        normalize_code_lower(upper, cand);
        if (strcmp(cand, "uk") == 0) q_strlcpy(cand, "gb", sizeof(cand));
        if (has_flag_or_valid(a, cand)) {
            q_strlcpy(out_code, cand, 8);
            return true;
        }
    }
    return false;
}

bool qsvg_find_asset_path(const char *exe_dir, const char *rel, char *out_path, size_t cap) {
    char exe_buf[512] = "";
    if (!exe_dir || !exe_dir[0]) {
        wchar_t wexe[512];
        DWORD n = GetModuleFileNameW(NULL, wexe, 512);
        if (n > 0 && n < 512) {
            WideCharToMultiByte(CP_UTF8, 0, wexe, -1, exe_buf, (int)sizeof(exe_buf), NULL, NULL);
            for (size_t i = strlen(exe_buf); i > 0; i--) {
                if (exe_buf[i - 1] == '\\' || exe_buf[i - 1] == '/') {
                    exe_buf[i - 1] = '\0';
                    break;
                }
            }
            exe_dir = exe_buf;
        }
    }
    return probe_asset_path(exe_dir, rel, out_path, cap);
}

bool qsvg_find_emoji_font_path(const char *exe_dir, char *out_path, size_t cap) {
    return qsvg_find_asset_path(exe_dir, "assets/fonts/AppleColorEmoji.ttf", out_path, cap);
}

int qsvg_flag_count(const QSvgAssets *a) {
    return a ? a->entry_count : 0;
}

bool qsvg_flag_code_at(const QSvgAssets *a, int index, char out_code[8]) {
    if (!a || index < 0 || index >= a->entry_count || !out_code) return false;
    q_strlcpy(out_code, a->entries[index].code, 8);
    return true;
}

bool qsvg_has_flag(const QSvgAssets *a, const char *code) {
    return find_flag_entry(a, code) != NULL;
}

bool qsvg_draw_iconsax(cui_ctx *ui,QSvgAssets *a,int icon,cui_rect r,cui_color tint) {
    if(!ui || !a || icon<0 || icon>=10) return false;
    int px=(int)ceilf(r.w*fmaxf(1,cui_dpi_scale(ui)));
    cui_texture tex=get_or_create_tex(a,ui,(QSvgTexKind)(4+icon),"icon",px,px);
    if(!tex) return false;
    cui_draw_image(ui,tex,r,(cui_rect){0,0,1,1},(cui_corners){0},tint);
    return true;
}

bool qsvg_draw_brand_tinted(cui_ctx *ui,QSvgAssets *a,cui_rect r,cui_color tint) {
    if(!ui || !a || r.w<=0 || r.h<=0) return false;
    float side=fminf(r.w,r.h), scale=fmaxf(1,cui_dpi_scale(ui));
    int px=(int)ceilf(side*scale); if(px<16) px=16;
    cui_texture tex=get_or_create_tex(a,ui,QSVG_KIND_BRAND_MASK,"mask",px,px);
    if(!tex) return false;
    cui_draw_image(ui,tex,(cui_rect){r.x+(r.w-side)*.5f,r.y+(r.h-side)*.5f,side,side},
        (cui_rect){0,0,1,1},(cui_corners){0},tint);
    return true;
}

bool qsvg_draw_scene(cui_ctx *ui,QSvgAssets *a,bool globe,cui_rect r,float alpha) {
    if(!ui || !a || r.w<=0 || r.h<=0) return false;
    float s=fmaxf(1,cui_dpi_scale(ui));
    cui_texture tex=get_or_create_tex(a,ui,globe ? QSVG_KIND_GLOBE : QSVG_KIND_WORLD,"scene",(int)ceilf(r.w*s),(int)ceilf(r.h*s));
    if(!tex) return false;
    cui_rect uv=globe ? (cui_rect){.033333f,.033333f,.933334f,.933334f} : (cui_rect){0,0,1,1};
    float rad=globe ? r.w*.5f : 0;
    cui_draw_image(ui,tex,r,uv,(cui_corners){rad,rad,rad,rad},cui_alpha(CUI_RGB(0xffffff),alpha));
    return true;
}

/* Draw the cached blurred continuation of the dashboard globe through frosted glass. */
bool qsvg_draw_glass_globe(cui_ctx *ui,QSvgAssets *a,cui_rect globe,cui_rect clip,float alpha) {
    if(!ui || !a || globe.w<=0) return false;
    cui_texture tex=get_or_create_tex(a,ui,QSVG_KIND_GLASS_GLOBE,"glass",128,128);
    if(!tex) return false;
    cui_push_clip(ui,clip);
    cui_draw_image(ui,tex,globe,(cui_rect){.033333f,.033333f,.933334f,.933334f},
        (cui_corners){0},cui_alpha(CUI_RGB(0xffffff),alpha));
    cui_pop_clip(ui);
    return true;
}
