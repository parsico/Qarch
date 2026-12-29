typedef struct QNavGlass { QSvgAssets *svg; bool dashboard,dark; } QNavGlass;
static void paint_nav_glass(cui_ctx *ui,cui_rect r,void *user) {
    QNavGlass *p=user;
    cui_draw_rect(ui,r,(cui_corners){0},CUI_COLOR_BACKGROUND);
    if(p->dashboard) {
        cui_rect t=cui_get_rect(ui,cui_make_id(ui,"concept-traffic"));
        float side=t.w+18;
        qsvg_draw_glass_globe(ui,p->svg,(cui_rect){t.x-9,t.y+65,side,side},r,p->dark ? .8f : .55f);
    }
    cui_color tint=p->dark ? CUI_RGB(0x141735) : CUI_RGB(0xf5f7ff);
    cui_draw_rect(ui,r,(cui_corners){0},cui_alpha(tint,p->dark ? .76f : .8f));
    cui_draw_line(ui,(cui_vec2){r.x,r.y+.5f},(cui_vec2){r.x+r.w,r.y+.5f},1,cui_alpha(CUI_RGB(0xffffff),p->dark ? .09f : .6f));
}
