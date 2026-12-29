/* Native implementation of the approved Qarch concept. */
#include "nav_glass.inc"
typedef struct QConceptNav { QSvgAssets *svg; int icon; const char *label; bool selected; float motion; } QConceptNav;
static void paint_concept_nav(cui_ctx *ui,cui_rect r,void *user) {
    QConceptNav *p=user;
    cui_color ink=p->selected ? CUI_COLOR_FOREGROUND : CUI_COLOR_TEXT_MUTED;
    if(r.w>130) {
        qsvg_draw_iconsax(ui,p->svg,p->icon,(cui_rect){r.x+14,r.y+16,22,22},cui_color_of(ui,ink));
        cui_draw_text(ui,CUI_FONT_MEDIUM,14,(cui_vec2){r.x+52,r.y+19},ink,p->label,-1); return;
    }
    /* Center the complete icon, label and underline group vertically. */
    float top=r.y+(r.h-36)*.5f+2;
    cui_draw_rect(ui,(cui_rect){r.x+r.w/2-10,top+34,20,2},(cui_corners){1,1,1,1},cui_alpha(CUI_RGB(0x008aff),p->motion));
    qsvg_draw_iconsax(ui,p->svg,p->icon,(cui_rect){r.x+r.w/2-10,top,20,20},cui_color_of(ui,ink));
    float w=cui_measure_text(ui,CUI_FONT_BODY,10,p->label,-1).width;
    cui_draw_text(ui,CUI_FONT_BODY,10,(cui_vec2){r.x+(r.w-w)/2,top+22},ink,p->label,-1);
}
static void concept_go(QAppState *st,int i) {
    if(i==0) { st->page=QPAGE_DASHBOARD; st->dashboard_details=false; }
    if(i==1) st->page=QPAGE_PROFILES;
    if(i==2) st->page=QPAGE_CONNECTIONS;
    if(i==3 || i==4) { st->page=QPAGE_ROUTING_DNS; st->routing_subtab=i==4 ? 1 : 0; }
    if(i==5 || i==6) { st->page=QPAGE_SETTINGS; st->settings_subtab=i==5 ? 2 : 0; }
    if(i==7) { st->page=QPAGE_LOGS_CORE; if(st->live_config_dirty || !st->live_config_json) qstate_rebuild_live_config(st); }
    st->mobile_drawer=false;
}
static void draw_concept_navigation(cui_ctx *ui,QAppState *st,bool bottom) {
    const char *labels[]={"Connect","Profiles","Activity","Network","Settings"};
    int icons[]={0,1,2,3,6},dest[]={0,1,2,3,6};
    cui_box(ui,.dir=CUI_STACK,.width=bottom ? CUI_FILL : CUI_PX(88),.height=bottom ? CUI_PX(52) : CUI_FILL) {
        if(bottom) {
            QNavGlass glass={st->svg,st->page==QPAGE_DASHBOARD && !st->dashboard_details,st->theme_idx==0};
            cui_canvas(ui,"bottom-glass",CUI_FILL,CUI_FILL,paint_nav_glass,&glass,sizeof(glass));
        }
    cui_box(ui,.dir=bottom ? CUI_ROW : CUI_COLUMN,.width=CUI_FILL,.height=CUI_FILL,.pad=4,.gap=4,.align=CUI_ALIGN_CENTER) {
        if(!bottom) cui_box(ui,.height=CUI_PX(20)) {}
        for(int i=0;i<5;i++) {
            bool selected=i==0 ? st->page==QPAGE_DASHBOARD : i==1 ? st->page==QPAGE_PROFILES : i==2 ? (st->page==QPAGE_CONNECTIONS || st->page==QPAGE_LOGS_CORE) : i==3 ? (st->page==QPAGE_ROUTING_DNS || (st->page==QPAGE_SETTINGS && st->settings_subtab==2)) : (st->page==QPAGE_SETTINGS && st->settings_subtab!=2);
            cui_push_id_int(ui,100+i);
            QConceptNav p={st->svg,icons[i],labels[i],selected,0};
            p.motion=cui_animate(ui,cui_make_id(ui,"nav-motion"),selected ? 1.f : 0.f);
            if(cui_canvas(ui,"concept-nav",bottom ? CUI_GROW(1) : CUI_FILL,CUI_PX(bottom ? 44 : 52),paint_concept_nav,&p,sizeof(p)).clicked) concept_go(st,dest[i]);
            cui_tooltip(ui,p.label); cui_pop_id(ui);
        }
        if(!bottom) {
            cui_spacer(ui);
            if(cui_canvas(ui,"concept-theme",CUI_FILL,CUI_PX(40),paint_theme_toggle,NULL,0).clicked) {
                st->theme_idx=1-st->theme_idx; st->data.settings.theme_mode=st->theme_idx;
                cui_set_theme(ui,st->theme_idx==0 ? CUI_THEME_DARK : CUI_THEME_LIGHT); mark_dirty(st);
            }
        }
    }
    }
}
typedef struct QConceptHero {
    QSvgAssets *svg; bool connected,busy,mobile; float motion,hover,phase;
    char server[256],protocol[64],country[8],ping[32],session[24],address[256];
} QConceptHero;
static float concept_hero_top(cui_rect r) { return fmaxf(0,(r.h-350)*.5f); }
static void paint_concept_hero(cui_ctx *ui,cui_rect r,void *user) {
    QConceptHero *p=user; float top=r.y+concept_hero_top(r),cx=r.x+r.w/2;
    bool dark=cui_get_theme_mode(ui)==CUI_THEME_DARK;
    qsvg_draw_scene(ui,p->svg,false,(cui_rect){r.x-10,top+20,r.w+20,(r.w+20)*.515f},dark ? .045f : .08f);
    session_label(ui,r,p->busy ? "Establishing connection" : "Connection time",top+5,14,CUI_COLOR_TEXT_SECONDARY);
    session_label(ui,r,p->session,top+35,46,CUI_COLOR_FOREGROUND);
    session_label(ui,r,p->address,top+94,12,CUI_COLOR_TEXT_MUTED);
    float m=fmaxf(0,fminf(1,p->motion));
    cui_color neutral=dark ? CUI_RGB(0xf7f8ff) : CUI_RGB(0x252b48);
    cui_color accent=cui_mix(neutral,CUI_RGB(0x008aff),m);
    cui_vec2 c={cx,top+191}; float rad=72,breath=.5f+.5f*sinf(p->phase);
    if(p->connected) {
        cui_draw_circle(ui,c,rad+13,cui_alpha(CUI_RGB(0x008aff),.025f+.018f*breath));
        cui_draw_arc(ui,c,rad+8+3*breath,0,6.2831853f,1,cui_alpha(accent,.08f+.06f*breath));
    }
    cui_draw_circle(ui,c,rad-2,cui_alpha(cui_color_of(ui,CUI_COLOR_SURFACE),p->hover*.35f));
    cui_draw_arc(ui,c,rad,0,6.2831853f,2.5f+p->hover,accent);
    if(p->busy) {
        cui_draw_arc(ui,c,rad+8,p->phase,p->phase+1.65f,2,CUI_RGB(0x008aff));
        cui_draw_arc(ui,c,rad+8,p->phase+3.14159f,p->phase+3.85f,1,CUI_COLOR_TEXT_SECONDARY);
    }
    cui_draw_arc(ui,c,17,-1.02f,4.16f,2.8f,accent);
    cui_draw_line(ui,(cui_vec2){cx,c.y-22},(cui_vec2){cx,c.y-4},3,accent);
    float w=r.w; cui_rect card={r.x,top+283,w,67};
    cui_draw_rect(ui,card,(cui_corners){23,23,23,23},CUI_COLOR_SURFACE);
    cui_draw_circle(ui,(cui_vec2){card.x+35,card.y+33.5f},22,CUI_COLOR_SURFACE_RAISED);
    if(p->country[0]) qsvg_draw_flag(ui,p->svg,p->country,(cui_rect){card.x+19,card.y+17,32,32},16,1);
    else qsvg_draw_iconsax(ui,p->svg,4,(cui_rect){card.x+23,card.y+21,24,24},cui_color_of(ui,CUI_COLOR_TEXT_SECONDARY));
    draw_fit_text(ui,p->server,CUI_FONT_MEDIUM,16,card.x+68,card.y+13,w-120,CUI_COLOR_FOREGROUND);
    draw_fit_text(ui,p->protocol,CUI_FONT_BODY,12,card.x+68,card.y+38,w-194,CUI_COLOR_TEXT_MUTED);
    if(p->ping[0]) draw_fit_text(ui,p->ping,CUI_FONT_BODY,11,card.x+w-110,card.y+39,54,CUI_COLOR_TEXT_SECONDARY);
    cui_draw_circle(ui,(cui_vec2){card.x+w-30,card.y+33.5f},17,CUI_COLOR_SURFACE_RAISED);
    cui_draw_icon(ui,CUI_ICON_CHEVRON_RIGHT,(cui_rect){card.x+w-38,card.y+25,16,16},16,CUI_COLOR_FOREGROUND);
}
typedef struct QConceptTraffic { char down[48],up[48],session[24]; QSvgAssets *svg; bool mobile; } QConceptTraffic;
static void paint_concept_traffic(cui_ctx *ui,cui_rect r,void *user) {
    QConceptTraffic *p=user; float half=r.w/2;
    const char *labels[]={"Download","Upload"},*values[]={p->down,p->up};
    for(int i=0;i<2;i++) {
        float x=r.x+i*half;
        cui_draw_icon(ui,i ? CUI_ICON_ARROW_UP : CUI_ICON_ARROW_DOWN,(cui_rect){x+7,r.y+18,18,18},17,CUI_COLOR_FOREGROUND);
        cui_draw_text(ui,CUI_FONT_BODY,12,(cui_vec2){x+34,r.y+4},CUI_COLOR_TEXT_SECONDARY,labels[i],-1);
        draw_fit_text(ui,values[i],CUI_FONT_MEDIUM,23,x+34,r.y+24,half-42,CUI_COLOR_FOREGROUND);
    }
    cui_draw_line(ui,(cui_vec2){r.x+half,r.y+5},(cui_vec2){r.x+half,r.y+47},1,CUI_COLOR_BORDER_STRONG);
    float side=r.w+18;
    qsvg_draw_scene(ui,p->svg,true,(cui_rect){r.x-9,r.y+65,side,side},cui_get_theme_mode(ui)==CUI_THEME_DARK ? 1 : .8f);
}
typedef struct QConceptMode { const char *label; bool on; float progress; QSvgAssets *svg; int icon; } QConceptMode;
static void paint_concept_mode(cui_ctx *ui,cui_rect r,void *user) {
    QConceptMode *p=user;
    cui_draw_rect_border(ui,r,(cui_corners){17,17,17,17},p->on ? CUI_COLOR_ACCENT_SUBTLE : CUI_TRANSPARENT,p->on ? CUI_COLOR_ACCENT : CUI_COLOR_BORDER,1);
    qsvg_draw_iconsax(ui,p->svg,p->icon,(cui_rect){r.x+12,r.y+(r.h-18)*.5f,18,18},p->on ? CUI_RGB(0x008aff) : cui_color_of(ui,CUI_COLOR_TEXT_SECONDARY));
    draw_fit_text(ui,p->label,CUI_FONT_MEDIUM,11,r.x+38,r.y+(r.h-14)*.5f,r.w-83,p->on ? CUI_COLOR_FOREGROUND : CUI_COLOR_TEXT_SECONDARY);
    cui_rect track={r.x+r.w-40,r.y+(r.h-16)*.5f,28,16};
    cui_draw_rect(ui,track,(cui_corners){8,8,8,8},p->on ? CUI_RGB(0x008aff) : CUI_COLOR_SURFACE_RAISED);
    cui_draw_circle(ui,(cui_vec2){track.x+8+12*p->progress,track.y+8},5,p->on ? CUI_RGB(0xffffff) : CUI_COLOR_TEXT_MUTED);
}
static void page_dashboard(cui_ctx *ui,QAppState *st) {
    if(st->dashboard_details) {
        if(cui_button(ui,"Back to overview",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST)) st->dashboard_details=false;
        page_dashboard_legacy(ui,st); return;
    }
    const QProfile *active=find_active_profile(st); bool mobile=st->data.settings.mobile_layout;
    cui_row(ui,.width=CUI_FILL,.height=CUI_PX(40),.align=CUI_ALIGN_CENTER,.gap=10) {
        ui_draw_brand_svg(ui,st,"connection-brand",28);
        cui_text(ui,"Qarch",.font=CUI_FONT_MEDIUM,.size=18);
        cui_spacer(ui);
        if(cui_button(ui,"Import",.icon=CUI_ICON_PLUS,.variant=CUI_BUTTON_OUTLINE,.size=CUI_SIZE_SM)) { st->import_buf[0]=0; st->import_dlg_open=true; }
    }
    QConceptHero hero={0}; hero.svg=st->svg; hero.mobile=mobile; hero.connected=st->connected; hero.busy=st->busy;
    hero.motion=cui_animate(ui,cui_make_id(ui,"connection-motion"),st->connected ? 1.f : 0.f);
    cui_rect hr=cui_get_rect(ui,cui_make_id(ui,"concept-hero"));
    cui_vec2 mouse=cui_mouse_pos(ui);
    hero.hover=cui_animate(ui,cui_make_id(ui,"connection-hover"),hypotf(mouse.x-hr.x-hr.w/2,mouse.y-hr.y-concept_hero_top(hr)-191)<72 ? 1.f : 0.f);
    if(st->busy || st->connected) {
        if(cui_theme_get(ui)->motion>0) {
            hero.phase=(float)fmod(cui_time(ui)*(st->busy ? 2.4 : 1.05),6.2831853);
            cui_request_wakeup(ui,1.f/30);
        } else cui_request_wakeup(ui,1);
    }
    unsigned sec=st->connected && st->session_start_time>0 ? (unsigned)fmax(0,dash_clock()-st->session_start_time) : 0;
    snprintf(hero.session,sizeof(hero.session),"%02u:%02u:%02u",sec/3600,(sec/60)%60,sec%60);
    q_strlcpy(hero.address,st->connected && st->geo_exit.valid ? st->geo_exit.ip : (st->connected ? "Connected" : "Not connected"),sizeof(hero.address));
    q_strlcpy(hero.server,active ? active->name : "Choose a server",sizeof(hero.server));
    q_strlcpy(hero.protocol,active ? qproto_short(active->proto) : "Add your first profile",sizeof(hero.protocol));
    if(active) { qsvg_extract_country_code(st->svg,active->exit_country[0] ? active->exit_country : active->name,hero.country); if(active->latency_ms>0) snprintf(hero.ping,sizeof(hero.ping),"%d ms",active->latency_ms); }
    cui_canvas_result c=cui_canvas(ui,"concept-hero",CUI_FILL,CUI_FILL,paint_concept_hero,&hero,sizeof(hero));
    server_context(ui,st,active,"concept-server-context");
    if(c.clicked && !st->busy) {
        float y=c.mouse.y-concept_hero_top(c.rect);
        if(y>=283 && y<=350) st->page=QPAGE_PROFILES;
        else if(hypotf(c.mouse.x-c.rect.w/2,y-191)<72) {
            if(active || st->connected) trigger_connect(st,st->connected ? NULL : active->id);
            else st->page=QPAGE_PROFILES;
        }
    }
    cui_row(ui,.width=CUI_FILL,.height=CUI_PX(36),.gap=6,.justify=CUI_JUSTIFY_CENTER,.align=CUI_ALIGN_CENTER) {
        for(int i=0;i<2;i++) {
            QConnMode wanted=i ? QMODE_TUN : QMODE_PROXY;
            QConceptMode t={i ? "TUN Mode" : "System Proxy",st->data.settings.conn_mode==wanted,0,st->svg,i ? 3 : 4};
            t.progress=cui_animate(ui,cui_make_id(ui,i ? "concept-tun" : "concept-proxy"),t.on ? 1.f : 0.f);
            if(cui_canvas(ui,i ? "concept-tun-toggle" : "concept-proxy-toggle",CUI_GROW(1),CUI_PX(36),paint_concept_mode,&t,sizeof(t)).clicked && !st->busy) {
                if(st->connected && t.on) trigger_connect(st,NULL);
                else { switch_conn_mode(st,wanted); if(!st->connected && active && !st->busy) trigger_connect(st,active->id); }
            }
        }
    }
    QConceptTraffic traffic={0}; traffic.svg=st->svg; traffic.mobile=mobile;
    bool live=st->connected || st->local_proxy_active;
    q_format_speed(live ? (int64_t)st->cur_dl_bps : 0,traffic.down,sizeof(traffic.down));
    q_format_speed(live ? (int64_t)st->cur_ul_bps : 0,traffic.up,sizeof(traffic.up));
    cui_canvas(ui,"concept-traffic",CUI_FILL,CUI_PX(172),paint_concept_traffic,&traffic,sizeof(traffic));
}

static void draw_concept_more(cui_ctx *ui,QAppState *st) {
    cui_scroll(ui,.id="more-navigation",.width=CUI_FILL,.height=CUI_FILL,.gap=4) {
        const char *labels[]={"Overview","Profiles","Connections","Routing","DNS","Hotspot","Settings","Logs"};
        int icons[]={0,1,2,3,4,5,6,1};
        for(int i=0;i<8;i++) {
            QConceptNav p={st->svg,icons[i],labels[i],false};
            cui_push_id_int(ui,200+i);
            if(cui_canvas(ui,"more-nav",CUI_FILL,CUI_PX(54),paint_concept_nav,&p,sizeof(p)).clicked) concept_go(st,i);
            cui_pop_id(ui);
        }
        if(cui_button(ui,st->theme_idx==0 ? "Use light theme" : "Use dark theme",.variant=CUI_BUTTON_GHOST)) { st->theme_idx=1-st->theme_idx; st->data.settings.theme_mode=st->theme_idx; cui_set_theme(ui,st->theme_idx==0 ? CUI_THEME_DARK : CUI_THEME_LIGHT); mark_dirty(st); }
    }
}

/* Shared workspace tabs keep desktop and compact navigation identical. */
static void concept_workspace_tabs(cui_ctx *ui,QAppState *st) {
    bool activity=st->page==QPAGE_CONNECTIONS || st->page==QPAGE_LOGS_CORE;
    bool network=st->page==QPAGE_ROUTING_DNS || (st->page==QPAGE_SETTINGS && st->settings_subtab==2);
    if(!activity && !network) return;
    cui_column(ui,.width=CUI_FILL,.pad_x=16,.pad_top=12,.gap=12) {
        section_header(ui,st,activity ? 2 : 3,activity ? "Activity" : "Network",activity ? "Every connection. One clear view." : "Protection, routing and sharing.");
        if(activity) {
            const char *tabs[]={"Connections","Logs & core"}; int tab=st->page==QPAGE_LOGS_CORE;
            if(cui_tabs(ui,"activity-workspace",tabs,2,&tab,.variant=CUI_TABS_PILL)) concept_go(st,tab ? 7 : 2);
        } else {
            const char *tabs[]={"Routing & DNS","Hotspot"}; int tab=st->page==QPAGE_SETTINGS;
            if(cui_tabs(ui,"network-workspace",tabs,2,&tab,.variant=CUI_TABS_PILL)) concept_go(st,tab ? 5 : 3);
        }
    }
}
