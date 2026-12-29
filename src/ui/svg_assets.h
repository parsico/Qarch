#ifndef QARCH_SVG_ASSETS_H
#define QARCH_SVG_ASSETS_H

#include "cui/cui.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct QSvgAssets QSvgAssets;

/* Loads packed flag SVGs (`assets/qarch_flags.pak`) and Qarch connect/disconnect SVGs. */
QSvgAssets *qsvg_init(const char *exe_dir);
void        qsvg_drop_textures(QSvgAssets *a, cui_ctx *ui);
void        qsvg_shutdown(QSvgAssets *a, cui_ctx *ui);

/* Callback suitable for `cui_set_flag_drawer(ui, qsvg_cui_flag_drawer, assets)`. */
bool        qsvg_cui_flag_drawer(cui_ctx *ui, const char *code, cui_rect r, float alpha, void *user);

/* Explicit UI vector icon drawing helpers. */
bool        qsvg_draw_flag(cui_ctx *ui, QSvgAssets *a, const char *code, cui_rect r, float rounding, float alpha);
bool        qsvg_draw_connect_icon(cui_ctx *ui, QSvgAssets *a, bool connected, cui_rect r, float alpha);
bool        qsvg_draw_brand_logo(cui_ctx *ui, QSvgAssets *a, cui_rect r, float alpha);
bool        qsvg_draw_brand_tinted(cui_ctx *ui, QSvgAssets *a, cui_rect r, cui_color tint);

bool qsvg_draw_iconsax(cui_ctx *ui, QSvgAssets *a, int icon, cui_rect r, cui_color tint);

bool qsvg_draw_scene(cui_ctx *ui,QSvgAssets *a,bool globe,cui_rect r,float alpha);

/* Country code / emoji flag helpers. */
bool        qsvg_flag_code_from_utf8(const char *s, char out_code[8]);
bool        qsvg_extract_country_code(const QSvgAssets *a, const char *text, char out_code[8]);
bool        qsvg_find_asset_path(const char *exe_dir, const char *rel, char *out_path, size_t cap);
bool        qsvg_find_emoji_font_path(const char *exe_dir, char *out_path, size_t cap);

/* Direct inspection and software RGBA rasterization APIs (used by tests & tools). */
int         qsvg_flag_count(const QSvgAssets *a);
bool        qsvg_flag_code_at(const QSvgAssets *a, int index, char out_code[8]);
bool        qsvg_has_flag(const QSvgAssets *a, const char *code);
bool        qsvg_render_flag_rgba(const QSvgAssets *a, const char *code, int w, int h, uint8_t **out_rgba);
bool        qsvg_render_connect_rgba(const QSvgAssets *a, bool connected, int side, uint8_t **out_rgba);
bool        qsvg_render_brand_rgba(const QSvgAssets *a, int side, uint8_t **out_rgba);

/* Cached blur of the scene beneath the compact bottom navigation. */
bool qsvg_draw_glass_globe(cui_ctx *ui,QSvgAssets *a,cui_rect globe,cui_rect clip,float alpha);

#endif
