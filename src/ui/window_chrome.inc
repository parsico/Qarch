/* Client-drawn window controls. Native hit testing handles the drag area. */
static void paint_window_control(cui_ctx *ui,cui_rect r,void *user) {
    bool close=*(bool *)user;
    cui_vec2 m=cui_mouse_pos(ui);
    if(m.x>=r.x && m.x<r.x+r.w && m.y>=r.y && m.y<r.y+r.h)
        cui_draw_rect(ui,r,(cui_corners){8,8,8,8},close ? cui_alpha(CUI_RGB(0xf05268),.22f) : CUI_COLOR_SURFACE_RAISED);
    float x=r.x+r.w/2,y=r.y+r.h/2;
    cui_color ink=CUI_COLOR_TEXT_SECONDARY;
    cui_draw_line(ui,(cui_vec2){x-4,y+(close ? -4 : 0)},(cui_vec2){x+4,y+(close ? 4 : 0)},1.4f,ink);
    if(close) cui_draw_line(ui,(cui_vec2){x-4,y+4},(cui_vec2){x+4,y-4},1.4f,ink);
}
static void draw_window_chrome(cui_ctx *ui,QAppState *st) {
    cui_row(ui,.width=CUI_FILL,.height=CUI_PX(30),.pad_x=8,.gap=4,.align=CUI_ALIGN_CENTER) {
        cui_spacer(ui);
        for(int i=0;i<2;i++) {
            bool close=i==1;
            if(cui_canvas(ui,close ? "window-close" : "window-minimize",CUI_PX(32),CUI_PX(26),paint_window_control,&close,sizeof(close)).clicked && st->window_action)
                st->window_action(st,close);
            cui_tooltip(ui,close ? "Close" : "Minimize");
        }
    }
}
