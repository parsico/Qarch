#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <psapi.h>
#include "ui/app_ui.h"
#include "core/backup_qarch.h"
#include "core/config_gen.h"
#include "core/link_parser.h"
#include "core/push_client.h"
#include "sys/win_sys.h"
#include "util/persian_obfs.h"
#include "util/str_util.h"

#include <cui/cui_icons.h>

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define Q_ROUTE_PROXY_CLR   CUI_RGB(0x1e88e5)
#define Q_ROUTE_DIRECT_CLR  CUI_RGB(0x43a047)
#define Q_ROUTE_BLOCK_CLR   CUI_RGB(0xe53935)
#define Q_ROUTE_CONFIG_CLR  CUI_RGB(0x8e24aa)

#include "design.inc"

static void mark_dirty(QAppState *st) {
    st->dirty_save = true;
    st->live_config_dirty = true;
    if (st->save_dirty_since <= 0.0) st->save_dirty_since = -1.0;
}

static void persist_now(QAppState *st) {
    st->dirty_save = true;
    st->live_config_dirty = true;
    if (st->save_now) st->save_now(st);
}

static void apply_live_if_connected(QAppState *st) {
    if (!st || st->smoke_mode || !st->dispatch_job) return;
    if (st->connected) {
        if (st->data.settings.active_profile_id[0]) {
            st->dispatch_job(st, QJOB_CONNECT, st->data.settings.active_profile_id, NULL, NULL, 0);
        }
    } else if (st->data.settings.auto_local_proxy) {
        if (st->data.settings.active_profile_id[0] &&
            qappdata_find_profile(&st->data, st->data.settings.active_profile_id)) {
            st->dispatch_job(st, QJOB_LOCAL_PROXY_START, st->data.settings.active_profile_id, NULL, NULL, 0);
        } else if (st->local_proxy_active) {
            st->dispatch_job(st, QJOB_LOCAL_PROXY_STOP, NULL, NULL, NULL, 0);
        }
    }
}


void qarch_apply_brand_theme(cui_ctx *ui) {
    if (!ui) return;
    cui_theme *t = cui_theme_get(ui);
    if (!t) return;
    bool dark = cui_get_theme_mode(ui) == CUI_THEME_DARK;
    t->colors[CUI_TOKEN_ACCENT] = dark ? CUI_RGB(0x8aabff) : CUI_RGB(0x3159ca);
    t->colors[CUI_TOKEN_ACCENT_STRONG] = dark ? CUI_RGB(0xbacaff) : CUI_RGB(0x2446b5);
    t->colors[CUI_TOKEN_ACCENT_SUBTLE] = dark ? CUI_RGB(0x2b365d) : CUI_RGB(0xe3eaff);
    t->colors[CUI_TOKEN_ACCENT_FOREGROUND] = CUI_RGB(0xffffff);
    t->colors[CUI_TOKEN_CONTROL_ON] = CUI_RGB(0x008aff);
    t->colors[CUI_TOKEN_CONTROL_GLYPH] = CUI_RGB(0xffffff);
    t->colors[CUI_TOKEN_CONTROL_THUMB_ON] = CUI_RGB(0xffffff);
    t->colors[CUI_TOKEN_FOCUS_RING] = CUI_RGBA(0x008aff80);
    t->colors[CUI_TOKEN_SERIES_1] = CUI_RGB(0x008aff);
    t->tone_sky = t->colors[CUI_TOKEN_ACCENT];
    t->tone_green = dark ? CUI_RGB(0x39d6c6) : CUI_RGB(0x00766f);
    if (dark) {
        t->colors[CUI_TOKEN_BACKGROUND] = CUI_RGB(0x141735);
        t->colors[CUI_TOKEN_SURFACE] = CUI_RGB(0x202547);
        t->colors[CUI_TOKEN_SURFACE_MUTED] = CUI_RGB(0x242a50);
        t->colors[CUI_TOKEN_SURFACE_RAISED] = CUI_RGB(0x292f54);
        t->colors[CUI_TOKEN_FOREGROUND] = CUI_RGB(0xf8f9ff);
        t->colors[CUI_TOKEN_TEXT_SECONDARY] = CUI_RGB(0xc0c4e1);
        t->colors[CUI_TOKEN_TEXT_MUTED] = CUI_RGB(0xa1a7cb);
        t->colors[CUI_TOKEN_BORDER] = CUI_RGB(0x3c4368);
        t->colors[CUI_TOKEN_BORDER_SUBTLE] = CUI_RGB(0x2c3358);
        t->colors[CUI_TOKEN_BORDER_STRONG] = CUI_RGB(0x737b9e);
        t->colors[CUI_TOKEN_HOVER] = CUI_RGB(0x30385e);
        t->colors[CUI_TOKEN_ACTIVE] = CUI_RGB(0x35416c);
    } else {
        t->colors[CUI_TOKEN_SURFACE] = CUI_RGB(0xffffff);
        t->colors[CUI_TOKEN_SURFACE_RAISED] = CUI_RGB(0xffffff);
        t->colors[CUI_TOKEN_TEXT_SECONDARY] = CUI_RGB(0x385675);
        t->colors[CUI_TOKEN_TEXT_MUTED] = CUI_RGB(0x506b87);
        t->colors[CUI_TOKEN_BACKGROUND] = CUI_RGB(0xf3f8ff);
        t->colors[CUI_TOKEN_SURFACE_MUTED] = CUI_RGB(0xeaf3ff);
        t->colors[CUI_TOKEN_BORDER] = CUI_RGB(0xcddff2);
        t->colors[CUI_TOKEN_FOREGROUND] = CUI_RGB(0x091e38);
        t->colors[CUI_TOKEN_BORDER_SUBTLE] = CUI_RGB(0xe0edfb);
        t->colors[CUI_TOKEN_BORDER_STRONG] = CUI_RGB(0x9cbedd);
        t->colors[CUI_TOKEN_HOVER] = CUI_RGB(0xe4f1ff);
        t->colors[CUI_TOKEN_ACTIVE] = CUI_RGB(0xd8ecff);
    }
    t->radius_control = 14;
    t->radius_panel = 20;
    t->radius_surface = 24;
    t->text_body = 13;
    t->text_sm = 12;
    t->control_md = 42;
    t->control_sm = 34;
    t->control_lg = 48;
    t->heading[2] = 22;
    t->heading[3] = 16;
    t->colors[CUI_TOKEN_SUCCESS] = t->tone_green;
    t->colors[CUI_TOKEN_INFO]    = t->tone_sky;
}

void qarch_apply_brand_theme_accent(cui_ctx *ui, int accent_idx) {
    (void)accent_idx;
    qarch_apply_brand_theme(ui);
}

static void switch_conn_mode(QAppState *st, QConnMode target) {
    if (!st) return;
    QConnMode prev = st->data.settings.conn_mode;
    if (prev == target && !(target == QMODE_TUN && !st->is_admin && !st->smoke_mode)) return;

    bool was_connected = st->connected;
    qsettings_set_conn_mode(&st->data.settings, &st->data.dns, target);
    qstate_sync_settings_mirrors(st);
    st->tun_warning_dismissed = false;
    mark_dirty(st);
    persist_now(st);

    if (st->smoke_mode) return;

    if (target != QMODE_PROXY && !st->connected) {
        char err[128] = "";
        const char *ih = st->data.settings.inbound_host[0] ? st->data.settings.inbound_host : "127.0.0.1";
        int mp = st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080;
        qsys_clear_qarch_system_proxy(ih, mp, err, sizeof(err));
        st->sys_proxy_active = qsys_is_system_proxy_active();
    }

    if (target == QMODE_TUN && !st->is_admin) {
        if (st->request_elevate_tun) {
            st->request_elevate_tun(st, was_connected);
        } else {
            if (st->connected && st->dispatch_job) {
                st->dispatch_job(st, QJOB_DISCONNECT, st->data.settings.active_profile_id, NULL, NULL, 0);
            }
            qstate_push_toast(st, CUI_TONE_WARNING, "Administrator required for TUN",
                              "Click Elevate & Restart as Admin in Settings for TUN Mode.");
        }
        return;
    }

    if (st->connected && prev != target) {
        apply_live_if_connected(st);
    }
}

typedef struct QStateSvgPaint {
    QSvgAssets *svg;
    bool brand;
    bool connected;
    float alpha;
    bool dark_theme;
} QStateSvgPaint;

static void __attribute__((unused)) paint_state_svg_cb(cui_ctx *ui, cui_rect r, void *user) {
    const QStateSvgPaint *d = (const QStateSvgPaint *)user;
    if (d && d->svg) {
        if (d->brand) {
            if (qsvg_draw_brand_logo(ui, d->svg, r, d->alpha)) return;
        } else {
            /* In Light theme (or transparent background), white/cyan Qarch mark needs charcoal plate contrast */
            if (!d->dark_theme) {
                float cx = r.x + r.w * 0.5f;
                float cy = r.y + r.h * 0.5f;
                float rad = (r.w < r.h ? r.w : r.h) * 0.49f;
                cui_draw_circle(ui, (cui_vec2){ cx, cy }, rad, CUI_RGB(0x232830));
                float pad = (r.w < r.h ? r.w : r.h) * 0.14f;
                cui_rect ir = { r.x + pad, r.y + pad, r.w - pad * 2.0f, r.h - pad * 2.0f };
                if (qsvg_draw_connect_icon(ui, d->svg, d->connected, ir, d->alpha)) return;
            } else {
                if (qsvg_draw_connect_icon(ui, d->svg, d->connected, r, d->alpha)) return;
            }
        }
    }
    float cx = r.x + r.w * 0.5f;
    float cy = r.y + r.h * 0.5f;
    float rad = (r.w < r.h ? r.w : r.h) * 0.48f;
    cui_draw_circle(ui, (cui_vec2){ cx, cy }, rad, CUI_RGB(0x232830));
    cui_draw_arc(ui, (cui_vec2){ cx, cy }, rad * 0.44f, 0.0f, 6.2831853f, rad * 0.22f,
                 (d && (d->brand || d->connected)) ? CUI_RGB(0x008aff) : CUI_RGB(0xffffff));
}

static void __attribute__((unused)) ui_draw_state_svg(cui_ctx *ui, QAppState *st, const char *id, bool connected, float side) {
    bool dark = cui_get_theme_mode(ui) == CUI_THEME_DARK;
    QStateSvgPaint p = { st ? st->svg : NULL, false, connected, 1.0f, dark };
    cui_canvas(ui, id, CUI_PX(side), CUI_PX(side), paint_state_svg_cb, &p, sizeof(p));
}

static void __attribute__((unused)) paint_connected_bare_cb(cui_ctx *ui, cui_rect r, void *user) {
    const QStateSvgPaint *d = (const QStateSvgPaint *)user;
    if (d && d->svg && qsvg_draw_connect_icon(ui, d->svg, true, r, d->alpha)) return;
    float cx = r.x + r.w * 0.5f;
    float cy = r.y + r.h * 0.5f;
    float rad = (r.w < r.h ? r.w : r.h) * 0.44f;
    cui_draw_arc(ui, (cui_vec2){ cx, cy }, rad, 0.0f, 6.2831853f, rad * 0.22f, CUI_RGB(0x008aff));
}

typedef struct QBrandPaint { QSvgAssets *svg; } QBrandPaint;
static void paint_brand_logo(cui_ctx *ui,cui_rect r,void *user) {
    const QBrandPaint *brand=user;
    if(brand && brand->svg) qsvg_draw_brand_logo(ui,brand->svg,r,1);
}
static void ui_draw_brand_svg(cui_ctx *ui,QAppState *st,const char *id,float side) {
    QBrandPaint brand={st->svg};
    cui_canvas(ui,id,CUI_PX(side),CUI_PX(side),paint_brand_logo,&brand,sizeof(brand));
}

typedef struct QFlagSvgPaint {
    QSvgAssets *svg;
    char code[8];
    float rounding;
} QFlagSvgPaint;

static void paint_flag_svg_cb(cui_ctx *ui, cui_rect r, void *user) {
    const QFlagSvgPaint *d = (const QFlagSvgPaint *)user;
    if (!d || !d->svg || !d->code[0]) return;
    qsvg_draw_flag(ui, d->svg, d->code, r, d->rounding, 1.0f);
}

static bool __attribute__((unused)) ui_draw_svg_flag(cui_ctx *ui, QAppState *st, const char *id, const char *code, float w, float h) {
    if (!ui || !st || !st->svg || !code || !code[0]) return false;
    char norm[8];
    if (!qsvg_extract_country_code(st->svg, code, norm)) return false;
    QFlagSvgPaint p;
    memset(&p, 0, sizeof(p));
    p.svg = st->svg;
    q_strlcpy(p.code, norm, sizeof(p.code));
    p.rounding = h >= 20.0f ? 3.5f : 2.0f;
    cui_canvas(ui, id, CUI_PX(w), CUI_PX(h), paint_flag_svg_cb, &p, sizeof(p));
    return true;
}

static bool __attribute__((unused)) utf8_has_ri_flag(const char *s) {
    if (!s || !s[0]) return false;
    char tmp[8];
    for (const char *p = s; *p; ) {
        if (qsvg_flag_code_from_utf8(p, tmp)) return true;
        unsigned char c = (unsigned char)*p;
        if (c < 0x80) p += 1;
        else if ((c & 0xE0) == 0xC0) p += (p[1] ? 2 : 1);
        else if ((c & 0xF0) == 0xE0) p += (p[1] && p[2] ? 3 : 1);
        else if ((c & 0xF8) == 0xF0) p += (p[1] && p[2] && p[3] ? 4 : 1);
        else p += 1;
    }
    return false;
}


static cui_tone __attribute__((unused)) proto_tone(QProto proto) {
    switch (proto) {
    case QPROTO_VLESS:
    case QPROTO_TUIC:      return CUI_TONE_INFO;
    case QPROTO_VMESS:
    case QPROTO_ANYTLS:    return CUI_TONE_VIOLET;
    case QPROTO_TROJAN:
    case QPROTO_WIREGUARD: return CUI_TONE_ACCENT;
    case QPROTO_HYSTERIA2:
    case QPROTO_HYSTERIA:  return CUI_TONE_TEAL;
    case QPROTO_SS:        return CUI_TONE_WARNING;
    default:               return CUI_TONE_NEUTRAL;
    }
}

static const QProfile *find_active_profile(const QAppState *st) {
    if (st->data.settings.active_profile_id[0]) {
        const QProfile *p = qappdata_find_profile((QAppData *)&st->data, st->data.settings.active_profile_id);
        if (p) return p;
    }
    if (st->selected_profile_id[0]) {
        const QProfile *p = qappdata_find_profile((QAppData *)&st->data, st->selected_profile_id);
        if (p) return p;
    }
    return st->data.profile_count > 0 ? &st->data.profiles[0] : NULL;
}

static const QGroup *current_group(const QAppState *st) {
    if (st->data.group_count <= 0) return NULL;
    int idx = st->selected_group_idx;
    if (idx < 0 || idx >= st->data.group_count) idx = 0;
    return &st->data.groups[idx];
}

static void dispatch_group_test(QAppState *st, QJobKind kind, const char *group_id, const char *only_id, bool auto_connect);

static void trigger_connect(QAppState *st, const char *profile_id) {
    if (profile_id && profile_id[0]) {
        q_strlcpy(st->data.settings.active_profile_id, profile_id, sizeof(st->data.settings.active_profile_id));
        q_strlcpy(st->selected_profile_id, profile_id, sizeof(st->selected_profile_id));
        persist_now(st);
    }
    if (st->smoke_mode) {
        st->connected = !st->connected;
        return;
    }
    if (!st->connected && st->data.settings.conn_mode == QMODE_TUN && !st->is_admin && st->request_elevate_tun) {
        st->request_elevate_tun(st, true);
        return;
    }
    if (st->dispatch_job) {
        if (!st->connected && st->data.settings.auto_connection) {
            const QProfile *p = qappdata_find_profile(&st->data, st->data.settings.active_profile_id);
            const QGroup *g = current_group(st);
            const char *gid = (p && p->group_id[0]) ? p->group_id : (g ? g->id : NULL);
            if (gid && gid[0]) {
                dispatch_group_test(st, QJOB_URL_TEST, gid, NULL, true);
                return;
            }
        }
        st->dispatch_job(st, st->connected ? QJOB_DISCONNECT : QJOB_CONNECT, st->data.settings.active_profile_id, NULL, NULL, 0);
    }
}

static void trigger_connect_specific(QAppState *st, const char *profile_id) {
    if (!profile_id || !profile_id[0]) return;
    q_strlcpy(st->data.settings.active_profile_id, profile_id, sizeof(st->data.settings.active_profile_id));
    q_strlcpy(st->selected_profile_id, profile_id, sizeof(st->selected_profile_id));
    persist_now(st);
    if (st->smoke_mode) {
        st->connected = true;
        return;
    }
    if (st->data.settings.conn_mode == QMODE_TUN && !st->is_admin && st->request_elevate_tun) {
        st->request_elevate_tun(st, true);
        return;
    }
    if (st->dispatch_job) {
        st->dispatch_job(st, QJOB_CONNECT, profile_id, NULL, NULL, 0);
    }
}

static const char *const k_transports[8] = {
    "tcp", "ws", "grpc", "http", "httpupgrade", "quic", "xhttp", "kcp"
};

static int transport_index_from_str(const char *t) {
    if (!t || !t[0] || q_strieq(t, "raw")) return 0;
    if (q_strieq(t, "websocket")) return 1;
    if (q_strieq(t, "splithttp")) return 6;
    if (q_strieq(t, "mkcp")) return 7;
    for (int i = 0; i < 8; i++) {
        if (q_strieq(t, k_transports[i])) return i;
    }
    return 0;
}

static void open_profile_dialog(QAppState *st, const QProfile *existing) {
    st->profile_dlg_open = true;
    qprofile_free(&st->profile_draft);
    qprofile_init(&st->profile_draft);
    if (existing) {
        st->profile_dlg_is_new = false;
        q_strlcpy(st->profile_dlg_edit_id, existing->id, sizeof(st->profile_dlg_edit_id));
        qprofile_copy(&st->profile_draft, existing);
        if (existing->custom_json) q_strlcpy(st->custom_json_buf, existing->custom_json, sizeof(st->custom_json_buf));
        else st->custom_json_buf[0] = '\0';
        q_strlcpy(st->vless_enc_buf,
                  (existing->vless_encryption && existing->vless_encryption[0]) ? existing->vless_encryption : "none",
                  sizeof(st->vless_enc_buf));
        q_strlcpy(st->reality_pqv_buf,
                  (existing->reality_pqv && existing->reality_pqv[0]) ? existing->reality_pqv : "",
                  sizeof(st->reality_pqv_buf));
        q_strlcpy(st->xhttp_extra_buf,
                  (existing->xhttp_extra && existing->xhttp_extra[0]) ? existing->xhttp_extra : "",
                  sizeof(st->xhttp_extra_buf));
    } else {
        st->profile_dlg_is_new = true;
        st->profile_dlg_edit_id[0] = '\0';
        const QGroup *g = current_group(st);
        if (g) q_strlcpy(st->profile_draft.group_id, g->id, sizeof(st->profile_draft.group_id));
        st->profile_draft.proto = QPROTO_VLESS;
        st->profile_draft.port = 443;
        st->profile_draft.wg_mtu = 1408;
        q_strlcpy(st->profile_draft.wg_local_address, "10.0.0.2/32", sizeof(st->profile_draft.wg_local_address));
        q_strlcpy(st->profile_draft.congestion_control, "bbr", sizeof(st->profile_draft.congestion_control));
        q_strlcpy(st->profile_draft.udp_relay_mode, "native", sizeof(st->profile_draft.udp_relay_mode));
        st->custom_json_buf[0] = '\0';
        q_strlcpy(st->vless_enc_buf, "none", sizeof(st->vless_enc_buf));
        st->reality_pqv_buf[0] = '\0';
        st->xhttp_extra_buf[0] = '\0';
    }

    st->proto_combo_idx = (int)st->profile_draft.proto;
    if (st->profile_draft.tls.reality_enabled) st->tls_mode_idx = 2;
    else if (st->profile_draft.tls.enabled) st->tls_mode_idx = 1;
    else st->tls_mode_idx = 0;

    st->transport_idx = transport_index_from_str(st->profile_draft.transport.type);
}

static const char *const k_rule_match_types[9] = {
    "domain_suffix", "domain", "domain_keyword", "domain_regex",
    "ip_cidr", "process_name", "port", "protocol", "rule_set"
};

static const int k_auto_update_mins[5] = { 0, 60, 360, 720, 1440 };

static int auto_update_idx_from_mins(int mins) {
    for (int i = 0; i < 5; i++) {
        if (k_auto_update_mins[i] == mins) return i;
    }
    return 0;
}

static void format_sub_time(int64_t ts, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (ts <= 0) {
        q_strlcpy(out, "Never", cap);
        return;
    }
    int64_t now = (int64_t)time(NULL);
    int64_t diff = now - ts;
    if (diff >= 0 && diff < 60) {
        q_strlcpy(out, "Just now", cap);
    } else if (diff >= 60 && diff < 3600) {
        snprintf(out, cap, "%lldm ago", (long long)(diff / 60));
    } else if (diff >= 3600 && diff < 86400) {
        snprintf(out, cap, "%lldh ago", (long long)(diff / 3600));
    } else {
        time_t t = (time_t)ts;
        struct tm tmv;
        memset(&tmv, 0, sizeof(tmv));
#ifdef _WIN32
        localtime_s(&tmv, &t);
#else
        struct tm *ptm = localtime(&t);
        if (ptm) tmv = *ptm;
#endif
        snprintf(out, cap, "%04d-%02d-%02d %02d:%02d",
                 tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
    }
}

static bool token_list_contains(const char *list, const char *tok) {
    if (!list || !list[0] || !tok || !tok[0]) return false;
    const char *p = list;
    while (*p) {
        while (*p == ',' || *p == ';' || *p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != ',' && *p != ';' && *p != '\r' && *p != '\n') p++;
        const char *e = p;
        while (e > s && (e[-1] == ' ' || e[-1] == '\t')) e--;
        size_t len = (size_t)(e - s);
        if (len == strlen(tok) && _strnicmp(s, tok, len) == 0) return true;
    }
    return false;
}

static void append_token_unique(char *dst, size_t cap, const char *tok) {
    if (!dst || cap == 0 || !tok || !tok[0]) return;
    if (token_list_contains(dst, tok)) return;
    size_t len = strlen(dst);
    while (len > 0 && (dst[len - 1] == ' ' || dst[len - 1] == '\t' || dst[len - 1] == ',' ||
                       dst[len - 1] == '\n' || dst[len - 1] == '\r')) {
        dst[--len] = '\0';
    }
    if (len > 0) q_strlcat(dst, ", ", cap);
    q_strlcat(dst, tok, cap);
}

static void append_tokens_csv_unique(char *dst, size_t cap, const char *csv) {
    if (!dst || cap == 0 || !csv || !csv[0]) return;
    char *copy = q_strdup(csv);
    if (!copy) return;
    char *p = copy;
    while (*p) {
        while (*p == ',' || *p == ';' || *p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *s = p;
        while (*p && *p != ',' && *p != ';' && *p != '\r' && *p != '\n') p++;
        char *e = p;
        if (*p) *p++ = '\0';
        while (e > s && (e[-1] == ' ' || e[-1] == '\t')) *--e = '\0';
        if (*s) append_token_unique(dst, cap, s);
    }
    free(copy);
}

static void open_qr_for_profile(QAppState *st, const QProfile *p) {
    if (!st || !p) return;
    char *link = qprofile_export_link(p);
    if (link) {
        qstate_open_qr(st, p->name, link);
        free(link);
    } else {
        qstate_open_qr(st, p->name, NULL);
        q_strlcpy(st->qr_err, "Custom JSON profiles do not map to a single share URI. Use Copy Config JSON instead.", sizeof(st->qr_err));
    }
}

static void open_config_viewer(QAppState *st, const QProfile *p) {
    if (!st || !p) return;
    snprintf(st->cfg_view_title, sizeof(st->cfg_view_title), "%s (%s)", p->name, qproto_short(p->proto));
    char *json = qconfig_build_profile_outbound_json(p);
    if (json) {
        q_strlcpy(st->cfg_view_json, json, sizeof(st->cfg_view_json));
        free(json);
    } else {
        q_strlcpy(st->cfg_view_json, "// Failed to format outbound JSON for this profile.", sizeof(st->cfg_view_json));
    }
    st->cfg_view_open = true;
}

static void open_move_dialog(QAppState *st, bool use_batch, const char *single_id) {
    if (!st) return;
    st->move_use_batch = use_batch;
    q_strlcpy(st->move_single_id, single_id ? single_id : "", sizeof(st->move_single_id));
    st->move_group_idx = st->selected_group_idx;
    if (st->data.group_count > 1 && st->move_group_idx == st->selected_group_idx) {
        st->move_group_idx = (st->selected_group_idx + 1) % st->data.group_count;
    }
    st->move_dlg_open = true;
}

static void copy_profile_link_single(QAppState *st, const QProfile *p) {
    if (!st || !p) return;
    char *link = qprofile_export_link(p);
    if (link) {
        if(!qsys_set_clipboard_utf8(link)) { free(link); qstate_push_toast(st,CUI_TONE_WARNING,"Clipboard is busy","Try copying again."); return; }
        free(link);
        qstate_push_toast(st, CUI_TONE_SUCCESS, "Share link copied", p->name);
    } else {
        qstate_push_toast(st, CUI_TONE_WARNING, "Cannot export URI", "Custom JSON profiles do not map to a single share link.");
    }
}

static void copy_profile_json_single(QAppState *st, const QProfile *p) {
    if (!st || !p) return;
    char *json = qconfig_build_profile_outbound_json(p);
    if (json) {
        if(!qsys_set_clipboard_utf8(json)) { free(json); qstate_push_toast(st,CUI_TONE_WARNING,"Clipboard is busy","Try copying again."); return; }
        free(json);
        qstate_push_toast(st, CUI_TONE_SUCCESS, "Config JSON copied", p->name);
    } else {
        qstate_push_toast(st, CUI_TONE_WARNING, "JSON export failed", p->name);
    }
}

static void copy_profile_obfs_single(QAppState *st, const QProfile *p) {
    if (!st || !p) return;
    char *link = qprofile_export_link(p);
    if (!link) {
        qstate_push_toast(st, CUI_TONE_WARNING, "Cannot export", "Profile has no standard link.");
        return;
    }
    char obfs[8192];
    if (qpersian_obfs_encode(link, obfs, sizeof(obfs))) {
        if(!qsys_set_clipboard_utf8(obfs)) { free(link); qstate_push_toast(st,CUI_TONE_WARNING,"Clipboard is busy","Try copying again."); return; }
        qstate_push_toast(st, CUI_TONE_SUCCESS, "Persian SMS config copied", "Copied to clipboard.");
    } else {
        qstate_push_toast(st, CUI_TONE_DANGER, "Encoding failed", "Cannot obfuscate link.");
    }
    free(link);
}

static void copy_profile_deep_single(QAppState *st, const QProfile *p) {
    if (!st || !p) return;
    char *link = qprofile_export_link(p);
    if (!link) {
        qstate_push_toast(st, CUI_TONE_WARNING, "Cannot export", "Profile has no standard link.");
        return;
    }
    char deep[8192];
    if (qarch_build_deep_link(link, deep, sizeof(deep))) {
        if(!qsys_set_clipboard_utf8(deep)) { free(link); qstate_push_toast(st,CUI_TONE_WARNING,"Clipboard is busy","Try copying again."); return; }
        qstate_push_toast(st, CUI_TONE_SUCCESS, "Deep link copied", deep);
    } else {
        qstate_push_toast(st, CUI_TONE_DANGER, "Deep link failed", "Cannot create qarch:// link.");
    }
    free(link);
}

static void open_push_dialog(QAppState *st, const char *title, const char *payload, bool is_sub) {
    if (!st) return;
    st->push_dlg_open = true;
    st->push_dlg_tab = 0;
    st->push_target_id[0] = '\0';
    st->push_is_sub = is_sub;
    st->push_sending = false;
    st->push_status_msg[0] = '\0';
    q_strlcpy(st->push_content_title, title ? title : "Config", sizeof(st->push_content_title));
    q_strlcpy(st->push_content_payload, payload ? payload : "", sizeof(st->push_content_payload));
}

static void copy_profiles_batch_links(QAppState *st, const char *group_id, bool selected_only) {
    if (!st) return;
    QBuf b;
    qbuf_init(&b);
    int n = 0;
    for (int i = 0; i < st->data.profile_count; i++) {
        const QProfile *p = &st->data.profiles[i];
        bool match = selected_only
                         ? qstate_is_selected(st, p->id)
                         : (!group_id || !group_id[0] || q_streq(p->group_id, group_id));
        if (!match) continue;
        char *uri = qprofile_export_link(p);
        if (uri) {
            if (n > 0) qbuf_append_byte(&b, '\n');
            qbuf_append_cstr(&b, uri);
            free(uri);
            n++;
        }
    }
    if (n > 0 && b.data) {
        if(!qsys_set_clipboard_utf8(b.data)) { qbuf_free(&b); qstate_push_toast(st,CUI_TONE_WARNING,"Clipboard is busy","Try copying again."); return; }
        char msg[64];
        snprintf(msg, sizeof(msg), "Copied %d share link(s)", n);
        qstate_push_toast(st, CUI_TONE_SUCCESS, msg, "Paste into any compatible client");
    } else {
        qstate_push_toast(st, CUI_TONE_WARNING, "Nothing to copy", "No exportable profile URIs in selection.");
    }
    qbuf_free(&b);
}

static void dispatch_selected_test(QAppState *st, QJobKind kind, bool auto_connect) {
    if (!st) return;
    if (st->smoke_mode) {
        qstate_push_toast(st, CUI_TONE_SUCCESS,
                          auto_connect ? "Connected best node" : "Probe completed",
                          "Tested selected profiles in preview mode.");
        return;
    }
    if (!st->dispatch_job || st->sel_count <= 0) return;
    QBatchTagTarget *targets = (QBatchTagTarget *)calloc((size_t)st->sel_count, sizeof(QBatchTagTarget));
    if (!targets) return;
    int tcnt = 0;
    for (int i = 0; i < st->sel_count; i++) {
        const QProfile *p = qappdata_find_profile(&st->data, st->sel_ids[i]);
        if (p) {
            snprintf(targets[tcnt].tag, sizeof(targets[tcnt].tag), "p-%d", tcnt);
            q_strlcpy(targets[tcnt].profile_id, p->id, sizeof(targets[tcnt].profile_id));
            tcnt++;
        }
    }
    if (tcnt > 0) {
        st->dispatch_job(st, kind, NULL, auto_connect ? "__auto_connect__" : NULL, targets, tcnt);
    }
    free(targets);
}

static void start_sync_all_subs(QAppState *st) {
    if (!st) return;
    if (st->smoke_mode) {
        qstate_push_toast(st, CUI_TONE_SUCCESS, "Synced all subscriptions", "Preview feeds verified up-to-date.");
        return;
    }
    st->sync_all_count = 0;
    st->sync_all_idx = 0;
    for (int i = 0; i < st->data.group_count && st->sync_all_count < 32; i++) {
        const QGroup *g = &st->data.groups[i];
        if (g->is_subscription && g->sub_url[0]) {
            q_strlcpy(st->sync_all_queue[st->sync_all_count++], g->id, sizeof(st->sync_all_queue[0]));
        }
    }
    if (st->sync_all_count > 0 && st->dispatch_job) {
        const QGroup *first = qappdata_find_group(&st->data, st->sync_all_queue[0]);
        if (first) {
            st->dispatch_job(st, QJOB_SYNC_SUBSCRIPTION, first->id, first->sub_url, NULL, 0);
        }
    } else {
        qstate_push_toast(st, CUI_TONE_INFO, "No subscription feeds", "Create a subscription group with a URL first.");
    }
}

static void sync_proxy_bypass_from_dns(QAppState *st) {
    if (!st) return;
    append_tokens_csv_unique(st->data.settings.proxy_bypass, sizeof(st->data.settings.proxy_bypass),
                             "localhost;127.*;10.*;172.16.*;192.168.*;<local>");
    if (st->data.dns.bypass_ips[0]) {
        append_tokens_csv_unique(st->data.settings.proxy_bypass, sizeof(st->data.settings.proxy_bypass),
                                 st->data.dns.bypass_ips);
    }
    /* Append simple suffix/domain entries usable in Windows proxy override */
    if (st->data.dns.bypass_domains[0]) {
        char *copy = q_strdup(st->data.dns.bypass_domains);
        if (copy) {
            char *p = copy;
            while (*p) {
                while (*p == ',' || *p == ';' || *p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') p++;
                if (!*p) break;
                char *s = p;
                while (*p && *p != ',' && *p != ';' && *p != '\r' && *p != '\n') p++;
                char *e = p;
                if (*p) *p++ = '\0';
                while (e > s && (e[-1] == ' ' || e[-1] == '\t')) *--e = '\0';
                if (!*s || strncmp(s, "regex:", 6) == 0 || strncmp(s, "keyword:", 8) == 0) continue;
                const char *dom = s;
                if (strncmp(dom, "full:", 5) == 0) dom += 5;
                else if (strncmp(dom, "domain:", 7) == 0) dom += 7;
                else if (strncmp(dom, "suffix:", 7) == 0) dom += 7;
                char wild[128];
                if (dom[0] == '.') snprintf(wild, sizeof(wild), "*%s", dom);
                else q_strlcpy(wild, dom, sizeof(wild));
                append_token_unique(st->data.settings.proxy_bypass, sizeof(st->data.settings.proxy_bypass), wild);
            }
            free(copy);
        }
    }
    {
        char norm_bp[512];
        if (qsys_normalize_wininet_proxy_bypass(st->data.settings.proxy_bypass, norm_bp, sizeof(norm_bp))) {
            q_strlcpy(st->data.settings.proxy_bypass, norm_bp, sizeof(st->data.settings.proxy_bypass));
        }
    }
    mark_dirty(st);
    if (!st->smoke_mode && st->connected && st->data.settings.system_proxy_on_connect) {
        char err[128] = "";
        st->sys_proxy_active = qsys_set_system_proxy(
            st->data.settings.inbound_host, st->data.settings.mixed_port, st->data.settings.proxy_bypass, err, sizeof(err));
    }
    qstate_push_toast(st, CUI_TONE_SUCCESS, "Synced Windows proxy bypass", "Updated system proxy exclusion list.");
}

static void open_rule_dialog(QAppState *st, const QRouteRule *existing) {
    st->rule_dlg_open = true;
    if (existing) {
        st->rule_dlg_is_new = false;
        q_strlcpy(st->rule_dlg_id, existing->id, sizeof(st->rule_dlg_id));
        q_strlcpy(st->rule_name_buf, existing->name, sizeof(st->rule_name_buf));
        q_strlcpy(st->rule_val_buf, existing->match_value, sizeof(st->rule_val_buf));
        st->rule_action_idx = (int)existing->action;
        st->rule_enabled_buf = existing->enabled;
        st->rule_match_idx = 0;
        for (int i = 0; i < 9; i++) {
            if (q_strieq(existing->match_type, k_rule_match_types[i])) st->rule_match_idx = i;
        }
    } else {
        st->rule_dlg_is_new = true;
        st->rule_dlg_id[0] = '\0';
        st->rule_name_buf[0] = '\0';
        st->rule_val_buf[0] = '\0';
        st->rule_match_idx = 0;
        st->rule_action_idx = 0;
        st->rule_enabled_buf = true;
    }
}

static void paint_theme_toggle(cui_ctx *ui,cui_rect r,void *user) {
    (void)user;
    bool light=cui_get_theme_mode(ui)==CUI_THEME_LIGHT;
    if(r.w<120) {
        cui_draw_icon(ui,light ? CUI_ICON_SUN : CUI_ICON_MOON,(cui_rect){r.x+r.w/2-10,r.y+10,20,20},20,CUI_COLOR_FOREGROUND);
        return;
    }
    cui_draw_rect_border(ui,r,(cui_corners){12,12,12,12},CUI_COLOR_BACKGROUND,CUI_COLOR_BORDER,1);
    cui_draw_icon(ui,light ? CUI_ICON_SUN : CUI_ICON_MOON,(cui_rect){r.x+14,r.y+9,22,22},22,CUI_COLOR_FOREGROUND);
    cui_draw_text(ui,CUI_FONT_BODY,14,(cui_vec2){r.x+49,r.y+12},CUI_COLOR_FOREGROUND,light ? "Light" : "Dark",-1);
    cui_draw_rect(ui,(cui_rect){r.x+r.w-48,r.y+11,36,20},(cui_corners){10,10,10,10},light ? CUI_RGB(0x168eff) : CUI_RGB(0x27344b));
    cui_draw_circle(ui,(cui_vec2){r.x+r.w-(light ? 22 : 38),r.y+21},8,CUI_RGB(0xffffff));
}

/* ---- Page 1: Dashboard ---- */

static const char *ui_local_connect_host(const QSettings *s) {
    if (!s || s->allow_lan || !s->inbound_host[0] ||
        strcmp(s->inbound_host, "0.0.0.0") == 0 || strcmp(s->inbound_host, "::") == 0) {
        return "127.0.0.1";
    }
    return s->inbound_host;
}

/* Text clipping is measured in pixels, so long IPv6 and city names stay inside cards. */
static void draw_fit_text(cui_ctx *ui,const char *text,cui_font font,float size,float x,float y,float width,cui_color color) {
    char buf[512];
    q_strlcpy(buf,text,sizeof(buf));
    size_t len=strlen(buf);
    if(cui_measure_text(ui,font,size,buf,-1).width>width) {
        size_t lo=0,hi=len;
        float available=width-cui_measure_text(ui,font,size,"...",-1).width;
        while(lo<hi) {
            size_t mid=lo+(hi-lo+1)/2;
            while(mid<hi && ((unsigned char)buf[mid]&0xc0)==0x80) mid++;
            if(cui_measure_text(ui,font,size,buf,(int)mid).width<=available) lo=mid;
            else {
                hi=mid-1;
                while(hi>lo && ((unsigned char)buf[hi]&0xc0)==0x80) hi--;
            }
        }
        buf[lo]=0;
        q_strlcat(buf,"...",sizeof(buf));
    }
    cui_draw_text(ui,font,size,(cui_vec2){x,y},color,buf,-1);
}
typedef struct QGeoPaint {
    QAppState *st;
    const QGeoLocation *loc;
    const char *title,*badge;
    bool loading,disconnected,dns;
} QGeoPaint;
static void paint_geo_location(cui_ctx *ui,cui_rect r,void *user) {
    QGeoPaint *p=user;
    const QGeoLocation *loc=p->loc;
    cui_draw_rect_border(ui,r,(cui_corners){12,12,12,12},CUI_COLOR_SURFACE_MUTED,CUI_COLOR_BORDER_SUBTLE,1);
    cui_rect flag={r.x+16,r.y+24,43,32};
    if(loc && loc->valid && !p->disconnected && !p->dns)
        qsvg_draw_flag(ui,p->st->svg,loc->country_code,flag,4,1);
    else cui_draw_icon(ui,CUI_ICON_GLOBE,flag,26,CUI_COLOR_TEXT_MUTED);
    float x=r.x+77;
    draw_fit_text(ui,p->title,CUI_FONT_BODY,11,x,r.y+9,r.w-88,CUI_COLOR_FOREGROUND);
    char place[140]="",headline[256]="",ip[180]="";
    if(p->loading) q_strlcpy(headline,"Detecting location...",sizeof(headline));
    else if(p->dns) q_strlcpy(headline,"DNS Only",sizeof(headline));
    else if(p->disconnected) q_strlcpy(headline,"Tunnel Disconnected",sizeof(headline));
    else if(loc && loc->valid) {
        qgeo_format_place(loc,place,sizeof(place));
        snprintf(headline,sizeof(headline),"%s%s%s",loc->country,place[0] ? ", " : "",place);
        q_strlcpy(ip,loc->ip,sizeof(ip));
    } else q_strlcpy(headline,loc && loc->unavailable ? "Location unavailable" : "Not detected yet",sizeof(headline));
    bool active=!p->disconnected && p->st->connected && loc==&p->st->geo_exit;
    float bw=cui_measure_text(ui,CUI_FONT_BODY,10,p->badge,-1).width+16;
    cui_rect pill={r.x+r.w-bw-12,r.y+27,bw,21};
    cui_draw_rect(ui,pill,(cui_corners){10,10,10,10},active ? (cui_get_theme_mode(ui)==CUI_THEME_DARK ? CUI_RGB(0x063c2c) : CUI_RGB(0xc5f6df)) : (cui_get_theme_mode(ui)==CUI_THEME_DARK ? CUI_RGB(0x1d2635) : CUI_RGB(0xe0e7f1)));
    cui_draw_text(ui,CUI_FONT_BODY,10,(cui_vec2){pill.x+8,pill.y+4},active ? CUI_COLOR_SUCCESS : CUI_COLOR_TEXT_SECONDARY,p->badge,-1);
    draw_fit_text(ui,headline,CUI_FONT_MEDIUM,14,x,r.y+28,pill.x-x-8,CUI_COLOR_FOREGROUND);
    draw_fit_text(ui,ip,CUI_FONT_BODY,12,x,r.y+49,r.w-88,CUI_COLOR_TEXT_SECONDARY);
}
static void draw_geo_card(cui_ctx *ui,QAppState *st,const char *id,const char *title,const char *badge,cui_tone tone,const QGeoLocation *loc,bool loading,bool disconnected,bool dns) {
    (void)tone;
    QGeoPaint p={st,loc,title,badge,loading,disconnected,dns};
    cui_canvas(ui,id,CUI_FILL,CUI_PX(cui_viewport_size(ui).y<650 ? 65 : 73),paint_geo_location,&p,sizeof(p));
}

static void __attribute__((unused)) draw_geo_panel(cui_ctx *ui, QAppState *st) {
    QConnMode cm = st->data.settings.conn_mode;
    bool dns_only = st->connected && (cm == QMODE_DNS);

    cui_card(ui, .pad = 10, .gap = 7, .width = CUI_FILL) {
        cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
            cui_icon(ui, CUI_ICON_MAP_PIN, 18, CUI_COLOR_ACCENT);
            cui_heading(ui, "IP Geolocation", 4);
            cui_spacer(ui);
            if (cui_button(ui, "Refresh IP", .icon = CUI_ICON_REFRESH_CW, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM,
                           .loading = (st->geo_orig_loading || st->geo_exit_loading),
                           .tooltip = "On-demand IP location check (never polls in background)")) {
                if (st->smoke_mode) {
                    qstate_push_toast(st, CUI_TONE_SUCCESS, "IP Geolocation checked", "Original & VPN exit locations verified.");
                } else if (st->dispatch_job) {
                    if (!st->connected || cm != QMODE_TUN) {
                        st->dispatch_job(st, QJOB_GEO_LOOKUP, "original", "direct://", NULL, 0);
                    }
                    if (st->connected) {
                        if (cm == QMODE_TUN) {
                            st->dispatch_job(st, QJOB_GEO_LOOKUP, "exit", "direct://", NULL, 0);
                        } else if (cm == QMODE_PROXY) {
                            char proxy_uri[160];
                            snprintf(proxy_uri, sizeof(proxy_uri), "http://%s:%d",
                                     ui_local_connect_host(&st->data.settings),
                                     st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080);
                            st->dispatch_job(st, QJOB_GEO_LOOKUP, "exit", proxy_uri, NULL, 0);
                        }
                    }
                }
            }
        }

        cui_row(ui, .gap = 12, .width = CUI_FILL, .align = CUI_ALIGN_CENTER) {
            draw_geo_card(ui, st, "geo_orig_flag", "Original IP (Your Location)", "Direct ISP", CUI_TONE_NEUTRAL,
                          &st->geo_original, st->geo_orig_loading, false, false);
            cui_icon(ui,CUI_ICON_ARROW_RIGHT,22,CUI_COLOR_ACCENT);
            draw_geo_card(ui, st, "geo_exit_flag", "Exit IP (Via Tunnel)",
                          !st->connected ? "Disconnected" : (dns_only ? "DNS Only" : "Active Tunnel"),
                          !st->connected ? CUI_TONE_WARNING : (dns_only ? CUI_TONE_INFO : CUI_TONE_SUCCESS),
                          &st->geo_exit, st->geo_exit_loading, !st->connected, dns_only);
        }
    }
}


/* Dashboard cards use snapshots for paint data; actions stay on the UI thread. */
static cui_color dash_surface(cui_ctx *ui) { return cui_color_of(ui,CUI_COLOR_SURFACE); }
static void dash_card(cui_ctx *ui,cui_rect r) {
    cui_draw_rect_border(ui,r,(cui_corners){14,14,14,14},dash_surface(ui),CUI_COLOR_BORDER_SUBTLE,1);
}
static void dash_pill(cui_ctx *ui,const char *text,float x,float y,cui_color color) {
    float w=cui_measure_text(ui,CUI_FONT_MEDIUM,9,text,-1).width+14;
    cui_draw_rect(ui,(cui_rect){x,y,w,18},(cui_corners){9,9,9,9},cui_alpha(cui_color_of(ui,color),.14f));
    cui_draw_text(ui,CUI_FONT_MEDIUM,9,(cui_vec2){x+7,y+4},color,text,-1);
}
static double dash_clock(void) {
    LARGE_INTEGER f,c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart/f.QuadPart;
}
static void dash_update_metrics(QAppState *st) {
    double now=dash_clock();
    if(st->dashboard_metrics_at>0 && now-st->dashboard_metrics_at<3) return;
    st->dashboard_metrics_at=now;
    PROCESS_MEMORY_COUNTERS mem={0}; mem.cb=sizeof(mem);
    if(K32GetProcessMemoryInfo(GetCurrentProcess(),&mem,sizeof(mem))) st->dashboard_app_memory=mem.WorkingSetSize;
    st->dashboard_core_memory=0;
    if(st->core_pid) {
        HANDLE process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,st->core_pid);
        if(process) { if(K32GetProcessMemoryInfo(process,&mem,sizeof(mem))) st->dashboard_core_memory=mem.WorkingSetSize; CloseHandle(process); }
    }
    q_strlcpy(st->dashboard_lan_ip,"Unavailable",sizeof(st->dashboard_lan_ip));
    ULONG size=16384;
    IP_ADAPTER_ADDRESSES *all=malloc(size);
    if(!all) return;
    ULONG rc=GetAdaptersAddresses(AF_INET,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER,NULL,all,&size);
    if(rc==ERROR_BUFFER_OVERFLOW) {
        IP_ADAPTER_ADDRESSES *larger=realloc(all,size);
        if(!larger) { free(all); return; } all=larger;
        rc=GetAdaptersAddresses(AF_INET,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER,NULL,all,&size);
    }
    bool found=false;
    if(rc==NO_ERROR) for(IP_ADAPTER_ADDRESSES *ad=all;ad && !found;ad=ad->Next) {
        if(ad->OperStatus!=IfOperStatusUp || (ad->IfType!=6 && ad->IfType!=71)) continue;
        for(IP_ADAPTER_UNICAST_ADDRESS *ip=ad->FirstUnicastAddress;ip;ip=ip->Next) {
            if(!ip->Address.lpSockaddr || ip->Address.lpSockaddr->sa_family!=AF_INET) continue;
            uint32_t host=ntohl(((struct sockaddr_in *)ip->Address.lpSockaddr)->sin_addr.s_addr);
            if((host>>24)==127 || (host&0xffffff00u)==0xc0a88900u || (host>>16)==0xa9fe) continue;
            snprintf(st->dashboard_lan_ip,sizeof(st->dashboard_lan_ip),"%u.%u.%u.%u",host>>24,(host>>16)&255,(host>>8)&255,host&255);
            found=true; break;
        }
    }
    free(all);
}
static void dash_refresh_ip(QAppState *st) {
    if(st->smoke_mode || !st->dispatch_job) return;
    if(!st->connected || st->data.settings.conn_mode!=QMODE_TUN) st->dispatch_job(st,QJOB_GEO_LOOKUP,"original","direct://",NULL,0);
    if(st->connected && st->data.settings.conn_mode!=QMODE_DNS) {
        char proxy[160]; snprintf(proxy,sizeof(proxy),"http://%s:%d",ui_local_connect_host(&st->data.settings),st->data.settings.mixed_port);
        st->dispatch_job(st,QJOB_GEO_LOOKUP,"exit",st->data.settings.conn_mode==QMODE_TUN ? "direct://" : proxy,NULL,0);
    }
}
static void dash_sparkline(cui_ctx *ui,cui_rect r,const float *v,cui_color color) {
    float maximum=1;
    for(int i=0;i<60;i++) if(v[i]>maximum) maximum=v[i];
    cui_vec2 points[178];
    for(int k=0;k<178;k++) {
        float at=k*59.f/177.f; int i=(int)at; float t=at-i;
        float p0=v[i>0 ? i-1 : 0],p1=v[i],p2=v[i<59 ? i+1 : 59],p3=v[i<58 ? i+2 : 59];
        float h=.5f*((2*p1)+(-p0+p2)*t+(2*p0-5*p1+4*p2-p3)*t*t+(-p0+3*p1-3*p2+p3)*t*t*t);
        if(h<0) h=0;
        if(h>maximum) h=maximum;
        points[k]=(cui_vec2){r.x+r.w*k/177.f,r.y+r.h-h/maximum*(r.h-3)};
        if(k && (points[k-1].y<r.y+r.h || points[k].y<r.y+r.h)) { cui_vec2 fill[4]={{points[k-1].x,r.y+r.h},points[k-1],points[k],{points[k].x,r.y+r.h}}; cui_draw_polygon(ui,fill,4,cui_alpha(color,.09f)); }
    }
    cui_draw_polyline(ui,points,178,1.4f,color,false);
}
typedef struct QDashStatus {
    QSvgAssets *svg;
    bool connected,busy;
    char ip[64],country[8],place[140],server[256],isp[96],runtime[24],protocol[32];
} QDashStatus;
static float power_radius(float h) {
    return fminf(67,fmaxf(24,(h-168)*.29f));
}
static void session_label(cui_ctx *ui,cui_rect r,const char *s,float y,float size,cui_color color) {
    float w=fminf(r.w-24,cui_measure_text(ui,CUI_FONT_MEDIUM,size,s,-1).width);
    draw_fit_text(ui,s,CUI_FONT_MEDIUM,size,r.x+(r.w-w)/2,y,w+1,color);
}
static void paint_dash_status(cui_ctx *ui,cui_rect r,void *user) {
    QDashStatus *p=user;
    float rad=power_radius(r.h), bottom=r.y+r.h;
    cui_vec2 c={r.x+r.w/2,r.y+(r.h-(r.h<260 ? 0 : 56))/2};
    bool dark=cui_get_theme_mode(ui)==CUI_THEME_DARK;
    cui_color blue=dark ? CUI_RGB(0x79c6ff) : CUI_RGB(0x005ebc);
    cui_color accent=p->busy ? CUI_RGB(0x75849a) : p->connected ? CUI_RGB(0x009b98) : CUI_RGB(0x008aff);
    const char *state=p->busy ? "Working..." : p->connected ? "Connected" : "Disconnected";
    session_label(ui,r,state,r.y,r.h<260 ? 16 : 24,CUI_COLOR_FOREGROUND);
    session_label(ui,r,p->runtime,r.y+(r.h<260 ? 21 : 33),12,CUI_COLOR_TEXT_SECONDARY);
    float space=fminf(1,fmaxf(0,(r.h-240)/160));
    for(int i=3;i>0;i--) {
        float radius=rad+(2+space*7)*i;
        cui_draw_circle(ui,c,radius,cui_alpha(accent,.05f));
        cui_draw_arc(ui,c,radius,0,6.2831853f,1,cui_alpha(accent,.18f));
    }
    cui_vec2 m=cui_mouse_pos(ui);
    bool hover=hypotf(m.x-c.x,m.y-c.y)<rad;
    cui_draw_circle(ui,c,rad,hover && !p->busy ? (p->connected ? CUI_RGB(0x007b79) : CUI_RGB(0x006ad9)) : accent);
    float k=rad*.33f;
    cui_draw_arc(ui,c,k,-.94f,4.08f,rad*.065f,CUI_RGB(0xffffff));
    cui_draw_line(ui,(cui_vec2){c.x,c.y-k*1.36f},(cui_vec2){c.x,c.y},rad*.065f,CUI_RGB(0xffffff));
    session_label(ui,r,p->busy ? "Please wait" : p->connected ? "Disconnect" : "Connect",c.y+rad+10+space*29,12,blue);
    if(r.h<260) {
        session_label(ui,r,p->server,bottom-32,12,CUI_COLOR_FOREGROUND);
        session_label(ui,r,p->ip,bottom-16,11,CUI_COLOR_TEXT_SECONDARY);
        return;
    }
    float x=r.x+12;
    if(p->country[0]) qsvg_draw_flag(ui,p->svg,p->country,(cui_rect){x,bottom-73,24,17},3,1);
    else cui_draw_icon(ui,CUI_ICON_GLOBE,(cui_rect){x,bottom-74,18,18},18,blue);
    draw_fit_text(ui,p->ip,CUI_FONT_DISPLAY,16,x+34,bottom-76,r.w-124,CUI_COLOR_FOREGROUND);
    dash_pill(ui,p->protocol,r.x+r.w-74,bottom-75,blue);
    draw_fit_text(ui,p->server,CUI_FONT_MEDIUM,13,x,bottom-52,r.w-24,CUI_COLOR_FOREGROUND);
    draw_fit_text(ui,p->place,CUI_FONT_BODY,11,x,bottom-32,r.w-24,CUI_COLOR_TEXT_SECONDARY);
    draw_fit_text(ui,p->isp,CUI_FONT_BODY,10,x,bottom-16,r.w-24,CUI_COLOR_TEXT_MUTED);
}
typedef struct QDashSpeed { bool upload; char speed[48],total[48],peak[48]; float samples[60]; } QDashSpeed;
static void paint_dash_speed(cui_ctx *ui,cui_rect r,void *user) {
    QDashSpeed *p=user; dash_card(ui,r);
    cui_color color=p->upload ? CUI_COLOR_SUCCESS : CUI_RGB(0x008aff);
    cui_draw_icon(ui,p->upload ? CUI_ICON_ARROW_UP : CUI_ICON_ARROW_DOWN,(cui_rect){r.x+14,r.y+15,14,14},13,color);
    cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){r.x+33,r.y+16},CUI_COLOR_TEXT_SECONDARY,p->upload ? "Upload" : "Download",-1);
    draw_fit_text(ui,p->speed,CUI_FONT_DISPLAY,22,r.x+15,r.y+42,r.w-26,CUI_COLOR_FOREGROUND);
    char total[64]; snprintf(total,sizeof(total),"Total %s",p->total);
    cui_draw_text(ui,CUI_FONT_BODY,10,(cui_vec2){r.x+15,r.y+75},CUI_COLOR_TEXT_MUTED,total,-1);
    char peak[64]; snprintf(peak,sizeof(peak),"Peak %s",p->peak);
    if(r.h>120) draw_fit_text(ui,peak,CUI_FONT_BODY,10,r.x+15,r.y+92,r.w-27,CUI_COLOR_TEXT_MUTED);
    float h=r.h>120 ? 30 : 12;
    dash_sparkline(ui,(cui_rect){r.x+13,r.y+r.h-h-4,r.w-26,h},p->samples,color);
}
typedef struct QDashMini { int kind; bool on,core,dns; char title[48],value[96],line1[128],line2[96]; float fraction; } QDashMini;
static void paint_dash_mini(cui_ctx *ui,cui_rect r,void *user) {
    QDashMini *p=user;
    if(p->kind) cui_draw_line(ui,(cui_vec2){r.x,r.y+16},(cui_vec2){r.x,r.y+r.h-16},1,CUI_COLOR_BORDER);
    const char *icons[]={CUI_ICON_SERVER,CUI_ICON_FOLDER,CUI_ICON_SHIELD,CUI_ICON_CPU};
    cui_draw_icon(ui,icons[p->kind],(cui_rect){r.x+13,r.y+13,13,13},13,CUI_COLOR_TEXT_MUTED);
    cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){r.x+31,r.y+14},CUI_COLOR_TEXT_SECONDARY,p->title,-1);
    draw_fit_text(ui,p->value,CUI_FONT_DISPLAY,p->kind==2 ? 15 : 16,r.x+13,r.y+34,r.w-26,CUI_COLOR_FOREGROUND);
    if(p->kind==0) {
        cui_rect toggle={r.x+10,r.y+r.h-35,r.w-20,27};
        cui_draw_rect(ui,toggle,(cui_corners){12,12,12,12},CUI_COLOR_SURFACE_MUTED);
        cui_draw_text(ui,CUI_FONT_MEDIUM,10,(cui_vec2){toggle.x+9,toggle.y+8},CUI_COLOR_TEXT_SECONDARY,"Allow LAN",-1);
        cui_draw_rect(ui,(cui_rect){toggle.x+toggle.w-41,toggle.y+5,31,18},(cui_corners){9,9,9,9},p->on ? CUI_COLOR_ACCENT : CUI_COLOR_BORDER_STRONG);
        cui_draw_circle(ui,(cui_vec2){toggle.x+toggle.w-(p->on ? 19 : 33),toggle.y+14},6,CUI_RGB(0xffffff));
    } else if(p->kind==2) {
        cui_draw_circle(ui,(cui_vec2){r.x+17,r.y+r.h-23},3,p->core ? CUI_COLOR_SUCCESS : CUI_COLOR_TEXT_MUTED);
        draw_fit_text(ui,p->line1,CUI_FONT_BODY,10,r.x+28,r.y+r.h-29,r.w-39,CUI_COLOR_TEXT_SECONDARY);
    } else {
        draw_fit_text(ui,p->line1,CUI_FONT_BODY,10,r.x+13,r.y+57,r.w-26,CUI_COLOR_TEXT_SECONDARY);
        if(p->kind==3) draw_fit_text(ui,p->line2,CUI_FONT_BODY,10,r.x+13,r.y+72,r.w-26,CUI_COLOR_TEXT_MUTED);
        cui_rect track={r.x+13,r.y+r.h-13,r.w-26,4};
        cui_draw_rect(ui,track,(cui_corners){2,2,2,2},CUI_COLOR_SURFACE_MUTED);
        if(p->fraction>0) cui_draw_rect(ui,(cui_rect){track.x,track.y,track.w*fminf(p->fraction,1),4},(cui_corners){2,2,2,2},CUI_COLOR_ACCENT);
    }
}
typedef struct QDashToggle { const char *label; bool on; float progress; } QDashToggle;
static void paint_dash_toggle(cui_ctx *ui,cui_rect r,void *user) {
    QDashToggle *p=user;
    cui_draw_rect(ui,r,(cui_corners){10,10,10,10},dash_surface(ui));
    draw_fit_text(ui,p->label,CUI_FONT_MEDIUM,12,r.x+12,r.y+(r.h-14)/2,r.w-68,CUI_COLOR_FOREGROUND);
    cui_draw_rect(ui,(cui_rect){r.x+r.w-49,r.y+(r.h-21)/2,36,21},(cui_corners){11,11,11,11},cui_mix(cui_color_of(ui,CUI_COLOR_BORDER_STRONG),cui_color_of(ui,CUI_COLOR_ACCENT),p->progress));
    cui_draw_circle(ui,(cui_vec2){r.x+r.w-38+15*p->progress,r.y+r.h/2},8,CUI_RGB(0xffffff));
}
typedef struct QDashServer { QSvgAssets *svg; char name[256],endpoint[320],country[8],latency[24]; bool active,connected; } QDashServer;
static void paint_dash_server(cui_ctx *ui,cui_rect r,void *user) {
    QDashServer *p=user;
    if(p->active) cui_draw_rect(ui,(cui_rect){r.x,r.y+2,r.w,r.h-4},(cui_corners){9,9,9,9},CUI_COLOR_ACCENT_SUBTLE);
    if(p->country[0]) qsvg_draw_flag(ui,p->svg,p->country,(cui_rect){r.x+11,r.y+15,24,18},3,1);
    else cui_draw_icon(ui,CUI_ICON_SERVER,(cui_rect){r.x+12,r.y+14,21,21},20,CUI_COLOR_TEXT_MUTED);
    draw_fit_text(ui,p->name,CUI_FONT_MEDIUM,12,r.x+45,r.y+10,r.w-132,CUI_COLOR_FOREGROUND);
    draw_fit_text(ui,p->endpoint,CUI_FONT_BODY,10,r.x+45,r.y+29,r.w-132,CUI_COLOR_TEXT_MUTED);
    cui_draw_text(ui,CUI_FONT_BODY,10,(cui_vec2){r.x+r.w-81,r.y+20},CUI_COLOR_TEXT_SECONDARY,p->latency,-1);
    cui_draw_icon(ui,p->connected ? CUI_ICON_PAUSE : CUI_ICON_PLAY,(cui_rect){r.x+r.w-30,r.y+16,18,18},16,p->active ? CUI_COLOR_ACCENT : CUI_COLOR_TEXT_MUTED);
}
typedef struct QDashGroup { char label[128]; bool selected; } QDashGroup;
static void paint_dash_group(cui_ctx *ui,cui_rect r,void *user) {
    QDashGroup *p=user;
    cui_draw_rect(ui,r,(cui_corners){8,8,8,8},p->selected ? CUI_COLOR_ACCENT_SUBTLE : CUI_COLOR_SURFACE_MUTED);
    draw_fit_text(ui,p->label,CUI_FONT_MEDIUM,10,r.x+12,r.y+9,r.w-24,p->selected ? CUI_COLOR_FOREGROUND : CUI_COLOR_TEXT_SECONDARY);
}
typedef struct QDashConnection { char app[96],destination[256],traffic[32]; bool direct; } QDashConnection;
static void paint_dash_connection(cui_ctx *ui,cui_rect r,void *user) {
    QDashConnection *p=user;
    cui_draw_line(ui,(cui_vec2){r.x,r.y+r.h},(cui_vec2){r.x+r.w,r.y+r.h},1,CUI_COLOR_BORDER_SUBTLE);
    cui_draw_circle(ui,(cui_vec2){r.x+5,r.y+15},3,p->direct ? CUI_COLOR_TEXT_MUTED : CUI_COLOR_ACCENT);
    draw_fit_text(ui,p->app,CUI_FONT_MEDIUM,10,r.x+15,r.y+6,r.w-78,CUI_COLOR_FOREGROUND);
    draw_fit_text(ui,p->destination,CUI_FONT_BODY,9,r.x+15,r.y+22,r.w-78,CUI_COLOR_TEXT_MUTED);
    draw_fit_text(ui,p->traffic,CUI_FONT_BODY,9,r.x+r.w-56,r.y+15,56,CUI_COLOR_TEXT_SECONDARY);
}
static void profile_copy_items(cui_ctx *ui,QAppState *st,const QProfile *p) {
    if(cui_menu_item(ui,"Copy link",.icon=CUI_ICON_COPY)) copy_profile_link_single(st,p);
    if(cui_menu_item(ui,"Copy JSON",.icon=CUI_ICON_COPY)) copy_profile_json_single(st,p);
    if(cui_menu_item(ui,"Copy server address",.icon=CUI_ICON_SERVER)) {
        char ep[512];
        snprintf(ep,sizeof(ep),strchr(p->server,':') && p->server[0]!='[' ? "[%s]:%d" : "%s:%d",p->server,p->port);
        bool ok=qsys_set_clipboard_utf8(ep);
        qstate_push_toast(st,ok?CUI_TONE_SUCCESS:CUI_TONE_WARNING,ok?"Endpoint copied":"Clipboard is busy",NULL);
    }
}

static void server_context(cui_ctx *ui,QAppState *st,const QProfile *p,const char *id) {
    if(!p) return;
    cui_context_menu(ui,id) {
        profile_copy_items(ui,st,p);
        cui_menu_separator(ui);
        if(cui_menu_item(ui,"Share QR code",.icon=CUI_ICON_GRID_3X3)) open_qr_for_profile(st,p);
        if(cui_menu_item(ui,"Edit",.icon=CUI_ICON_PENCIL)) open_profile_dialog(st,p);
        if(cui_menu_item(ui,"Test latency",.icon=CUI_ICON_ZAP,.disabled=st->busy))
            dispatch_group_test(st,QJOB_URL_TEST,NULL,p->id,false);
    }
}

static void stream_context(cui_ctx *ui,QAppState *st,const QPbConnMeta *c) {
    cui_push_id(ui,c->id && *c->id ? c->id : (c->dest ? c->dest : "stream"));
    cui_context_menu(ui,"stream-menu") {
        const char *dest=c->dest && *c->dest ? c->dest : c->domain;
        if(cui_menu_item(ui,"Copy destination",.icon=CUI_ICON_COPY,.disabled=!dest || !*dest)) {
            bool ok=qsys_set_clipboard_utf8(dest);
            qstate_push_toast(st,ok?CUI_TONE_SUCCESS:CUI_TONE_WARNING,ok?"Destination copied":"Clipboard is busy",NULL);
        }
        const QProfile *p=qappdata_find_profile(&st->data,st->data.settings.active_profile_id);
        if(p) {
            cui_menu_separator(ui);
            cui_text(ui,"Active profile",.size=11,.color=CUI_COLOR_TEXT_MUTED);
            profile_copy_items(ui,st,p);
        }
    }
    cui_pop_id(ui);
}

#include "dashboard.inc"

/* ---- Page 2: Profiles ---- */

static void open_group_dialog(QAppState *st, const QGroup *existing) {
    st->group_dlg_open = true;
    if (existing) {
        st->group_dlg_is_new = false;
        q_strlcpy(st->group_dlg_id, existing->id, sizeof(st->group_dlg_id));
        q_strlcpy(st->group_name_buf, existing->name, sizeof(st->group_name_buf));
        q_strlcpy(st->group_url_buf, existing->sub_url, sizeof(st->group_url_buf));
        q_strlcpy(st->group_ua_buf, existing->user_agent[0] ? existing->user_agent : "QarchDesktop/1.0", sizeof(st->group_ua_buf));
        st->group_is_sub = existing->is_subscription;
        st->group_auto_connect_best = existing->auto_connect_best;
        st->group_auto_update_idx = auto_update_idx_from_mins(existing->auto_update_minutes);
    } else {
        st->group_dlg_is_new = true;
        st->group_dlg_id[0] = '\0';
        st->group_name_buf[0] = '\0';
        st->group_url_buf[0] = '\0';
        q_strlcpy(st->group_ua_buf, "QarchDesktop/1.0", sizeof(st->group_ua_buf));
        st->group_is_sub = false;
        st->group_auto_connect_best = false;
        st->group_auto_update_idx = 0;
    }
}

static void dispatch_group_test(QAppState *st, QJobKind kind, const char *group_id, const char *only_id, bool auto_connect) {
    if (st->smoke_mode) {
        qstate_push_toast(st, CUI_TONE_SUCCESS,
                          auto_connect ? "Connected best node" : "Probe completed",
                          auto_connect ? "Lowest-ping server (21 ms) activated in preview mode."
                                       : "Updated benchmark metrics in preview mode.");
        return;
    }
    if (!st->dispatch_job) return;
    QBatchTagTarget *targets = (QBatchTagTarget *)calloc((size_t)(st->data.profile_count + 1), sizeof(QBatchTagTarget));
    if (!targets) return;
    int tcnt = 0;
    for (int i = 0; i < st->data.profile_count; i++) {
        const QProfile *p = &st->data.profiles[i];
        bool match = (only_id && only_id[0]) ? q_streq(p->id, only_id) : (!group_id || !group_id[0] || q_streq(p->group_id, group_id));
        if (match) {
            snprintf(targets[tcnt].tag, sizeof(targets[tcnt].tag), "p-%d", tcnt);
            q_strlcpy(targets[tcnt].profile_id, p->id, sizeof(targets[tcnt].profile_id));
            tcnt++;
        }
    }
    /* Round-robin scheduling: rotate the probe start offset so repeated Auto
     * Connection runs do not always queue the same nodes first. Selection stays
     * least-latency; rotation also breaks equal-latency ties in round-robin order. */
    if (auto_connect && tcnt > 1) {
        int rot = st->auto_connection_rr % tcnt;
        if (rot > 0) {
            QBatchTagTarget *tmp = (QBatchTagTarget *)calloc((size_t)rot, sizeof(QBatchTagTarget));
            if (tmp) {
                memcpy(tmp, targets, (size_t)rot * sizeof(QBatchTagTarget));
                memmove(targets, targets + rot, (size_t)(tcnt - rot) * sizeof(QBatchTagTarget));
                memcpy(targets + (tcnt - rot), tmp, (size_t)rot * sizeof(QBatchTagTarget));
                free(tmp);
            }
        }
        st->auto_connection_rr = (st->auto_connection_rr + 1) % 104729;
    }
    if (tcnt > 0) {
        st->dispatch_job(st, kind, group_id, auto_connect ? "__auto_connect__" : only_id, targets, tcnt);
    } else {
        qstate_push_toast(st, CUI_TONE_WARNING, "No profiles in group", "Import or create a profile first.");
    }
    free(targets);
}

enum {
    ROW_ACT_NONE = 0,
    ROW_ACT_PASTE,
    ROW_ACT_CONNECT,
    ROW_ACT_DISCONNECT,
    ROW_ACT_ACTIVATE,
    ROW_ACT_EDIT,
    ROW_ACT_DUPLICATE,
    ROW_ACT_MOVE,
    ROW_ACT_COPY_URI,
    ROW_ACT_COPY_OBFS,
    ROW_ACT_COPY_DEEP,
    ROW_ACT_PUSH,
    ROW_ACT_COPY_JSON,
    ROW_ACT_COPY_ADDR,
    ROW_ACT_QR,
    ROW_ACT_VIEW_JSON,
    ROW_ACT_TEST,
    ROW_ACT_IP_TEST,
    ROW_ACT_CLEAR_RESULTS,
    ROW_ACT_RESET_USAGE,
    ROW_ACT_DELETE
};


static bool profile_matches(const QProfile *p,const QGroup *g,const char *query) {
    return (!g || q_streq(p->group_id,g->id)) && (!query[0] || q_contains_ci(p->name,query) || q_contains_ci(p->server,query) || q_contains_ci(qproto_name(p->proto),query));
}
static void profiles_copy(QAppState *st) {
    if(st->sel_count) copy_profiles_batch_links(st,NULL,true);
    else {
        QProfile *p=qappdata_find_profile(&st->data,st->selected_profile_id);
        if(p) copy_profile_link_single(st,p);
        else qstate_push_toast(st,CUI_TONE_INFO,"Select a server first",NULL);
    }
}
static bool import_subscription(QAppState *st,const char *text) {
    char url[512];
    if(!qlink_subscription_url(text,url,sizeof(url))) return false;
    QGroup *group=NULL;
    for(int i=0;i<st->data.group_count;i++) if(st->data.groups[i].is_subscription && q_streq(st->data.groups[i].sub_url,url)) { group=&st->data.groups[i]; st->selected_group_idx=i; break; }
    if(!group) {
        QGroup new_group={0}; q_gen_uuid(new_group.id,sizeof(new_group.id));
        const char *host=strstr(url,"://")+3;
        size_t n=strcspn(host,"/:?#"); if(n>=sizeof(new_group.name)) n=sizeof(new_group.name)-1;
        memcpy(new_group.name,host,n); new_group.name[n]=0;
        new_group.is_subscription=true; q_strlcpy(new_group.sub_url,url,sizeof(new_group.sub_url));
        q_strlcpy(new_group.user_agent,"QarchDesktop/1.0",sizeof(new_group.user_agent));
        group=qappdata_add_group(&st->data,&new_group);
        if(!group) { qstate_push_toast(st,CUI_TONE_DANGER,"Could not add subscription",NULL); return true; }
        st->selected_group_idx=st->data.group_count-1;
    }
    q_strlcpy(st->data.settings.active_group_id,group->id,sizeof(st->data.settings.active_group_id));
    st->profile_search[0]=0; qstate_clear_selection(st); persist_now(st);
    if(st->dispatch_job && !st->smoke_mode) st->dispatch_job(st,QJOB_SYNC_SUBSCRIPTION,group->id,group->sub_url,NULL,0);
    qstate_push_toast(st,CUI_TONE_INFO,"Subscription detected",st->smoke_mode ? "Feed added" : "Downloading servers into its group...");
    return true;
}
static void profiles_paste(cui_ctx *ui,QAppState *st) {
    char *clip=qsys_get_clipboard_utf8();
    if(!clip || !clip[0]) { free(clip); qstate_push_toast(st,CUI_TONE_INFO,"Clipboard is empty","Copy a server link, then paste it here."); return; }
    if(import_subscription(st,clip)) { free(clip); return; }
    const QGroup *g=current_group(st);
    QProfile *parsed=NULL; int count=0; char err[256]="";
    int result=qlink_parse_batch(clip,g ? g->id : "default",&parsed,&count,err,sizeof(err));
    int added=0;
    for(int i=0;i<count;i++) {
        if(result>0 && qappdata_add_profile(&st->data,&parsed[i])) {
            if(added==0) {
                q_strlcpy(st->selected_profile_id,parsed[i].id,sizeof(st->selected_profile_id));
                if(!st->data.settings.active_profile_id[0]) q_strlcpy(st->data.settings.active_profile_id,parsed[i].id,sizeof(st->data.settings.active_profile_id));
            }
            added++;
        }
        qprofile_free(&parsed[i]);
    }
    free(parsed);
    if(added>0) {
        cui_scroll_to(ui,"profile-list",0);
        st->profile_search[0]=0;
        qstate_clear_selection(st);
        persist_now(st);
        char note[64]; snprintf(note,sizeof(note),"Added %d server%s",added,added==1 ? "" : "s");
        qstate_push_toast(st,CUI_TONE_SUCCESS,note,g ? g->name : "Default");
    } else {
        st->import_dlg_open=true;
        q_strlcpy(st->import_buf,clip,sizeof(st->import_buf));
        qstate_push_toast(st,CUI_TONE_INFO,"Review clipboard content",err[0] ? err : "Paste a server link or use Groups for subscriptions.");
    }
    free(clip);
}
/* The comparator is used synchronously on the UI thread only. */
static const QAppData *profile_sort_data;
static cui_table_sort profile_sort_order;
static int compare_profile_indices(const void *va,const void *vb) {
    int ia=*(const int *)va,ib=*(const int *)vb;
    const QProfile *a=&profile_sort_data->profiles[ia],*b=&profile_sort_data->profiles[ib];
    int cmp=0;
    if(profile_sort_order.column==1) cmp=_stricmp(a->name,b->name);
    else if(profile_sort_order.column==3) {
        int pa=a->latency_ms>0 ? a->latency_ms : 2147483647;
        int pb=b->latency_ms>0 ? b->latency_ms : 2147483647;
        cmp=(pa>pb)-(pa<pb);
    }
    if(cmp && profile_sort_order.descending) cmp=-cmp;
    return cmp ? cmp : (ia>ib)-(ia<ib);
}
typedef struct QProfileRowPaint { char name[256],server[256],country[8]; QSvgAssets *svg; int port,latency_ms; QProto proto; bool selected,checked,connected,hover; } QProfileRowPaint;
#include "profile_style.inc"
static int profile_menu_items(cui_ctx *ui,QAppState *st,const QProfile *p) {
    int action=ROW_ACT_NONE;
    bool connected=st->connected && q_streq(p->id,st->data.settings.active_profile_id);
    if(cui_menu_item(ui,connected ? "Disconnect" : "Connect",.icon=connected ? CUI_ICON_PAUSE : CUI_ICON_PLAY,.disabled=st->busy)) action=connected ? ROW_ACT_DISCONNECT : ROW_ACT_CONNECT;
    profile_copy_items(ui,st,p);
    if(cui_menu_item(ui,"Paste servers",.icon=CUI_ICON_CLIPBOARD,.shortcut="Ctrl V")) action=ROW_ACT_PASTE;
    cui_menu_separator(ui);
    if(cui_menu_item(ui,"Edit",.icon=CUI_ICON_PENCIL,.shortcut="F2")) action=ROW_ACT_EDIT;
    if(cui_menu_item(ui,"Test latency",.icon=CUI_ICON_ZAP,.disabled=st->busy)) action=ROW_ACT_TEST;
    if(cui_menu_item(ui,"Share QR code",.icon=CUI_ICON_GRID_3X3)) action=ROW_ACT_QR;
    cui_menu_separator(ui);
    if(cui_menu_item(ui,"Delete...",.icon=CUI_ICON_TRASH_2,.danger=true,.disabled=connected,.shortcut="Del")) {
        q_strlcpy(st->open_row_del_id,p->id,sizeof(st->open_row_del_id));
        st->profile_delete_open=true;
        st->profile_delete_batch=false;
    }
    if(!cui_is_disabled(ui)) {
        if(cui_shortcut(ui,CUI_MOD_PRIMARY,CUI_KEY_C)) action=ROW_ACT_COPY_URI;
        if(cui_shortcut(ui,CUI_MOD_PRIMARY,CUI_KEY_V)) action=ROW_ACT_PASTE;
        if(cui_key_pressed(ui,CUI_KEY_F2)) action=ROW_ACT_EDIT;
    }
    return action;
}

static void paint_empty_profiles(cui_ctx *ui,cui_rect r,void *user) {
    bool filtered=*(bool *)user;
    float cx=r.x+r.w/2,cy=r.y+r.h/2-30;
    cui_draw_icon(ui,filtered ? CUI_ICON_SEARCH : CUI_ICON_SERVER,(cui_rect){cx-18,cy-58,36,36},34,CUI_COLOR_TEXT_MUTED);
    const char *title=filtered ? "No matching servers" : "Add your first server";
    const char *hint=filtered ? "Try another name or clear the search." : "Copy a server link, then paste it here.";
    float tw=cui_measure_text(ui,CUI_FONT_MEDIUM,17,title,-1).width;
    cui_draw_text(ui,CUI_FONT_MEDIUM,17,(cui_vec2){cx-tw/2,cy},CUI_COLOR_FOREGROUND,title,-1);
    tw=cui_measure_text(ui,CUI_FONT_BODY,13,hint,-1).width;
    cui_draw_text(ui,CUI_FONT_BODY,13,(cui_vec2){cx-tw/2,cy+29},CUI_COLOR_TEXT_SECONDARY,hint,-1);
    cui_rect button={cx-88,cy+65,176,36};
    cui_draw_rect(ui,button,(cui_corners){12,12,12,12},CUI_COLOR_ACCENT);
    const char *label=filtered ? "Clear search" : "Paste from clipboard";
    tw=cui_measure_text(ui,CUI_FONT_MEDIUM,13,label,-1).width;
    cui_draw_text(ui,CUI_FONT_MEDIUM,13,(cui_vec2){cx-tw/2,button.y+10},CUI_RGB(0xffffff),label,-1);
}

static void page_profiles(cui_ctx *ui,QAppState *st) {
    if(st->selected_group_idx<0 || st->selected_group_idx>=st->data.group_count) st->selected_group_idx=0;
    cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {
        section_header(ui,st,1,"Profiles","Your servers, neatly organised.");
        cui_push_id(ui,"profile-search-toggle");
        if(cui_icon_button(ui,CUI_ICON_SEARCH,.variant=CUI_BUTTON_GHOST,
            .selected=st->profile_search_open,.tooltip="Search servers")) {
            st->profile_search_open=!st->profile_search_open;
            if(!st->profile_search_open) { st->profile_search[0]=0; cui_scroll_to(ui,"profile-list",0); }
        }
        cui_pop_id(ui);
    }
    cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {
        if(cui_button(ui,"Groups",.icon=CUI_ICON_FOLDER,.variant=CUI_BUTTON_OUTLINE,.width=CUI_GROW(1))) st->sub_mgr_open=true;
        if(cui_button(ui,"Add server",.icon=CUI_ICON_PLUS,.variant=CUI_BUTTON_PRIMARY,.width=CUI_GROW(1))) open_profile_dialog(st,NULL);
    }
    cui_column(ui,.width=CUI_FILL,.gap=10) {
        const char *groups[64]; int n=st->data.group_count<64 ? st->data.group_count : 64;
        for(int i=0;i<n;i++) groups[i]=st->data.groups[i].name;
        if(st->selected_group_idx>=n) st->selected_group_idx=0;
        if(n && cui_select(ui,"profile-group",groups,n,&st->selected_group_idx,.width=CUI_FILL)) {
            q_strlcpy(st->data.settings.active_group_id,st->data.groups[st->selected_group_idx].id,sizeof(st->data.settings.active_group_id));
            qstate_clear_selection(st); st->profile_search[0]=0; cui_scroll_to(ui,"profile-list",0); mark_dirty(st);
        }
        if(st->profile_search_open && cui_search(ui,"profile-search",st->profile_search,sizeof(st->profile_search),.placeholder="Search servers...",.width=CUI_FILL,.clearable=true)) cui_scroll_to(ui,"profile-list",0);
    }
    const QGroup *g=current_group(st);
    const char *gid=g ? g->id : NULL;
    int row_act=ROW_ACT_NONE; char row_act_id[48]="";
    QProfile *selected=qappdata_find_profile(&st->data,st->selected_profile_id);
    if(selected && !profile_matches(selected,g,st->profile_search)) selected=NULL;
    bool modal=st->import_dlg_open || st->profile_dlg_open || st->group_dlg_open || st->sub_mgr_open || st->qr_dlg_open || st->cfg_view_open || st->move_dlg_open || st->push_dlg_open || st->backup_dlg_open || st->profile_delete_open || st->profile_tools_open || st->palette_open;
    if(!modal && !cui_wants_keyboard(ui) && !cui_has_open_popup(ui)) {
        if(cui_shortcut(ui,CUI_MOD_PRIMARY,CUI_KEY_C)) { if(st->sel_count || selected) profiles_copy(st); }
        if(cui_shortcut(ui,CUI_MOD_PRIMARY,CUI_KEY_V)) { profiles_paste(ui,st); selected=qappdata_find_profile(&st->data,st->selected_profile_id); }
        if(cui_shortcut(ui,CUI_MOD_PRIMARY,CUI_KEY_A)) {
            qstate_clear_selection(st);
            for(int i=0;i<st->data.profile_count;i++) if(profile_matches(&st->data.profiles[i],g,st->profile_search)) qstate_set_selected(st,st->data.profiles[i].id,true);
        }
        if(cui_key_pressed(ui,CUI_KEY_ESCAPE)) { qstate_clear_selection(st); st->open_row_menu_id[0]=0; }
        if(selected && cui_key_pressed(ui,CUI_KEY_F2)) open_profile_dialog(st,selected);
        if(selected && cui_key_pressed(ui,CUI_KEY_ENTER) && !st->busy) { row_act=st->connected && q_streq(selected->id,st->data.settings.active_profile_id) ? ROW_ACT_DISCONNECT : ROW_ACT_CONNECT; q_strlcpy(row_act_id,selected->id,sizeof(row_act_id)); }
        if((selected || st->sel_count) && cui_key_pressed(ui,CUI_KEY_DELETE)) {
            st->profile_delete_open=true; st->profile_delete_batch=st->sel_count>0;
            if(selected) q_strlcpy(st->open_row_del_id,selected->id,sizeof(st->open_row_del_id));
        }
    }
    cui_row(ui,.width=CUI_FILL,.gap=7,.align=CUI_ALIGN_CENTER,.wrap=true) {
        if(cui_button(ui,"Paste",.icon=CUI_ICON_CLIPBOARD,.variant=CUI_BUTTON_PRIMARY,.size=CUI_SIZE_SM,.tooltip="Paste server links from clipboard (Ctrl V)")) { profiles_paste(ui,st); selected=qappdata_find_profile(&st->data,st->selected_profile_id); }
        if(cui_button(ui,"Copy",.variant=CUI_BUTTON_OUTLINE,.size=CUI_SIZE_SM,.disabled=!selected && !st->sel_count,.tooltip="Copy selected server links (Ctrl C)")) profiles_copy(st);
        if(cui_button(ui,"Test",.variant=CUI_BUTTON_OUTLINE,.size=CUI_SIZE_SM,.disabled=st->busy)) {
            if(st->sel_count) dispatch_selected_test(st,QJOB_URL_TEST,false);
            else dispatch_group_test(st,QJOB_URL_TEST,gid,NULL,false);
        }
        if(g && g->is_subscription && cui_button(ui,"Sync",.variant=CUI_BUTTON_OUTLINE,.size=CUI_SIZE_SM,.disabled=st->busy)) {
            if(st->dispatch_job && !st->smoke_mode) st->dispatch_job(st,QJOB_SYNC_SUBSCRIPTION,g->id,g->sub_url,NULL,0);
        }
        cui_menu(ui,"More",.variant=CUI_BUTTON_GHOST,.width=240,.placement=CUI_PLACE_BOTTOM_END) {
            if(cui_menu_item(ui,"Import text / configuration...",.icon=CUI_ICON_FILE_TEXT)) { st->import_buf[0]=0; st->import_dlg_open=true; }
            if(cui_menu_item(ui,"Connect fastest server",.icon=CUI_ICON_SPARKLES,.disabled=st->busy)) dispatch_group_test(st,QJOB_URL_TEST,gid,NULL,true);
            if(g && cui_menu_item(ui,"Edit group / subscription",.icon=CUI_ICON_PENCIL)) open_group_dialog(st,g);
            if(cui_menu_item(ui,"New group / subscription",.icon=CUI_ICON_FOLDER)) open_group_dialog(st,NULL);
            if(cui_menu_item(ui,st->data.settings.auto_connection ? "Disable automatic connection" : "Enable automatic connection",.icon=CUI_ICON_ACTIVITY)) {
                st->data.settings.auto_connection=!st->data.settings.auto_connection; persist_now(st);
                if(st->data.settings.auto_connection) dispatch_group_test(st,QJOB_URL_TEST,gid,NULL,true);
            }
            if(cui_menu_item(ui,"Copy all links in group",.icon=CUI_ICON_COPY)) copy_profiles_batch_links(st,gid,false);
            if(cui_menu_item(ui,"Select all visible",.icon=CUI_ICON_LIST_CHECKS,.shortcut="Ctrl A")) {
                for(int i=0;i<st->data.profile_count;i++) if(profile_matches(&st->data.profiles[i],g,st->profile_search)) qstate_set_selected(st,st->data.profiles[i].id,true);
            }
            if(selected && cui_menu_item(ui,"Share selected server...",.icon=CUI_ICON_SHARE_2)) {
                char *link=qprofile_export_link(selected); open_push_dialog(st,selected->name,link ? link : "",false); free(link);
            }
            cui_menu_separator(ui);
            if(cui_menu_item(ui,"Tools & backup...",.icon=CUI_ICON_SETTINGS)) st->profile_tools_open=true;
        }
    }
    if(st->sel_count) {
        cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {
            char note[48]; snprintf(note,sizeof(note),"%d selected",st->sel_count);
            cui_badge(ui,note,.tone=CUI_TONE_ACCENT);
            if(cui_button(ui,"Move",.icon=CUI_ICON_FOLDER,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.disabled=st->data.group_count<2)) open_move_dialog(st,true,NULL);
            if(cui_button(ui,"Delete...",.icon=CUI_ICON_TRASH_2,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM)) { st->profile_delete_open=true; st->profile_delete_batch=true; }
            cui_spacer(ui);
            if(cui_button(ui,"Clear selection",.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM)) qstate_clear_selection(st);
        }
    }
    int *vis=malloc((size_t)(st->data.profile_count+1)*sizeof(int));
    if(!vis) { cui_muted(ui,"Could not display profiles. Try again."); return; }
    int count=0;
    for(int i=0;i<st->data.profile_count;i++) if(profile_matches(&st->data.profiles[i],g,st->profile_search)) vis[count++]=i;
    if(st->profile_sort.column==1 || st->profile_sort.column==3) {
        profile_sort_data=&st->data; profile_sort_order=st->profile_sort;
        qsort(vis,(size_t)count,sizeof(int),compare_profile_indices);
    }
    if(!modal && !cui_wants_keyboard(ui) && !cui_has_open_popup(ui) && count &&
       (cui_key_pressed(ui,CUI_KEY_UP) || cui_key_pressed(ui,CUI_KEY_DOWN))) {
        int pos=-1;
        for(int i=0;i<count;i++) if(q_streq(st->data.profiles[vis[i]].id,st->selected_profile_id)) { pos=i; break; }
        int next=pos+(cui_key_pressed(ui,CUI_KEY_DOWN) ? 1 : -1);
        if(next<0) next=0;
        if(next>=count) next=count-1;
        q_strlcpy(st->selected_profile_id,st->data.profiles[vis[next]].id,sizeof(st->selected_profile_id));
        cui_scroll_to(ui,"profile-list",next*76.0f);
    }
    cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {
        char note[64]; snprintf(note,sizeof(note),"%d server%s",count,count==1 ? "" : "s");
        cui_text(ui,note,.font=CUI_FONT_MEDIUM,.size=15,.color=CUI_COLOR_TEXT_SECONDARY);
        cui_spacer(ui);
        static const char *orders[]={"Original order","Name A-Z","Lowest latency"};
        int order=st->profile_sort.column==1 ? 1 : (st->profile_sort.column==3 ? 2 : 0);
        if(cui_select(ui,"profile-order",orders,3,&order,.width=CUI_PX(150))) { st->profile_sort.column=order==1 ? 1 : (order==2 ? 3 : 0); st->profile_sort.descending=false; }
    }
    if(!count) {
        bool filtered=st->profile_search[0]!=0;
        cui_canvas_result empty=cui_canvas(ui,"profiles-empty",CUI_FILL,CUI_FILL,paint_empty_profiles,&filtered,sizeof(filtered));
        if(empty.clicked && fabsf(empty.mouse.x-empty.rect.w/2)<88 && empty.mouse.y>empty.rect.h/2+35 && empty.mouse.y<empty.rect.h/2+71) {
            if(filtered) { st->profile_search[0]=0; cui_scroll_to(ui,"profile-list",0); }
            else profiles_paste(ui,st);
        }
        cui_context_menu(ui,"empty-profile-actions") {
            if(cui_menu_item(ui,"Paste servers",.icon=CUI_ICON_CLIPBOARD,.shortcut="Ctrl V")) row_act=ROW_ACT_PASTE;
            if(cui_menu_item(ui,"Add server...",.icon=CUI_ICON_PLUS)) open_profile_dialog(st,NULL);
        }
    } else {
        int first=0,last=0;
        cui_box(ui,.dir=CUI_COLUMN,.width=CUI_FILL,.height=CUI_FILL,.radius=22,.bg=CUI_TRANSPARENT,.clip=true) {
            cui_virtual_list(ui,"profile-list",count,76,CUI_FILL,&first,&last) {
                for(int k=first;k<last;k++) {
                    const QProfile *p=&st->data.profiles[vis[k]];
                    cui_push_id(ui,p->id);
                    cui_rect prev=cui_get_rect(ui,cui_make_id(ui,"server-row"));
                    cui_vec2 mouse=cui_mouse_pos(ui);
                    bool hover=mouse.x>=prev.x && mouse.x<prev.x+prev.w && mouse.y>=prev.y && mouse.y<prev.y+prev.h;
                    bool connected=st->connected && q_streq(p->id,st->data.settings.active_profile_id);
                    QProfileRowPaint paint={0};
                    q_strlcpy(paint.name,p->name,sizeof(paint.name)); q_strlcpy(paint.server,p->server,sizeof(paint.server));
                    paint.svg=st->svg; qsvg_extract_country_code(st->svg,p->exit_country[0] ? p->exit_country : p->name,paint.country);
                    paint.port=p->port; paint.proto=p->proto; paint.latency_ms=p->latency_ms;
                    paint.selected=q_streq(p->id,st->selected_profile_id); paint.checked=qstate_is_selected(st,p->id); paint.connected=connected; paint.hover=hover;
                    cui_canvas_result row=cui_canvas(ui,"server-row",CUI_FILL,CUI_PX(76),paint_profile_row,&paint,sizeof(paint));
                    if(row.clicked) {
                        q_strlcpy(st->selected_profile_id,p->id,sizeof(st->selected_profile_id));
                        if(row.mouse.x<50 || (cui_key_mods(ui)&CUI_MOD_PRIMARY)) qstate_toggle_selected(st,p->id);
                        else if(row.mouse.x>row.rect.w-43 && row.mouse.y<38) { q_strlcpy(st->open_row_menu_id,p->id,sizeof(st->open_row_menu_id)); cui_popover_open(ui,"profile-actions"); }
                        else if(!st->busy) {
                            qstate_clear_selection(st);
                            row_act=connected ? ROW_ACT_DISCONNECT : ROW_ACT_CONNECT;
                            q_strlcpy(row_act_id,p->id,sizeof(row_act_id));
                        }
                    }
                    if(row.hovered && cui_mouse_clicked(ui,CUI_MOUSE_RIGHT)) q_strlcpy(st->selected_profile_id,p->id,sizeof(st->selected_profile_id));
                    if(st->smoke_open_first_row_menu && k==0) { cui_popover_open(ui,"profile-actions"); st->smoke_open_first_row_menu=false; }
                    cui_context_menu(ui,"profile-context") {
                        int action=profile_menu_items(ui,st,p);
                        if(action) { row_act=action; q_strlcpy(row_act_id,p->id,sizeof(row_act_id)); }
                    }
                    cui_popover(ui,"profile-actions",.placement=CUI_PLACE_BOTTOM_END,.width=228,.pad=6,.gap=1) {
                        int action=profile_menu_items(ui,st,p);
                        if(action) { row_act=action; q_strlcpy(row_act_id,p->id,sizeof(row_act_id)); cui_popover_close(ui,"profile-actions"); }
                    }
                    cui_pop_id(ui);
                }
            }
        }
    }
    free(vis);
    if(st->profile_delete_open) {
        QProfile *target=qappdata_find_profile(&st->data,st->open_row_del_id);
        const char *desc=st->profile_delete_batch ? "Remove the selected servers? A connected server will be kept." : (target ? target->name : "This server is no longer available.");
        cui_dialog(ui,"Delete servers?",&st->profile_delete_open,.width=420,.description=desc) {
            cui_text(ui,"This removes the saved configuration.",.color=CUI_COLOR_TEXT_SECONDARY);
            cui_dialog_footer(ui) {
                if(cui_button(ui,"Cancel")) st->profile_delete_open=false;
                if(cui_button(ui,"Delete",.variant=CUI_BUTTON_DANGER)) {
                    if(st->profile_delete_batch) {
                        for(int i=0;i<st->sel_count;i++) {
                            if(st->connected && q_streq(st->sel_ids[i],st->data.settings.active_profile_id)) continue;
                            qappdata_remove_profile(&st->data,st->sel_ids[i]);
                        }
                        qstate_clear_selection(st);
                        if(!qappdata_find_profile(&st->data,st->selected_profile_id)) st->selected_profile_id[0]=0;
                        if(!qappdata_find_profile(&st->data,st->data.settings.active_profile_id)) { st->data.settings.active_profile_id[0]=0; apply_live_if_connected(st); }
                        persist_now(st);
                    } else if(target) { row_act=ROW_ACT_DELETE; q_strlcpy(row_act_id,target->id,sizeof(row_act_id)); }
                    st->profile_delete_open=false;
                }
            }
        }
    }
    if(row_act==ROW_ACT_PASTE) profiles_paste(ui,st);

    /* Apply deferred actions after building the list. Paint data owns its text. */
    if (row_act != ROW_ACT_NONE && row_act_id[0]) {
        QProfile *target = qappdata_find_profile(&st->data, row_act_id);
        if (target) {
            switch (row_act) {
            case ROW_ACT_CONNECT:
                trigger_connect_specific(st, target->id);
                break;
            case ROW_ACT_DISCONNECT:
                trigger_connect(st, NULL);
                break;
            case ROW_ACT_ACTIVATE:
                q_strlcpy(st->data.settings.active_profile_id, target->id, sizeof(st->data.settings.active_profile_id));
                q_strlcpy(st->selected_profile_id, target->id, sizeof(st->selected_profile_id));
                persist_now(st);
                apply_live_if_connected(st);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Active profile updated", target->name);
                break;
            case ROW_ACT_EDIT:
                open_profile_dialog(st, target);
                break;
            case ROW_ACT_DUPLICATE: {
                QProfile *dup = qappdata_duplicate_profile(&st->data, target->id);
                if (dup) {
                    q_strlcpy(st->selected_profile_id, dup->id, sizeof(st->selected_profile_id));
                    mark_dirty(st);
                    qstate_push_toast(st, CUI_TONE_SUCCESS, "Profile duplicated", dup->name);
                }
                break;
            }
            case ROW_ACT_MOVE:
                open_move_dialog(st, false, target->id);
                break;
            case ROW_ACT_COPY_URI:
                copy_profile_link_single(st, target);
                break;
            case ROW_ACT_COPY_OBFS:
                copy_profile_obfs_single(st, target);
                break;
            case ROW_ACT_COPY_DEEP:
                copy_profile_deep_single(st, target);
                break;
            case ROW_ACT_PUSH: {
                char *link = qprofile_export_link(target);
                open_push_dialog(st, target->name, link ? link : target->server, false);
                free(link);
                break;
            }
            case ROW_ACT_COPY_JSON:
                copy_profile_json_single(st, target);
                break;
            case ROW_ACT_COPY_ADDR: {
                char ep[300];
                snprintf(ep, sizeof(ep), "%s:%d", target->server, target->port);
                qsys_set_clipboard_utf8(ep);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Endpoint copied", ep);
                break;
            }
            case ROW_ACT_QR:
                open_qr_for_profile(st, target);
                break;
            case ROW_ACT_VIEW_JSON:
                open_config_viewer(st, target);
                break;
            case ROW_ACT_TEST:
                dispatch_group_test(st, QJOB_URL_TEST, NULL, target->id, false);
                break;
            case ROW_ACT_IP_TEST:
                dispatch_group_test(st, QJOB_IP_TEST, NULL, target->id, false);
                break;
            case ROW_ACT_CLEAR_RESULTS:
                qappdata_clear_test_results(&st->data, NULL, target->id);
                mark_dirty(st);
                qstate_push_toast(st, CUI_TONE_NEUTRAL, "Cleared test results", target->name);
                break;
            case ROW_ACT_RESET_USAGE:
                qappdata_reset_usage(&st->data, NULL, target->id);
                mark_dirty(st);
                qstate_push_toast(st, CUI_TONE_NEUTRAL, "Reset usage counters", target->name);
                break;
            case ROW_ACT_DELETE: {
                if (st->connected && q_streq(target->id, st->data.settings.active_profile_id)) break;
                char pname[128];
                q_strlcpy(pname, target->name, sizeof(pname));
                bool was_act = q_streq(st->data.settings.active_profile_id, row_act_id);
                qappdata_remove_profile(&st->data, row_act_id);
                qstate_prune_selection(st);
                if (q_streq(st->selected_profile_id, row_act_id)) {
                    st->selected_profile_id[0] = '\0';
                    if (st->data.profile_count > 0) q_strlcpy(st->selected_profile_id, st->data.profiles[0].id, sizeof(st->selected_profile_id));
                }
                if (was_act) {
                    st->data.settings.active_profile_id[0] = '\0';
                    if (st->data.profile_count > 0) {
                        q_strlcpy(st->data.settings.active_profile_id, st->data.profiles[0].id, sizeof(st->data.settings.active_profile_id));
                    }
                    if (!st->connected) apply_live_if_connected(st);
                }
                mark_dirty(st);
                qstate_push_toast(st, CUI_TONE_NEUTRAL, "Profile deleted", pname);
                break;
            }
            default:
                break;
            }
        }
    }
}

/* ---- Page 3: Connections ---- */

typedef struct { const QPbConnMeta *conn; bool selected; } StreamRow;
static void paint_stream(cui_ctx *ui,cui_rect r,void *data) {
    StreamRow *row=data;
    const QPbConnMeta *c=row->conn;
    if(!c || row->selected) cui_draw_rect(ui,r,(cui_corners){5,5,5,5},row->selected ? CUI_COLOR_ACCENT_SUBTLE : CUI_COLOR_SURFACE_MUTED);
    const char *app="App", *dest="Destination", *route="Connection", *bytes="Download / Upload";
    char traffic[64];
    if(c) {
        app=c->process && *c->process ? c->process : "system";
        for(const char *s=app;*s;s++) if(*s=='/' || *s=='\\') app=s+1;
        dest=c->dest && *c->dest ? c->dest : (c->domain ? c->domain : "-");
        const char *ob=c->outbound ? c->outbound : "";
        route=q_contains_ci(ob,"direct") ? "Direct" :
            (q_contains_ci(ob,"block") || q_contains_ci(ob,"reject")) ? "Block" : "Proxy";
        char dn[24],up[24];
        q_format_bytes(c->download,dn,sizeof(dn));
        q_format_bytes(c->upload,up,sizeof(up));
        snprintf(traffic,sizeof(traffic),"%s / %s",dn,up);
        bytes=traffic;
    }
    if(r.w<600) {
        paint_compact_stream(ui,r,app,dest,route,bytes,c!=NULL);
        return;
    }
    float x=r.x+7,y=r.y+(r.h-12)/2,w=(r.w-14)/100;
    cui_color fg=c ? CUI_COLOR_FOREGROUND : CUI_COLOR_TEXT_SECONDARY;
    draw_fit_text(ui,app,CUI_FONT_BODY,11,x,y,21*w-5,fg);
    draw_fit_text(ui,dest,CUI_FONT_MEDIUM,11,x+21*w,y,39*w-5,fg);
    draw_fit_text(ui,route,CUI_FONT_MEDIUM,11,x+60*w,y,15*w-5,!c ? fg :
        q_streq(route,"Direct") ? CUI_COLOR_SUCCESS : q_streq(route,"Block") ? CUI_COLOR_DANGER : CUI_COLOR_ACCENT);
    draw_fit_text(ui,bytes,CUI_FONT_BODY,11,x+75*w,y,25*w,fg);
    cui_draw_line(ui,(cui_vec2){r.x,r.y+r.h},(cui_vec2){r.x+r.w,r.y+r.h},1,CUI_COLOR_BORDER_SUBTLE);
}

static void page_connections(cui_ctx *ui, QAppState *st) {
    /* The Activity workspace supplies the section heading. */
    cui_row(ui, .gap = 10, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
        static const char *ctabs[2] = { "Live", "History" };
        static const char *cicons[2] = { CUI_ICON_ACTIVITY, CUI_ICON_HISTORY };
        cui_tabs(ui, "conn-tabs", ctabs, 2, &st->conn_tab, .variant = CUI_TABS_PILL, .icons = cicons);
    }
    cui_search(ui, "conn-search", st->conn_search, sizeof(st->conn_search), .placeholder = "Search app or address...", .width = CUI_FILL, .clearable = true);
    cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {

        if (cui_button(ui, "Refresh", .icon = CUI_ICON_REFRESH_CW, .variant = CUI_BUTTON_OUTLINE, .width = CUI_GROW(1))) {
            if (!st->smoke_mode && st->dispatch_job && (st->connected || st->local_proxy_active)) {
                st->dispatch_job(st, QJOB_POLL_LIVE, NULL, NULL, NULL, 0);
            }
        }
        if (cui_button(ui, "Close All", .icon = CUI_ICON_CIRCLE_X, .variant = CUI_BUTTON_OUTLINE, .color=CUI_COLOR_DANGER, .width = CUI_GROW(1), .disabled = (st->active_conn_count == 0))) {
            if (st->smoke_mode) {
                qpb_connections_resp_free(&(QPbConnectionsResp){
                    .active = st->active_conns, .active_count = st->active_conn_count,
                    .closed = st->closed_conns, .closed_count = st->closed_conn_count
                });
                st->active_conns = NULL;
                st->closed_conns = NULL;
                st->active_conn_count = 0;
                st->closed_conn_count = 0;
            } else if (st->dispatch_job) {
                st->dispatch_job(st, QJOB_DISCONNECT, "close_conns_all", NULL, NULL, 0);
            }
        }
    }

    const QPbConnMeta *arr = st->conn_tab == 0 ? st->active_conns : st->closed_conns;
    int cnt = st->conn_tab == 0 ? st->active_conn_count : st->closed_conn_count;

    if (cnt == 0) {
        cui_card(ui, .pad = 24, .width = CUI_FILL) {
            bool live_core = st->connected || st->local_proxy_active;
            const char *empty_title = st->connected ? "No matching connections"
                                                    : (st->local_proxy_active ? "No active local proxy streams" : "Tunnel disconnected");
            const char *empty_desc = live_core
                ? "Active outbound connections through sing-box (Proxy / TUN / Local HTTP-SOCKS) will appear here live."
                : "Activate a profile or connect a tunnel to monitor process traffic, routing matches, and DNS resolution.";
            cui_empty_state(ui, empty_title,
                .icon = CUI_ICON_ACTIVITY,
                .description = empty_desc);
        }
        return;
    }

    int *matches=NULL, count=cnt;
    if(st->conn_search[0]) {
        matches=malloc((size_t)cnt*sizeof(*matches));
        if(!matches) return;
        count=0;
        for(int i=0;i<cnt;i++) {
            const QPbConnMeta *c=&arr[i];
            const char *q=st->conn_search;
            if(q_contains_ci(c->process ? c->process : "system",q) ||
               q_contains_ci(c->dest ? c->dest : "",q) || q_contains_ci(c->domain ? c->domain : "",q) ||
               q_contains_ci(c->outbound ? c->outbound : "proxy",q) || q_contains_ci(c->rule ? c->rule : "final",q))
                matches[count++]=i;
        }
    }
    if(!count) cui_secondary(ui,"No matching connections");
    else {
        int first,last;
        StreamRow title={0};
        cui_canvas(ui,"stream-header",CUI_FILL,CUI_PX(32),paint_stream,&title,sizeof(title));
        cui_virtual_list(ui,"streams",count,72,CUI_FILL,&first,&last) {
            for(int n=first;n<last;n++) {
                int i=matches ? matches[n] : n;
                StreamRow row={&arr[i],st->selected_conn_idx==i};
                cui_push_id_int(ui,i);
                if(cui_canvas(ui,"stream",CUI_FILL,CUI_PX(72),paint_stream,&row,sizeof(row)).clicked) st->selected_conn_idx=i;
                stream_context(ui,st,row.conn);
                cui_pop_id(ui);
            }
        }
    }
    free(matches);
}

/* ---- Page 4: Routing & DNS / Quick Shield ---- */

static const char *bypass_basename_ptr(const char *s) {
    if (!s) return "";
    const char *last = s;
    for (const char *p = s; *p; p++) {
        if (*p == '\\' || *p == '/') last = p + 1;
    }
    return last[0] ? last : s;
}

static cui_texture ensure_bypass_app_tex(
    cui_ctx *ui,
    QAppState *st,
    const char *tok,
    char *out_name,
    size_t name_cap,
    char *out_sub,
    size_t sub_cap)
{
    if (out_name && name_cap > 0) out_name[0] = '\0';
    if (out_sub && sub_cap > 0) out_sub[0] = '\0';
    if (!tok || !tok[0]) return 0;

    bool has_sep = (strchr(tok, '\\') != NULL || strchr(tok, '/') != NULL);
    const char *base = has_sep ? bypass_basename_ptr(tok) : tok;
    if (out_name && name_cap > 0) q_strlcpy(out_name, base, name_cap);

    char resolved[512] = "";
    if (has_sep) {
        q_strlcpy(resolved, tok, sizeof(resolved));
    } else if (!qapp_resolve_exe_path(tok, resolved, sizeof(resolved))) {
        resolved[0] = '\0';
    }

    if (out_sub && sub_cap > 0) {
        q_strlcpy(out_sub, resolved[0] ? resolved : "Matches process name", sub_cap);
    }

    if (!ui || !st) return 0;
    if (st->bypass_icon_ctx && st->bypass_icon_ctx != ui) {
        for (int i = 0; i < st->bypass_icon_count; i++) {
            if (st->bypass_icons[i].tex) {
                cui_image_destroy(st->bypass_icon_ctx, st->bypass_icons[i].tex);
                st->bypass_icons[i].tex = 0;
            }
        }
        free(st->bypass_icons);
        st->bypass_icons = NULL;
        st->bypass_icon_count = 0;
        st->bypass_icon_cap = 0;
        st->bypass_icon_ctx = NULL;
    }
    st->bypass_icon_ctx = ui;

    for (int i = 0; i < st->bypass_icon_count; i++) {
        if (q_strieq(st->bypass_icons[i].key, tok)) {
            return st->bypass_icons[i].tex;
        }
    }

    if (st->bypass_icon_count >= st->bypass_icon_cap) {
        int new_cap = st->bypass_icon_cap ? st->bypass_icon_cap * 2 : 16;
        QBypassAppIconEntry *na = (QBypassAppIconEntry *)realloc(st->bypass_icons, (size_t)new_cap * sizeof(QBypassAppIconEntry));
        if (!na) return 0;
        st->bypass_icons = na;
        st->bypass_icon_cap = new_cap;
    }

    QBypassAppIconEntry *ent = &st->bypass_icons[st->bypass_icon_count++];
    memset(ent, 0, sizeof(*ent));
    q_strlcpy(ent->key, tok, sizeof(ent->key));
    ent->attempted = true;

    const char *extract_src = resolved[0] ? resolved : NULL;
    if (!extract_src) {
        for (int d = 0; d < st->discovered_apps.count; d++) {
            if (q_strieq(st->discovered_apps.items[d].exe_name, base) &&
                st->discovered_apps.items[d].exe_path[0]) {
                extract_src = st->discovered_apps.items[d].exe_path;
                if (out_sub && sub_cap > 0) q_strlcpy(out_sub, extract_src, sub_cap);
                break;
            }
        }
    }

    if (extract_src && extract_src[0]) {
        uint8_t *rgba = NULL;
        if (qapp_extract_exe_icon_rgba(extract_src, 32, &rgba) && rgba) {
            ent->tex = cui_image_create(ui, 32, 32, rgba);
            free(rgba);
        }
    }
    return ent->tex;
}

static void page_routing_dns(cui_ctx *ui, QAppState *st) {
    /* The Network workspace supplies the section heading. */
    static const char *rtabs[3] = { "Protection", "DNS", "Rules" };
    static const char *ricons[3] = { CUI_ICON_SHIELD, CUI_ICON_GLOBE, CUI_ICON_SLIDERS_HORIZONTAL };
    static const char *strats[5] = { "auto", "prefer_ipv4", "prefer_ipv6", "ipv4_only", "ipv6_only" };
    static const char *rmodes[3] = { "Rule", "Global", "Direct" };

    if (st->routing_subtab < 0 || st->routing_subtab >= 3) {
        st->routing_subtab = 0;
    }

    cui_row(ui, .gap = 10, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
        cui_tabs(ui, "routing-subtabs", rtabs, 3, &st->routing_subtab, .variant = CUI_TABS_PILL, .icons = ricons);
    }
    cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {
        if (cui_segmented(ui, "rt-mode-seg", rmodes, 3, &st->routing_mode_idx, .size = CUI_SIZE_SM,.full_width=true)) {
            st->data.dns.routing_mode = (QRoutingMode)st->routing_mode_idx;
            persist_now(st);
            apply_live_if_connected(st);
        }
        if (cui_button(ui, st->connected ? "Apply Live" : "Apply", .icon = CUI_ICON_SAVE, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM, .loading = st->busy)) {
            mark_dirty(st);
            if (st->connected && !st->smoke_mode && st->dispatch_job && st->data.settings.active_profile_id[0]) {
                st->dispatch_job(st, QJOB_CONNECT, st->data.settings.active_profile_id, NULL, NULL, 0);
            } else {
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Routing & DNS saved",
                                  st->connected ? "Reloaded live configuration." : "Rules & resolvers will apply on next connect.");
            }
        }
    }

    if (st->routing_subtab == 0) {
        cui_box(ui, .dir = CUI_GRID, .columns = 2, .min_column_width = 330, .gap = 12, .width = CUI_FILL) {
            cui_card(ui, .pad = 16, .gap = 8, .width = CUI_FILL) {
                cui_heading(ui, "Protection", 4);
                if (cui_switch(ui, "Keep local devices accessible", &st->data.dns.bypass_lan)) mark_dirty(st);
                if (cui_switch(ui, "Match DNS to routing rules", &st->data.dns.dns_routing)) mark_dirty(st);
                if (cui_switch(ui, "Block ads and trackers", &st->data.dns.block_ads)) mark_dirty(st);
                if (cui_switch(ui, "Use compatible web connections", &st->data.dns.block_quic)) mark_dirty(st);
                if (cui_switch(ui, "Prevent IPv6 leaks", &st->data.dns.disable_ipv6)) mark_dirty(st);

                static const char *cc_labels[4] = {
                    "None",
                    "Iran",
                    "China",
                    "Russia"
                };
                static const char *cc_codes[4] = { "", "ir", "cn", "ru" };
                if (cui_select(ui, "bypass-cc-sel", cc_labels, 4, &st->bypass_country_idx, .label = "Local websites outside the VPN", .width = CUI_FILL)) {
                    q_strlcpy(st->data.dns.bypass_country, cc_codes[st->bypass_country_idx], sizeof(st->data.dns.bypass_country));
                    mark_dirty(st);
                }
            }

            cui_card(ui, .pad = 16, .gap = 8, .width = CUI_FILL) {
                cui_heading(ui, "Apps outside the VPN", 4);
                cui_label(ui, "These apps use your regular internet");
                cui_row(ui, .gap = 5, .wrap = true, .align = CUI_ALIGN_CENTER) {
                    if (cui_button(ui, "Choose App", .icon = CUI_ICON_FOLDER_OPEN, .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM,
                                   .tooltip = "Pick an executable to bypass the tunnel")) {
                        if (!st->smoke_mode && st->browse_exe) {
                            char bp[1024] = "", bn[128] = "", bl[128] = "";
                            if (st->browse_exe(st, bp, sizeof(bp), bn, sizeof(bn), bl, sizeof(bl))) {
                                if (bn[0] && (q_strieq(bn, "QarchCore.exe") || q_strieq(bn, "xray.exe") || q_strieq(bn, "QarchDesktop.exe"))) {
                                    qstate_push_toast(st, CUI_TONE_WARNING, "Built-in Qarch binary", "Core processes are already managed automatically.");
                                } else {
                                    const char *val = bp[0] ? bp : bn;
                                    if (q_token_list_add_unique(st->data.dns.bypass_apps, sizeof(st->data.dns.bypass_apps), val, true)) {
                                        mark_dirty(st);
                                        persist_now(st);
                                        apply_live_if_connected(st);
                                        qstate_push_toast(st, CUI_TONE_SUCCESS, "Added bypassed application", bn[0] ? bn : val);
                                    } else {
                                        qstate_push_toast(st, CUI_TONE_INFO, "Already in bypass list", bn[0] ? bn : val);
                                    }
                                }
                            }
                        }
                    }
                    if (cui_button(ui, "Clear##bpapps", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM,
                                   .disabled = (st->data.dns.bypass_apps[0] == '\0'))) {
                        st->data.dns.bypass_apps[0] = '\0';
                        mark_dirty(st);
                        persist_now(st);
                        apply_live_if_connected(st);
                    }
                }

                char (*bp_tokens)[512] = (char (*)[512])calloc(64, 512);
                int bp_count = bp_tokens ? q_token_list_parse(st->data.dns.bypass_apps, bp_tokens, 64) : 0;
                if (bp_count == 0) {
                    cui_box(ui, .pad_x = 10, .pad_y = 10, .radius = 8, .bg = CUI_COLOR_SURFACE_MUTED,
                            .border = 1, .border_color = CUI_COLOR_BORDER_SUBTLE, .width = CUI_FILL) {
                        cui_muted(ui, "No bypassed applications yet. Use Choose App to pick one.");
                    }
                } else {
                    cui_scroll(ui, .id = "qs-bp-apps-scroll", .width = CUI_FILL, .height = CUI_PX(136), .gap = 4) {
                        int rm_idx = -1;
                        for (int i = 0; i < bp_count; i++) {
                            char disp_name[128] = "";
                            char disp_sub[512] = "";
                            cui_push_id_int(ui, i);
                            cui_texture tex = ensure_bypass_app_tex(ui, st, bp_tokens[i],
                                                                    disp_name, sizeof(disp_name),
                                                                    disp_sub, sizeof(disp_sub));
                            cui_box(ui, .pad_x = 8, .pad_y = 5, .radius = 8, .bg = CUI_COLOR_SURFACE_MUTED,
                                    .border = 1, .border_color = CUI_COLOR_BORDER_SUBTLE, .width = CUI_FILL) {
                                cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                                    if (tex) {
                                        cui_image(ui, tex, .width = CUI_PX(22), .height = CUI_PX(22), .radius = 4);
                                    } else {
                                        cui_box(ui, .width = CUI_PX(22), .height = CUI_PX(22), .radius = 4,
                                                .bg = CUI_COLOR_SURFACE_RAISED, .align = CUI_ALIGN_CENTER, .justify = CUI_JUSTIFY_CENTER) {
                                            cui_icon(ui, CUI_ICON_PACKAGE, 13, CUI_COLOR_TEXT_SECONDARY);
                                        }
                                    }
                                    cui_column(ui, .gap = 1, .width = CUI_FILL) {
                                        cui_text(ui, disp_name[0] ? disp_name : bp_tokens[i],
                                                 .font = CUI_FONT_MEDIUM, .size = 12, .nowrap = true);
                                        cui_text(ui, disp_sub, .size = 11, .color = CUI_COLOR_TEXT_MUTED, .nowrap = true);
                                    }
                                    if (cui_icon_button(ui, CUI_ICON_X, .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM, .tooltip = "Remove application")) {
                                        rm_idx = i;
                                    }
                                }
                            }
                            cui_pop_id(ui);
                        }
                        if (rm_idx >= 0) {
                            q_token_list_remove_at(st->data.dns.bypass_apps, sizeof(st->data.dns.bypass_apps), rm_idx);
                            mark_dirty(st);
                            persist_now(st);
                            apply_live_if_connected(st);
                        }
                    }
                }
                free(bp_tokens);

                cui_row(ui, .gap = 6, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                    cui_label(ui, "Local addresses outside the VPN");
                    cui_spacer(ui);
                    if (cui_button(ui, "Clear##bpips", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM)) {
                        st->data.dns.bypass_ips[0] = '\0';
                        mark_dirty(st);
                    }
                }
                cui_textarea(ui, "bp-ips", st->data.dns.bypass_ips, sizeof(st->data.dns.bypass_ips),
                             .placeholder = "192.168.0.0/16, 10.0.0.0/8, 172.16.0.0/12", .height = 66);
            }
        }

        cui_card(ui, .pad = 16, .gap = 8, .width = CUI_FILL) {
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
                cui_heading(ui, "Bypass Domains (Direct DNS + Direct Route)", 4);
                cui_spacer(ui);
                cui_secondary(ui, "Syntax: .suffix, domain:host, full:exact, keyword:word, regex:pat");
            }
            cui_row(ui, .gap = 6, .wrap = true, .align = CUI_ALIGN_CENTER) {
                if (cui_button(ui, "+ Local (.local, .lan)", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    append_tokens_csv_unique(st->data.dns.bypass_domains, sizeof(st->data.dns.bypass_domains),
                                             ".local, .lan, localhost, .home.arpa");
                    mark_dirty(st);
                }
                if (cui_button(ui, "+ Iran Banks (.ir)", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    append_tokens_csv_unique(st->data.dns.bypass_domains, sizeof(st->data.dns.bypass_domains),
                                             ".ir, .shaparak.ir, .bankmellat.ir");
                    mark_dirty(st);
                }
                if (cui_button(ui, "+ China (.cn)", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    append_tokens_csv_unique(st->data.dns.bypass_domains, sizeof(st->data.dns.bypass_domains),
                                             ".cn, .baidu.com, .qq.com, .taobao.com");
                    mark_dirty(st);
                }
                if (cui_button(ui, "+ Game CDNs", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    append_tokens_csv_unique(st->data.dns.bypass_domains, sizeof(st->data.dns.bypass_domains),
                                             ".steamcontent.com, .epicgames.com, .riotgames.com");
                    mark_dirty(st);
                }
                if (cui_button(ui, "Clear##bpdoms", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM)) {
                    st->data.dns.bypass_domains[0] = '\0';
                    mark_dirty(st);
                }
            }
            cui_textarea(ui, "bp-doms", st->data.dns.bypass_domains, sizeof(st->data.dns.bypass_domains),
                         .placeholder = "Comma or newline separated: .local, .ir, full:intranet.corp, keyword:lan", .height = 76);
            cui_row(ui, .gap = 8, .wrap = true, .align = CUI_ALIGN_CENTER) {
                if (cui_button(ui, "Save Bypass Rules", .icon = CUI_ICON_SAVE, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM)) {
                    mark_dirty(st);
                    qstate_push_toast(st, CUI_TONE_SUCCESS, "Bypass rules saved",
                                      st->connected ? "Click Apply Live above to reload active tunnel." : "Saved to qarch_desktop.json.");
                }
                if (cui_button(ui, "Sync Windows bypass", .icon = CUI_ICON_GLOBE, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    sync_proxy_bypass_from_dns(st);
                }
            }
        }
    } else if (st->routing_subtab == 1) {
        cui_box(ui, .dir = CUI_GRID, .columns = 2, .min_column_width = 330, .gap = 12, .width = CUI_FILL) {
            cui_card(ui, .pad = 16, .gap = 10, .width = CUI_FILL) {
                cui_heading(ui, "DNS resolvers", 4);
                cui_row(ui, .gap = 5, .wrap = true, .align = CUI_ALIGN_CENTER) {
                    if (cui_button(ui, "Google DoH", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                        q_strlcpy(st->data.dns.remote_dns, "https://8.8.8.8/dns-query", sizeof(st->data.dns.remote_dns));
                        q_strlcpy(st->data.dns.direct_dns, "udp://8.8.4.4", sizeof(st->data.dns.direct_dns));
                        mark_dirty(st);
                    }
                    if (cui_button(ui, "Cloudflare DoH", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                        q_strlcpy(st->data.dns.remote_dns, "https://1.1.1.1/dns-query", sizeof(st->data.dns.remote_dns));
                        q_strlcpy(st->data.dns.direct_dns, "udp://1.1.1.1", sizeof(st->data.dns.direct_dns));
                        mark_dirty(st);
                    }
                    if (cui_button(ui, "Quad9 DoH", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                        q_strlcpy(st->data.dns.remote_dns, "https://9.9.9.9/dns-query", sizeof(st->data.dns.remote_dns));
                        q_strlcpy(st->data.dns.direct_dns, "udp://9.9.9.9", sizeof(st->data.dns.direct_dns));
                        mark_dirty(st);
                    }
                    if (cui_button(ui, "AdGuard DoH", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                        q_strlcpy(st->data.dns.remote_dns, "https://94.140.14.14/dns-query", sizeof(st->data.dns.remote_dns));
                        q_strlcpy(st->data.dns.direct_dns, "udp://1.1.1.1", sizeof(st->data.dns.direct_dns));
                        mark_dirty(st);
                    }
                    if (cui_button(ui, "Local System", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                        q_strlcpy(st->data.dns.direct_dns, "local", sizeof(st->data.dns.direct_dns));
                        mark_dirty(st);
                    }
                }
                cui_input(ui, "dns-remote", st->data.dns.remote_dns, sizeof(st->data.dns.remote_dns), .label = "Remote DNS via VPN", .placeholder = "https://8.8.8.8/dns-query");
                cui_input(ui, "dns-direct", st->data.dns.direct_dns, sizeof(st->data.dns.direct_dns), .label = "Direct DNS", .placeholder = "udp://1.1.1.1 or local");
                if (cui_select(ui, "dns-strat", strats, 5, &st->dns_strategy_idx, .label = "Address preference", .width = CUI_FILL)) {
                    q_strlcpy(st->data.dns.domain_strategy, strats[st->dns_strategy_idx], sizeof(st->data.dns.domain_strategy));
                    mark_dirty(st);
                }
                if (cui_switch(ui, "Use direct DNS as fallback", &st->data.dns.dns_final_direct)) mark_dirty(st);
                if (cui_switch(ui, "FakeIP in Tunnel mode", &st->data.dns.enable_fakeip)) mark_dirty(st);
                if (st->data.dns.enable_fakeip) {
                    cui_row(ui, .gap = 10, .width = CUI_FILL) {
                        cui_input(ui, "fk-v4", st->data.dns.fakeip_inet4, sizeof(st->data.dns.fakeip_inet4), .label = "FakeIPv4", .width = CUI_FILL);
                        cui_input(ui, "fk-v6", st->data.dns.fakeip_inet6, sizeof(st->data.dns.fakeip_inet6), .label = "FakeIPv6", .width = CUI_FILL);
                    }
                }
                cui_row(ui, .gap = 8, .wrap = true, .width = CUI_FILL) {
                    if (cui_button(ui, "Save DNS Settings", .icon = CUI_ICON_SAVE, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM)) {
                        mark_dirty(st);
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "DNS settings saved", "Reconnect or click Apply Live to use updated resolvers.");
                    }
                    if (cui_button(ui, "Update Rule Sets", .icon = CUI_ICON_DOWNLOAD, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM, .loading = st->busy)) {
                        if (!st->smoke_mode && st->dispatch_job) {
                            st->dispatch_job(st, QJOB_UPDATE_RULESETS, NULL, NULL, NULL, 0);
                        } else {
                            qstate_push_toast(st, CUI_TONE_INFO, "Rule sets updated", "All remote SRS rule-sets verified.");
                        }
                    }
                }
            }

            cui_card(ui, .pad = 16, .gap = 10, .width = CUI_FILL) {
                cui_heading(ui, "DNS Pipeline & Live Probe", 4);
                cui_row(ui, .gap = 6, .wrap = true) {
                    cui_badge(ui, st->data.dns.dns_routing ? "Smart DNS ON" : "Remote Only",
                              .tone = st->data.dns.dns_routing ? CUI_TONE_SUCCESS : CUI_TONE_NEUTRAL, .size = CUI_SIZE_SM);
                    cui_badge(ui, st->data.dns.dns_final_direct ? "Final: dns-direct" : "Final: dns-remote",
                              .tone = CUI_TONE_INFO, .size = CUI_SIZE_SM);
                    if (st->data.dns.disable_ipv6) {
                        cui_badge(ui, "IPv6 Blocked", .tone = CUI_TONE_WARNING, .size = CUI_SIZE_SM);
                    }
                    if (st->data.dns.bypass_country[0]) {
                        char ccb[40];
                        snprintf(ccb, sizeof(ccb), "GeoIP Direct: %s", st->data.dns.bypass_country);
                        cui_badge(ui, ccb, .tone = CUI_TONE_TEAL, .size = CUI_SIZE_SM);
                    }
                }
                cui_secondary(ui, "Bypass domains & Direct rules automatically resolve via Direct DNS; all other traffic uses Remote DNS through the proxy outbound.");
                cui_separator(ui);
                cui_label(ui, "ResolveDomains RPC Tester");
                cui_row(ui, .gap = 8, .align = CUI_ALIGN_END, .width = CUI_FILL) {
                    cui_input(ui, "res-dom", st->resolve_input, sizeof(st->resolve_input), .placeholder = "github.com, cloudflare.com", .width = CUI_FILL);
                    if (cui_button(ui, "Resolve", .icon = CUI_ICON_SEARCH, .variant = CUI_BUTTON_SECONDARY, .loading = st->busy)) {
                        if (!st->smoke_mode && st->dispatch_job) {
                            st->dispatch_job(st, QJOB_RESOLVE_DOMAINS, st->resolve_input, NULL, NULL, 0);
                        } else {
                            snprintf(st->resolve_output, sizeof(st->resolve_output), "%s -> 140.82.121.4 (via dns-direct)", st->resolve_input);
                        }
                    }
                }
                if (st->resolve_output[0]) {
                    cui_code_block(ui, "res-out", st->resolve_output, .lang = "text", .max_height = 140, .no_header = true);
                }
            }
        }
    } else {
        cui_card(ui, .pad = 16, .gap = 10, .width = CUI_FILL) {
            cui_row(ui, .gap = 6, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
                cui_column(ui, .gap = 2) {
                    cui_heading(ui, "Custom Routing Rules", 4);
                    cui_secondary(ui, "Evaluated top-to-bottom after Sniff & Hijack-DNS before default fallback.");
                }
                cui_spacer(ui);
                if (cui_button(ui, "Add Rule", .icon = CUI_ICON_PLUS, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM)) {
                    open_rule_dialog(st, NULL);
                }
                if (st->selected_rule_idx >= 0 && st->selected_rule_idx < st->data.rule_count) {
                    QRouteRule *sr = &st->data.rules[st->selected_rule_idx];
                    if (cui_button(ui, sr->enabled ? "Disable" : "Enable", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                        sr->enabled = !sr->enabled;
                        mark_dirty(st);
                    }
                    if (cui_icon_button(ui, CUI_ICON_ARROW_UP, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM,
                                        .disabled = (st->selected_rule_idx <= 0), .tooltip = "Move Rule Up")) {
                        if (qappdata_move_rule(&st->data, st->selected_rule_idx, -1)) {
                            st->selected_rule_idx--;
                            mark_dirty(st);
                        }
                    }
                    if (cui_icon_button(ui, CUI_ICON_ARROW_DOWN, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM,
                                        .disabled = (st->selected_rule_idx >= st->data.rule_count - 1), .tooltip = "Move Rule Down")) {
                        if (qappdata_move_rule(&st->data, st->selected_rule_idx, 1)) {
                            st->selected_rule_idx++;
                            mark_dirty(st);
                        }
                    }
                    if (cui_icon_button(ui, CUI_ICON_COPY, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM, .tooltip = "Duplicate Rule")) {
                        QRouteRule *dup = qappdata_duplicate_rule(&st->data, st->selected_rule_idx);
                        if (dup) {
                            st->selected_rule_idx++;
                            mark_dirty(st);
                        }
                    }
                    if (cui_icon_button(ui, CUI_ICON_PENCIL, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM, .tooltip = "Edit Rule")) {
                        open_rule_dialog(st, &st->data.rules[st->selected_rule_idx]);
                    }
                    if (cui_icon_button(ui, CUI_ICON_TRASH_2, .variant = CUI_BUTTON_DANGER, .size = CUI_SIZE_SM, .tooltip = "Delete Rule")) {
                        qappdata_remove_rule(&st->data, st->data.rules[st->selected_rule_idx].id);
                        if (st->selected_rule_idx >= st->data.rule_count) st->selected_rule_idx = st->data.rule_count - 1;
                        mark_dirty(st);
                    }
                }
            }

            cui_row(ui, .gap = 6, .wrap = true, .align = CUI_ALIGN_CENTER) {
                if (cui_button(ui, "+ Block Ads (SRS)", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    QRouteRule r = { .enabled = true, .action = QACTION_BLOCK };
                    q_strlcpy(r.name, "Block Ads (Rule-Set)", sizeof(r.name));
                    q_strlcpy(r.match_type, "rule_set", sizeof(r.match_type));
                    q_strlcpy(r.match_value, "throne-adblocksingbox", sizeof(r.match_value));
                    qappdata_add_rule(&st->data, &r);
                    st->selected_rule_idx = st->data.rule_count - 1;
                    mark_dirty(st);
                }
                if (cui_button(ui, "+ Block QUIC (UDP 443)", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    QRouteRule r = { .enabled = true, .action = QACTION_BLOCK };
                    q_strlcpy(r.name, "Reject QUIC", sizeof(r.name));
                    q_strlcpy(r.match_type, "protocol", sizeof(r.match_type));
                    q_strlcpy(r.match_value, "quic", sizeof(r.match_value));
                    qappdata_add_rule(&st->data, &r);
                    st->selected_rule_idx = st->data.rule_count - 1;
                    mark_dirty(st);
                }
                if (cui_button(ui, "+ Proxy AI / Dev", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    QRouteRule r = { .enabled = true, .action = QACTION_PROXY };
                    q_strlcpy(r.name, "Proxy AI Services", sizeof(r.name));
                    q_strlcpy(r.match_type, "domain_suffix", sizeof(r.match_type));
                    q_strlcpy(r.match_value, "openai.com, chatgpt.com, anthropic.com, claude.ai", sizeof(r.match_value));
                    qappdata_add_rule(&st->data, &r);
                    st->selected_rule_idx = st->data.rule_count - 1;
                    mark_dirty(st);
                }
                if (cui_button(ui, "+ Direct Local", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    QRouteRule r = { .enabled = true, .action = QACTION_DIRECT };
                    q_strlcpy(r.name, "Direct Local Domains", sizeof(r.name));
                    q_strlcpy(r.match_type, "domain_suffix", sizeof(r.match_type));
                    q_strlcpy(r.match_value, "local, lan, localhost, internal", sizeof(r.match_value));
                    qappdata_add_rule(&st->data, &r);
                    st->selected_rule_idx = st->data.rule_count - 1;
                    mark_dirty(st);
                }
            }

            if(cui_viewport_size(ui).x<600) {
                cui_scroll(ui,.id="compact-rules",.width=CUI_FILL,.height=CUI_PX(280),.gap=4) {
                    for(int i=0;i<st->data.rule_count;i++) {
                        cui_push_id_int(ui,i);
                        QRulePaint paint={&st->data.rules[i],st->selected_rule_idx==i};
                        if(cui_canvas(ui,"rule-card",CUI_FILL,CUI_PX(82),paint_rule_card,&paint,sizeof(paint)).clicked) st->selected_rule_idx=i;
                        cui_pop_id(ui);
                    }
                }
            } else {
            cui_table_column rcols[5] = {
                { "Enabled",     CUI_PX(76),     CUI_TEXT_LEFT,  false },
                { "Rule Name",   CUI_GROW(1.3f), CUI_TEXT_LEFT,  false },
                { "Match Field", CUI_PX(126),    CUI_TEXT_LEFT,  false },
                { "Pattern",     CUI_GROW(2.0f), CUI_TEXT_LEFT,  false },
                { "Action",      CUI_PX(96),     CUI_TEXT_RIGHT, false }
            };
            cui_table(ui, "rules-tbl", rcols, 5, .selectable = true, .striped = true, .compact = true, .height = CUI_PX(280)) {
                for (int i = 0; i < st->data.rule_count; i++) {
                    QRouteRule *r = &st->data.rules[i];
                    if (cui_table_row(ui, st->selected_rule_idx == i)) {
                        st->selected_rule_idx = i;
                    }
                    cui_table_cell(ui);
                    cui_badge(ui, r->enabled ? "On" : "Off", .tone = r->enabled ? CUI_TONE_SUCCESS : CUI_TONE_NEUTRAL, .size = CUI_SIZE_SM);
                    cui_table_cell_text(ui, r->name);
                    cui_table_cell_text(ui, r->match_type);
                    cui_table_cell_text(ui, r->match_value);
                    cui_table_cell(ui);
                    if (r->action == QACTION_DIRECT) {
                        cui_badge(ui, "Direct", .tone = CUI_TONE_SUCCESS, .size = CUI_SIZE_SM);
                    } else if (r->action == QACTION_BLOCK) {
                        cui_badge(ui, "Block", .tone = CUI_TONE_DANGER, .size = CUI_SIZE_SM);
                    } else {
                        cui_badge(ui, "Proxy", .tone = CUI_TONE_INFO, .size = CUI_SIZE_SM);
                    }
                }
            }
        }
    }
    }
}

/* ---- Page 5: Logs & Core Tools ---- */

static void page_logs_core(cui_ctx *ui, QAppState *st) {
    /* The Activity workspace supplies the section heading. */
    static const char *ltabs[3] = { "Logs", "Config", "Tools" };
    static const char *licons[3] = { CUI_ICON_SQUARE_TERMINAL, CUI_ICON_CODE, CUI_ICON_KEY_ROUND };
    cui_column(ui, .gap = 12, .width = CUI_FILL) {
        cui_tabs(ui, "logs-subtabs", ltabs, 3, &st->logs_subtab, .variant = CUI_TABS_PILL, .icons = licons);
        if (st->logs_subtab == 1) {
            cui_badge(ui, st->live_need_xray ? "sing-box + Xray Sidecar" : "sing-box Native",
                      .tone = st->live_need_xray ? CUI_TONE_TEAL : CUI_TONE_NEUTRAL, .size = CUI_SIZE_SM);
            if (cui_button(ui, "Validate Config", .icon = CUI_ICON_CIRCLE_CHECK, .variant = CUI_BUTTON_PRIMARY, .full_width=true, .loading = st->busy,
                           .tooltip = "Run QarchCore CheckConfig against the generated JSON")) {
                qstate_rebuild_live_config(st);
                if (!st->smoke_mode && st->dispatch_job) {
                    st->dispatch_job(st, QJOB_CHECK_CONFIG, "__live__", NULL, NULL, 0);
                } else {
                    qstate_push_toast(st, CUI_TONE_SUCCESS, "Config valid",
                                      st->live_need_xray ? "sing-box v1.15 + Xray passed CheckConfig"
                                                         : "sing-box v1.15 schema passed CheckConfig");
                }
            }
        }
    }

    if (st->logs_subtab == 0) {
        cui_log_view(ui, "qarch-core-log", &st->log_buf, .height = -1.0f, .timestamps = true);
    } else if (st->logs_subtab == 1) {
        if (!st->live_config_json || st->live_config_dirty) qstate_rebuild_live_config(st);
        if (st->live_need_xray && st->live_xray_json) {
            cui_scroll(ui, .id = "cfg-json-scroll", .width = CUI_FILL, .height = CUI_FILL, .gap = 12) {
                cui_code_block(ui, "live-cfg-json", st->live_config_json ? st->live_config_json : "{}",
                               .lang = "json", .title = "Generated sing-box v1.15 Configuration", .line_numbers = true, .max_height = 360);
                cui_code_block(ui, "live-xray-json", st->live_xray_json,
                               .lang = "json", .title = "Generated Xray Sidecar Configuration", .line_numbers = true, .max_height = 360);
            }
        } else {
            cui_code_block(ui, "live-cfg-json", st->live_config_json ? st->live_config_json : "{}",
                           .lang = "json", .title = "Generated sing-box v1.15 Configuration", .line_numbers = true, .max_height = fmaxf(140,cui_viewport_size(ui).y-440));
        }
    } else {
        cui_card(ui, .pad = 18, .gap = 12, .width = CUI_FILL) {
            cui_heading(ui, "WireGuard & WARP", 4);
            cui_secondary(ui, "Generate Curve25519 keypairs directly in QarchCore or provision a fresh Cloudflare WARP profile.");
            cui_row(ui, .gap = 10, .wrap = true, .align = CUI_ALIGN_CENTER) {
                if (cui_button(ui, "Add WARP profile", .icon = CUI_ICON_SHIELD, .variant = CUI_BUTTON_PRIMARY, .loading = st->busy)) {
                    if (!st->smoke_mode && st->dispatch_job) {
                        st->dispatch_job(st, QJOB_WARP_REGISTER, NULL, NULL, NULL, 0);
                    } else {
                        q_strlcpy(st->warp_result_summary, "Registered demo WARP device: engage.cloudflareclient.com:2408 (172.16.0.2/32)", sizeof(st->warp_result_summary));
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "WARP Registered", "Demo preview device generated.");
                    }
                }
                if (cui_button(ui, "Generate keys", .icon = CUI_ICON_KEY_ROUND, .variant = CUI_BUTTON_OUTLINE, .loading = st->busy)) {
                    if (!st->smoke_mode && st->dispatch_job) {
                        st->dispatch_job(st, QJOB_WARP_REGISTER, "keypair_only", NULL, NULL, 0);
                    } else {
                        q_strlcpy(st->warp_pub, "bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo=", sizeof(st->warp_pub));
                        q_strlcpy(st->warp_priv, "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=", sizeof(st->warp_priv));
                    }
                }
            }
            if (st->warp_pub[0]) {
                cui_input(ui, "wg-pub-ro", st->warp_pub, sizeof(st->warp_pub), .label = "Public Key", .read_only = true);
                cui_input(ui, "wg-prv-ro", st->warp_priv, sizeof(st->warp_priv), .label = "Private Key", .read_only = true, .password = true);
            }
            if (st->warp_result_summary[0]) {
                cui_alert(ui, "Registration Result", .description = st->warp_result_summary, .tone = CUI_TONE_SUCCESS);
            }
        }
    }
}

/* ---- Page 6: Settings ---- */

static void ui_format_epoch_short(int64_t epoch, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (epoch <= 0) {
        q_strlcpy(out, "Never", cap);
        return;
    }
    time_t t = (time_t)epoch;
    struct tm lt;
    struct tm *ptm = localtime(&t);
    if (ptm) {
        lt = *ptm;
        snprintf(out, cap, "%04d-%02d-%02d %02d:%02d",
                 lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    } else {
        snprintf(out, cap, "%lld", (long long)epoch);
    }
}

static cui_tone ai_state_tone(QAiEnforceState s) {
    switch (s) {
    case QAI_STATE_ROUTED:           return CUI_TONE_SUCCESS;
    case QAI_STATE_PARTIAL:          return CUI_TONE_WARNING;
    case QAI_STATE_COULD_NOT_ENFORCE:return CUI_TONE_DANGER;
    default:                         return CUI_TONE_NEUTRAL;
    }
}

static void draw_settings_ai_diagnostics(cui_ctx *ui, QAppState *st) {
    cui_box(ui, .dir = CUI_GRID, .columns = 2, .min_column_width = 340, .gap = 12, .width = CUI_FILL) {
        /* Left Card: AI App Targets */
        cui_card(ui, .pad = 16, .gap = 10, .width = CUI_FILL) {
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
                cui_icon(ui, CUI_ICON_CPU, 18, CUI_COLOR_ACCENT);
                cui_heading(ui, "VPN for your apps", 4);
                cui_spacer(ui);
                if (cui_icon_button(ui, CUI_ICON_REFRESH_CW, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM,
                                    .tooltip = "Re-scan AI processes & enforcement state")) {
                    if (!st->smoke_mode && st->refresh_ai_status) st->refresh_ai_status(st);
                }
                if (cui_button(ui, "Add app", .icon = CUI_ICON_PLUS, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM)) {
                    st->ai_custom_label[0] = '\0';
                    st->ai_custom_exes[0] = '\0';
                    st->ai_custom_path[0] = '\0';
                    st->ai_custom_fail_closed = true;
                    st->ai_custom_dlg_open = true;
                }
            }
            cui_secondary(ui, "Choose which apps should always use the VPN. Protected apps stay offline when the VPN disconnects.");

            if (!st->is_admin) {
                cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
                    cui_badge(ui, "Standard User: Fail-Closed WFP requires Admin", .tone = CUI_TONE_WARNING, .size = CUI_SIZE_SM);
                    if (st->request_elevate && cui_button(ui, "Elevate", .icon = CUI_ICON_SHIELD, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                        st->request_elevate(st);
                    }
                }
            }

            cui_separator(ui);

            cui_scroll(ui, .id = "ai-targets-scroll", .width = CUI_FILL, .height = CUI_PX(310), .gap = 8) {
                int del_idx = -1;
                for (int i = 0; i < st->data.ai_target_count; i++) {
                    QAiAppTarget *tgt = &st->data.ai_targets[i];
                    const QAiTargetStatus *as = NULL;
                    for (int j = 0; j < st->ai_status_count; j++) {
                        if (q_streq(st->ai_statuses[j].id, tgt->id)) {
                            as = &st->ai_statuses[j];
                            break;
                        }
                    }

                    cui_push_id_int(ui, i);
                    cui_box(ui, .pad = 12, .radius = 8, .bg = CUI_COLOR_SURFACE_MUTED,
                            .border = 1, .border_color = tgt->enabled ? CUI_COLOR_BORDER_STRONG : CUI_COLOR_BORDER_SUBTLE,
                            .width = CUI_FILL) {
                        cui_column(ui, .gap = 6, .width = CUI_FILL) {
                            cui_row(ui, .gap = 6, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
                                cui_text(ui, tgt->label, .font = CUI_FONT_MEDIUM, .size = 13);
                                cui_badge(ui, tgt->builtin ? "Built-in" : "Custom", .tone = CUI_TONE_NEUTRAL, .size = CUI_SIZE_SM);
                                QAiEnforceState estate = as ? as->state : QAI_STATE_NOT_DETECTED;
                                cui_badge(ui, qai_state_label(estate), .tone = ai_state_tone(estate), .size = CUI_SIZE_SM);
                                if (as && as->running) {
                                    cui_badge(ui, "Running", .tone = CUI_TONE_INFO, .dot = true, .size = CUI_SIZE_SM);
                                }
                                if (as && as->wfp_blocked) {
                                    cui_badge(ui, "WFP Active", .tone = CUI_TONE_TEAL, .size = CUI_SIZE_SM);
                                }
                                cui_spacer(ui);
                                if (!tgt->builtin && cui_icon_button(ui, CUI_ICON_TRASH_2, .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM, .tooltip = "Remove custom AI app")) {
                                    del_idx = i;
                                }
                            }

                            cui_muted(ui, tgt->exe_names[0] ? tgt->exe_names : tgt->exe_path);
                            if (as && as->reason[0]) {
                                cui_secondary(ui, as->reason);
                            }

                            cui_row(ui, .gap = 14, .wrap = true, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                                if (cui_switch(ui, "Force via VPN", &tgt->enabled)) {
                                    mark_dirty(st);
                                    if (!st->smoke_mode && st->refresh_ai_status) st->refresh_ai_status(st);
                                    apply_live_if_connected(st);
                                }
                                if (cui_switch(ui, "Fail-Closed Block (WFP)", &tgt->fail_closed)) {
                                    mark_dirty(st);
                                    if (!st->smoke_mode && st->refresh_ai_status) st->refresh_ai_status(st);
                                }
                            }
                        }
                    }
                    cui_pop_id(ui);
                }
                if (del_idx >= 0) {
                    qappdata_remove_ai_target(&st->data, st->data.ai_targets[del_idx].id);
                    mark_dirty(st);
                    if (!st->smoke_mode && st->refresh_ai_status) st->refresh_ai_status(st);
                    apply_live_if_connected(st);
                }
            }
        }

        /* Right Card: Honest Leak & Enforcement Diagnostics */
        cui_card(ui, .pad = 16, .gap = 10, .width = CUI_FILL) {
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                cui_icon(ui, CUI_ICON_SHIELD, 18, CUI_COLOR_ACCENT);
                cui_heading(ui, "Leak & Enforcement Diagnostics", 4);
            }
            cui_secondary(ui, "Inspects real transport coverage across TUN, DNS, IPv6, QUIC/UDP, and Windows Filtering Platform. Bypass or Proxy-only modes can leak non-proxy-aware processes.");

            const QAiLeakReport *lr = &st->ai_leak_report;
            cui_row(ui, .gap = 6, .wrap = true, .width = CUI_FILL) {
                cui_badge(ui, lr->tun_active ? "TUN Intercept Active" : "TUN Inactive",
                          .tone = lr->tun_active ? CUI_TONE_SUCCESS : CUI_TONE_WARNING, .size = CUI_SIZE_SM);
                cui_badge(ui, lr->dns_protected ? "DNS Routed" : "DNS Risk",
                          .tone = lr->dns_protected ? CUI_TONE_SUCCESS : CUI_TONE_WARNING, .size = CUI_SIZE_SM);
                cui_badge(ui, lr->ipv6_mitigated ? "IPv6 Guarded" : "IPv6 Unfiltered",
                          .tone = lr->ipv6_mitigated ? CUI_TONE_SUCCESS : CUI_TONE_WARNING, .size = CUI_SIZE_SM);
                cui_badge(ui, lr->quic_mitigated ? "QUIC Blocked" : "QUIC Open",
                          .tone = lr->quic_mitigated ? CUI_TONE_SUCCESS : CUI_TONE_WARNING, .size = CUI_SIZE_SM);
                cui_badge(ui, lr->wfp_fail_closed_active ? "WFP Fail-Closed ON" : "WFP Fail-Closed Off",
                          .tone = lr->wfp_fail_closed_active ? CUI_TONE_TEAL : CUI_TONE_NEUTRAL, .size = CUI_SIZE_SM);
            }

            if (lr->summary[0]) {
                cui_alert(ui, "Diagnostic Summary",
                          .description = lr->summary,
                          .tone = (lr->warning_count == 0 && lr->enabled_count > 0) ? CUI_TONE_SUCCESS : CUI_TONE_INFO);
            }

            if (!st->data.dns.disable_ipv6 || !st->data.dns.block_quic || !st->data.dns.dns_routing) {
                if (cui_button(ui, "Enable DNS + IPv6 + QUIC Leak Hardening", .icon = CUI_ICON_SHIELD, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    st->data.dns.enable_dns = true;
                    st->data.dns.dns_routing = true;
                    st->data.dns.disable_ipv6 = true;
                    st->data.dns.block_quic = true;
                    mark_dirty(st);
                    if (!st->smoke_mode && st->refresh_ai_status) st->refresh_ai_status(st);
                    apply_live_if_connected(st);
                    qstate_push_toast(st, CUI_TONE_SUCCESS, "Leak guards enabled", "DNS routing, IPv6 guard, and QUIC block enabled.");
                }
            }

            if (lr->warning_count > 0) {
                cui_separator(ui);
                cui_label(ui, "Detected Gaps & Caveats");
                for (int w = 0; w < lr->warning_count; w++) {
                    cui_alert(ui, "Diagnostic Notice", .description = lr->warnings[w], .tone = CUI_TONE_WARNING);
                }
            }
        }
    }
}

static void draw_settings_ai_tab(cui_ctx *ui,QAppState *st) {
    if(st->ai_diagnostics_open) {
        if(cui_button(ui,"Back to apps",.variant=CUI_BUTTON_GHOST)) st->ai_diagnostics_open=false;
        draw_settings_ai_diagnostics(ui,st);
        return;
    }
    cui_column(ui,.width=CUI_FILL,.gap=10) {
        cui_text(ui,"Choose apps that should always use your VPN.",.color=CUI_COLOR_TEXT_SECONDARY,.size=13);
        if(cui_button(ui,"Add app",.icon=CUI_ICON_PLUS,.variant=CUI_BUTTON_PRIMARY,.full_width=true)) {
            st->ai_custom_label[0]=0; st->ai_custom_exes[0]=0; st->ai_custom_path[0]=0;
            st->ai_custom_fail_closed=true; st->ai_custom_dlg_open=true;
        }
    }
    bool changed=false;
    int remove=-1;
    cui_box(ui,.dir=CUI_GRID,.columns=2,.min_column_width=290,.gap=10,.width=CUI_FILL) {
        for(int i=0;i<st->data.ai_target_count;i++) {
            QAiAppTarget *target=&st->data.ai_targets[i];
            const QAiTargetStatus *status=NULL;
            for(int k=0;k<st->ai_status_count;k++) if(q_streq(st->ai_statuses[k].id,target->id)) { status=&st->ai_statuses[k]; break; }
            cui_push_id(ui,target->id);
            cui_card(ui,.pad=13,.gap=10,.width=CUI_FILL) {
                cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {
                    cui_text(ui,target->label,.font=CUI_FONT_MEDIUM);
                    cui_spacer(ui);
                    if(!target->builtin && cui_icon_button(ui,CUI_ICON_TRASH_2,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.tooltip="Remove app")) remove=i;
                }
                if(cui_switch(ui,"Always use VPN",&target->enabled)) changed=true;
                if(cui_checkbox(ui,"Stay offline if VPN disconnects",&target->fail_closed)) changed=true;
                const char *state=!target->enabled ? "Uses your normal connection" :
                    (!status ? "Waiting for the app" : (status->wfp_blocked ? "Internet paused until VPN connects" :
                    (status->state==QAI_STATE_ROUTED ? "Using VPN" : (status->state==QAI_STATE_PARTIAL ? "Use Tunnel mode for full coverage" : (status->state==QAI_STATE_COULD_NOT_ENFORCE ? "Needs attention - open diagnostics" : "Waiting for the app")))));
                cui_text(ui,state,.size=11,.color=CUI_COLOR_TEXT_MUTED);
            }
            cui_pop_id(ui);
        }
    }
    if(remove>=0) { qappdata_remove_ai_target(&st->data,st->data.ai_targets[remove].id); changed=true; }
    if(changed) {
        persist_now(st);
        if(!st->smoke_mode && st->refresh_ai_status) st->refresh_ai_status(st);
        apply_live_if_connected(st);
    }
    if(cui_button(ui,"Advanced diagnostics",.icon=CUI_ICON_ACTIVITY,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM)) st->ai_diagnostics_open=true;
}

static void draw_settings_hotspot_power_tab(cui_ctx *ui,QAppState *st) {
    bool working=st->hotspot_busy || st->hotspot_start_pending;
    cui_card(ui,.pad=16,.gap=14,.width=CUI_FILL) {
        cui_row(ui,.width=CUI_FILL,.gap=10,.align=CUI_ALIGN_CENTER) {
            cui_icon(ui,CUI_ICON_WIFI,24,CUI_COLOR_ACCENT);
            cui_heading(ui,"Wi-Fi sharing",4);
            cui_spacer(ui);
            cui_badge(ui,working ? "Starting..." : (st->hotspot_st.active ? "Sharing" : "Off"),.tone=st->hotspot_st.active ? CUI_TONE_SUCCESS : CUI_TONE_NEUTRAL,.dot=true);
        }
        cui_text(ui,"Connect your phone or other devices to this Wi-Fi. No proxy setup is needed.",.size=13,.color=CUI_COLOR_TEXT_SECONDARY);
        const QProfile *profile=find_active_profile(st);
        cui_box(ui,.dir=CUI_ROW,.width=CUI_FILL,.pad=11,.gap=10,.radius=12,.bg=CUI_COLOR_SURFACE_MUTED,.align=CUI_ALIGN_CENTER) {
            cui_icon(ui,CUI_ICON_SHIELD,20,CUI_COLOR_ACCENT);
            if(profile) {
                if(cui_button(ui,profile->name,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM)) st->page=QPAGE_PROFILES;
                server_context(ui,st,profile,"hotspot-profile");
            } else cui_text(ui,"Choose a server in Profiles first",.font=CUI_FONT_MEDIUM,.nowrap=true);
        }
        cui_push_disabled(ui,working || st->hotspot_st.active);
        cui_column(ui,.width=CUI_FILL,.gap=12) {
            if(cui_input(ui,"hs-ssid",st->data.settings.hotspot_ssid,sizeof(st->data.settings.hotspot_ssid),.label="Wi-Fi name",.width=CUI_FILL)&CUI_CHANGED) mark_dirty(st);
            if(cui_input(ui,"hs-pass",st->data.settings.hotspot_password,sizeof(st->data.settings.hotspot_password),.label="Wi-Fi password",.password=!st->hotspot_show_pass,.width=CUI_FILL)&CUI_CHANGED) mark_dirty(st);
        }
        cui_column(ui,.width=CUI_FILL,.gap=10) {
            cui_checkbox(ui,"Show password",&st->hotspot_show_pass);
            const char *bands[]={"Automatic band","2.4 GHz (compatible)","5 GHz (faster)"};
            if(cui_select(ui,"hs-band",bands,3,&st->data.settings.hotspot_band,.width=CUI_FILL)) mark_dirty(st);
        }
        cui_pop_disabled(ui);
        cui_text(ui,"Sharing switches to Tunnel mode automatically. Devices lose internet if the VPN disconnects.",.size=12,.color=CUI_COLOR_TEXT_SECONDARY);
        cui_row(ui,.width=CUI_FILL,.gap=10,.align=CUI_ALIGN_CENTER) {
            if(cui_button(ui,st->hotspot_st.active ? "Stop sharing" : "Start Wi-Fi sharing",.icon=st->hotspot_st.active ? CUI_ICON_PAUSE : CUI_ICON_WIFI,.variant=st->hotspot_st.active ? CUI_BUTTON_OUTLINE : CUI_BUTTON_PRIMARY,.loading=working,.disabled=working || (!profile && !st->hotspot_st.active))) {
                st->data.settings.hotspot_fail_closed=true;
                persist_now(st);
                if(st->smoke_mode) st->hotspot_st.active=!st->hotspot_st.active;
                else if(st->dispatch_job) st->dispatch_job(st,st->hotspot_st.active ? QJOB_HOTSPOT_STOP : QJOB_HOTSPOT_START,NULL,NULL,NULL,0);
            }
            cui_spacer(ui);
            if(cui_button(ui,"Refresh",.icon=CUI_ICON_REFRESH_CW,.variant=CUI_BUTTON_GHOST,.size=CUI_SIZE_SM,.disabled=working)) {
                if(st->dispatch_job && !st->smoke_mode) st->dispatch_job(st,QJOB_HOTSPOT_REFRESH,NULL,NULL,NULL,0);
            }
        }
        if(st->hotspot_st.last_error[0]) cui_alert(ui,"Could not share Wi-Fi",.description=st->hotspot_st.last_error,.tone=CUI_TONE_DANGER);
        else if(st->hotspot_probed && !st->hotspot_cap.capable) cui_alert(ui,"Wi-Fi adapter needs attention",.description=st->hotspot_cap.limitation_reason,.tone=CUI_TONE_WARNING);
    }
    cui_card(ui,.pad=14,.gap=10,.width=CUI_FILL) {
        cui_row(ui,.width=CUI_FILL,.align=CUI_ALIGN_CENTER) {
            cui_heading(ui,"Connected devices",4);
            cui_spacer(ui);
            cui_textf(ui,"%d devices",st->hotspot_st.client_count);
        }
        if(!st->hotspot_st.client_count) cui_text(ui,"Devices appear here after connecting to your Wi-Fi.",.color=CUI_COLOR_TEXT_MUTED,.size=12);
        for(int i=0;i<st->hotspot_st.client_count;i++) {
            cui_row(ui,.width=CUI_FILL,.gap=12) {
                cui_icon(ui,CUI_ICON_WIFI,16,CUI_COLOR_ACCENT);
                cui_text(ui,st->hotspot_st.clients[i].ip);
                cui_spacer(ui);
                cui_text(ui,st->hotspot_st.clients[i].mac,.color=CUI_COLOR_TEXT_MUTED,.size=12);
            }
        }
    }
}

static void draw_settings_updates_tab(cui_ctx *ui, QAppState *st) {
    cui_card(ui, .pad = 16, .gap = 12, .width = CUI_FILL) {
        cui_row(ui, .gap = 10, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
            cui_icon(ui, CUI_ICON_DOWNLOAD, 18, CUI_COLOR_ACCENT);
            cui_heading(ui, "Updates", 4);
            cui_spacer(ui);
            char iv[48];
            snprintf(iv, sizeof(iv), "Installed: v%s", QARCH_APP_VERSION);
            cui_badge(ui, iv, .tone = CUI_TONE_TEAL, .size = CUI_SIZE_SM);
            if (st->update_res.manifest.valid && st->update_res.manifest.version[0]) {
                char lv[48];
                snprintf(lv, sizeof(lv), "Latest: v%s", st->update_res.manifest.version);
                cui_badge(ui, lv, .tone = st->update_res.update_available ? CUI_TONE_SUCCESS : CUI_TONE_NEUTRAL, .size = CUI_SIZE_SM);
            }
        }

        cui_secondary(ui, "Checks automatically at startup and every hour. Get Update opens the GitHub release.");
        char checked_str[64];
        ui_format_epoch_short(st->data.settings.update_last_checked, checked_str, sizeof(checked_str));
        cui_row(ui, .gap = 16, .wrap = true, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
            char lbuf[96];
            snprintf(lbuf, sizeof(lbuf), "Last checked: %s%s", checked_str,
                     st->update_res.from_cache ? " (1h cache)" : "");
            cui_muted(ui, lbuf);
            if (st->update_res.manifest.release_date[0]) {
                char rbuf[64];
                snprintf(rbuf, sizeof(rbuf), "Release Date: %s", st->update_res.manifest.release_date);
                cui_muted(ui, rbuf);
            }
        }

        if (st->update_action_err[0]) {
            cui_alert(ui, "Update Notice", .description = st->update_action_err, .tone = CUI_TONE_WARNING);
        } else if (st->update_res.error[0]) {
            cui_alert(ui, "Update Check Error", .description = st->update_res.error, .tone = CUI_TONE_WARNING);
        } else if (st->update_res.status_text[0]) {
            cui_alert(ui, "Update Status", .description = q_contains_ci(st->update_res.status_text,"manifest") ? "Updates are not available for this portable build yet." : st->update_res.status_text,
                      .tone = st->update_res.update_available ? CUI_TONE_INFO : CUI_TONE_SUCCESS);
        }

        cui_row(ui, .gap = 8, .wrap = true, .align = CUI_ALIGN_CENTER) {
            if (cui_button(ui, "Check for Updates", .icon = CUI_ICON_REFRESH_CW, .variant = CUI_BUTTON_PRIMARY, .loading = st->update_checking)) {
                if (st->smoke_mode) {
                    qstate_push_toast(st, CUI_TONE_INFO, "Update check", "Preview mode: no network request was sent.");
                } else if (st->dispatch_job) {
                    st->dispatch_job(st, QJOB_CHECK_UPDATES, "force", NULL, NULL, 0);
                }
            }
            if (cui_button(ui, st->update_res.update_available ? "Get Update" : "GitHub",
                           .icon = CUI_ICON_SHARE_2, .variant = CUI_BUTTON_OUTLINE,
                           .disabled = !QARCH_RELEASES_URL[0])) {
                if (!st->smoke_mode && QARCH_RELEASES_URL[0]) qsys_open_url(QARCH_RELEASES_URL);
            }
        }
        if (st->update_res.manifest.notes[0]) {
            cui_code_block(ui, "upd-notes", st->update_res.manifest.notes,
                           .lang = "text", .title = "Release Notes", .max_height = 140);
        }
    }
}

static void draw_settings_advanced(cui_ctx *ui,QAppState *st) {
    cui_box(ui, .dir = CUI_GRID, .columns = 2, .min_column_width = 340, .gap = 12, .width = CUI_FILL) {
        /* Card 1: Connection Mode & Local Inbound */
        cui_card(ui, .pad = 14, .gap = 10, .width = CUI_FILL) {
            cui_heading(ui, "Connection & local proxy", 4);
            cui_label(ui, "Connection mode");
            static const char *cm_labels[3] = { "Proxy Mode", "TUN Mode", "DNS Mode" };
            int cm_idx = (int)st->data.settings.conn_mode;
            if (cm_idx < 0 || cm_idx > 2) cm_idx = 0;
            if (cui_segmented(ui, "set-conn-mode", cm_labels, 3, &cm_idx, .full_width = true)) {
                if (!st->busy) {
                    switch_conn_mode(st, (QConnMode)cm_idx);
                }
            }

            bool allow_lan = st->data.settings.allow_lan;
            if (cui_switch(ui, "Allow LAN connections", &allow_lan)) {
                qsettings_set_allow_lan(&st->data.settings, allow_lan);
                mark_dirty(st);
                apply_live_if_connected(st);
            }

            if (cui_switch(ui, "Keep local proxy available",
                           &st->data.settings.auto_local_proxy,
                           .description = "Starts local HTTP + SOCKS5 tunnel on Mixed Port as soon as a profile is active, without System Proxy or TUN.")) {
                mark_dirty(st);
                if (!st->smoke_mode && st->dispatch_job && !st->connected) {
                    if (st->data.settings.auto_local_proxy) {
                        apply_live_if_connected(st);
                    } else if (st->local_proxy_active) {
                        st->dispatch_job(st, QJOB_LOCAL_PROXY_STOP, NULL, NULL, NULL, 0);
                    }
                }
            }

            if (cui_input(ui, "set-host", st->data.settings.inbound_host, sizeof(st->data.settings.inbound_host),
                          .label = "Listen Host", .placeholder = "127.0.0.1") & CUI_CHANGED) {
                st->data.settings.allow_lan = q_streq(st->data.settings.inbound_host, "0.0.0.0") ||
                                              q_streq(st->data.settings.inbound_host, "::");
                mark_dirty(st);
            }

            cui_row(ui, .gap = 10, .width = CUI_FILL) {
                if (cui_number(ui, "set-port", &st->mixed_port_num, 1024, 65535, .step = 1, .decimals = 0,
                               .label = "Mixed Proxy Port", .width = CUI_FILL)) {
                    st->data.settings.mixed_port = (int)st->mixed_port_num;
                    mark_dirty(st);
                }
                if (cui_number(ui, "set-dnsport", &st->dns_port_num, 1, 65535, .step = 1, .decimals = 0,
                               .label = "DNS Mode Port", .width = CUI_FILL)) {
                    st->data.settings.dns_listen_port = (int)st->dns_port_num;
                    mark_dirty(st);
                }
            }

            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                if (cui_button(ui, "Apply Port & Host", .icon = CUI_ICON_CHECK, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    persist_now(st);
                    apply_live_if_connected(st);
                    qstate_push_toast(st, CUI_TONE_INFO, "Inbound settings applied",
                                      st->connected ? "Reloading tunnel..."
                                                    : (st->data.settings.auto_local_proxy ? "Restarting local HTTP/SOCKS listener..." : "Saved."));
                }
                cui_spacer(ui);
                if (!st->connected && st->local_proxy_active) {
                    char lpb[96];
                    snprintf(lpb, sizeof(lpb), "Listening %s:%d",
                             st->local_proxy_host[0] ? st->local_proxy_host : "127.0.0.1",
                             st->local_proxy_port > 0 ? st->local_proxy_port : st->data.settings.mixed_port);
                    cui_badge(ui, lpb, .tone = CUI_TONE_SUCCESS, .size = CUI_SIZE_SM);
                } else if (!st->connected && st->local_proxy_has_error) {
                    cui_badge(ui, "Port Bind Error", .tone = CUI_TONE_DANGER, .size = CUI_SIZE_SM);
                }
            }
            if (!st->connected && st->local_proxy_has_error && st->local_proxy_error[0]) {
                cui_alert(ui, "Local HTTP/SOCKS Listener Error", .description = st->local_proxy_error, .tone = CUI_TONE_DANGER);
            }

            if (cui_switch(ui, "Traffic statistics", &st->data.settings.enable_stats)) mark_dirty(st);
            if (cui_switch(ui, "Detect connection protocol", &st->data.settings.enable_sniff)) mark_dirty(st);
        }

        /* Card 2: System Proxy & TUN Adapter */
        cui_card(ui, .pad = 14, .gap = 10, .width = CUI_FILL) {
            cui_heading(ui, "System proxy & Tunnel", 4);
            if (cui_switch(ui, "Set system proxy on connect", &st->data.settings.system_proxy_on_connect)) {
                mark_dirty(st);
            }
            if (cui_textarea(ui, "set-bypass", st->data.settings.proxy_bypass, sizeof(st->data.settings.proxy_bypass),
                             .label = "System Proxy Bypass List", .height = 64) & CUI_CHANGED) {
                mark_dirty(st);
            }
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                if (cui_button(ui, "Clear System Proxy Now", .icon = CUI_ICON_CIRCLE_X, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    if (!st->smoke_mode) {
                        char err[128] = "";
                        qsys_clear_system_proxy(err, sizeof(err));
                        st->sys_proxy_active = false;
                    }
                    qstate_push_toast(st, CUI_TONE_INFO, "System proxy cleared", NULL);
                }
                cui_spacer(ui);
                cui_badge(ui, st->data.settings.conn_mode == QMODE_TUN ? "TUN Selected" : "Standby",
                          .tone = st->data.settings.conn_mode == QMODE_TUN ? CUI_TONE_TEAL : CUI_TONE_NEUTRAL, .size = CUI_SIZE_SM);
            }

            cui_separator(ui);

            cui_row(ui, .gap = 10, .width = CUI_FILL) {
                if (cui_input(ui, "set-tuncidr", st->data.settings.tun_ipv4_cidr, sizeof(st->data.settings.tun_ipv4_cidr),
                              .label = "TUN IPv4 CIDR", .width = CUI_FILL) & CUI_CHANGED) {
                    mark_dirty(st);
                }
                if (cui_number(ui, "set-mtu", &st->tun_mtu_num, 1280, 1500, .step = 20, .decimals = 0,
                               .label = "TUN MTU", .width = CUI_PX(140))) {
                    st->data.settings.tun_mtu = (int)st->tun_mtu_num;
                    mark_dirty(st);
                }
            }
            if (cui_switch(ui, "Strict routing", &st->data.settings.tun_strict_route)) mark_dirty(st);

            cui_row(ui, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                cui_column(ui, .gap = 2, .width = CUI_FILL) {
                    cui_label(ui, st->is_admin ? "Elevated Administrator Token" : "Standard User Token");
                    cui_muted(ui, st->is_admin ? "TUN mode & raw socket privileges granted." : "UAC elevation required for TUN adapter creation.");
                }
                if (!st->is_admin && cui_button(ui, "Relaunch as Admin", .icon = CUI_ICON_SHIELD, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM)) {
                    if (st->request_elevate) st->request_elevate(st);
                }
            }
        }

        /* Card 3: System Tray, Startup & Diagnostics */
        cui_card(ui, .pad = 14, .gap = 10, .width = CUI_FILL) {
            cui_heading(ui, "System & diagnostics", 4);
            bool autostart = st->data.settings.start_with_system;
            if (cui_switch(ui, "Start with Windows (minimized to tray)", &autostart)) {
                if (st->smoke_mode) {
                    st->data.settings.start_with_system = autostart;
                    mark_dirty(st);
                } else if (st->apply_autostart) {
                    st->apply_autostart(st, autostart);
                }
            }
            if (cui_switch(ui, "Remember last active profile & auto-connect", &st->data.settings.remember_last_profile)) {
                mark_dirty(st);
            }
            if (cui_switch(ui, "Minimize to system tray on close", &st->data.settings.minimize_to_tray)) {
                mark_dirty(st);
            }
            cui_row(ui, .gap = 8, .wrap = true, .align = CUI_ALIGN_CENTER) {
                if (cui_button(ui, "Restart Core", .icon = CUI_ICON_ROTATE_CCW, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM, .loading = st->busy)) {
                    if (st->smoke_mode) {
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "Core restarted", "QarchCore.exe ready");
                    } else if (st->restart_core) {
                        st->restart_core(st);
                    }
                }
                if (cui_button(ui, "Restart Program", .icon = CUI_ICON_REFRESH_CW, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                    if (st->smoke_mode) {
                        qstate_push_toast(st, CUI_TONE_INFO, "Restart requested", "Preview mode cannot relaunch.");
                    } else if (st->restart_program) {
                        st->restart_program(st);
                    }
                }
            }

            cui_separator(ui);

            if (cui_input(ui, "set-turl", st->data.settings.test_url, sizeof(st->data.settings.test_url), .label = "Latency Probe URL") & CUI_CHANGED) {
                mark_dirty(st);
            }
            cui_row(ui, .gap = 10, .width = CUI_FILL) {
                if (cui_number(ui, "set-tconc", &st->test_conc_num, 1, 32, .step = 1, .decimals = 0, .label = "Concurrency", .width = CUI_FILL)) {
                    st->data.settings.test_concurrency = (int)st->test_conc_num;
                    mark_dirty(st);
                }
                if (cui_number(ui, "set-tto", &st->test_timeout_num, 1000, 30000, .step = 500, .decimals = 0, .label = "Timeout (ms)", .width = CUI_FILL)) {
                    st->data.settings.test_timeout_ms = (int)st->test_timeout_num;
                    mark_dirty(st);
                }
            }
            cui_row(ui, .gap = 12, .wrap = true) {
                if (cui_switch(ui, "Sync Subs via Proxy", &st->data.settings.sub_use_proxy)) mark_dirty(st);
                if (cui_switch(ui, "Verbose Core Logs", &st->data.settings.debug_core)) mark_dirty(st);
            }
        }

        cui_card(ui,.pad=14,.gap=10,.width=CUI_FILL) {
            cui_heading(ui,"Storage",4);
            cui_input(ui,"set-cfgdir",st->config_dir,sizeof(st->config_dir),.label="Data folder",.read_only=true);
            cui_text(ui,"Preferences are saved automatically.",.size=12,.color=CUI_COLOR_TEXT_MUTED);
            if(cui_button(ui,"Apply connection settings",.icon=CUI_ICON_CHECK,.variant=CUI_BUTTON_PRIMARY)) { persist_now(st); apply_live_if_connected(st); }
        }
    }
}

static void page_settings(cui_ctx *ui,QAppState *st) {
    if(st->settings_subtab!=2) section_header(ui,st,6,"Settings","Make Qarch work your way.");
    const char *tabs[]={"General","Apps","Updates","Advanced"};
    if(st->settings_subtab<0 || st->settings_subtab>4) st->settings_subtab=0;
    if(st->settings_subtab!=2) {
        int tab=st->settings_subtab>2 ? st->settings_subtab-1 : st->settings_subtab;
        if(cui_tabs(ui,"settings-subtabs",tabs,4,&tab)) st->settings_subtab=tab>1 ? tab+1 : tab;
    }
    if(st->settings_subtab==1) { draw_settings_ai_tab(ui,st); return; }
    if(st->settings_subtab==2) { draw_settings_hotspot_power_tab(ui,st); return; }
    if(st->settings_subtab==3) { draw_settings_updates_tab(ui,st); return; }
    if(st->settings_subtab==4) { draw_settings_advanced(ui,st); return; }
    cui_box(ui,.dir=CUI_GRID,.columns=2,.min_column_width=290,.gap=12,.width=CUI_FILL) {
        cui_card(ui,.pad=16,.gap=15,.width=CUI_FILL) {
            cui_heading(ui,"Startup & background",4);
            bool start=st->data.settings.start_with_system;
            if(cui_switch(ui,"Open with Windows",&start)) {
                if(st->apply_autostart && !st->smoke_mode) st->apply_autostart(st,start);
                else { st->data.settings.start_with_system=start; mark_dirty(st); }
            }
            if(cui_switch(ui,"Remember my last server",&st->data.settings.remember_last_profile)) mark_dirty(st);
            if(cui_switch(ui,"Keep running when closed",&st->data.settings.minimize_to_tray)) mark_dirty(st);
            cui_text(ui,"Find Qarch beside the Windows clock.",.size=12,.color=CUI_COLOR_TEXT_MUTED);
            if(cui_switch(ui,"Reconnect after sleep",&st->data.settings.keep_connected_on_sleep_lid)) mark_dirty(st);
        }
        cui_card(ui,.pad=16,.gap=15,.width=CUI_FILL) {
            cui_heading(ui,"Connection",4);
            if(cui_switch(ui,"Choose the fastest server",&st->data.settings.auto_connection)) {
                persist_now(st);
                if(st->data.settings.auto_connection) { const QGroup *g=current_group(st); dispatch_group_test(st,QJOB_URL_TEST,g ? g->id : NULL,NULL,true); }
            }
            cui_text(ui,"Tests the selected group before connecting.",.size=12,.color=CUI_COLOR_TEXT_MUTED);
            if(cui_switch(ui,"Use VPN for subscription updates",&st->data.settings.sub_use_proxy)) mark_dirty(st);
            cui_separator(ui);
            cui_heading(ui,"Appearance",4);
            const char *themes[]={"Dark","Light"};
            if(cui_segmented(ui,"general-theme",themes,2,&st->theme_idx,.full_width=true)) {
                st->data.settings.theme_mode=st->theme_idx;
                cui_set_theme(ui,st->theme_idx==0 ? CUI_THEME_DARK : CUI_THEME_LIGHT); mark_dirty(st);
            }
        }
    }
    cui_column(ui,.width=CUI_FILL,.gap=10) {
        cui_text(ui,"Changes are saved automatically.",.size=12,.color=CUI_COLOR_TEXT_MUTED);
        if(cui_button(ui,"Open data folder",.icon=CUI_ICON_FOLDER,.variant=CUI_BUTTON_OUTLINE,.full_width=true)) qsys_open_url(st->config_dir);
    }
}

/* ---- Modal Dialogs & Palette ---- */

static void draw_dialogs(cui_ctx *ui, QAppState *st) {
    /* Import Batch Dialog */
    cui_dialog(ui, "Import profiles", &st->import_dlg_open, .width = 560,
               .description = "Supports vless://, vmess://, trojan://, ss://, hy2://, tuic://, wg://, Base64 subscriptions, WireGuard INI, or sing-box JSON.") {
        cui_textarea(ui, "imp-txt", st->import_buf, sizeof(st->import_buf), .placeholder = "Paste links or subscription text here...", .height = 220);
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Paste Clipboard", .icon = CUI_ICON_CLIPBOARD, .variant = CUI_BUTTON_OUTLINE)) {
                char *clip = qsys_get_clipboard_utf8();
                if (clip) {
                    q_strlcpy(st->import_buf, clip, sizeof(st->import_buf));
                    free(clip);
                }
            }
            if (cui_button(ui, "Cancel##imp")) st->import_dlg_open = false;
            if (cui_button(ui, "Import Profiles", .variant = CUI_BUTTON_PRIMARY, .icon = CUI_ICON_PLUS)) {
                if(import_subscription(st,st->import_buf)) { st->import_dlg_open=false; st->import_buf[0]=0; }
                else {
                const QGroup *g = current_group(st);
                QProfile *parsed = NULL;
                int pcnt = 0;
                char err[128] = "";
                int added = qlink_parse_batch(st->import_buf, g ? g->id : "default", &parsed, &pcnt, err, sizeof(err));
                if (added > 0) {
                    bool had_active = st->data.settings.active_profile_id[0] &&
                                      qappdata_find_profile(&st->data, st->data.settings.active_profile_id) != NULL;
                    for (int i = 0; i < pcnt; i++) {
                        qappdata_add_profile(&st->data, &parsed[i]);
                        if (i == 0) {
                            q_strlcpy(st->selected_profile_id, parsed[i].id, sizeof(st->selected_profile_id));
                            if (!had_active) {
                                q_strlcpy(st->data.settings.active_profile_id, parsed[i].id,
                                          sizeof(st->data.settings.active_profile_id));
                            }
                        }
                        qprofile_free(&parsed[i]);
                    }
                    free(parsed);
                    persist_now(st);
                    if (!had_active && !st->connected) apply_live_if_connected(st);
                    st->import_dlg_open = false;
                    st->import_buf[0] = '\0';
                    char msg[64];
                    snprintf(msg, sizeof(msg), "Imported %d profile(s)", added);
                    qstate_push_toast(st, CUI_TONE_SUCCESS, msg, g ? g->name : "Default");
                } else {
                    for (int i = 0; i < pcnt; i++) qprofile_free(&parsed[i]);
                    free(parsed);
                    qstate_push_toast(st, CUI_TONE_DANGER, "Import failed", err[0] ? err : "No valid proxy links recognized");
                }
            }
        }
        }
    }

    cui_dialog(ui,"Profile tools",&st->profile_tools_open,.width=540) {
        QProfile *p=qappdata_find_profile(&st->data,st->selected_profile_id);
        const QGroup *g=current_group(st);
        const char *gid=g ? g->id : NULL;
        cui_scroll(ui,.id="profile-tools-scroll",.width=CUI_FILL,.height=CUI_PX(fminf(440,cui_viewport_size(ui).y-210)),.gap=14) {
        cui_heading(ui,"Selected server",4);
        cui_text(ui,p ? p->name : "Select a server to use these actions.",.color=CUI_COLOR_TEXT_SECONDARY,.nowrap=true);
        cui_box(ui,.dir=CUI_GRID,.columns=2,.min_column_width=120,.width=CUI_FILL,.gap=8) {
            if(cui_button(ui,"Edit",.icon=CUI_ICON_PENCIL,.full_width=true,.disabled=!p)) { open_profile_dialog(st,p); st->profile_tools_open=false; }
            if(cui_button(ui,"Duplicate",.icon=CUI_ICON_COPY,.full_width=true,.disabled=!p)) {
                QProfile *copy=qappdata_duplicate_profile(&st->data,p->id);
                if(copy) { q_strlcpy(st->selected_profile_id,copy->id,sizeof(st->selected_profile_id)); persist_now(st); }
                p=qappdata_find_profile(&st->data,st->selected_profile_id);
                st->profile_tools_open=false;
            }
            if(cui_button(ui,"Move...",.icon=CUI_ICON_FOLDER,.full_width=true,.disabled=!p || st->data.group_count<2)) { open_move_dialog(st,false,p->id); st->profile_tools_open=false; }
            if(cui_button(ui,"View JSON",.icon=CUI_ICON_CODE,.full_width=true,.disabled=!p)) { open_config_viewer(st,p); st->profile_tools_open=false; }
        }
        cui_box(ui,.dir=CUI_GRID,.columns=2,.min_column_width=120,.width=CUI_FILL,.gap=8) {
            if(cui_button(ui,"Copy JSON",.full_width=true,.disabled=!p)) copy_profile_json_single(st,p);
            if(cui_button(ui,"Copy SMS text",.full_width=true,.disabled=!p)) copy_profile_obfs_single(st,p);
            if(cui_button(ui,"Copy deep link",.full_width=true,.disabled=!p)) copy_profile_deep_single(st,p);
        }
        cui_separator(ui);
        cui_heading(ui,"Group maintenance",4);
        cui_box(ui,.dir=CUI_GRID,.columns=2,.min_column_width=120,.width=CUI_FILL,.gap=8) {
            if(cui_button(ui,"Clear test results",.full_width=true)) { qappdata_clear_test_results(&st->data,gid,NULL); persist_now(st); }
            if(cui_button(ui,"Reset traffic",.full_width=true)) { qappdata_reset_usage(&st->data,gid,NULL); persist_now(st); }
            if(cui_button(ui,"Remove duplicates",.full_width=true)) { qappdata_remove_duplicates(&st->data,gid); qstate_prune_selection(st); persist_now(st); }
        }
        cui_column(ui,.width=CUI_FILL,.gap=8) {
            if(cui_confirm_button(ui,"Remove failed servers",.confirm_label="Confirm removal?",.variant=CUI_BUTTON_OUTLINE)) {
                qappdata_remove_failed(&st->data,gid); qstate_prune_selection(st); persist_now(st);
            }
            if(cui_button(ui,"Speed test",.icon=CUI_ICON_DOWNLOAD,.full_width=true)) qsys_open_url("https://speed.parsico.org/");
            if(g && g->is_subscription && cui_button(ui,"Share subscription",.full_width=true)) { open_push_dialog(st,g->name,g->sub_url,true); st->profile_tools_open=false; }
        }
        cui_separator(ui);
        cui_heading(ui,"Backup",4);
        cui_row(ui,.width=CUI_FILL,.gap=8) {
            for(int i=0;i<2;i++) {
                if(cui_button(ui,i ? "Restore backup" : "Export backup",.width=CUI_GROW(1),.icon=i ? CUI_ICON_DOWNLOAD : CUI_ICON_PACKAGE)) {
                    st->backup_dlg_open=true; st->backup_is_export=!i;
                    st->backup_inc_settings=true; st->backup_inc_profiles=true; st->backup_inc_rules=true;
                    if(i) st->backup_file_path[0]=0;
                    else { q_strlcpy(st->backup_file_path,st->config_dir,sizeof(st->backup_file_path)); q_strlcat(st->backup_file_path,"\\backup.qarch",sizeof(st->backup_file_path)); }
                    st->profile_tools_open=false;
                }
            }
        }
        }
        cui_dialog_footer(ui) { if(cui_button(ui,"Done",.variant=CUI_BUTTON_PRIMARY)) st->profile_tools_open=false; }
    }

    /* Subscription & Group Manager Dialog (drawn before Group/QR dialogs so child modals stack cleanly on top) */
    cui_dialog(ui, "Groups & subscriptions", &st->sub_mgr_open, .width = 748) {
        cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
            if (cui_button(ui, "New Group / Subscription", .icon = CUI_ICON_PLUS, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM)) {
                open_group_dialog(st, NULL);
                st->group_is_sub = true;
            }
            if (cui_button(ui, "Sync All Subscriptions", .icon = CUI_ICON_REFRESH_CW, .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM, .loading = st->busy)) {
                start_sync_all_subs(st);
            }
            cui_spacer(ui);
            char gcnt_s[32];
            snprintf(gcnt_s, sizeof(gcnt_s), "%d group(s)", st->data.group_count);
            cui_muted(ui, gcnt_s);
        }

        int move_idx = -1;
        int move_delta = 0;
        int sel_gidx = -1;
        char del_gid[48] = "";
        char edit_gid[48] = "";
        char sync_gid[48] = "";
        char sync_url[512] = "";
        char clear_gid[48] = "";
        char exp_gid[48] = "";
        char qr_gtitle[160] = "";
        char qr_gurl[512] = "";

        cui_scroll(ui, .id = "submgr-scroll", .width = CUI_FILL, .height = CUI_PX(300), .gap = 10) {
            for (int i = 0; i < st->data.group_count; i++) {
                QGroup *g = &st->data.groups[i];
                int node_cnt = 0;
                for (int pi = 0; pi < st->data.profile_count; pi++) {
                    if (q_streq(st->data.profiles[pi].group_id, g->id)) node_cnt++;
                }

                cui_push_id(ui, g->id);
                cui_card(ui, .pad = 12, .gap = 8, .selected = (i == st->selected_group_idx), .width = CUI_FILL) {
                    cui_row(ui, .gap = 4, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
                        cui_text(ui, g->name, .font = CUI_FONT_MEDIUM, .size = 14, .nowrap = true);
                        cui_badge(ui, g->is_subscription ? "Sub" : "Local",
                                  .tone = g->is_subscription ? CUI_TONE_TEAL : CUI_TONE_NEUTRAL, .size = CUI_SIZE_SM);
                        char nbuf[24];
                        snprintf(nbuf, sizeof(nbuf), "%d node%s", node_cnt, node_cnt == 1 ? "" : "s");
                        cui_badge(ui, nbuf, .tone = CUI_TONE_INFO, .size = CUI_SIZE_SM);
                        if (i == st->selected_group_idx) {
                            cui_badge(ui, "Active", .tone = CUI_TONE_ACCENT, .size = CUI_SIZE_SM);
                        }
                    }
                    cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {
                        if (cui_icon_button(ui, CUI_ICON_ARROW_UP, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_GHOST,
                                            .disabled = (i == 0), .tooltip = "Move Up")) {
                            move_idx = i;
                            move_delta = -1;
                        }
                        if (cui_icon_button(ui, CUI_ICON_ARROW_DOWN, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_GHOST,
                                            .disabled = (i >= st->data.group_count - 1), .tooltip = "Move Down")) {
                            move_idx = i;
                            move_delta = 1;
                        }
                        if (g->is_subscription) {
                            if (cui_icon_button(ui, CUI_ICON_REFRESH_CW, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_SECONDARY,
                                                .disabled = (!g->sub_url[0] || st->busy), .tooltip = "Sync Feed Now")) {
                                q_strlcpy(sync_gid, g->id, sizeof(sync_gid));
                                q_strlcpy(sync_url, g->sub_url, sizeof(sync_url));
                            }
                            if (cui_icon_button(ui, CUI_ICON_COPY, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_OUTLINE,
                                                .disabled = !g->sub_url[0], .tooltip = "Copy Subscription URL")) {
                                qsys_set_clipboard_utf8(g->sub_url);
                                qstate_push_toast(st, CUI_TONE_SUCCESS, "Subscription URL copied", g->name);
                            }
                            if (cui_icon_button(ui, CUI_ICON_GRID_3X3, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_OUTLINE,
                                                .disabled = !g->sub_url[0], .tooltip = "Show Subscription QR Code")) {
                                q_strlcpy(qr_gtitle, g->name, sizeof(qr_gtitle));
                                q_strlcpy(qr_gurl, g->sub_url, sizeof(qr_gurl));
                            }
                        }
                        if (cui_icon_button(ui, CUI_ICON_SHARE_2, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_OUTLINE,
                                            .disabled = (node_cnt == 0), .tooltip = "Export Group Links (Copy)")) {
                            q_strlcpy(exp_gid, g->id, sizeof(exp_gid));
                        }
                        if (cui_icon_button(ui, CUI_ICON_PENCIL, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_OUTLINE,
                                            .tooltip = "Edit Group Settings")) {
                            q_strlcpy(edit_gid, g->id, sizeof(edit_gid));
                        }
                    }
                    cui_row(ui,.width=CUI_FILL,.gap=8,.align=CUI_ALIGN_CENTER) {
                        if (node_cnt > 0) {
                            if (cui_confirm_button(ui, "Clear##sclr", .confirm_label = "Clear Nodes?", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                                q_strlcpy(clear_gid, g->id, sizeof(clear_gid));
                            }
                        }
                        if (st->data.group_count > 1) {
                            if (cui_confirm_button(ui, "Del##sdel", .icon = CUI_ICON_TRASH_2, .confirm_label = "Delete?", .variant = CUI_BUTTON_DANGER, .size = CUI_SIZE_SM)) {
                                q_strlcpy(del_gid, g->id, sizeof(del_gid));
                            }
                        }
                    }

                    if (g->is_subscription) {
                        cui_text(ui, g->sub_url[0] ? g->sub_url : "(No subscription URL configured)",
                                 .size = 11, .font = CUI_FONT_MONO, .color = CUI_COLOR_TEXT_SECONDARY, .nowrap = true);
                        char upd_s[48];
                        format_sub_time(g->last_updated, upd_s, sizeof(upd_s));
                        static const char *const upd_short[5] = { "Manual", "1h", "6h", "12h", "24h" };
                        int uidx = auto_update_idx_from_mins(g->auto_update_minutes);
                        char meta[256];
                        snprintf(meta, sizeof(meta), "Updated: %s / Sync: %s",upd_s,upd_short[uidx]);
                        cui_row(ui, .gap = 10, .align = CUI_ALIGN_CENTER, .wrap = true, .width = CUI_FILL) {
                            cui_text(ui, meta, .size = 11, .color = CUI_COLOR_TEXT_MUTED, .nowrap = true);
                            cui_spacer(ui);
                            if (cui_switch(ui, "Auto Best##ab", &g->auto_connect_best)) {
                                mark_dirty(st);
                            }
                            if (i != st->selected_group_idx && cui_button(ui, "Open Group", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                                sel_gidx = i;
                            }
                        }
                        if (g->sub_total > 0) {
                            char used_s[32], tot_s[32], qlabel[192];
                            int64_t used_b = g->sub_upload + g->sub_download;
                            q_format_bytes(used_b, used_s, sizeof(used_s));
                            q_format_bytes(g->sub_total, tot_s, sizeof(tot_s));
                            float frac = (float)((double)used_b / (double)g->sub_total);
                            if (frac < 0.0f) frac = 0.0f;
                            if (frac > 1.0f) frac = 1.0f;
                            if (g->sub_expire > 0) {
                                char exp_s[48];
                                format_sub_time(g->sub_expire, exp_s, sizeof(exp_s));
                                snprintf(qlabel, sizeof(qlabel), "Quota: %s / %s , Expires %s", used_s, tot_s, exp_s);
                            } else {
                                snprintf(qlabel, sizeof(qlabel), "Quota: %s / %s", used_s, tot_s);
                            }
                            cui_progress(ui, frac, .height = 6.0f, .tone = frac > 0.85f ? CUI_TONE_WARNING : CUI_TONE_TEAL,
                                         .width = CUI_FILL, .show_value = true, .label = qlabel);
                        }
                        if (g->sub_last_error[0]) {
                            cui_alert(ui, "Last Sync Error", .description = g->sub_last_error, .tone = CUI_TONE_DANGER);
                        }
                    } else {
                        cui_row(ui, .gap = 10, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                            cui_muted(ui, "Local profile group for manual & imported configurations.");
                            cui_spacer(ui);
                            if (i != st->selected_group_idx && cui_button(ui, "Open Group", .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM)) {
                                sel_gidx = i;
                            }
                        }
                    }
                }
                cui_pop_id(ui);
            }
        }

        if (sel_gidx >= 0 && sel_gidx < st->data.group_count) {
            st->selected_group_idx = sel_gidx;
            q_strlcpy(st->data.settings.active_group_id, st->data.groups[sel_gidx].id, sizeof(st->data.settings.active_group_id));
            qstate_clear_selection(st);
            mark_dirty(st);
            st->sub_mgr_open = false;
        }
        if (move_idx >= 0) {
            char cur_gid[48];
            q_strlcpy(cur_gid, st->data.settings.active_group_id, sizeof(cur_gid));
            if (qappdata_move_group(&st->data, move_idx, move_delta)) {
                for (int gi = 0; gi < st->data.group_count; gi++) {
                    if (q_streq(st->data.groups[gi].id, cur_gid)) {
                        st->selected_group_idx = gi;
                        break;
                    }
                }
                mark_dirty(st);
            }
        }
        if (edit_gid[0]) {
            const QGroup *eg = qappdata_find_group(&st->data, edit_gid);
            if (eg) open_group_dialog(st, eg);
        }
        if (sync_gid[0]) {
            if (!st->smoke_mode && st->dispatch_job) {
                st->dispatch_job(st, QJOB_SYNC_SUBSCRIPTION, sync_gid, sync_url, NULL, 0);
            } else {
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Subscription synced", "Servers verified up-to-date");
            }
        }
        if (qr_gurl[0]) {
            qstate_open_qr(st, qr_gtitle, qr_gurl);
        }
        if (exp_gid[0]) {
            copy_profiles_batch_links(st, exp_gid, false);
        }
        if (clear_gid[0]) {
            int rm = qappdata_clear_group_profiles(&st->data, clear_gid);
            qstate_prune_selection(st);
            if (st->selected_profile_id[0] && !qappdata_find_profile(&st->data, st->selected_profile_id)) {
                st->selected_profile_id[0] = '\0';
                if (st->data.profile_count > 0) q_strlcpy(st->selected_profile_id, st->data.profiles[0].id, sizeof(st->selected_profile_id));
            }
            if (st->data.settings.active_profile_id[0] &&
                !qappdata_find_profile(&st->data, st->data.settings.active_profile_id)) {
                st->data.settings.active_profile_id[0] = '\0';
                if (st->data.profile_count > 0) {
                    q_strlcpy(st->data.settings.active_profile_id, st->data.profiles[0].id,
                              sizeof(st->data.settings.active_profile_id));
                }
                if (!st->connected) apply_live_if_connected(st);
            }
            mark_dirty(st);
            char msg[64];
            snprintf(msg, sizeof(msg), "Cleared %d profile(s) from group", rm);
            qstate_push_toast(st, CUI_TONE_NEUTRAL, "Group cleared", msg);
        }
        if (del_gid[0]) {
            qappdata_remove_group(&st->data, del_gid);
            if (st->selected_group_idx >= st->data.group_count) st->selected_group_idx = st->data.group_count - 1;
            if (st->selected_group_idx < 0) st->selected_group_idx = 0;
            if (st->data.group_count > 0) {
                q_strlcpy(st->data.settings.active_group_id, st->data.groups[st->selected_group_idx].id,
                          sizeof(st->data.settings.active_group_id));
            }
            qstate_prune_selection(st);
            if (st->selected_profile_id[0] && !qappdata_find_profile(&st->data, st->selected_profile_id)) {
                st->selected_profile_id[0] = '\0';
                if (st->data.profile_count > 0) q_strlcpy(st->selected_profile_id, st->data.profiles[0].id, sizeof(st->selected_profile_id));
            }
            if (st->data.settings.active_profile_id[0] &&
                !qappdata_find_profile(&st->data, st->data.settings.active_profile_id)) {
                st->data.settings.active_profile_id[0] = '\0';
                if (st->data.profile_count > 0) {
                    q_strlcpy(st->data.settings.active_profile_id, st->data.profiles[0].id,
                              sizeof(st->data.settings.active_profile_id));
                }
                if (!st->connected) apply_live_if_connected(st);
            }
            mark_dirty(st);
            qstate_push_toast(st, CUI_TONE_NEUTRAL, "Group deleted", NULL);
        }

        cui_dialog_footer(ui) {
            if (cui_button(ui, "Close##submgr", .variant = CUI_BUTTON_PRIMARY)) st->sub_mgr_open = false;
        }
    }

    /* Group / Subscription Dialog */
    cui_dialog(ui, st->group_dlg_is_new ? "Create Profile Group" : "Edit Group", &st->group_dlg_open, .width = 480) {
        cui_input(ui, "g-name", st->group_name_buf, sizeof(st->group_name_buf), .label = "Group Name", .placeholder = "e.g. Cloud Nodes");
        cui_switch(ui, "Subscription Feed URL", &st->group_is_sub);
        if (st->group_is_sub) {
            cui_input(ui, "g-url", st->group_url_buf, sizeof(st->group_url_buf), .label = "Subscription URL", .placeholder = "https://...");
            cui_input(ui, "g-ua", st->group_ua_buf, sizeof(st->group_ua_buf), .label = "Custom User-Agent");
            static const char *upd_labels[5] = {
                "Manual Only", "Every 1 Hour", "Every 6 Hours", "Every 12 Hours", "Every 24 Hours"
            };
            cui_select(ui, "g-autoupd", upd_labels, 5, &st->group_auto_update_idx, .label = "Auto-Update Interval", .width = CUI_FILL);
            cui_switch(ui, "Auto-Connect Best (Least Ping)", &st->group_auto_connect_best,
                       .description = "Automatically test all nodes on sync and connect to the lowest-ping configuration.");
        }
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel##grp")) st->group_dlg_open = false;
            if (cui_button(ui, "Save Group", .variant = CUI_BUTTON_PRIMARY)) {
                if (st->group_name_buf[0] || (st->group_is_sub && st->group_url_buf[0])) {
                    const char *gname = st->group_name_buf[0] ? st->group_name_buf : "Subscription";
                    int upd_mins = st->group_is_sub ? k_auto_update_mins[st->group_auto_update_idx] : 0;
                    if (st->group_dlg_is_new) {
                        QGroup g;
                        memset(&g, 0, sizeof(g));
                        q_gen_uuid(g.id, sizeof(g.id));
                        q_strlcpy(g.name, gname, sizeof(g.name));
                        g.is_subscription = st->group_is_sub;
                        g.auto_connect_best = st->group_is_sub ? st->group_auto_connect_best : false;
                        g.auto_update_minutes = upd_mins;
                        q_strlcpy(g.sub_url, st->group_url_buf, sizeof(g.sub_url));
                        q_strlcpy(g.user_agent, st->group_ua_buf, sizeof(g.user_agent));
                        qappdata_add_group(&st->data, &g);
                        st->selected_group_idx = st->data.group_count - 1;
                        q_strlcpy(st->data.settings.active_group_id, g.id, sizeof(st->data.settings.active_group_id));
                        persist_now(st);
                        st->group_dlg_open = false;
                        if (g.is_subscription && g.sub_url[0] && !st->smoke_mode && st->dispatch_job) {
                            st->dispatch_job(st, QJOB_SYNC_SUBSCRIPTION, g.id, g.sub_url, NULL, 0);
                        }
                    } else {
                        QGroup *eg = qappdata_find_group(&st->data, st->group_dlg_id);
                        if (eg) {
                            bool url_changed = (!eg->is_subscription || !q_streq(eg->sub_url, st->group_url_buf));
                            q_strlcpy(eg->name, gname, sizeof(eg->name));
                            eg->is_subscription = st->group_is_sub;
                            eg->auto_connect_best = st->group_is_sub ? st->group_auto_connect_best : false;
                            eg->auto_update_minutes = upd_mins;
                            q_strlcpy(eg->sub_url, st->group_url_buf, sizeof(eg->sub_url));
                            q_strlcpy(eg->user_agent, st->group_ua_buf, sizeof(eg->user_agent));
                            int pcnt_in_grp = 0;
                            for (int i = 0; i < st->data.profile_count; i++) {
                                if (q_streq(st->data.profiles[i].group_id, eg->id)) pcnt_in_grp++;
                            }
                            persist_now(st);
                            st->group_dlg_open = false;
                            if (eg->is_subscription && eg->sub_url[0] && (url_changed || pcnt_in_grp == 0) &&
                                !st->smoke_mode && st->dispatch_job) {
                                st->dispatch_job(st, QJOB_SYNC_SUBSCRIPTION, eg->id, eg->sub_url, NULL, 0);
                            } else {
                                qstate_push_toast(st, CUI_TONE_SUCCESS, "Group updated", eg->name);
                            }
                        } else {
                            st->group_dlg_open = false;
                        }
                    }
                }
            }
        }
    }

    /* Profile Add / Edit Dialog */
    cui_dialog(ui, st->profile_dlg_is_new ? "Add server" : "Edit server", &st->profile_dlg_open, .width = 600) {
        QProfile *d = &st->profile_draft;
        static const char *pnames[QPROTO_COUNT] = {
            "VLESS", "VMess", "Trojan", "Shadowsocks", "Hysteria2", "Hysteria",
            "TUIC", "SOCKS5", "HTTP", "WireGuard", "AnyTLS", "Custom JSON"
        };
        cui_scroll(ui, .id = "pd-scroll", .width = CUI_FILL, .height = CUI_PX(340), .gap = 10) {
            cui_column(ui, .gap = 12, .width = CUI_FILL) {
                if (cui_select(ui, "pd-proto", pnames, QPROTO_COUNT, &st->proto_combo_idx, .label = "Protocol", .width = CUI_FILL)) {
                    d->proto = (QProto)st->proto_combo_idx;
                }
                cui_input(ui, "pd-name", d->name, sizeof(d->name), .label = "Server name", .width = CUI_FILL);
            }

            if (d->proto == QPROTO_CUSTOM) {
                cui_textarea(ui, "pd-cjson", st->custom_json_buf, sizeof(st->custom_json_buf), .label = "Sing-Box Outbound/Endpoint JSON", .height = 240);
            } else {
                cui_row(ui, .gap = 10, .width = CUI_FILL) {
                    cui_input(ui, "pd-srv", d->server, sizeof(d->server), .label = "Server Address", .width = CUI_FILL);
                    double pnum = (double)(d->port > 0 ? d->port : 443);
                    if (cui_number(ui, "pd-port", &pnum, 1, 65535, .step = 1, .decimals = 0, .label = "Port", .width = CUI_PX(130))) {
                        d->port = (int)pnum;
                    }
                }

                if (d->proto == QPROTO_VLESS || d->proto == QPROTO_VMESS || d->proto == QPROTO_TUIC) {
                    cui_input(ui, "pd-uuid", d->uuid, sizeof(d->uuid), .label = "UUID");
                }
                if (d->proto == QPROTO_VLESS) {
                    cui_column(ui, .gap = 12, .width = CUI_FILL) {
                        cui_input(ui, "pd-flow", d->flow, sizeof(d->flow), .label = "VLESS flow", .width = CUI_FILL);
                        cui_input(ui, "pd-venc", st->vless_enc_buf, sizeof(st->vless_enc_buf), .label = "VLESS encryption", .width = CUI_FILL);
                    }
                }
                if (d->proto == QPROTO_TROJAN || d->proto == QPROTO_SS || d->proto == QPROTO_HYSTERIA2 ||
                    d->proto == QPROTO_TUIC || d->proto == QPROTO_SOCKS || d->proto == QPROTO_HTTP || d->proto == QPROTO_ANYTLS) {
                    if (d->proto == QPROTO_SS) {
                        cui_input(ui, "pd-mth", d->method, sizeof(d->method), .label = "Cipher");
                    } else if (d->proto == QPROTO_SOCKS || d->proto == QPROTO_HTTP) {
                        cui_input(ui, "pd-usr", d->username, sizeof(d->username), .label = "Username (Optional)");
                    }
                    cui_input(ui, "pd-pw", d->password, sizeof(d->password), .label = "Password / Token", .password = true);
                }
                if (d->proto == QPROTO_WIREGUARD) {
                    cui_input(ui, "pd-wg-prv", d->wg_private_key, sizeof(d->wg_private_key), .label = "Local Private Key", .password = true);
                    cui_input(ui, "pd-wg-pub", d->wg_peer_public_key, sizeof(d->wg_peer_public_key), .label = "Peer Public Key");
                    cui_column(ui, .gap = 12, .width = CUI_FILL) {
                        cui_input(ui, "pd-wg-adr", d->wg_local_address, sizeof(d->wg_local_address), .label = "Local Address CIDR(s)", .width = CUI_FILL);
                        cui_input(ui, "pd-wg-res", d->wg_reserved, sizeof(d->wg_reserved), .label = "Reserved Bytes", .width = CUI_FILL);
                    }
                } else {
                    static const char *tlsm[3] = { "No TLS", "TLS", "TLS + Reality" };
                    if (cui_segmented(ui, "pd-tlsm", tlsm, 3, &st->tls_mode_idx, .full_width = true)) {
                        d->tls.enabled = st->tls_mode_idx > 0;
                        d->tls.reality_enabled = st->tls_mode_idx == 2;
                        if (d->tls.reality_enabled) d->tls.utls_enabled = true;
                    }
                    if (st->tls_mode_idx > 0) {
                        cui_column(ui, .gap = 12, .width = CUI_FILL) {
                            cui_input(ui, "pd-sni", d->tls.server_name, sizeof(d->tls.server_name), .label = "SNI / Server Name", .width = CUI_FILL);
                            cui_input(ui, "pd-fp", d->tls.utls_fingerprint, sizeof(d->tls.utls_fingerprint), .label = "uTLS Fingerprint", .width = CUI_FILL);
                        }
                        if (st->tls_mode_idx == 2) {
                            cui_column(ui, .gap = 12, .width = CUI_FILL) {
                                cui_input(ui, "pd-pbk", d->tls.reality_public_key, sizeof(d->tls.reality_public_key), .label = "Reality Public Key (pbk)", .width = CUI_FILL);
                                cui_input(ui, "pd-sid", d->tls.reality_short_id, sizeof(d->tls.reality_short_id), .label = "Short ID (sid)", .width = CUI_FILL);
                            }
                            cui_column(ui, .gap = 12, .width = CUI_FILL) {
                                cui_input(ui, "pd-pqv", st->reality_pqv_buf, sizeof(st->reality_pqv_buf), .label = "PQ Verify Key (pqv, ML-DSA-65)", .width = CUI_FILL);
                                cui_input(ui, "pd-spx", d->spider_x, sizeof(d->spider_x), .label = "SpiderX (spx)", .width = CUI_FILL);
                            }
                        } else {
                            cui_switch(ui, "Allow Insecure Cert", &d->tls.insecure);
                        }
                    }
                    if (d->proto == QPROTO_VLESS || d->proto == QPROTO_VMESS || d->proto == QPROTO_TROJAN) {
                        if (cui_select(ui, "pd-tp", k_transports, 8, &st->transport_idx, .label = "Transport", .width = CUI_FILL)) {
                            q_strlcpy(d->transport.type, k_transports[st->transport_idx], sizeof(d->transport.type));
                        }
                        if (st->transport_idx > 0 && st->transport_idx != 5) {
                            cui_row(ui, .gap = 10, .width = CUI_FILL) {
                                cui_input(ui, "pd-th", d->transport.host, sizeof(d->transport.host), .label = "Host", .width = CUI_FILL);
                                cui_input(ui, "pd-tpa", d->transport.path, sizeof(d->transport.path),
                                          .label = st->transport_idx == 2 ? "Service Name" : (st->transport_idx == 7 ? "mKCP Seed" : "Path"),
                                          .width = CUI_FILL);
                            }
                            if (st->transport_idx == 2) q_strlcpy(d->transport.service_name, d->transport.path, sizeof(d->transport.service_name));
                        }
                        if (st->transport_idx == 2) {
                            cui_row(ui, .gap = 10, .width = CUI_FILL) {
                                cui_input(ui, "pd-auth", d->authority, sizeof(d->authority), .label = "gRPC Authority", .width = CUI_FILL);
                                cui_input(ui, "pd-tmode", d->transport_mode, sizeof(d->transport_mode), .label = "gRPC Mode (gun / multi)", .width = CUI_PX(170));
                            }
                        } else if (st->transport_idx == 6) {
                            cui_input(ui, "pd-tmode", d->transport_mode, sizeof(d->transport_mode), .label = "XHTTP Mode (auto / packet-up / stream-up / stream-one)");
                            cui_textarea(ui, "pd-xextra", st->xhttp_extra_buf, sizeof(st->xhttp_extra_buf), .label = "XHTTP Extra JSON (Optional)", .height = 72);
                        }
                    }
                }
            }
        }

        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel##pdlg")) st->profile_dlg_open = false;
            if (cui_button(ui, "Save Profile", .variant = CUI_BUTTON_PRIMARY)) {
                if (d->proto == QPROTO_CUSTOM) {
                    free(d->custom_json);
                    d->custom_json = q_strdup(st->custom_json_buf);
                }
                free(d->vless_encryption);
                d->vless_encryption = (st->vless_enc_buf[0] && !q_strieq(st->vless_enc_buf, "none"))
                                          ? q_strdup(st->vless_enc_buf) : NULL;
                free(d->reality_pqv);
                d->reality_pqv = st->reality_pqv_buf[0] ? q_strdup(st->reality_pqv_buf) : NULL;
                free(d->xhttp_extra);
                d->xhttp_extra = st->xhttp_extra_buf[0] ? q_strdup(st->xhttp_extra_buf) : NULL;
                bool reload_active = false;
                if (st->profile_dlg_is_new) {
                    bool had_active = st->data.settings.active_profile_id[0] &&
                                      qappdata_find_profile(&st->data, st->data.settings.active_profile_id) != NULL;
                    qappdata_add_profile(&st->data, d);
                    q_strlcpy(st->selected_profile_id, d->id, sizeof(st->selected_profile_id));
                    if (!had_active) {
                        q_strlcpy(st->data.settings.active_profile_id, d->id, sizeof(st->data.settings.active_profile_id));
                        reload_active = true;
                    }
                } else {
                    QProfile *dst = qappdata_find_profile(&st->data, st->profile_dlg_edit_id);
                    if (dst) {
                        qprofile_free(dst);
                        qprofile_copy(dst, d);
                        q_strlcpy(dst->id, st->profile_dlg_edit_id, sizeof(dst->id));
                        if (q_streq(dst->id, st->data.settings.active_profile_id)) {
                            reload_active = true;
                        }
                    }
                }
                persist_now(st);
                if (reload_active) apply_live_if_connected(st);
                st->profile_dlg_open = false;
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Profile saved", d->name);
            }
        }
    }

    /* Rule Dialog */
    cui_dialog(ui, st->rule_dlg_is_new ? "Add Routing Rule" : "Edit Routing Rule", &st->rule_dlg_open, .width = 480) {
        static const char *acts[3] = { "Proxy", "Direct", "Block (Reject)" };
        cui_input(ui, "rd-name", st->rule_name_buf, sizeof(st->rule_name_buf), .label = "Rule Label");
        cui_select(ui, "rd-mt", k_rule_match_types, 9, &st->rule_match_idx, .label = "Match Field", .width = CUI_FILL);
        cui_input(ui, "rd-val", st->rule_val_buf, sizeof(st->rule_val_buf), .label = "Comma-Separated Values",
                  .placeholder = (st->rule_match_idx == 8)
                                     ? "e.g. throne-adblocksingbox or geosite-ir"
                                     : "e.g. .ir, .cn, localhost, 192.168.0.0/16");
        cui_select(ui, "rd-act", acts, 3, &st->rule_action_idx, .label = "Route Action", .width = CUI_FILL);
        cui_switch(ui, "Rule Enabled", &st->rule_enabled_buf);
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel##rdlg")) st->rule_dlg_open = false;
            if (cui_button(ui, "Save Rule", .variant = CUI_BUTTON_PRIMARY)) {
                if (st->rule_val_buf[0]) {
                    if (st->rule_dlg_is_new) {
                        QRouteRule r;
                        memset(&r, 0, sizeof(r));
                        r.enabled = st->rule_enabled_buf;
                        q_strlcpy(r.name, st->rule_name_buf[0] ? st->rule_name_buf : st->rule_val_buf, sizeof(r.name));
                        q_strlcpy(r.match_type, k_rule_match_types[st->rule_match_idx], sizeof(r.match_type));
                        q_strlcpy(r.match_value, st->rule_val_buf, sizeof(r.match_value));
                        r.action = (QRouteAction)st->rule_action_idx;
                        qappdata_add_rule(&st->data, &r);
                        st->selected_rule_idx = st->data.rule_count - 1;
                    } else if (st->selected_rule_idx >= 0 && st->selected_rule_idx < st->data.rule_count) {
                        QRouteRule *r = &st->data.rules[st->selected_rule_idx];
                        r->enabled = st->rule_enabled_buf;
                        q_strlcpy(r->name, st->rule_name_buf, sizeof(r->name));
                        q_strlcpy(r->match_type, k_rule_match_types[st->rule_match_idx], sizeof(r->match_type));
                        q_strlcpy(r->match_value, st->rule_val_buf, sizeof(r->match_value));
                        r->action = (QRouteAction)st->rule_action_idx;
                    }
                    persist_now(st);
                    st->rule_dlg_open = false;
                }
            }
        }
    }

    /* QR Code Share Dialog */
    cui_dialog(ui, "Share QR Code", &st->qr_dlg_open, .width = 450) {
        cui_column(ui, .width = CUI_FILL, .align = CUI_ALIGN_CENTER, .gap = 10) {
            if (st->qr_title[0]) {
                cui_text(ui, st->qr_title, .font = CUI_FONT_MEDIUM, .size = 14, .nowrap = true);
            }
            if (st->qr_err[0]) {
                cui_alert(ui, "QR Code Unavailable", .description = st->qr_err, .tone = CUI_TONE_WARNING);
            } else if (st->qr_tex) {
                float disp = (st->qr_img_w > 204) ? 204.0f : (float)st->qr_img_w;
                if (disp < 168.0f) disp = 168.0f;
                cui_box(ui, .bg = CUI_RGB(0xffffff), .pad = 10, .radius = 10) {
                    cui_image(ui, st->qr_tex, .width = CUI_PX(disp), .height = CUI_PX(disp));
                }
            }
        }
        if (st->qr_uri[0]) {
            cui_input(ui, "qr-uri-ro", st->qr_uri, sizeof(st->qr_uri), .label = "Share Link (URI)", .read_only = true);
            cui_row(ui, .gap = 8, .wrap=true, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                if (cui_button(ui, "SMS", .icon = CUI_ICON_MESSAGE_SQUARE, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM,
                               .tooltip = "Copy Persian SMS obfuscated config")) {
                    char obfs[8192];
                    if (qpersian_obfs_encode(st->qr_uri, obfs, sizeof(obfs))) {
                        qsys_set_clipboard_utf8(obfs);
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "SMS config copied", "Copied to clipboard.");
                    }
                }
                if (cui_button(ui, "Deep link", .icon = CUI_ICON_EXTERNAL_LINK, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM,
                               .tooltip = "Copy qarch:// deep link")) {
                    char deep[8192];
                    if (qarch_build_deep_link(st->qr_uri, deep, sizeof(deep))) {
                        qsys_set_clipboard_utf8(deep);
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "Deep link copied", deep);
                    }
                }
                if (cui_button(ui, "Send to peer", .icon = CUI_ICON_SHARE_2, .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM,
                               .tooltip = "Send directly to user by ID")) {
                    open_push_dialog(st, st->qr_title, st->qr_uri, false);
                }
            }
        }
        cui_dialog_footer(ui) {
            if (st->qr_uri[0] && cui_button(ui, "Copy URI", .icon = CUI_ICON_COPY, .variant = CUI_BUTTON_OUTLINE)) {
                qsys_set_clipboard_utf8(st->qr_uri);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "URI copied", st->qr_title);
            }
            if (!st->qr_err[0] && st->qr_rgba &&
                cui_button(ui, "Save PNG", .icon = CUI_ICON_DOWNLOAD, .variant = CUI_BUTTON_SECONDARY)) {
                if (st->save_qr_png) {
                    st->save_qr_png(st, st->qr_title);
                } else {
                    qstate_push_toast(st, CUI_TONE_SUCCESS, "QR PNG Ready", "Run interactively to save PNG to disk.");
                }
            }
            if (cui_button(ui, "Close##qrdlg", .variant = CUI_BUTTON_PRIMARY)) {
                st->qr_dlg_open = false;
            }
        }
    }

    /* Config JSON Viewer Dialog */
    cui_dialog(ui, "Outbound Configuration JSON", &st->cfg_view_open, .width = 620) {
        if (st->cfg_view_title[0]) {
            cui_text(ui, st->cfg_view_title, .font = CUI_FONT_MEDIUM, .size = 14, .nowrap = true);
        }
        cui_code_block(ui, "cfg-view-blk", st->cfg_view_json[0] ? st->cfg_view_json : "{}",
                       .lang = "json", .line_numbers = true, .max_height = 310);
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Copy JSON", .icon = CUI_ICON_COPY, .variant = CUI_BUTTON_OUTLINE)) {
                qsys_set_clipboard_utf8(st->cfg_view_json);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Config JSON copied", st->cfg_view_title);
            }
            if (cui_button(ui, "Close##cfgv", .variant = CUI_BUTTON_PRIMARY)) {
                st->cfg_view_open = false;
            }
        }
    }

    /* Move Profile(s) to Group Dialog */
    cui_dialog(ui, "Move Profile(s) to Group", &st->move_dlg_open, .width = 420) {
        if (st->data.group_count < 2) {
            cui_muted(ui, "Create another group first via Subs -> New Group.");
        } else {
            const char *gnames[64];
            int gc = st->data.group_count > 64 ? 64 : st->data.group_count;
            for (int i = 0; i < gc; i++) gnames[i] = st->data.groups[i].name;
            if (st->move_group_idx < 0 || st->move_group_idx >= gc) st->move_group_idx = 0;
            char desc[64];
            if (st->move_use_batch) {
                snprintf(desc, sizeof(desc), "Move %d selected profile(s) into:", st->sel_count);
            } else {
                const QProfile *mp = qappdata_find_profile(&st->data, st->move_single_id);
                snprintf(desc, sizeof(desc), "Move \"%.40s\" into:", mp ? mp->name : "profile");
            }
            cui_secondary(ui, desc);
            cui_select(ui, "mv-grp-sel", gnames, gc, &st->move_group_idx, .label = "Destination Group", .width = CUI_FILL);
        }
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel##mvdlg")) st->move_dlg_open = false;
            if (st->data.group_count >= 2 && cui_button(ui, "Move Here", .icon = CUI_ICON_FOLDER, .variant = CUI_BUTTON_PRIMARY)) {
                const QGroup *tg = &st->data.groups[st->move_group_idx];
                int moved = 0;
                if (st->move_use_batch) {
                    for (int i = 0; i < st->sel_count; i++) {
                        if (qappdata_move_profile(&st->data, st->sel_ids[i], tg->id)) moved++;
                    }
                    qstate_clear_selection(st);
                } else if (st->move_single_id[0]) {
                    if (qappdata_move_profile(&st->data, st->move_single_id, tg->id)) moved = 1;
                }
                persist_now(st);
                st->move_dlg_open = false;
                char msg[200];
                snprintf(msg, sizeof(msg), "Moved %d profile(s) to %s", moved, tg->name);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Moved to group", msg);
            }
        }
    }

    /* Add Custom AI Tool Dialog (W6) */
    cui_dialog(ui, "Add Custom AI Application", &st->ai_custom_dlg_open, .width = 480,
               .description = "Add an executable pattern to Force Proxy for AI with optional WFP fail-closed protection.") {
        cui_input(ui, "aic-lbl", st->ai_custom_label, sizeof(st->ai_custom_label),
                  .label = "Display Name", .placeholder = "e.g. Cursor AI");
        cui_input(ui, "aic-exes", st->ai_custom_exes, sizeof(st->ai_custom_exes),
                  .label = "Executable Names (semicolon separated)", .placeholder = "e.g. cursor.exe");
        cui_row(ui, .gap = 8, .align = CUI_ALIGN_END, .width = CUI_FILL) {
            cui_input(ui, "aic-path", st->ai_custom_path, sizeof(st->ai_custom_path),
                      .label = "Optional Full Executable Path", .placeholder = "C:\\Path\\To\\App.exe", .width = CUI_FILL);
            if (cui_button(ui, "Browse...", .icon = CUI_ICON_FOLDER_OPEN, .variant = CUI_BUTTON_OUTLINE)) {
                if (!st->smoke_mode && st->browse_exe) {
                    char bp[512] = "", bn[128] = "", bl[128] = "";
                    if (st->browse_exe(st, bp, sizeof(bp), bn, sizeof(bn), bl, sizeof(bl))) {
                        q_strlcpy(st->ai_custom_path, bp, sizeof(st->ai_custom_path));
                        if (!st->ai_custom_exes[0]) q_strlcpy(st->ai_custom_exes, bn, sizeof(st->ai_custom_exes));
                        if (!st->ai_custom_label[0]) q_strlcpy(st->ai_custom_label, bl, sizeof(st->ai_custom_label));
                    }
                }
            }
        }
        cui_switch(ui, "Stay offline when VPN disconnects", &st->ai_custom_fail_closed);
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel##aic")) st->ai_custom_dlg_open = false;
            if (cui_button(ui, "Add Target", .icon = CUI_ICON_PLUS, .variant = CUI_BUTTON_PRIMARY,
                           .disabled = (!st->ai_custom_label[0] && !st->ai_custom_exes[0]))) {
                QAiAppTarget nt;
                memset(&nt, 0, sizeof(nt));
                snprintf(nt.id, sizeof(nt.id), "custom_%lld", (long long)time(NULL));
                q_strlcpy(nt.label, st->ai_custom_label[0] ? st->ai_custom_label : st->ai_custom_exes, sizeof(nt.label));
                q_strlcpy(nt.exe_names, st->ai_custom_exes, sizeof(nt.exe_names));
                q_strlcpy(nt.exe_path, st->ai_custom_path, sizeof(nt.exe_path));
                nt.builtin = false;
                nt.enabled = true;
                nt.fail_closed = st->ai_custom_fail_closed;
                qappdata_upsert_ai_target(&st->data, &nt);
                st->ai_custom_dlg_open = false;
                mark_dirty(st);
                if (!st->smoke_mode && st->refresh_ai_status) st->refresh_ai_status(st);
                apply_live_if_connected(st);
                qstate_push_toast(st, CUI_TONE_SUCCESS, "Added AI target", nt.label);
            }
        }
    }

    /* Windows Lid-Close Power Policy Explicit Consent Modal (W2) */
    cui_dialog(ui, "Configure Windows Lid-Close Action", &st->lid_consent_dlg_open, .width = 480) {
        cui_alert(ui, "Thermal & Battery Notice",
                  .description = "Setting the laptop lid-close action to 'Do nothing' keeps Windows awake while closed. This increases heat inside closed bags/sleeves and consumes battery when unplugged.",
                  .tone = CUI_TONE_WARNING);
        cui_checkbox(ui, "Apply 'Do nothing' when Plugged In (AC)", &st->lid_apply_ac);
        cui_checkbox(ui, "Apply 'Do nothing' when On Battery (DC)", &st->lid_apply_dc);
        if (!st->is_admin) {
            cui_alert(ui, "Administrator Privileges Required",
                      .description = "Modifying system powercfg schemes requires Administrator rights.",
                      .tone = CUI_TONE_DANGER);
        }
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel##lid")) st->lid_consent_dlg_open = false;
            if (!st->is_admin && st->request_elevate &&
                cui_button(ui, "Elevate as Admin", .icon = CUI_ICON_SHIELD, .variant = CUI_BUTTON_OUTLINE)) {
                st->lid_consent_dlg_open = false;
                st->request_elevate(st);
            }
            if (cui_button(ui, "Confirm & Apply Power Policy", .icon = CUI_ICON_CIRCLE_CHECK, .variant = CUI_BUTTON_PRIMARY,
                           .disabled = (!st->is_admin || (!st->lid_apply_ac && !st->lid_apply_dc)))) {
                if (!st->smoke_mode && st->apply_lid_do_nothing) {
                    if (st->apply_lid_do_nothing(st, st->lid_apply_ac, st->lid_apply_dc)) {
                        st->lid_consent_dlg_open = false;
                    }
                } else {
                    st->lid_consent_dlg_open = false;
                }
            }
        }
    }

    /* Push & Share Peer Dialog */
    cui_dialog(ui, "Push & Share Peer", &st->push_dlg_open, .width = 520) {
        static const char *ptabs[2] = { "Send to Peer", "Inbox / Received" };
        static const char *picons[2] = { CUI_ICON_SHARE_2, CUI_ICON_DOWNLOAD };
        cui_tabs(ui, "push-tabs", ptabs, 2, &st->push_dlg_tab, .variant = CUI_TABS_PILL, .icons = picons);

        if (st->push_dlg_tab == 0) {
            /* Send Tab */
            cui_column(ui, .gap = 8, .width = CUI_FILL) {
                cui_row(ui, .gap = 8, .align = CUI_ALIGN_END, .width = CUI_FILL) {
                    cui_input(ui, "push-my-id", st->data.settings.user_id, sizeof(st->data.settings.user_id),
                              .label = "Your User ID", .read_only = true, .width = CUI_FILL);
                    if (cui_button(ui, "Copy ID", .icon = CUI_ICON_COPY, .variant = CUI_BUTTON_OUTLINE)) {
                        qsys_set_clipboard_utf8(st->data.settings.user_id);
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "User ID copied", st->data.settings.user_id);
                    }
                }
                cui_input(ui, "push-tgt-id", st->push_target_id, sizeof(st->push_target_id),
                          .label = "Target User ID", .placeholder = "e.g. QRCH-ABCD-1234");
                cui_input(ui, "push-item-title", st->push_content_title, sizeof(st->push_content_title),
                          .label = "Title", .placeholder = "e.g. Fast Server or Subscription");
                cui_input(ui, "push-item-payload", st->push_content_payload, sizeof(st->push_content_payload),
                          .label = "Payload", .placeholder = "vmess://, vless://, or sub url");
                cui_input(ui, "push-relay-url", st->data.settings.push_relay_url, sizeof(st->data.settings.push_relay_url),
                          .label = "cPanel Relay URL", .placeholder = "https://your-domain.com/cpanel/push.php");
                if (st->push_status_msg[0]) {
                    cui_alert(ui, "Push Status", .description = st->push_status_msg, .tone = CUI_TONE_INFO);
                }
            }
            cui_dialog_footer(ui) {
                if (cui_button(ui, "Cancel##psh")) st->push_dlg_open = false;
                if (cui_button(ui, "Encrypt & Send", .icon = CUI_ICON_SHARE_2, .variant = CUI_BUTTON_PRIMARY,
                               .loading = st->push_sending,
                               .disabled = (!st->push_target_id[0] || !st->push_content_payload[0]))) {
                    st->push_sending = true;
                    char err[256] = "";
                    const char *rurl = st->data.settings.push_relay_url[0] ? st->data.settings.push_relay_url : "https://api.qarch.org/cpanel/push.php";
                    bool ok = qpush_send(rurl, st->data.settings.user_id, st->push_target_id,
                                         st->push_is_sub ? "subscription" : "profile",
                                         st->push_content_title, st->push_content_payload, err, sizeof(err));
                    st->push_sending = false;
                    if (ok) {
                        st->push_dlg_open = false;
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "Sent to peer", st->push_target_id);
                    } else {
                        snprintf(st->push_status_msg, sizeof(st->push_status_msg), "Send failed: %s", err[0] ? err : "Relay unreachable");
                        qstate_push_toast(st, CUI_TONE_WARNING, "Push notice", st->push_status_msg);
                    }
                }
            }
        } else {
            /* Inbox Tab */
            cui_column(ui, .gap = 8, .width = CUI_FILL) {
                cui_column(ui, .gap = 12, .width = CUI_FILL) {
                    cui_secondary(ui, "Messages are removed from the relay after 5 hours.");
                    if (cui_button(ui, "Check Inbox", .icon = CUI_ICON_REFRESH_CW, .variant = CUI_BUTTON_OUTLINE, .full_width=true, .loading = st->push_checking_inbox)) {
                        st->push_checking_inbox = true;
                        char err[256] = "";
                        const char *rurl = st->data.settings.push_relay_url[0] ? st->data.settings.push_relay_url : "https://api.qarch.org/cpanel/push.php";
                        st->push_inbox_count = qpush_receive(rurl, st->data.settings.user_id, st->push_inbox, 16, err, sizeof(err));
                        st->push_checking_inbox = false;
                        if (st->push_inbox_count > 0) {
                            qstate_push_toast(st, CUI_TONE_SUCCESS, "New items received", "Loaded incoming messages.");
                        } else {
                            qstate_push_toast(st, CUI_TONE_NEUTRAL, "Inbox is empty", "No pending messages for your User ID.");
                        }
                    }
                }
                if (st->push_inbox_count <= 0) {
                    cui_box(ui, .pad = 16, .radius = 8, .bg = CUI_COLOR_SURFACE_MUTED, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                        cui_muted(ui, "No pending items in your inbox. Click 'Check Inbox' to poll relay.");
                    }
                } else {
                    for (int m = 0; m < st->push_inbox_count; m++) {
                        QPushMessage *msg = &st->push_inbox[m];
                        cui_card(ui, .pad = 8, .gap = 6, .width = CUI_FILL) {
                            cui_row(ui, .gap = 6, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                                cui_badge(ui, msg->type[0] ? msg->type : "profile", .tone = CUI_TONE_TEAL, .size = CUI_SIZE_SM);
                                cui_text(ui, msg->title[0] ? msg->title : "Shared Item", .font = CUI_FONT_MEDIUM);
                                cui_spacer(ui);
                                cui_muted(ui, msg->sender_id);
                            }
                            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER, .width = CUI_FILL) {
                                cui_text(ui, msg->payload, .size = 11, .color = CUI_COLOR_TEXT_SECONDARY, .nowrap = true, .width = CUI_FILL);
                                if (cui_button(ui, "Import", .icon = CUI_ICON_PLUS, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM)) {
                                    QProfile parsed;
                                    char parse_err[128] = "";
                                    if (qlink_parse_single(msg->payload, &parsed, parse_err, sizeof(parse_err))) {
                                        qappdata_add_profile(&st->data, &parsed);
                                        mark_dirty(st);
                                        persist_now(st);
                                        const char *rurl = st->data.settings.push_relay_url[0] ? st->data.settings.push_relay_url : "https://api.qarch.org/cpanel/push.php";
                                        qpush_ack(rurl, st->data.settings.user_id, msg->id, NULL, 0);
                                        qstate_push_toast(st, CUI_TONE_SUCCESS, "Imported profile", parsed.name);
                                    } else {
                                        qstate_push_toast(st, CUI_TONE_WARNING, "Import notice", parse_err[0] ? parse_err : "Unrecognized link format");
                                    }
                                }
                            }
                        }
                    }
                }
            }
            cui_dialog_footer(ui) {
                if (cui_button(ui, "Close##pshinb")) st->push_dlg_open = false;
            }
        }
    }

    /* .qarch Backup Export & Import Dialog */
    cui_dialog(ui, st->backup_is_export ? "Export .qarch Backup" : "Import .qarch Backup", &st->backup_dlg_open, .width = 460) {
        cui_column(ui, .gap = 10, .width = CUI_FILL) {
            cui_secondary(ui, st->backup_is_export
                          ? "Select configuration sections to export into an encrypted .qarch archive:"
                          : "Select configuration sections to restore from a .qarch archive:");
            cui_checkbox(ui, "Application settings", &st->backup_inc_settings);
            cui_checkbox(ui, "Profiles & groups", &st->backup_inc_profiles);
            cui_checkbox(ui, "Routing & DNS rules", &st->backup_inc_rules);
            cui_input(ui, "bk-path", st->backup_file_path, sizeof(st->backup_file_path),
                      .label = st->backup_is_export ? "Destination File (.qarch)" : "Source File (.qarch)",
                      .placeholder = "C:\\path\\to\\backup.qarch", .width = CUI_FILL);
        }
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel##bkdlg")) st->backup_dlg_open = false;
            if (st->backup_is_export) {
                if (cui_button(ui, "Export Archive", .icon = CUI_ICON_PACKAGE, .variant = CUI_BUTTON_PRIMARY,
                               .disabled = (!st->backup_file_path[0]))) {
                    uint32_t flags = 0;
                    if (st->backup_inc_settings) flags |= QARCH_BACKUP_SETTINGS;
                    if (st->backup_inc_profiles) flags |= QARCH_BACKUP_PROFILES;
                    if (st->backup_inc_rules) flags |= QARCH_BACKUP_RULES;
                    char err[256] = "";
                    if (qarch_export_backup_file(&st->data, flags, st->backup_file_path, err, sizeof(err))) {
                        st->backup_dlg_open = false;
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "Backup exported", st->backup_file_path);
                    } else {
                        qstate_push_toast(st, CUI_TONE_DANGER, "Export failed", err[0] ? err : "Unknown error");
                    }
                }
            } else {
                if (cui_button(ui, "Restore Archive", .icon = CUI_ICON_DOWNLOAD, .variant = CUI_BUTTON_PRIMARY,
                               .disabled = (!st->backup_file_path[0]))) {
                    uint32_t flags = 0;
                    if (st->backup_inc_settings) flags |= QARCH_BACKUP_SETTINGS;
                    if (st->backup_inc_profiles) flags |= QARCH_BACKUP_PROFILES;
                    if (st->backup_inc_rules) flags |= QARCH_BACKUP_RULES;
                    char err[256] = "";
                    if (qarch_import_backup_file(&st->data, flags, st->backup_file_path, err, sizeof(err))) {
                        st->backup_dlg_open = false;
                        persist_now(st);
                        mark_dirty(st);
                        qstate_sync_settings_mirrors(st);
                        qstate_push_toast(st, CUI_TONE_SUCCESS, "Backup restored", "Configuration successfully imported.");
                    } else {
                        qstate_push_toast(st, CUI_TONE_DANGER, "Restore failed", err[0] ? err : "File invalid");
                    }
                }
            }
        }
    }

    /* Command Palette */
    static const cui_command pal_base[] = {
        { "Connect / Disconnect Tunnel",           CUI_ICON_PLAY,             "Tunnel",      "Ctrl Space" },
        { "Auto-Connect Best Server (Least Ping)", CUI_ICON_SPARKLES,         "Tunnel",      NULL },
        { "Probe All Group Latency (URLTest)",     CUI_ICON_ZAP,              "Diagnostics", NULL },
        { "Sync All Subscriptions",                CUI_ICON_REFRESH_CW,       "Profiles",    NULL },
        { "Open Subscription & Group Manager",     CUI_ICON_LAYERS,           "Profiles",    NULL },
        { "Import Links from Clipboard",           CUI_ICON_CLIPBOARD,        "Profiles",    NULL },
        { "Clear Test Results (Current Group)",    CUI_ICON_ROTATE_CCW,       "Profiles",    NULL },
        { "Reset Traffic Usage (Current Group)",   CUI_ICON_ROTATE_CCW,       "Profiles",    NULL },
        { "Go to Dashboard",                       CUI_ICON_LAYOUT_DASHBOARD, "Navigation",  NULL },
        { "Go to Profiles",                        CUI_ICON_SERVER,           "Navigation",  NULL },
        { "Go to Connections",                     CUI_ICON_ACTIVITY,         "Navigation",  NULL },
        { "Go to Routing & DNS",                   CUI_ICON_GIT_BRANCH,       "Navigation",  NULL },
        { "Go to Logs & Core",               CUI_ICON_TERMINAL,         "Navigation",  NULL },
        { "Go to Settings",                        CUI_ICON_SETTINGS,         "Navigation",  NULL },
        { "Toggle Dark / Light Theme",             CUI_ICON_SUN,              "Appearance",  "Ctrl J" }
    };

    /* Quick search covers the whole app, not a fixed subset: the base actions above
     * plus every server and every group, so anything can be reached by typing. */
    enum { PAL_MAX = 220, PAL_BASE = 15 };
    static char pal_text[PAL_MAX][128];
    static cui_command pal_cmds[PAL_MAX];
    static int pal_kind[PAL_MAX];
    static int pal_arg[PAL_MAX];
    static int cached_count;
    int pc = st->palette_open ? 0 : cached_count;
    if (st->palette_open) {
    for (int i = 0; i < PAL_BASE && pc < PAL_MAX; i++) {
        pal_cmds[pc] = pal_base[i];
        pal_kind[pc] = 0;
        pal_arg[pc] = 0;
        pc++;
    }
    for (int i = 0; i < st->data.profile_count && pc < PAL_MAX; i++) {
        const QProfile *pp = &st->data.profiles[i];
        snprintf(pal_text[pc], sizeof(pal_text[pc]), "Connect to %.100s", pp->name[0] ? pp->name : pp->server);
        pal_cmds[pc] = (cui_command){ pal_text[pc], CUI_ICON_PLAY, "Servers", NULL };
        pal_kind[pc] = 1;
        pal_arg[pc] = i;
        pc++;
    }
    for (int i = 0; i < st->data.group_count && pc < PAL_MAX; i++) {
        snprintf(pal_text[pc], sizeof(pal_text[pc]), "Open group %.100s", st->data.groups[i].name);
        pal_cmds[pc] = (cui_command){ pal_text[pc], CUI_ICON_LAYERS, "Groups", NULL };
        pal_kind[pc] = 2;
        pal_arg[pc] = i;
        pc++;
    }
        cached_count = pc;
    }
    int chosen = cui_command_palette(ui, &st->palette_open, pal_cmds, pc);
    if (!st->palette_open && chosen >= PAL_BASE && pal_kind[chosen] == 1 && pal_arg[chosen] >= st->data.profile_count) chosen = -1;
    if (chosen == 0) {
        const QProfile *act = find_active_profile(st);
        trigger_connect(st, act ? act->id : NULL);
    } else if (chosen == 1) {
        const QGroup *g = current_group(st);
        dispatch_group_test(st, QJOB_URL_TEST, g ? g->id : NULL, NULL, true);
    } else if (chosen == 2) {
        const QGroup *g = current_group(st);
        dispatch_group_test(st, QJOB_URL_TEST, g ? g->id : NULL, NULL, false);
    } else if (chosen == 3) {
        start_sync_all_subs(st);
    } else if (chosen == 4) {
        st->page = QPAGE_PROFILES;
        st->sub_mgr_open = true;
    } else if (chosen == 5) {
        st->page = QPAGE_PROFILES;
        st->import_dlg_open = true;
    } else if (chosen == 6) {
        const QGroup *g = current_group(st);
        int cleared = qappdata_clear_test_results(&st->data, g ? g->id : NULL, NULL);
        mark_dirty(st);
        char msg[64];
        snprintf(msg, sizeof(msg), "Cleared test results on %d server(s)", cleared);
        qstate_push_toast(st, CUI_TONE_NEUTRAL, "Test results cleared", msg);
    } else if (chosen == 7) {
        const QGroup *g = current_group(st);
        int reset_n = qappdata_reset_usage(&st->data, g ? g->id : NULL, NULL);
        mark_dirty(st);
        char msg[64];
        snprintf(msg, sizeof(msg), "Zeroed traffic counters on %d server(s)", reset_n);
        qstate_push_toast(st, CUI_TONE_NEUTRAL, "Usage counters reset", msg);
    } else if (chosen >= 8 && chosen <= 13) {
        st->page = (QNavPage)(chosen - 8);
        if (st->page == QPAGE_LOGS_CORE && (!st->live_config_json || st->live_config_dirty)) qstate_rebuild_live_config(st);
    } else if (chosen == 14) {
        st->theme_idx = 1 - st->theme_idx;
        st->data.settings.theme_mode = st->theme_idx;
        cui_set_theme(ui, st->theme_idx == 0 ? CUI_THEME_DARK : CUI_THEME_LIGHT);
        mark_dirty(st);
    } else if (chosen >= PAL_BASE && pal_kind[chosen] == 1) {
        const QProfile *pp = &st->data.profiles[pal_arg[chosen]];
        q_strlcpy(st->selected_profile_id, pp->id, sizeof(st->selected_profile_id));
        st->page = QPAGE_PROFILES;
        trigger_connect(st, pp->id);
    } else if (chosen >= PAL_BASE && pal_kind[chosen] == 2) {
        st->page = QPAGE_PROFILES;
        st->selected_group_idx = pal_arg[chosen];
        q_strlcpy(st->data.settings.active_group_id, st->data.groups[pal_arg[chosen]].id,
                  sizeof(st->data.settings.active_group_id));
        qstate_clear_selection(st);
        mark_dirty(st);
    }
}

#include "concept.inc"
#include "window_chrome.inc"

void qarch_ui_frame(cui_ctx *ui, QAppState *st) {
    if (!ui || !st) return;
    qarch_apply_brand_theme(ui);
    cui_toast_placement(ui, true, 64); /* 52px footer + 12px breathing room */

    if (st->qr_tex_dirty || (st->qr_rgba && st->qr_img_w > 0 && st->qr_img_h > 0 && st->qr_tex_ctx != ui)) {
        if (st->qr_tex && st->qr_tex_ctx == ui) {
            cui_image_destroy(ui, st->qr_tex);
            st->qr_tex = 0;
        }
        if (st->qr_rgba && st->qr_img_w > 0 && st->qr_img_h > 0) {
            st->qr_tex = cui_image_create(ui, st->qr_img_w, st->qr_img_h, st->qr_rgba);
            st->qr_tex_ctx = ui;
        } else {
            st->qr_tex = 0;
            st->qr_tex_ctx = NULL;
        }
        st->qr_tex_dirty = false;
    }

    if (st->pending_toast.active) {
        cui_toast(ui, st->pending_toast.title,
                  .description = st->pending_toast.desc[0] ? st->pending_toast.desc : NULL,
                  .tone = st->pending_toast.tone);
        st->pending_toast.active = false;
    }

    if (!cui_wants_keyboard(ui)) {
        if (cui_shortcut(ui, CUI_MOD_PRIMARY, CUI_KEY_K)) st->palette_open = !st->palette_open;
        if (cui_shortcut(ui, CUI_MOD_PRIMARY, CUI_KEY_J)) {
            st->theme_idx = 1 - st->theme_idx;
            st->data.settings.theme_mode = st->theme_idx;
            cui_set_theme(ui, st->theme_idx == 0 ? CUI_THEME_DARK : CUI_THEME_LIGHT);
            mark_dirty(st);
        }
        if (cui_shortcut(ui, CUI_MOD_PRIMARY, CUI_KEY_SPACE)) {
            const QProfile *act = find_active_profile(st);
            trigger_connect(st, act ? act->id : NULL);
        }
    }

    /* The compact window uses client-drawn controls. */
    float vw = cui_viewport_size(ui).x;
    /* Qarch now has one fixed compact layout, including older saved settings. */
    st->data.settings.mobile_layout = true;
    bool narrow = true;
    bool compact = vw < 1120.0f;
    float page_pad = 16.0f;
    if (!narrow) st->mobile_drawer = false;

    cui_column(ui, .width = CUI_FILL, .height = CUI_FILL, .bg = CUI_COLOR_BACKGROUND, .clip = true) {
        draw_window_chrome(ui,st);
        cui_row(ui, .width = CUI_FILL, .height = CUI_FILL, .align = CUI_ALIGN_STRETCH) {
            if (!narrow) {
                draw_concept_navigation(ui, st, false);
            }

            cui_column(ui, .width = CUI_FILL, .height = CUI_FILL,.radius=0,.clip=true,
                .bg=CUI_COLOR_BACKGROUND) {
                concept_workspace_tabs(ui,st);
                bool fixed_fill = (st->page == QPAGE_DASHBOARD || st->page == QPAGE_PROFILES || st->page == QPAGE_CONNECTIONS || st->page == QPAGE_LOGS_CORE);
                if (fixed_fill) {
                    cui_column(ui, .width = CUI_FILL, .height = CUI_FILL, .pad_x = page_pad, .pad_top = page_pad, .pad_bottom = 0, .gap = 12) {
                        if(st->page==QPAGE_DASHBOARD) page_dashboard(ui,st);
                        else if (st->page == QPAGE_PROFILES) page_profiles(ui, st);
                        else if (st->page == QPAGE_CONNECTIONS) page_connections(ui, st);
                        else page_logs_core(ui, st);
                    }
                } else {
                    cui_scroll(ui, .id = "main-scroll", .width = CUI_FILL, .height = CUI_FILL, .fade_edges = true) {
                        cui_column(ui, .width = CUI_FILL, .pad_x = (st->page == QPAGE_DASHBOARD && compact) ? 9 : page_pad, .pad_top = page_pad, .pad_bottom = 0,
                                   .gap = st->page == QPAGE_DASHBOARD ? (cui_viewport_size(ui).y<650 ? 6 : 10) : 12) {
                            if (st->page == QPAGE_DASHBOARD) page_dashboard(ui, st);
                            else if (st->page == QPAGE_ROUTING_DNS) page_routing_dns(ui, st);
                            else if (st->page == QPAGE_SETTINGS) page_settings(ui, st);
                        }
                    }
                }
            }
        }

        /* Keep the compact bottom bar free of the redundant connection footer. */
        if(narrow) draw_concept_navigation(ui,st,true);
        if(!narrow && st->page!=QPAGE_DASHBOARD) cui_box(ui, .width = CUI_FILL, .bg = st->theme_idx==0 ? CUI_RGB(0x060b14) : CUI_COLOR_BACKGROUND) {
            cui_status_bar(ui, "qarch-status") {
                QConnMode cm = st->data.settings.conn_mode;
                int mp = st->data.settings.mixed_port > 0 ? st->data.settings.mixed_port : 2080;
                const char *lhost = ui_local_connect_host(&st->data.settings);
                if (st->busy) {
                    cui_status_bar_text(ui, st->busy_label[0] ? st->busy_label : "Working...", .icon = CUI_ICON_LOADER_CIRCLE, .tone = CUI_TONE_INFO);
                } else if (st->connected) {
                    const char *conn_txt = (cm == QMODE_TUN) ? "TUN Connected"
                                         : (cm == QMODE_DNS ? "DNS Active" : "Proxy Connected");
                    cui_status_bar_text(ui, conn_txt, .icon = CUI_ICON_SHIELD, .tone = CUI_TONE_SUCCESS);
                } else if (st->local_proxy_active) {
                    cui_status_bar_text(ui, "Local Proxy Active", .icon = CUI_ICON_SERVER, .tone = CUI_TONE_TEAL);
                } else if (st->local_proxy_has_error) {
                    cui_status_bar_text(ui, "Local Listener Error", .icon = CUI_ICON_TRIANGLE_ALERT, .tone = CUI_TONE_DANGER);
                } else {
                    cui_status_bar_text(ui, "Ready", .icon = CUI_ICON_CIRCLE, .tone = CUI_TONE_NEUTRAL);
                }

                cui_status_bar_spacer(ui);

                if (st->local_proxy_active && !st->connected) {
                    char lpb[96];
                    snprintf(lpb, sizeof(lpb), "HTTP/SOCKS %s:%d",
                             st->local_proxy_host[0] ? st->local_proxy_host : lhost,
                             st->local_proxy_port > 0 ? st->local_proxy_port : mp);
                    cui_status_bar_item(ui, lpb, .icon = CUI_ICON_SERVER, .tone = CUI_TONE_TEAL);
                }

                if (cm == QMODE_PROXY) {
                    char spb[96];
                    if (st->sys_proxy_active) {
                        snprintf(spb, sizeof(spb), "SysProxy %s:%d", lhost, mp);
                        cui_status_bar_item(ui, spb, .icon = CUI_ICON_SERVER, .tone = CUI_TONE_SUCCESS);
                    } else if (!st->local_proxy_active) {
                        snprintf(spb, sizeof(spb), "Proxy %s:%d",
                                 st->data.settings.inbound_host[0] ? st->data.settings.inbound_host : "127.0.0.1", mp);
                        cui_status_bar_item(ui, spb, .icon = CUI_ICON_SERVER, .tone = CUI_TONE_NEUTRAL);
                    }
                } else if (cm == QMODE_TUN) {
                    char tunb[96];
                    if (st->connected) {
                        snprintf(tunb, sizeof(tunb), "TUN qarch-tun + Local :%d", mp);
                    } else {
                        snprintf(tunb, sizeof(tunb), "%s", st->is_admin ? "TUN Ready" : "TUN Needs Admin");
                    }
                    cui_status_bar_item(ui, tunb,
                                        .icon = CUI_ICON_SHIELD,
                                        .tone = st->is_admin ? (st->connected ? CUI_TONE_SUCCESS : CUI_TONE_TEAL) : CUI_TONE_WARNING);
                } else {
                    char dnsb[96];
                    int dp = (st->data.settings.dns_listen_port > 0 && st->data.settings.dns_listen_port <= 65535)
                                 ? st->data.settings.dns_listen_port : 1053;
                    if (st->connected && dp != mp) {
                        snprintf(dnsb, sizeof(dnsb), "DNS :%d + Local :%d", dp, mp);
                    } else {
                        snprintf(dnsb, sizeof(dnsb), "DNS %s:%d",
                                 st->data.settings.inbound_host[0] ? st->data.settings.inbound_host : "127.0.0.1", dp);
                    }
                    cui_status_bar_item(ui, dnsb, .icon = CUI_ICON_GLOBE,
                                        .tone = st->connected ? CUI_TONE_INFO : CUI_TONE_NEUTRAL);
                }
            }
        }
    }

    cui_sheet(ui, "Qarch", &st->mobile_drawer, .side = CUI_SIDE_LEFT, .size = 260) {
        draw_concept_more(ui,st);
    }

    draw_dialogs(ui, st);
}
