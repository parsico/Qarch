#include "ui/app_ui.h"
#include "core/link_parser.h"
#include "ui/app_state.h"
#include "sys/win_sys.h"
#include "util/str_util.h"
#include "cui_internal.h"
#include <cui/cui_render.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int failed;
static int window_minimize_count,window_close_count;
static void test_window_action(QAppState *st,bool close) {
    (void)st; if(close) window_close_count++; else window_minimize_count++;
}
#define CHECK(v,msg) do { if(!(v)) { fprintf(stderr,"FAIL: %s\n",msg); failed++; } } while(0)
static void frames(cui_ctx *ui,QAppState *st,int n) {
    for(int i=0;i<n;i++) { cui_begin_frame(ui,1.0f/60); qarch_ui_frame(ui,st); cui_end_frame(ui); }
}
static void click(cui_ctx *ui,QAppState *st,float x,float y,cui_mouse_button button) {
    cui_input_mouse_move(ui,x,y); frames(ui,st,2);

    cui_input_mouse_button(ui,button,true); frames(ui,st,1);
    cui_input_mouse_button(ui,button,false); frames(ui,st,18);
}
static void key(cui_ctx *ui,QAppState *st,cui_key k,int mods) {
    cui_input_key(ui,k,true,mods); frames(ui,st,1);
    cui_input_key(ui,k,false,0); cui_input_key(ui,CUI_KEY_NONE,false,0); frames(ui,st,18);
}
static cui_rect row_rect(cui_ctx *ui,const char *id) {
    cui_push_id(ui,id); cui_rect r=cui_get_rect(ui,cui_make_id(ui,"server-row")); cui_pop_id(ui); return r;
}
static int open_popups(cui_ctx *ui) {
    int n=0; for(int i=0;i<ui->popup_count;i++) n+=ui->popups[i].open ? 1 : 0; return n;
}
static bool click_text(cui_ctx *ui,QAppState *st,const char *text) {
    for(int i=ui->node_count-1;i>=0;i--) {
        cui_node *n=&ui->nodes[i];
        if(n->text && strcmp(n->text,text)==0) { cui_rect r=n->rect; click(ui,st,r.x+r.w/2,r.y+r.h/2,CUI_MOUSE_LEFT); return true; }
    }
    return false;
}
static int render_settings_previews(const char *dir,int only) {
    qsys_ensure_dir(dir);
    for(int page=0;page<40;page++) {
        if(only>=0 && page!=only) continue;
        cui_sw_renderer *sw=cui_sw_create();
        cui_ctx *ui=cui_create(&(cui_ctx_desc){.theme=CUI_THEME_DARK,.renderer=cui_sw_iface(sw)});
        QAppState *st=calloc(1,sizeof(*st)); qstate_init(st,""); qstate_populate_smoke_demo(st);
        st->svg=qsvg_init(QARCH_SOURCE_DIR);
        st->page=page==0 || page>=6 ? QPAGE_DASHBOARD : QPAGE_SETTINGS;
        st->dashboard_tab=page==7 ? 1 : page==8 ? 2 : 0;
        if(page==6 || page==37) st->connected=false;
        if(page==38) { st->connected=false; st->busy=true; }
        bool mobile=true;
        int w=420,h=760;
        st->data.settings.mobile_layout=mobile;
        st->dashboard_details=false;
        if(page==9 || page==36 || page==39) st->page=QPAGE_PROFILES;
        if(page==9 || page==39) {
            int sample=0; int latencies[]={158,650,1200};
            const char *gid=st->data.groups[st->selected_group_idx].id;
            for(int i=0;i<st->data.profile_count;i++) if(q_streq(st->data.profiles[i].group_id,gid)) {
                st->data.profiles[i].latency_ms=latencies[sample%3];
                if(sample==1) qstate_set_selected(st,st->data.profiles[i].id,true);
                sample++;
            }
        }
        if(page==36) st->profile_search_open=true;
        if(page==10) st->page=QPAGE_SETTINGS;
        if(page==11) st->page=QPAGE_CONNECTIONS;
        if(page>=12 && page<=14) { st->page=QPAGE_ROUTING_DNS; st->routing_subtab=page-12; }
        if(page>=15 && page<=17) { st->page=QPAGE_LOGS_CORE; st->logs_subtab=page-15; }
        if(page>=18 && page<=25) {
            st->page=QPAGE_PROFILES;
            st->import_dlg_open=page==18; st->profile_dlg_open=page==19;
            st->sub_mgr_open=page==20; st->group_dlg_open=page==21;
            st->profile_tools_open=page==22; st->backup_dlg_open=page==23;
            st->ai_custom_dlg_open=page==24; st->cfg_view_open=page==25;
        }
        if(page>=30 && page<=36) {
            st->page=QPAGE_PROFILES;
            if(page==30) qstate_open_qr(st,"Share server","https://qarch.example/server");
            st->push_dlg_open=page==31 || page==32; st->push_dlg_tab=page==32;
            st->rule_dlg_open=page==33; st->move_dlg_open=page==34;
            st->profile_tools_open=page==35;
        }
        /* Preview uses the same bundled Inter/Geist roles as the application. */
        cui_font persian=cui_font_load_file(ui,QARCH_SOURCE_DIR "/assets/fonts/YekanBakh-Regular.ttf");
        if(persian>=0) { cui_font_add_fallback(ui,CUI_FONT_BODY,persian); cui_font_add_fallback(ui,CUI_FONT_MEDIUM,persian); }
        st->settings_subtab=page>0 && page<6 ? page-1 : 0;
        if(page==26 || page==27) { st->page=QPAGE_SETTINGS; st->settings_subtab=page==26 ? 0 : 4; }
        if(page==28) { st->page=QPAGE_ROUTING_DNS; st->routing_subtab=0; }
        if(page==29) { st->page=QPAGE_SETTINGS; st->settings_subtab=2; }
        st->theme_idx=page==7 || page==26 || page==37 || page==39; st->data.settings.theme_mode=st->theme_idx;
        if(st->theme_idx) cui_set_theme(ui,CUI_THEME_LIGHT);
        cui_set_viewport(ui,w,h,1);
        if(page==6 || page==37) qstate_push_toast(st,CUI_TONE_SUCCESS,"Share link copied","Copied to clipboard.");
        frames(ui,st,45);
        if(page==6 || page==37) {
            cui_rect toast=cui_get_rect(ui,0x70A57u);
            CHECK(fabsf(toast.x+toast.w/2-w/2.f)<1,"toast is horizontally centered");
            CHECK(fabsf(toast.y+toast.h-(h-64))<1,"toast clears the bottom navigation by 12px");
        }
        if(page>=27 && page<=29) { cui_scroll_to(ui,"main-scroll",100000); frames(ui,st,45); }
        if(page==35) {
            cui_push_id_int(ui,(int)(cui_make_id(ui,"Profile tools") ^ 0xD1A106u));
            cui_scroll_to(ui,"profile-tools-scroll",100000); cui_pop_id(ui); frames(ui,st,45);
        }
        const cui_draw_data *dd=cui_get_draw_data(ui);
        unsigned char *pixels=malloc((size_t)w*h*4);
        cui_sw_render(sw,dd,pixels,w,h,w*4,CUI_SW_RGBA);
        char path[1024]; snprintf(path,sizeof(path),"%s/view-%d.png",dir,page);
        bool ok=cui_write_png(path,pixels,w,h,w*4);
        free(pixels);
        qsvg_shutdown(st->svg,ui); st->svg=NULL; qstate_free(st); free(st); cui_destroy(ui); cui_sw_destroy(sw);
        if(!ok) return 1;
    }
    return failed ? 1 : 0;
}
int main(int argc,char **argv) {
    if(argc>=3 && strcmp(argv[1],"--preview")==0) return render_settings_previews(argv[2],argc>3 ? atoi(argv[3]) : -1);

    char *saved_clip=qsys_get_clipboard_utf8();
    cui_ctx *ui=cui_create(&(cui_ctx_desc){.theme=CUI_THEME_DARK});
    QAppState *st=calloc(1,sizeof(*st));
    CHECK(ui && st,"create headless UI"); if(!ui || !st) return 1;
    qstate_init(st,""); qstate_populate_smoke_demo(st); st->page=QPAGE_PROFILES;
    st->connected=false; st->local_proxy_active=false; st->sys_proxy_active=false;
    cui_set_viewport(ui,1022,574,1); frames(ui,st,24);
    const QGroup *g=&st->data.groups[st->selected_group_idx];
    char ids[2][48]={{0}}; int n=0;
    for(int i=0;i<st->data.profile_count && n<2;i++) if(q_streq(st->data.profiles[i].group_id,g->id)) q_strlcpy(ids[n++],st->data.profiles[i].id,48);
    CHECK(n==2,"fixture has visible servers");
    CHECK(!st->profile_search_open,"profile search starts collapsed");
    cui_push_id(ui,"profile-search-toggle");
    cui_id search_toggle=cui__hash_str(CUI_ICON_SEARCH,cui_make_id(ui,"Search servers"));
    cui_pop_id(ui);
    cui_rect sr=cui_get_rect(ui,search_toggle);
    CHECK(sr.w>0,"search icon is available");
    click(ui,st,sr.x+sr.w/2,sr.y+sr.h/2,CUI_MOUSE_LEFT);
    CHECK(st->profile_search_open,"search icon opens field");
    q_strlcpy(st->profile_search,"no-such-server",sizeof(st->profile_search)); frames(ui,st,2);
    click(ui,st,sr.x+sr.w/2,sr.y+sr.h/2,CUI_MOUSE_LEFT);
    CHECK(!st->profile_search_open && !st->profile_search[0],"closing search clears filter");
    cui_rect first=row_rect(ui,ids[0]),second=row_rect(ui,ids[1]);
    CHECK(first.w>300 && first.h==76,"stable full-width row bounds");
    click(ui,st,second.x+100,second.y+25,CUI_MOUSE_LEFT);
    CHECK(q_streq(st->selected_profile_id,ids[1]),"single click selects exact row");
    CHECK(st->connected && q_streq(st->data.settings.active_profile_id,ids[1]),"single click connects exact server");
    click(ui,st,second.x+100,second.y+25,CUI_MOUSE_LEFT);
    CHECK(!st->connected,"clicking connected row disconnects");
    click(ui,st,first.x+100,first.y+25,CUI_MOUSE_LEFT);
    click(ui,st,second.x+100,second.y+25,CUI_MOUSE_LEFT);
    CHECK(st->connected && q_streq(st->data.settings.active_profile_id,ids[1]),"clicking another row switches server");
    st->busy=true; click(ui,st,second.x+100,second.y+25,CUI_MOUSE_LEFT);
    CHECK(st->connected,"busy row ignores connection clicks");
    st->busy=false; click(ui,st,second.x+100,second.y+25,CUI_MOUSE_LEFT);
    click(ui,st,second.x+23,second.y+29,CUI_MOUSE_LEFT);
    CHECK(st->sel_count==1,"flag selects one server");
    CHECK(!st->connected,"flag selection does not connect");
    key(ui,st,CUI_KEY_C,CUI_MOD_PRIMARY);
    char *copied=qsys_get_clipboard_utf8();
    CHECK(copied && strstr(copied,"://"),"Ctrl C copies a real share link");
    free(copied);
    int before=st->data.profile_count;
    key(ui,st,CUI_KEY_V,CUI_MOD_PRIMARY);
    CHECK(st->data.profile_count==before+1,"Ctrl V imports copied server");
    CHECK(st->sel_count==0,"paste clears stale multiselection");
    second=row_rect(ui,ids[1]);
    click(ui,st,second.x+100,second.y+25,CUI_MOUSE_RIGHT);
    CHECK(q_streq(st->selected_profile_id,ids[1]),"right click selects target row");
    CHECK(open_popups(ui)==1,"right click opens one context menu");
    for(int i=0;i<ui->popup_count;i++) if(ui->popups[i].open) {
        cui_rect r=cui_get_rect(ui,ui->popups[i].id);
        CHECK(r.w<310 && r.w>150,"context menu does not inherit full row width");
        CHECK(r.x>=0 && r.y>=0 && r.x+r.w<=1023 && r.y+r.h<=575,"context menu fits small viewport");
    }
    CHECK(click_text(ui,st,"Copy link"),"context copy action exists");
    copied=qsys_get_clipboard_utf8();
    char *expected=qprofile_export_link(qappdata_find_profile(&st->data,ids[1]));
    if(!copied || !expected || strcmp(copied,expected)!=0) fprintf(stderr,"COPY actual=%s expected=%s selected=%s\n",copied ? copied : "NULL",expected ? expected : "NULL",st->selected_profile_id);
    CHECK(copied && expected && strcmp(copied,expected)==0,"right click copy exports the clicked server");
    free(copied); free(expected);
    CHECK(open_popups(ui)==0,"menu closes after copy");
    frames(ui,st,60);
    second=row_rect(ui,ids[1]);
    click(ui,st,second.x+second.w-22,second.y+29,CUI_MOUSE_LEFT);
    CHECK(open_popups(ui)==1,"ellipsis opens actions");
    CHECK(click_text(ui,st,"Edit"),"edit action is reachable");
    CHECK(st->profile_dlg_open,"edit opens the server editor");
    st->profile_dlg_open=false; frames(ui,st,24);
    int count=st->data.profile_count;
    key(ui,st,CUI_KEY_DELETE,0);
    CHECK(st->profile_delete_open && st->data.profile_count==count,"Delete asks before changing profiles");
    CHECK(click_text(ui,st,"Cancel"),"delete dialog has cancel");
    CHECK(!st->profile_delete_open && st->data.profile_count==count,"cancel preserves profiles");
    key(ui,st,CUI_KEY_A,CUI_MOD_PRIMARY);
    CHECK(st->sel_count>=5,"Ctrl A selects visible group");
    key(ui,st,CUI_KEY_ESCAPE,0); CHECK(st->sel_count==0,"Escape clears selection");
    int total=st->data.profile_count;
    key(ui,st,CUI_KEY_DELETE,0);
    CHECK(st->profile_delete_open,"delete confirmation can be reopened");
    CHECK(click_text(ui,st,"Delete"),"confirmed delete is reachable");
    CHECK(st->data.profile_count==total-1,"confirmed deletion removes exactly one profile");
    frames(ui,st,24);
    st->page=QPAGE_DASHBOARD;
    cui_set_viewport(ui,420,760,1); frames(ui,st,24);
    CHECK(st->data.group_count>1,"dashboard fixture has multiple groups");
    CHECK(cui_get_rect(ui,cui_make_id(ui,"concept-hero")).h>=350,"overview shows central connection control");
    /* Let the preceding deletion toast expire before clicking the footer beneath it. */
    cui_input_mouse_move(ui,0,0); frames(ui,st,300);
    cui_rect power=cui_get_rect(ui,cui_make_id(ui,"concept-hero"));
    float power_y=power.y+fmaxf(0,(power.h-350)*.5f)+191;
    bool was_connected=st->connected; st->busy=true; frames(ui,st,2);
    click(ui,st,power.x+power.w/2,power_y,CUI_MOUSE_LEFT);
    CHECK(st->connected==was_connected,"busy power control ignores clicks");
    st->busy=false; frames(ui,st,2);
    click(ui,st,power.x+power.w/2,power_y,CUI_MOUSE_LEFT);
    CHECK(st->connected!=was_connected,"power control changes connection state");
    click(ui,st,power.x+power.w/2,power_y,CUI_MOUSE_LEFT);
    CHECK(!click_text(ui,st,"Mobile") && !click_text(ui,st,"Desktop"),"layout switch is removed");
    st->data.settings.mobile_layout=false;
    cui_set_viewport(ui,420,760,1); frames(ui,st,24);
    CHECK(st->data.settings.mobile_layout,"old desktop preference migrates to mobile");
    CHECK(cui_get_rect(ui,cui_make_id(ui,"concept-hero")).w<418,"mobile overview fits window");
    cui_push_id_int(ui,102);
    cui_rect nav=cui_get_rect(ui,cui_make_id(ui,"concept-nav")); cui_pop_id(ui);
    click(ui,st,nav.x+nav.w/2,nav.y+nav.h/2,CUI_MOUSE_LEFT);
    CHECK(st->page==QPAGE_CONNECTIONS,"activity navigation opens connections");
    CHECK(click_text(ui,st,"Logs & core"),"activity log tab is reachable");
    CHECK(st->page==QPAGE_LOGS_CORE,"log tab opens core workspace");
    cui_push_id_int(ui,103); nav=cui_get_rect(ui,cui_make_id(ui,"concept-nav")); cui_pop_id(ui);
    click(ui,st,nav.x+nav.w/2,nav.y+nav.h/2,CUI_MOUSE_LEFT);
    CHECK(st->page==QPAGE_ROUTING_DNS,"network navigation opens routing");
    CHECK(click_text(ui,st,"Hotspot"),"network exposes hotspot tab");
    CHECK(st->page==QPAGE_SETTINGS && st->settings_subtab==2,"hotspot tab preserves its controls");
    st->page=QPAGE_SETTINGS; st->settings_subtab=0; frames(ui,st,24);
    CHECK(click_text(ui,st,"Updates") && st->settings_subtab==3,"compact updates tab maps to updates");
    CHECK(click_text(ui,st,"Advanced") && st->settings_subtab==4,"compact advanced tab maps to advanced");
    st->profile_tools_open=true; frames(ui,st,24);
    CHECK(click_text(ui,st,"Done") && !st->profile_tools_open,"tools footer remains reachable");
    st->page=QPAGE_LOGS_CORE; st->logs_subtab=1; frames(ui,st,24);
    cui_push_id_int(ui,104); cui_rect config_nav=cui_get_rect(ui,cui_make_id(ui,"concept-nav")); cui_pop_id(ui);
    CHECK(config_nav.h>0 && config_nav.y+config_nav.h<=760,"generated config keeps bottom navigation in window");
    st->page=QPAGE_DASHBOARD; frames(ui,st,24);
    /* Exercise the retained legacy renderer independently of compact navigation. */
    st->dashboard_details=true;
    cui_set_viewport(ui,996,728,1); frames(ui,st,24);
    for(int group_index=0;group_index<st->data.group_count;group_index++) {
        cui_push_id(ui,st->data.groups[group_index].id);
        cui_rect group_rect=cui_get_rect(ui,cui_make_id(ui,"dashboard-group"));
        cui_pop_id(ui);
        if(group_rect.w<=0 || group_rect.x+group_rect.w>665) continue;
        click(ui,st,group_rect.x+group_rect.w/2,group_rect.y+14,CUI_MOUSE_LEFT);
        CHECK(st->selected_group_idx==group_index,"dashboard group click selects that group");
        for(int j=0;j<st->data.profile_count;j++) {
            cui_push_id(ui,st->data.profiles[j].id);
            cui_id row_id=cui_make_id(ui,"dashboard-server");
            cui_pop_id(ui);
            bool rendered=false;
            for(int node=0;node<ui->node_count;node++) if(ui->nodes[node].id==row_id) rendered=true;
            if(rendered) CHECK(q_streq(st->data.profiles[j].group_id,st->data.groups[group_index].id),"dashboard only renders servers from the selected group");
        }
    }
    cui_rect status_rect=cui_get_rect(ui,cui_make_id(ui,"dashboard-status"));
    if(!(status_rect.h>340 && status_rect.y<140 && status_rect.w>=280)) fprintf(stderr,"status bounds: %.1f %.1f %.1f %.1f\n",status_rect.x,status_rect.y,status_rect.w,status_rect.h);
    CHECK(status_rect.h>340 && status_rect.y<140 && status_rect.w>=280,"session panel has room for the power control");
    cui_rect graph=cui_get_rect(ui,cui_make_id(ui,"dashboard-download"));
    CHECK(graph.x>=status_rect.x+status_rect.w && graph.h==150,"traffic sits beside the session");
    st->dashboard_details=false; st->data.settings.mobile_layout=true;
    cui_set_viewport(ui,420,760,1); frames(ui,st,24);
    cui_rect hero=cui_get_rect(ui,cui_make_id(ui,"concept-hero"));
    cui_rect footer=cui_get_rect(ui,cui_make_id(ui,"concept-traffic"));
    CHECK(hero.h>=350 && hero.w<=418,"mobile connection and server controls fit");
    cui_rect proxy=cui_get_rect(ui,cui_make_id(ui,"concept-proxy-toggle"));
    cui_rect tun=cui_get_rect(ui,cui_make_id(ui,"concept-tun-toggle"));
    CHECK(fabsf(proxy.x-footer.x)<1 && fabsf(tun.x+tun.w-footer.x-footer.w)<1,"mode cards align with traffic edges");
    CHECK(fabsf(proxy.w-tun.w)<1 && fabsf(tun.x-proxy.x-proxy.w-6)<1,"mode cards have equal widths and consistent gap");
    cui_push_id_int(ui,100);
    cui_rect bottom_nav=cui_get_rect(ui,cui_make_id(ui,"concept-nav")); cui_pop_id(ui);
    cui_rect glass=cui_get_rect(ui,cui_make_id(ui,"bottom-glass"));
    CHECK(glass.h==52 && fabsf(glass.y+glass.h-760)<1,"compact glass bar anchors to bottom");
    CHECK(bottom_nav.h==44 && fabsf(bottom_nav.y+22-glass.y-26)<1,"navigation items center vertically inside glass");
    CHECK(footer.y>=hero.y+hero.h+36 && footer.y+footer.h<=bottom_nav.y,"traffic remains above bottom navigation");
    st->window_action=test_window_action;
    cui_rect wc=cui_get_rect(ui,cui_make_id(ui,"window-close"));
    cui_rect wm=cui_get_rect(ui,cui_make_id(ui,"window-minimize"));
    CHECK(wc.w==32 && wc.h==26 && wc.y<30 && wm.x+wm.w<wc.x,"custom caption controls fit and do not overlap");
    click(ui,st,wm.x+16,wm.y+13,CUI_MOUSE_LEFT);
    click(ui,st,wc.x+16,wc.y+13,CUI_MOUSE_LEFT);
    CHECK(window_minimize_count==1 && window_close_count==1,"caption controls dispatch distinct actions");
    st->window_action=NULL;
    st->data.settings.mobile_layout=false;
    cui_set_viewport(ui,996,651,1);
    st->page=QPAGE_PROFILES; frames(ui,st,24);
    st->page=QPAGE_PROFILES; frames(ui,st,24);
    int groups_before=st->data.group_count;
    qsys_set_clipboard_utf8("https://example.com/sub/demo");
    key(ui,st,CUI_KEY_V,CUI_MOD_PRIMARY);
    CHECK(st->data.group_count==groups_before+1,"paste automatically creates a subscription group");
    CHECK(st->data.groups[st->selected_group_idx].is_subscription,"subscription type is detected automatically");
    key(ui,st,CUI_KEY_V,CUI_MOD_PRIMARY);
    CHECK(st->data.group_count==groups_before+1,"same subscription is reused instead of duplicated");
    // Reallocation while importing must not invalidate the canvas paint data.
    const QProfile *base=qappdata_find_profile(&st->data,ids[0]);
    QProfile sample; qprofile_init(&sample); qprofile_copy(&sample,base);
    for(int i=0;i<3000;i++) { sample.id[0]=0; qappdata_add_profile(&st->data,&sample); }
    qprofile_free(&sample); frames(ui,st,24);
    CHECK(ui->node_count<650,"large lists render only visible rows");
    cui_input_mouse_move(ui,500,350); cui_input_scroll(ui,0,-30); frames(ui,st,30);
    CHECK(ui->node_count<650,"scrolling remains virtualized");
    cui_theme *t=cui_theme_get(ui);
    CHECK(t->colors[CUI_TOKEN_BACKGROUND].r==0x14 && t->colors[CUI_TOKEN_BACKGROUND].g==0x17 && t->colors[CUI_TOKEN_BACKGROUND].b==0x35,"reference navy background is applied");
    qsys_set_clipboard_utf8(saved_clip ? saved_clip : ""); free(saved_clip);
    qstate_free(st); free(st); cui_destroy(ui);
    printf("Profiles interaction tests: %d failures\n",failed);
    return failed ? 1 : 0;
}
