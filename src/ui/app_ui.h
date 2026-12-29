#ifndef QARCH_APP_UI_H
#define QARCH_APP_UI_H

#include "ui/app_state.h"

/* Apply Qarch Theme accent palette over active CUI theme (0..11). */
void qarch_apply_brand_theme_accent(cui_ctx *ui, int accent_idx);
void qarch_apply_brand_theme(cui_ctx *ui);

/* Render one complete frame of Qarch Desktop inside cui_begin_frame/cui_end_frame. */
void qarch_ui_frame(cui_ctx *ui, QAppState *st);

#endif
