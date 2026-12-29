/* Location rows: body toggles connection; flag toggles multiselection. */
static void paint_profile_row(cui_ctx *ui,cui_rect r,void *user) {
    QProfileRowPaint *p=user;
    cui_rect card={r.x,r.y+3,r.w,r.h-6};
    cui_draw_rect(ui,card,(cui_corners){22,22,22,22},p->hover ? CUI_COLOR_SURFACE_MUTED : CUI_COLOR_SURFACE);
    cui_vec2 fc={r.x+27,r.y+38};
    cui_draw_circle(ui,fc,21,p->checked || p->connected ? CUI_COLOR_ACCENT : CUI_COLOR_SURFACE_RAISED);
    cui_draw_circle(ui,fc,18,CUI_COLOR_SURFACE);
    if(p->country[0]) qsvg_draw_flag(ui,p->svg,p->country,(cui_rect){fc.x-15,fc.y-15,30,30},15,1);
    else qsvg_draw_iconsax(ui,p->svg,4,(cui_rect){fc.x-11,fc.y-11,22,22},cui_color_of(ui,CUI_COLOR_TEXT_SECONDARY));
    if(p->checked) {
        cui_draw_circle(ui,(cui_vec2){fc.x+13,fc.y+13},7,CUI_COLOR_ACCENT);
        cui_draw_icon(ui,CUI_ICON_CHECK,(cui_rect){fc.x+8,fc.y+8,10,10},10,CUI_RGB(0xffffff));
    }
    draw_fit_text(ui,p->name,CUI_FONT_MEDIUM,15,r.x+58,r.y+16,r.w-106,CUI_COLOR_FOREGROUND);
    char meta[64];
    snprintf(meta,sizeof(meta),"%s%s",qproto_short(p->proto),p->connected ? "  /  Connected" : "");
    draw_fit_text(ui,meta,CUI_FONT_BODY,11,r.x+58,r.y+44,r.w-186,p->connected ? CUI_COLOR_ACCENT : CUI_COLOR_TEXT_MUTED);
    char ping[32];
    if(p->latency_ms>0) snprintf(ping,sizeof(ping),"%d ms",p->latency_ms);
    else snprintf(ping,sizeof(ping),"%s",p->latency_ms<0 ? "Unavailable" : "Not tested");
    bool dark=cui_get_theme_mode(ui)==CUI_THEME_DARK;
    cui_color green=dark ? CUI_RGB(0x4ade80) : CUI_RGB(0x15803d);
    cui_color yellow=dark ? CUI_RGB(0xfacc15) : CUI_RGB(0xa16207);
    cui_color red=dark ? CUI_RGB(0xfb7185) : CUI_RGB(0xdc2626);
    cui_color tone=p->latency_ms<0 ? red : p->latency_ms==0 ? CUI_COLOR_TEXT_MUTED : p->latency_ms<500 ? green : p->latency_ms<1000 ? yellow : red;
    float pw=cui_measure_text(ui,CUI_FONT_MEDIUM,13,ping,-1).width;
    float px=r.x+r.w-18-pw,base=r.y+57;
    int bars=p->latency_ms>0 ? (p->latency_ms<500 ? 3 : p->latency_ms<1000 ? 2 : 1) : 0;
    for(int i=0;i<3;i++) {
        float h=4+i*3;
        cui_draw_rect(ui,(cui_rect){px-19+i*5,base-h,3,h},(cui_corners){1,1,1,1},i<bars ? tone : cui_alpha(cui_color_of(ui,CUI_COLOR_TEXT_MUTED),.3f));
    }
    cui_draw_text(ui,CUI_FONT_MEDIUM,13,(cui_vec2){px,r.y+44},tone,ping,-1);
    cui_draw_icon(ui,CUI_ICON_ELLIPSIS,(cui_rect){r.x+r.w-36,r.y+11,24,24},20,CUI_COLOR_TEXT_SECONDARY);
}
