static void page_dashboard_legacy(cui_ctx *ui,QAppState *st) {
    QDashStatus status={0};
    dash_update_metrics(st);
    const QProfile *active=find_active_profile(st);
    const QGroup *group=current_group(st);
    bool live=st->connected || st->local_proxy_active;
    bool small=cui_viewport_size(ui).y<560;
    float left=fminf(440,fmaxf(300,(cui_viewport_size(ui).x-110)*.42f));
    cui_row(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=14) {
        cui_column(ui,.width=CUI_PX(left),.height=CUI_FILL,.gap=6,.pad=10,.radius=20,
        .bg=cui_get_theme_mode(ui)==CUI_THEME_DARK ? CUI_RGB(0x0d2949) : CUI_RGB(0xe2f0ff)) {
            cui_row(ui,.width=CUI_FILL,.height=CUI_PX(28),.gap=10,.align=CUI_ALIGN_CENTER) {
                cui_text(ui,"Session",.font=CUI_FONT_MEDIUM,.size=14);
                cui_spacer(ui);
                if(st->geo_original.valid) { ui_draw_svg_flag(ui,st,"dash-original-flag",st->geo_original.country_code,22,16); cui_text(ui,st->geo_original.country_code,.size=10,.color=CUI_COLOR_TEXT_MUTED); }
                cui_icon(ui,CUI_ICON_ARROW_RIGHT,13,CUI_COLOR_TEXT_MUTED);
                const char *exit_cc=st->connected && st->geo_exit.valid ? st->geo_exit.country_code : (active ? active->exit_country : "");
                if(exit_cc[0]) { ui_draw_svg_flag(ui,st,"dash-exit-flag",exit_cc,22,16); cui_text(ui,exit_cc,.size=10,.color=CUI_COLOR_TEXT_MUTED); }
                if(cui_icon_button(ui,CUI_ICON_REFRESH_CW,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Refresh public IP")) dash_refresh_ip(st);
                cui_icon(ui,st->connected ? CUI_ICON_CIRCLE_CHECK : CUI_ICON_CIRCLE,23,st->connected ? CUI_COLOR_SUCCESS : CUI_COLOR_TEXT_MUTED);
            }
            status.svg=st->svg; status.connected=st->connected; status.busy=st->busy;
            q_strlcpy(status.ip,st->connected && st->geo_exit.valid ? st->geo_exit.ip : (st->geo_original.valid ? st->geo_original.ip : "IP not checked"),sizeof(status.ip));
            const QGeoLocation *loc=st->connected && st->geo_exit.valid ? &st->geo_exit : &st->geo_original;
            q_strlcpy(status.country,loc->valid ? loc->country_code : "",sizeof(status.country));
            if(loc->valid) { snprintf(status.place,sizeof(status.place),"%s%s%s",loc->country,loc->city[0] ? ", " : "",loc->city); q_strlcpy(status.isp,loc->isp,sizeof(status.isp)); }
            else { q_strlcpy(status.place,"Refresh to check location",sizeof(status.place)); q_strlcpy(status.isp,"Not detected",sizeof(status.isp)); }
            q_strlcpy(status.server,active ? active->name : "Select a server",sizeof(status.server));
            q_strlcpy(status.protocol,active ? qproto_short(active->proto) : "No server",sizeof(status.protocol));
            double duration=st->connected && st->session_start_time>0 ? dash_clock()-st->session_start_time : 0;
            if(duration<0) duration=0;
            unsigned sec=(unsigned)duration; snprintf(status.runtime,sizeof(status.runtime),"%02u:%02u:%02u",sec/3600,(sec/60)%60,sec%60);
            cui_canvas_result card=cui_canvas(ui,"dashboard-status",CUI_FILL,CUI_FILL,paint_dash_status,&status,sizeof(status));
            server_context(ui,st,active,"status-server");
            if(card.clicked && !st->busy && hypotf(card.mouse.x-card.rect.w/2,
            card.mouse.y-(card.rect.h-(card.rect.h<260 ? 0 : 56))/2)<=power_radius(card.rect.h)) {
                if(active || st->connected) trigger_connect(st,st->connected ? NULL : active->id);
                else qstate_push_toast(st,CUI_TONE_INFO,"Choose a server","Select a group and server.");
            }
            cui_box(ui,.dir=CUI_ROW,.width=CUI_FILL,.height=CUI_PX(39),.radius=10,.bg=dash_surface(ui),.align=CUI_ALIGN_CENTER,.pad_x=10,.gap=8) {
                cui_text(ui,"Outbound",.size=10,.color=CUI_COLOR_TEXT_SECONDARY);
                cui_spacer(ui);
                const char *modes[]={"Rule","Global","Direct"};
                int mode=st->data.dns.routing_mode;
                if(cui_segmented(ui,"dashboard-route",modes,3,&mode,.size=CUI_SIZE_SM)) { st->data.dns.routing_mode=(QRoutingMode)mode; st->routing_mode_idx=mode; persist_now(st); apply_live_if_connected(st); }
            }
            cui_row(ui,.width=CUI_FILL,.gap=10,.height=CUI_PX(39)) {
                for(int i=0;i<2;i++) {
                    QDashToggle toggle={i==0 ? (left<345 ? "Proxy" : "System proxy") : "TUN",st->connected && st->data.settings.conn_mode==(i==0 ? QMODE_PROXY : QMODE_TUN),0};
                    toggle.progress=cui_animate(ui,cui_make_id(ui,i ? "tun-motion" : "proxy-motion"),toggle.on ? 1.f : 0.f);
                    cui_canvas_result c=cui_canvas(ui,i==0 ? "dashboard-system-proxy" : "dashboard-tun",CUI_GROW(1),CUI_PX(39),paint_dash_toggle,&toggle,sizeof(toggle));
                    if(c.clicked && !st->busy) {
                        QConnMode wanted=i==0 ? QMODE_PROXY : QMODE_TUN;
                        if(toggle.on) trigger_connect(st,NULL);
                        else if(st->data.settings.conn_mode!=wanted) { switch_conn_mode(st,wanted); if(!st->connected && active && !st->busy) trigger_connect(st,active->id); }
                        else if(active) trigger_connect(st,active->id);
                    }
                }
            }
        }
        cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=12) {
            cui_row(ui,.width=CUI_FILL,.align=CUI_ALIGN_CENTER) {
                const char *tabs[]={"Servers","Activity","Details"};
                cui_segmented(ui,"session-tabs",tabs,3,&st->dashboard_tab,.size=CUI_SIZE_SM);
                cui_spacer(ui);
                if(cui_icon_button(ui,CUI_ICON_PLUS,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Manage profiles")) st->page=QPAGE_PROFILES;
            }
            if(st->dashboard_tab==0) {
                cui_box(ui,.dir=CUI_COLUMN,.width=CUI_FILL,.height=CUI_FILL,.pad=12,.gap=7,.radius=14,.bg=dash_surface(ui),.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.clip=true) {
                    cui_scroll(ui,.id="dashboard-groups",.width=CUI_FILL,.height=CUI_PX(31),.horizontal=true) {
                        cui_row(ui,.gap=6) {
                            for(int i=0;i<st->data.group_count;i++) {
                                QDashGroup chip={0}; q_strlcpy(chip.label,st->data.groups[i].name,sizeof(chip.label)); chip.selected=i==st->selected_group_idx;
                                float width=cui_measure_text(ui,CUI_FONT_MEDIUM,10,chip.label,-1).width+26; if(width<60) width=60; if(width>130) width=130;
                                cui_push_id(ui,st->data.groups[i].id);
                                if(cui_canvas(ui,"dashboard-group",CUI_PX(width),CUI_PX(29),paint_dash_group,&chip,sizeof(chip)).clicked) {
                                    st->selected_group_idx=i; q_strlcpy(st->data.settings.active_group_id,st->data.groups[i].id,sizeof(st->data.settings.active_group_id));
                                    qstate_clear_selection(st); cui_scroll_to(ui,"dashboard-servers",0); mark_dirty(st);
                                }
                                cui_pop_id(ui);
                            }
                        }
                    }
                    group=current_group(st);
                    int *indices=malloc((size_t)(st->data.profile_count+1)*sizeof(int)); int count=0;
                    if(indices) for(int i=0;i<st->data.profile_count;i++) if(!group || q_streq(st->data.profiles[i].group_id,group->id)) indices[count++]=i;
                    char choice[48]="",connect_id[48]=""; bool disconnect=false;
                    if(!count) {
                        cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.align=CUI_ALIGN_CENTER,.justify=CUI_JUSTIFY_CENTER,.gap=8) {
                            cui_text(ui,"No servers in this group",.size=12,.color=CUI_COLOR_TEXT_MUTED);
                            if(cui_button(ui,"Add servers",.variant=CUI_BUTTON_OUTLINE,.size=CUI_SIZE_SM)) st->page=QPAGE_PROFILES;
                        }
                    } else {
                        int first,last;
                        cui_virtual_list(ui,"dashboard-servers",count,50,CUI_FILL,&first,&last) {
                            for(int n=first;n<last;n++) {
                                const QProfile *p=&st->data.profiles[indices[n]];
                                QDashServer row={0}; row.svg=st->svg; q_strlcpy(row.name,p->name,sizeof(row.name));
                                snprintf(row.endpoint,sizeof(row.endpoint),"%s / %s:%d",qproto_short(p->proto),p->server,p->port);
                                if(p->exit_country[0]) qsvg_extract_country_code(st->svg,p->exit_country,row.country);
                                if(!row.country[0]) qsvg_extract_country_code(st->svg,p->name,row.country);
                                if(p->latency_ms>0) snprintf(row.latency,sizeof(row.latency),"%d ms",p->latency_ms); else q_strlcpy(row.latency,p->latency_ms<0 ? "Failed" : "--",sizeof(row.latency));
                                row.active=q_streq(st->data.settings.active_profile_id,p->id); row.connected=row.active && st->connected;
                                cui_push_id(ui,p->id);
                                cui_canvas_result c=cui_canvas(ui,"dashboard-server",CUI_FILL,CUI_PX(50),paint_dash_server,&row,sizeof(row));
                                server_context(ui,st,p,"dash-server-menu");
                                if(c.clicked && !st->busy) {
                                    if(c.mouse.x>c.rect.w-39) { if(row.connected) disconnect=true; else q_strlcpy(connect_id,p->id,sizeof(connect_id)); }
                                    else q_strlcpy(choice,p->id,sizeof(choice));
                                }
                                cui_pop_id(ui);
                            }
                        }
                    }
                    free(indices);
                    if(disconnect) trigger_connect(st,NULL);
                    else if(connect_id[0]) trigger_connect_specific(st,connect_id);
                    else if(choice[0] && !q_streq(choice,st->data.settings.active_profile_id)) {
                        if(st->connected) trigger_connect_specific(st,choice);
                        else { q_strlcpy(st->data.settings.active_profile_id,choice,sizeof(st->data.settings.active_profile_id)); q_strlcpy(st->selected_profile_id,choice,sizeof(st->selected_profile_id)); persist_now(st); apply_live_if_connected(st); }
                    }
                }
            } else if(st->dashboard_tab==1) {
                cui_box(ui,.dir=CUI_COLUMN,.width=CUI_GROW(1),.height=CUI_FILL,.pad=12,.gap=7,.radius=14,.bg=dash_surface(ui),.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.clip=true) {
                    cui_row(ui,.width=CUI_FILL,.gap=5,.align=CUI_ALIGN_CENTER) {
                        cui_text(ui,"Live connections",.font=CUI_FONT_MEDIUM,.size=12);
                        char total[24]; snprintf(total,sizeof(total),"%d",st->active_conn_count); cui_badge(ui,total,.tone=CUI_TONE_ACCENT,.size=CUI_SIZE_SM);
                        cui_spacer(ui);
                        if(cui_icon_button(ui,CUI_ICON_ARROW_UP_RIGHT,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="View all connections")) st->page=QPAGE_CONNECTIONS;
                    }
                    if(st->active_conn_count==0) {
                        cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.align=CUI_ALIGN_CENTER,.justify=CUI_JUSTIFY_CENTER,.gap=8) {
                            cui_icon(ui,CUI_ICON_ACTIVITY,24,CUI_COLOR_TEXT_MUTED);
                            cui_text(ui,"No live traffic",.size=12,.color=CUI_COLOR_TEXT_MUTED);
                        }
                    } else {
                        int first,last;
                        cui_virtual_list(ui,"dashboard-live",st->active_conn_count,39,CUI_FILL,&first,&last) {
                            for(int i=first;i<last;i++) {
                                const QPbConnMeta *conn=&st->active_conns[i]; QDashConnection row={0};
                                const char *process=conn->process && conn->process[0] ? conn->process : "System";
                                const char *base=process; for(const char *p=process;*p;p++) if(*p=='\\' || *p=='/') base=p+1;
                                q_strlcpy(row.app,base,sizeof(row.app)); q_strlcpy(row.destination,conn->dest && conn->dest[0] ? conn->dest : (conn->domain ? conn->domain : "--"),sizeof(row.destination));
                                q_format_bytes(conn->download+conn->upload,row.traffic,sizeof(row.traffic)); row.direct=conn->outbound && q_contains_ci(conn->outbound,"direct");
                                cui_push_id_int(ui,i);
                                if(cui_canvas(ui,"dashboard-connection",CUI_FILL,CUI_PX(39),paint_dash_connection,&row,sizeof(row)).clicked) { st->selected_conn_idx=i; st->page=QPAGE_CONNECTIONS; }
                                stream_context(ui,st,conn);
                                cui_pop_id(ui);
                            }
                        }
                    }
                }
            } else {
                cui_scroll(ui,.id="session-details",.height=CUI_FILL,.gap=8) {
                    cui_text(ui,status.place,.size=12);
                    cui_text(ui,status.isp,.size=11,.color=CUI_COLOR_TEXT_SECONDARY);
                    for(int pair=0;pair<2;pair++) {
                        cui_box(ui,.dir=CUI_ROW,.width=CUI_FILL,.height=CUI_PX(108),.bg=dash_surface(ui),.radius=14,.border=1,.border_color=CUI_COLOR_BORDER_SUBTLE,.gap=0) {
                            for(int i=pair*2;i<pair*2+2;i++) {
                                QDashMini mini={0}; mini.kind=i;
                                if(i==0) { q_strlcpy(mini.title,"Intranet IP",sizeof(mini.title)); q_strlcpy(mini.value,st->dashboard_lan_ip,sizeof(mini.value)); mini.on=st->data.settings.allow_lan; }
                                if(i==1) {
                                    q_strlcpy(mini.title,"Profile",sizeof(mini.title)); q_strlcpy(mini.value,group ? group->name : "No groups",sizeof(mini.value));
                                    int count=0; for(int k=0;k<st->data.profile_count;k++) if(!group || q_streq(st->data.profiles[k].group_id,group->id)) count++;
                                    if(group && group->sub_total>0) { char used[32],total[32]; q_format_bytes(group->sub_upload+group->sub_download,used,sizeof(used)); q_format_bytes(group->sub_total,total,sizeof(total)); snprintf(mini.line1,sizeof(mini.line1),"%s / %s",used,total); mini.fraction=(float)((double)(group->sub_upload+group->sub_download)/group->sub_total); }
                                    else snprintf(mini.line1,sizeof(mini.line1),"%d servers  /  %s",count,group && group->is_subscription ? "Subscription" : "Local");
                                }
                                if(i==2) {
                                    q_strlcpy(mini.title,"Service status",sizeof(mini.title));
                                    if(active && active->latency_ms>0) snprintf(mini.value,sizeof(mini.value),"%d ms latency",active->latency_ms);
                                    else q_strlcpy(mini.value,"Not tested",sizeof(mini.value));
                                    mini.core=st->core_alive; snprintf(mini.line1,sizeof(mini.line1),"Core %s / DNS %s",st->core_alive ? "running" : "offline",st->data.dns.enable_dns ? "on" : "off");
                                }
                                if(i==3) {
                                    q_strlcpy(mini.title,"Memory info",sizeof(mini.title)); snprintf(mini.value,sizeof(mini.value),"%.1f MiB",(st->dashboard_app_memory+st->dashboard_core_memory)/1048576.0);
                                    snprintf(mini.line1,sizeof(mini.line1),"App  %.1f MiB",st->dashboard_app_memory/1048576.0);
                                    snprintf(mini.line2,sizeof(mini.line2),"Core  %.1f MiB",st->dashboard_core_memory/1048576.0);
                                    mini.fraction=(float)((double)st->dashboard_app_memory/(st->dashboard_app_memory+st->dashboard_core_memory+1));
                                }
                                cui_push_id_int(ui,i);
                                cui_canvas_result c=cui_canvas(ui,"dashboard-info",CUI_GROW(1),CUI_PX(108),paint_dash_mini,&mini,sizeof(mini));
                                if(c.clicked && i==0 && c.mouse.y>c.rect.h-37) { qsettings_set_allow_lan(&st->data.settings,!st->data.settings.allow_lan); persist_now(st); apply_live_if_connected(st); }
                                if(c.clicked && i==2) st->page=QPAGE_LOGS_CORE;
                                cui_pop_id(ui);
                            }
                        }
                    }
                }
            }
            cui_row(ui,.width=CUI_FILL,.gap=10,.height=CUI_PX(small ? 108 : 150)) {
                for(int i=0;i<2;i++) {
                    QDashSpeed speed={0}; speed.upload=i==0;
                    const float *samples=i==0 ? st->ul_history : st->dl_history;
                    float peak=0;
                    if(live) for(int k=0;k<60;k++) { speed.samples[k]=samples[k]; if(samples[k]>peak) peak=samples[k]; }
                    q_format_speed(live ? (int64_t)(i==0 ? st->cur_ul_bps : st->cur_dl_bps) : 0,speed.speed,sizeof(speed.speed));
                    q_format_bytes(live ? (int64_t)(i==0 ? st->total_up_bytes : st->total_down_bytes) : 0,speed.total,sizeof(speed.total));
                    q_format_speed((int64_t)(peak*1024),speed.peak,sizeof(speed.peak));
                    cui_canvas(ui,i==0 ? "dashboard-upload" : "dashboard-download",CUI_GROW(1),CUI_FILL,paint_dash_speed,&speed,sizeof(speed));
                }
            }
        }
    }
}
