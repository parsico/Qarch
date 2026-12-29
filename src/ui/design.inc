/* Compact Qarch design system shared by every workspace and dialog. */
static void draw_fit_text(cui_ctx *,const char *,cui_font,float,float,float,float,cui_color);
typedef struct QSectionIcon { QSvgAssets *svg; int icon; } QSectionIcon;
static void paint_section_icon(cui_ctx *ui,cui_rect r,void *user) {
    QSectionIcon *p=user;
    qsvg_draw_iconsax(ui,p->svg,p->icon,(cui_rect){r.x+5,r.y+5,28,28},cui_color_of(ui,CUI_COLOR_FOREGROUND));
}
static void section_header(cui_ctx *ui,QAppState *st,int icon,const char *title,const char *description) {
    cui_row(ui,.width=CUI_FILL,.height=CUI_PX(56),.gap=12,.align=CUI_ALIGN_CENTER) {
        QSectionIcon p={st->svg,icon};
        cui_canvas(ui,title,CUI_PX(38),CUI_PX(38),paint_section_icon,&p,sizeof(p));
        cui_column(ui,.width=CUI_FILL,.gap=5) {
            cui_text(ui,title,.font=CUI_FONT_MEDIUM,.size=22);
            cui_text(ui,description,.size=12,.color=CUI_COLOR_TEXT_MUTED);
        }
    }
}
static bool compact_tabs(cui_ctx *ui,const char *id,const char *const *items,int count,int *index,const cui_tabs_opts *opts) {
    cui_tabs_opts style=opts ? *opts : (cui_tabs_opts){0};
    style.variant=CUI_TABS_PILL; style.full_width=true; style.icons=NULL;
    return cui_tabs_ex(ui,id,items,count,index,&style);
}
#undef cui_tabs
#define cui_tabs(ui,id,items,n,idx,...) compact_tabs((ui),(id),(items),(n),(idx),CUI__OPTS(cui_tabs_opts,__VA_ARGS__))
/* Footers must wrap within the compact window, including import and backup. */
#undef cui_dialog_footer
#define cui_dialog_footer(ui) cui_row(ui,.width=CUI_FILL,.gap=8,.pad_top=12,.wrap=true,.justify=CUI_JUSTIFY_END,.align=CUI_ALIGN_CENTER)

static void paint_compact_stream(cui_ctx *ui,cui_rect r,const char *app,const char *dest,const char *route,const char *bytes,bool data) {
    if(!data) {
        cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){r.x+12,r.y+9},CUI_COLOR_TEXT_MUTED,"APPLICATION / DESTINATION",-1);
        return;
    }
    cui_draw_rect(ui,(cui_rect){r.x,r.y+2,r.w,r.h-6},(cui_corners){20,20,20,20},CUI_COLOR_SURFACE);
    cui_color tone=q_streq(route,"Direct") ? CUI_COLOR_SUCCESS : q_streq(route,"Block") ? CUI_COLOR_DANGER : CUI_COLOR_ACCENT;
    cui_draw_circle(ui,(cui_vec2){r.x+16,r.y+20},3,tone);
    draw_fit_text(ui,app,CUI_FONT_MEDIUM,13,r.x+28,r.y+12,r.w-100,CUI_COLOR_FOREGROUND);
    cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){r.x+r.w-50,r.y+14},tone,route,-1);
    draw_fit_text(ui,dest,CUI_FONT_BODY,12,r.x+12,r.y+33,r.w-24,CUI_COLOR_TEXT_SECONDARY);
    cui_draw_text(ui,CUI_FONT_BODY,10,(cui_vec2){r.x+12,r.y+52},CUI_COLOR_TEXT_MUTED,bytes,-1);
}

static bool compact_card(cui_ctx *ui,const cui_card_opts *opts) {
    cui_card_opts style=opts ? *opts : (cui_card_opts){0};
    style.pad=16; style.gap=12; style.muted=!style.selected;
    return cui_card_begin(ui,&style);
}
#undef cui_card
#define cui_card(ui,...) CUI__SCOPE(compact_card((ui),CUI__OPTS(cui_card_opts,__VA_ARGS__)),cui_card_end(ui))

typedef struct QRulePaint { const QRouteRule *rule; bool selected; } QRulePaint;
static void paint_rule_card(cui_ctx *ui,cui_rect r,void *data) {
    QRulePaint *p=data; const QRouteRule *rule=p->rule;
    cui_draw_rect_border(ui,(cui_rect){r.x,r.y+2,r.w,r.h-6},(cui_corners){20,20,20,20},p->selected ? CUI_COLOR_ACCENT_SUBTLE : CUI_COLOR_SURFACE_MUTED,p->selected ? CUI_COLOR_ACCENT : CUI_COLOR_BORDER_SUBTLE,1);
    draw_fit_text(ui,rule->name,CUI_FONT_MEDIUM,14,r.x+12,r.y+12,r.w-65,CUI_COLOR_FOREGROUND);
    cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){r.x+r.w-38,r.y+14},rule->enabled ? CUI_COLOR_SUCCESS : CUI_COLOR_TEXT_MUTED,rule->enabled ? "ON" : "OFF",-1);
    draw_fit_text(ui,rule->match_value,CUI_FONT_BODY,12,r.x+12,r.y+35,r.w-24,CUI_COLOR_TEXT_SECONDARY);
    cui_draw_text(ui,CUI_FONT_BODY,11,(cui_vec2){r.x+12,r.y+57},CUI_COLOR_TEXT_MUTED,rule->match_type,-1);
    const char *action=rule->action==QACTION_DIRECT ? "Direct" : rule->action==QACTION_BLOCK ? "Block" : "Proxy";
    cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){r.x+r.w-50,r.y+57},CUI_COLOR_ACCENT,action,-1);
}

/* Reference-style outlined actions, shared by pages, sheets and dialogs. */
static bool qarch_styled_button(cui_ctx *ui,const char *label,const cui_button_opts *opts) {
    cui_button_opts style=opts ? *opts : (cui_button_opts){0};
    if(style.variant==CUI_BUTTON_PRIMARY && cui_get_theme_mode(ui)==CUI_THEME_DARK) {
        style.variant=CUI_BUTTON_OUTLINE;
        style.color=CUI_COLOR_FOREGROUND;
    }
    return cui_button_ex(ui,label,&style);
}
#undef cui_button
#define cui_button(ui,label,...) qarch_styled_button((ui),(label),CUI__OPTS(cui_button_opts,__VA_ARGS__))
