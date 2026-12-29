#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include "sys/tray_win.h"
#include "sys/win_sys.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#ifndef NIN_SELECT
#define NIN_SELECT (WM_USER + 0)
#endif
#ifndef NIN_KEYSELECT
#define NIN_KEYSELECT (WM_USER + 1)
#endif

#define QARCH_TRAY_UID   1001u
#define QARCH_TRAY_MSG   (WM_APP + 0x41)
#define QARCH_TRAY_PROP  L"QarchTrayInstancePtr"

enum {
    IDM_SHOW_WINDOW = 41001,
    IDM_TOGGLE_AUTOSTART = 41002,
    IDM_TOGGLE_REMEMBER = 41003,
    IDM_TOGGLE_ALLOW_LAN = 41004,
    IDM_MODE_TUN = 41010,
    IDM_MODE_DNS = 41011,
    IDM_MODE_PROXY = 41012,
    IDM_ROUTE_RULE = 41020,
    IDM_ROUTE_GLOBAL = 41021,
    IDM_ROUTE_DIRECT = 41022,
    IDM_STATUS_HEADER = 41030,
    IDM_TOGGLE_CONNECT = 41031,
    IDM_RESTART_CORE = 41040,
    IDM_RESTART_PROGRAM = 41041,
    IDM_EXIT = 41042,
    IDM_PROFILE_BASE = 41100
};

#define QTRAY_MAX_PROFILES 128

typedef struct QTrayMenuItem {
    WCHAR label[192];
    bool checked;
    bool radio;
    bool disabled;
    bool is_sep;
    bool has_sub;
    int min_width;
} QTrayMenuItem;

struct QTray {
    HWND hwnd;
    cui_ctx *ui;
    const QSvgAssets *svg;
    QTrayCallbacks cb;
    WNDPROC prev_proc;
    UINT msg_taskbar_created;

    HICON icon_conn;
    HICON icon_disc;
    HICON icon_fallback;
    HICON status_icon;
    unsigned status_color;
    bool icon_added;
    bool cur_connected;
    bool cur_busy;
    bool cur_error;
    bool last_light_taskbar;
    UINT last_dpi;
    char cur_tip[128];

    HBRUSH dark_brush;
    HFONT menu_font;
    QTrayMenuItem **active_items;
    int active_item_count;
    int active_item_cap;
    bool using_v4;
    bool menu_open;
    ULONGLONG last_menu_close_tick;
};

static void utf8_to_wbuf(const char *s, WCHAR *dst, int cap) {
    if (!dst || cap <= 0) return;
    dst[0] = L'\0';
    if (!s || !s[0]) return;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, dst, cap);
    dst[cap - 1] = L'\0';
}

static HICON hicon_from_rgba(const uint8_t *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) return NULL;

    BITMAPV5HEADER bi;
    memset(&bi, 0, sizeof(bi));
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = w;
    bi.bV5Height = -h; /* top-down */
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;

    void *bits = NULL;
    HDC hdc = GetDC(NULL);
    HBITMAP hbm_color = CreateDIBSection(hdc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, hdc);
    if (!hbm_color || !bits) {
        if (hbm_color) DeleteObject(hbm_color);
        return NULL;
    }

    uint32_t *dst = (uint32_t *)bits;
    size_t count = (size_t)w * (size_t)h;
    for (size_t i = 0; i < count; i++) {
        uint8_t r = rgba[i * 4u + 0u];
        uint8_t g = rgba[i * 4u + 1u];
        uint8_t b = rgba[i * 4u + 2u];
        uint8_t a = rgba[i * 4u + 3u];
        dst[i] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    HBITMAP hbm_mask = CreateBitmap(w, h, 1, 1, NULL);
    if (!hbm_mask) {
        DeleteObject(hbm_color);
        return NULL;
    }

    ICONINFO ii;
    memset(&ii, 0, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = hbm_mask;
    ii.hbmColor = hbm_color;
    HICON hi = CreateIconIndirect(&ii);

    DeleteObject(hbm_mask);
    DeleteObject(hbm_color);
    return hi;
}

static UINT query_hwnd_dpi(HWND hwnd) {
    typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
    static GetDpiForWindowFn fn = NULL;
    static bool loaded = false;
    if (!loaded) {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        if (u32) fn = (GetDpiForWindowFn)(void *)GetProcAddress(u32, "GetDpiForWindow");
        loaded = true;
    }
    if (fn && hwnd) {
        UINT d = fn(hwnd);
        if (d >= 96) return d;
    }
    HDC hdc = GetDC(hwnd);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSY) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi >= 96 ? (UINT)dpi : 96u;
}

static HICON build_svg_tray_hicon(const QSvgAssets *svg, bool connected, UINT dpi, bool light_taskbar) {
    int sm = GetSystemMetrics(SM_CXSMICON);
    int dpi_side = MulDiv(16, (int)(dpi >= 96 ? dpi : 96), 96);
    int side = sm > dpi_side ? sm : dpi_side;
    if (side < 24) side = 24;
    if (side > 64) side = 64;
    (void)connected;
    (void)light_taskbar;
    uint8_t *rgba=NULL;
    if(!svg || !qsvg_render_brand_rgba(svg,side,&rgba) || !rgba) { free(rgba); return NULL; }
    HICON icon=hicon_from_rgba(rgba,side,side);
    free(rgba);
    return icon;
}

static HFONT create_tray_menu_font(HWND hwnd) {
    UINT dpi = query_hwnd_dpi(hwnd);
    int px = -MulDiv(9, (int)dpi, 72);
    return CreateFontW(px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_OUTLINE_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

static float tray_dpi_scale(HWND hwnd) {
    UINT dpi = query_hwnd_dpi(hwnd);
    return dpi > 96 ? (float)dpi / 96.0f : 1.0f;
}

static QTrayMenuItem *alloc_menu_item(QTray *t, const char *utf8_label, bool checked, bool radio,
                                      bool disabled, bool is_sep, bool has_sub, int min_width) {
    if (!t) return NULL;
    if (t->active_item_count >= t->active_item_cap) {
        int ncap = t->active_item_cap > 0 ? t->active_item_cap * 2 : 64;
        QTrayMenuItem **narr = (QTrayMenuItem **)realloc(t->active_items, (size_t)ncap * sizeof(QTrayMenuItem *));
        if (!narr) return NULL;
        t->active_items = narr;
        t->active_item_cap = ncap;
    }
    QTrayMenuItem *it = (QTrayMenuItem *)calloc(1, sizeof(QTrayMenuItem));
    if (!it) return NULL;
    if (utf8_label) utf8_to_wbuf(utf8_label, it->label, (int)(sizeof(it->label) / sizeof(it->label[0])));
    it->checked = checked;
    it->radio = radio;
    it->disabled = disabled;
    it->is_sep = is_sep;
    it->has_sub = has_sub;
    it->min_width = min_width;
    t->active_items[t->active_item_count++] = it;
    return it;
}

static void free_menu_items(QTray *t) {
    if (!t) return;
    for (int i = 0; i < t->active_item_count; i++) {
        free(t->active_items[i]);
        t->active_items[i] = NULL;
    }
    t->active_item_count = 0;
}

static void add_owner_item(QTray *t, HMENU menu, UINT id, HMENU sub, const char *label,
                           bool checked, bool radio, bool disabled, int min_w) {
    QTrayMenuItem *it = alloc_menu_item(t, label, checked, radio, disabled, false, sub != NULL, min_w);
    MENUITEMINFOW mii;
    memset(&mii, 0, sizeof(mii));
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_DATA | MIIM_ID | (sub ? MIIM_SUBMENU : 0);
    mii.fType = MFT_OWNERDRAW;
    mii.fState = (disabled ? MFS_DISABLED : MFS_ENABLED) | (checked ? MFS_CHECKED : MFS_UNCHECKED);
    mii.wID = id;
    mii.hSubMenu = sub;
    mii.dwItemData = (ULONG_PTR)it;
    InsertMenuItemW(menu, GetMenuItemCount(menu), TRUE, &mii);
}

static void add_owner_sep(QTray *t, HMENU menu) {
    QTrayMenuItem *it = alloc_menu_item(t, NULL, false, false, true, true, false, 0);
    MENUITEMINFOW mii;
    memset(&mii, 0, sizeof(mii));
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_FTYPE | MIIM_DATA;
    mii.fType = MFT_OWNERDRAW | MFT_SEPARATOR;
    mii.dwItemData = (ULONG_PTR)it;
    InsertMenuItemW(menu, GetMenuItemCount(menu), TRUE, &mii);
}

static void apply_dark_menu_brush(QTray *t, HMENU m) {
    if (!t || !m || !t->dark_brush) return;
    MENUINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    mi.fMask = MIM_BACKGROUND | MIM_APPLYTOSUBMENUS;
    mi.hbrBack = t->dark_brush;
    SetMenuInfo(m, &mi);
}

static bool add_or_update_notify_icon(QTray *t, DWORD msg) {
    if (!t || !t->hwnd) return false;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = t->hwnd;
    nid.uID = QARCH_TRAY_UID;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = QARCH_TRAY_MSG;
    nid.hIcon=t->status_icon ? t->status_icon : (t->icon_disc ? t->icon_disc : t->icon_fallback);
    utf8_to_wbuf(t->cur_tip[0] ? t->cur_tip : "Qarch", nid.szTip, (int)(sizeof(nid.szTip) / sizeof(nid.szTip[0])));
    if (msg == NIM_ADD) {
        BOOL ok = Shell_NotifyIconW(NIM_ADD, &nid);
        if (ok) {
            nid.uVersion = NOTIFYICON_VERSION_4;
            t->using_v4 = (Shell_NotifyIconW(NIM_SETVERSION, &nid) != FALSE);
        } else {
            t->using_v4 = false;
        }
        return ok != FALSE;
    }
    return Shell_NotifyIconW(msg, &nid) != FALSE;
}

static void remove_notify_icon(QTray *t) {
    if (!t || !t->icon_added) return;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = t->hwnd;
    nid.uID = QARCH_TRAY_UID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    t->icon_added = false;
}

static void format_profile_label(const QTrayProfileEntry *pe, char *out, size_t cap) {
    if (pe->latency_ms > 0) {
        snprintf(out, cap, "%s  (%dms)", pe->name[0] ? pe->name : "Unnamed", pe->latency_ms);
    } else {
        snprintf(out, cap, "%s", pe->name[0] ? pe->name : "Unnamed");
    }
}

static void show_tray_context_menu(QTray *t) {
    if (!t || !t->hwnd || t->menu_open) return;
    t->menu_open = true;

    QTraySnapshot snap;
    memset(&snap, 0, sizeof(snap));
    if (t->cb.fill_snapshot) t->cb.fill_snapshot(t->cb.user, &snap);

    QTrayProfileEntry *profs = (QTrayProfileEntry *)calloc(QTRAY_MAX_PROFILES, sizeof(QTrayProfileEntry));
    int prof_count = 0;
    if (profs && t->cb.get_profiles) {
        prof_count = t->cb.get_profiles(t->cb.user, profs, QTRAY_MAX_PROFILES);
    }

    float sc = tray_dpi_scale(t->hwnd);
    int root_min_w = (int)(238.0f * sc);
    int sub_min_w = (int)(162.0f * sc);

    free_menu_items(t);

    UINT next_sub_id = 42000;
    HMENU root = CreatePopupMenu();
    HMENU prof_menu = CreatePopupMenu();
    HMENU route_menu = CreatePopupMenu();
    HMENU mode_menu = CreatePopupMenu();

    /* Select Profile submenu */
    if (prof_count <= 0) {
        add_owner_item(t, prof_menu, next_sub_id++, NULL, "No profiles available", false, false, true, sub_min_w);
    } else {
        char groups[16][64];
        int group_count = 0;
        for (int i = 0; i < prof_count; i++) {
            const char *gn = profs[i].group_name[0] ? profs[i].group_name : "Default";
            bool seen = false;
            for (int g = 0; g < group_count; g++) {
                if (q_streq(groups[g], gn)) { seen = true; break; }
            }
            if (!seen && group_count < 16) {
                q_strlcpy(groups[group_count++], gn, sizeof(groups[0]));
            }
        }
        if (group_count <= 1) {
            for (int i = 0; i < prof_count && i < QTRAY_MAX_PROFILES; i++) {
                char lbl[160];
                format_profile_label(&profs[i], lbl, sizeof(lbl));
                add_owner_item(t, prof_menu, (UINT)(IDM_PROFILE_BASE + i), NULL, lbl,
                               profs[i].active, true, false, sub_min_w);
            }
        } else {
            for (int g = 0; g < group_count; g++) {
                HMENU gm = CreatePopupMenu();
                bool grp_active = false;
                int added = 0;
                for (int i = 0; i < prof_count && added < QTRAY_MAX_PROFILES; i++) {
                    const char *gn = profs[i].group_name[0] ? profs[i].group_name : "Default";
                    if (!q_streq(gn, groups[g])) continue;
                    char lbl[160];
                    format_profile_label(&profs[i], lbl, sizeof(lbl));
                    add_owner_item(t, gm, (UINT)(IDM_PROFILE_BASE + i), NULL, lbl,
                                   profs[i].active, true, false, sub_min_w);
                    if (profs[i].active) grp_active = true;
                    added++;
                }
                add_owner_item(t, prof_menu, next_sub_id++, gm, groups[g], grp_active, false, false, sub_min_w);
            }
        }
    }

    /* Select Routing submenu */
    add_owner_item(t, route_menu, IDM_ROUTE_RULE, NULL, "Rule",
                   snap.routing_mode == QROUTE_RULE, true, false, sub_min_w);
    add_owner_item(t, route_menu, IDM_ROUTE_GLOBAL, NULL, "Global",
                   snap.routing_mode == QROUTE_GLOBAL, true, false, sub_min_w);
    add_owner_item(t, route_menu, IDM_ROUTE_DIRECT, NULL, "Direct",
                   snap.routing_mode == QROUTE_DIRECT, true, false, sub_min_w);

    /* Operation Mode submenu (mutually exclusive) */
    add_owner_item(t, mode_menu, IDM_MODE_TUN, NULL, "TUN Mode",
                   snap.conn_mode == QMODE_TUN, true, false, sub_min_w);
    add_owner_item(t, mode_menu, IDM_MODE_DNS, NULL, "DNS Mode",
                   snap.conn_mode == QMODE_DNS, true, false, sub_min_w);
    add_owner_item(t, mode_menu, IDM_MODE_PROXY, NULL, "Proxy Mode",
                   snap.conn_mode == QMODE_PROXY, true, false, sub_min_w);

    /* Root tray menu */
    add_owner_item(t, root, IDM_SHOW_WINDOW, NULL, "Show Window", false, false, false, root_min_w);
    add_owner_sep(t, root);
    add_owner_item(t, root, IDM_TOGGLE_AUTOSTART, NULL, "Start with system",
                   snap.start_with_system, false, false, root_min_w);
    add_owner_item(t, root, IDM_TOGGLE_REMEMBER, NULL, "Remember last profile",
                   snap.remember_last_profile, false, false, root_min_w);
    add_owner_item(t, root, IDM_TOGGLE_ALLOW_LAN, NULL, "Allow other devices to connect",
                   snap.allow_lan, false, false, root_min_w);
    add_owner_sep(t, root);
    add_owner_item(t, root, next_sub_id++, prof_menu, "Select Profile", false, false, false, root_min_w);
    add_owner_item(t, root, next_sub_id++, route_menu, "Select Routing", false, false, false, root_min_w);
    add_owner_item(t, root, next_sub_id++, mode_menu, "Operation Mode", false, false, false, root_min_w);
    add_owner_sep(t, root);

    const char *m_str = (snap.conn_mode == QMODE_TUN) ? "TUN Mode"
                      : (snap.conn_mode == QMODE_DNS) ? "DNS Mode" : "Proxy Mode";
    char status_lbl[192];
    if (snap.busy) {
        snprintf(status_lbl, sizeof(status_lbl),
                 snap.status_note[0] ? "%s (%s)" : "Connecting (%s)...",
                 snap.status_note[0] ? snap.status_note : "Connecting", m_str);
    } else if (snap.has_error) {
        snprintf(status_lbl, sizeof(status_lbl), "Attention: %s",
                 snap.status_note[0] ? snap.status_note : "Connection needs attention");
    } else if (snap.connected) {
        if (snap.active_profile_name[0]) {
            snprintf(status_lbl, sizeof(status_lbl), "Connected - %s (%s)", m_str, snap.active_profile_name);
        } else {
            snprintf(status_lbl, sizeof(status_lbl), "Connected - %s", m_str);
        }
    } else if (snap.local_proxy_active) {
        int lp = snap.local_proxy_port > 0 ? snap.local_proxy_port : 2080;
        if (snap.active_profile_name[0]) {
            snprintf(status_lbl, sizeof(status_lbl), "Local Proxy :%d (%s)", lp, snap.active_profile_name);
        } else {
            snprintf(status_lbl, sizeof(status_lbl), "Local Proxy :%d Active", lp);
        }
    } else {
        snprintf(status_lbl, sizeof(status_lbl), "Disconnected (%s)", m_str);
    }
    add_owner_item(t, root, IDM_STATUS_HEADER, NULL, status_lbl, false, false, true, root_min_w);
    add_owner_item(t, root, IDM_TOGGLE_CONNECT, NULL,
                   (snap.connected || snap.busy) ? "Disconnect" : (snap.has_error ? "Retry Connect" : "Connect"),
                   snap.connected, false,
                   (!snap.connected && !snap.busy && !snap.active_profile_id[0]), root_min_w);
    add_owner_sep(t, root);
    add_owner_item(t, root, IDM_RESTART_CORE, NULL, "Restart Core", false, false, false, root_min_w);
    add_owner_item(t, root, IDM_RESTART_PROGRAM, NULL, "Restart Program", false, false, false, root_min_w);
    add_owner_item(t, root, IDM_EXIT, NULL, "Exit", false, false, false, root_min_w);

    apply_dark_menu_brush(t, root);

    POINT pt;
    GetCursorPos(&pt);
    EndMenu();
    SetForegroundWindow(t->hwnd);
    UINT cmd = (UINT)TrackPopupMenuEx(root, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_BOTTOMALIGN,
                                      pt.x, pt.y, t->hwnd, NULL);
    PostMessageW(t->hwnd, WM_NULL, 0, 0);

    t->menu_open = false;
    t->last_menu_close_tick = GetTickCount64();

    DestroyMenu(root);
    free_menu_items(t);

    if (cmd && t->cb.on_command) {
        if (cmd == IDM_SHOW_WINDOW) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_SHOW_WINDOW, 0, NULL);
        } else if (cmd == IDM_TOGGLE_CONNECT) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_TOGGLE_CONNECT, 0, NULL);
        } else if (cmd == IDM_MODE_PROXY) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_SELECT_MODE, (int)QMODE_PROXY, NULL);
        } else if (cmd == IDM_MODE_TUN) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_SELECT_MODE, (int)QMODE_TUN, NULL);
        } else if (cmd == IDM_MODE_DNS) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_SELECT_MODE, (int)QMODE_DNS, NULL);
        } else if (cmd == IDM_ROUTE_RULE) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_SELECT_ROUTING, (int)QROUTE_RULE, NULL);
        } else if (cmd == IDM_ROUTE_GLOBAL) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_SELECT_ROUTING, (int)QROUTE_GLOBAL, NULL);
        } else if (cmd == IDM_ROUTE_DIRECT) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_SELECT_ROUTING, (int)QROUTE_DIRECT, NULL);
        } else if (cmd == IDM_TOGGLE_AUTOSTART) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_TOGGLE_AUTOSTART, 0, NULL);
        } else if (cmd == IDM_TOGGLE_REMEMBER) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_TOGGLE_REMEMBER_LAST, 0, NULL);
        } else if (cmd == IDM_TOGGLE_ALLOW_LAN) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_TOGGLE_ALLOW_LAN, 0, NULL);
        } else if (cmd == IDM_RESTART_CORE) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_RESTART_CORE, 0, NULL);
        } else if (cmd == IDM_RESTART_PROGRAM) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_RESTART_PROGRAM, 0, NULL);
        } else if (cmd == IDM_EXIT) {
            t->cb.on_command(t->cb.user, QTRAY_CMD_EXIT, 0, NULL);
        } else if (cmd >= IDM_PROFILE_BASE && (int)(cmd - IDM_PROFILE_BASE) < prof_count) {
            int idx = (int)(cmd - IDM_PROFILE_BASE);
            t->cb.on_command(t->cb.user, QTRAY_CMD_SELECT_PROFILE, idx, profs[idx].id);
        }
        if (t->ui) cui_request_redraw(t->ui);
    }

    free(profs);
}

static LRESULT CALLBACK tray_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    QTray *t = (QTray *)GetPropW(hwnd, QARCH_TRAY_PROP);
    if (!t) return DefWindowProcW(hwnd, msg, wp, lp);

    if (t->msg_taskbar_created && msg == t->msg_taskbar_created) {
        qtray_reload_icons(t);
        t->icon_added = add_or_update_notify_icon(t, NIM_ADD);
        return 0;
    }

    switch (msg) {
    case QARCH_TRAY_MSG: {
        UINT ev = LOWORD(lp);
        if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK || ev == NIN_SELECT || ev == NIN_KEYSELECT) {
            if (t->menu_open) return 0;
            if (t->cb.on_command) t->cb.on_command(t->cb.user, QTRAY_CMD_SHOW_WINDOW, 0, NULL);
            else qtray_show_window(t);
            return 0;
        }
        if (ev == WM_CONTEXTMENU || (!t->using_v4 && ev == WM_RBUTTONUP)) {
            ULONGLONG now_tc = GetTickCount64();
            if (t->menu_open || (t->last_menu_close_tick && (now_tc - t->last_menu_close_tick) < 120)) {
                return 0;
            }
            show_tray_context_menu(t);
            return 0;
        }
        return 0;
    }

    case WM_NCHITTEST: {
        POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
        ScreenToClient(hwnd, &p);
        RECT client; GetClientRect(hwnd, &client);
        float scale = query_hwnd_dpi(hwnd) / 96.f;
        if (p.y >= 0 && p.y < 30 * scale && p.x >= 0 &&
            p.x < client.right - 88 * scale) return HTCAPTION;
        break;
    }
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTCAPTION) return 0; /* Fixed compact window. */
        break;

    case WM_DPICHANGED:
        qtray_reload_icons(t);
        break;

    case WM_SETTINGCHANGE: {
        UINT cur_dpi = query_hwnd_dpi(hwnd);
        bool cur_light = qsys_is_light_taskbar();
        if (cur_dpi != t->last_dpi || cur_light != t->last_light_taskbar) {
            qtray_reload_icons(t);
        }
        break;
    }

    case WM_POWERBROADCAST:
        if (t->cb.on_power_event) {
            t->cb.on_power_event(t->cb.user, msg, wp, lp);
        }
        break;

    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mis = (MEASUREITEMSTRUCT *)lp;
        if (mis && mis->CtlType == ODT_MENU && mis->itemData) {
            QTrayMenuItem *it = (QTrayMenuItem *)mis->itemData;
            float sc = tray_dpi_scale(hwnd);
            if (it->is_sep) {
                mis->itemWidth = (UINT)(it->min_width > 0 ? it->min_width : 120);
                mis->itemHeight = (UINT)(9.0f * sc);
                return TRUE;
            }
            HDC hdc = GetDC(hwnd);
            HFONT old_f = hdc ? (HFONT)SelectObject(hdc, t->menu_font) : NULL;
            SIZE sz = { 120, 18 };
            if (hdc && it->label[0]) {
                GetTextExtentPoint32W(hdc, it->label, (int)wcslen(it->label), &sz);
            }
            if (hdc) {
                if (old_f) SelectObject(hdc, old_f);
                ReleaseDC(hwnd, hdc);
            }
            UINT w = (UINT)(sz.cx + (int)(56.0f * sc));
            if (it->min_width > 0 && w < (UINT)it->min_width) w = (UINT)it->min_width;
            mis->itemWidth = w;
            mis->itemHeight = (UINT)(30.0f * sc);
            return TRUE;
        }
        break;
    }

    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lp;
        if (dis && dis->CtlType == ODT_MENU && dis->itemData) {
            QTrayMenuItem *it = (QTrayMenuItem *)dis->itemData;
            HDC hdc = dis->hDC;
            RECT rc = dis->rcItem;
            float sc = tray_dpi_scale(hwnd);
            int saved_dc = SaveDC(hdc);

            HBRUSH bg_b = CreateSolidBrush(RGB(31, 31, 31));
            FillRect(hdc, &rc, bg_b);
            DeleteObject(bg_b);

            if (it->is_sep) {
                int mid_y = (rc.top + rc.bottom) / 2;
                HPEN pen = CreatePen(PS_SOLID, 1, RGB(52, 56, 62));
                HPEN old_p = (HPEN)SelectObject(hdc, pen);
                MoveToEx(hdc, rc.left + (int)(8.0f * sc), mid_y, NULL);
                LineTo(hdc, rc.right - (int)(8.0f * sc), mid_y);
                SelectObject(hdc, old_p);
                DeleteObject(pen);
                if (saved_dc) RestoreDC(hdc, saved_dc);
                return TRUE;
            }

            if ((dis->itemState & ODS_SELECTED) && !it->disabled) {
                HBRUSH hi_b = CreateSolidBrush(RGB(52, 57, 65));
                RECT hrc = { rc.left + 2, rc.top + 1, rc.right - 2, rc.bottom - 1 };
                FillRect(hdc, &hrc, hi_b);
                DeleteObject(hi_b);
            }

            int check_cx = (int)(28.0f * sc);
            int right_pad = (int)(22.0f * sc);
            if (it->checked) {
                int cy = (rc.top + rc.bottom) / 2;
                int cx = rc.left + check_cx / 2;
                if (it->radio) {
                    int r = (int)(3.5f * sc);
                    if (r < 3) r = 3;
                    HBRUSH dot_b = CreateSolidBrush(RGB(1, 242, 225));
                    HPEN dot_p = CreatePen(PS_SOLID, 1, RGB(1, 242, 225));
                    HBRUSH old_b = (HBRUSH)SelectObject(hdc, dot_b);
                    HPEN old_p = (HPEN)SelectObject(hdc, dot_p);
                    Ellipse(hdc, cx - r, cy - r, cx + r + 1, cy + r + 1);
                    SelectObject(hdc, old_b);
                    SelectObject(hdc, old_p);
                    DeleteObject(dot_b);
                    DeleteObject(dot_p);
                } else {
                    int lw = sc >= 1.4f ? 2 : 1;
                    HPEN ck_p = CreatePen(PS_SOLID, lw, RGB(230, 236, 245));
                    HPEN old_p = (HPEN)SelectObject(hdc, ck_p);
                    POINT pts[3] = {
                        { cx - (int)(4.0f * sc), cy },
                        { cx - (int)(1.0f * sc), cy + (int)(3.0f * sc) },
                        { cx + (int)(5.0f * sc), cy - (int)(3.5f * sc) }
                    };
                    Polyline(hdc, pts, 3);
                    SelectObject(hdc, old_p);
                    DeleteObject(ck_p);
                }
            }

            HFONT old_f = t->menu_font ? (HFONT)SelectObject(hdc, t->menu_font) : NULL;
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, it->disabled ? RGB(140, 147, 160) : RGB(242, 244, 248));
            RECT trc = { rc.left + check_cx, rc.top, rc.right - right_pad, rc.bottom };
            DrawTextW(hdc, it->label, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (old_f) SelectObject(hdc, old_f);

            if (it->has_sub) {
                int cy = (rc.top + rc.bottom) / 2;
                int ax = rc.right - (int)(12.0f * sc);
                int ah = (int)(4.0f * sc);
                if (ah < 3) ah = 3;
                HPEN ap = CreatePen(PS_SOLID, sc >= 1.4f ? 2 : 1, RGB(205, 212, 222));
                HPEN old_p = (HPEN)SelectObject(hdc, ap);
                POINT apts[3] = {
                    { ax - ah / 2, cy - ah },
                    { ax + ah / 2, cy },
                    { ax - ah / 2, cy + ah }
                };
                Polyline(hdc, apts, 3);
                SelectObject(hdc, old_p);
                DeleteObject(ap);
            }
            if (saved_dc) RestoreDC(hdc, saved_dc);
            return TRUE;
        }
        break;
    }

    case WM_CLOSE: {
        bool quit = true;
        if (t->cb.should_quit_on_close) {
            quit = t->cb.should_quit_on_close(t->cb.user);
        }
        if (!quit) {
            qtray_hide_to_tray(t);
            return 0;
        }
        break;
    }

    case WM_QUERYENDSESSION:
        return TRUE;

    case WM_ENDSESSION:
        if (wp != FALSE && t->cb.on_system_endsession) {
            t->cb.on_system_endsession(t->cb.user);
        }
        break;

    case WM_NCDESTROY: {
        WNDPROC prev = t->prev_proc;
        remove_notify_icon(t);
        RemovePropW(hwnd, QARCH_TRAY_PROP);
        t->hwnd = NULL;
        t->prev_proc = NULL;
        if (prev) {
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)prev);
            return CallWindowProcW(prev, hwnd, msg, wp, lp);
        }
        break;
    }

    default:
        break;
    }

    return t->prev_proc ? CallWindowProcW(t->prev_proc, hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

static void reload_tray_resources(QTray *t) {
    if (!t || !t->hwnd) return;
    UINT dpi = query_hwnd_dpi(t->hwnd);
    bool light_tb = qsys_is_light_taskbar();
    HICON new_conn = build_svg_tray_hicon(t->svg, true, dpi, light_tb);
    HICON new_disc = build_svg_tray_hicon(t->svg, false, dpi, light_tb);
    if (new_conn) {
        if (t->icon_conn) DestroyIcon(t->icon_conn);
        t->icon_conn = new_conn;
    }
    if (new_disc) {
        if (t->icon_disc) DestroyIcon(t->icon_disc);
        t->icon_disc = new_disc;
    }
    HFONT nf = create_tray_menu_font(t->hwnd);
    if (nf) {
        if (t->menu_font) DeleteObject(t->menu_font);
        t->menu_font = nf;
    }
    t->last_dpi = dpi;
    t->last_light_taskbar = light_tb;
}

void qtray_reload_icons(QTray *t) {
    if (!t || !t->hwnd) return;
    reload_tray_resources(t);
    if (t->icon_added) {
        if (!add_or_update_notify_icon(t, NIM_MODIFY)) {
            t->icon_added = add_or_update_notify_icon(t, NIM_ADD);
        }
    }
}

QTray *qtray_create(HWND hwnd, cui_ctx *ui, const QSvgAssets *svg, const QTrayCallbacks *cb) {
    if (!hwnd) return NULL;
    QTray *t = (QTray *)calloc(1, sizeof(QTray));
    if (!t) return NULL;

    t->hwnd = hwnd;
    t->ui = ui;
    t->svg = svg;
    if (cb) t->cb = *cb;
    t->msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");

    reload_tray_resources(t);
    t->icon_fallback = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
    if (!t->icon_fallback) t->icon_fallback = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);

    t->dark_brush = CreateSolidBrush(RGB(31, 31, 31));
    q_strlcpy(t->cur_tip, "Qarch - Disconnected", sizeof(t->cur_tip));

    SetPropW(hwnd, QARCH_TRAY_PROP, (HANDLE)t);
    t->prev_proc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)tray_subclass_proc);

    t->icon_added = add_or_update_notify_icon(t, NIM_ADD);
    return t;
}

void qtray_destroy(QTray *t) {
    if (!t) return;
    if (t->hwnd && IsWindow(t->hwnd)) {
        if (t->prev_proc) {
            SetWindowLongPtrW(t->hwnd, GWLP_WNDPROC, (LONG_PTR)t->prev_proc);
            t->prev_proc = NULL;
        }
        RemovePropW(t->hwnd, QARCH_TRAY_PROP);
    }
    remove_notify_icon(t);
    free_menu_items(t);
    free(t->active_items);
    t->active_items = NULL;
    t->active_item_cap = 0;
    if(t->status_icon) { DestroyIcon(t->status_icon); t->status_icon=NULL; }
    if (t->icon_conn) { DestroyIcon(t->icon_conn); t->icon_conn = NULL; }
    if (t->icon_disc) { DestroyIcon(t->icon_disc); t->icon_disc = NULL; }
    if (t->dark_brush) { DeleteObject(t->dark_brush); t->dark_brush = NULL; }
    if (t->menu_font) { DeleteObject(t->menu_font); t->menu_font = NULL; }
    free(t);
}

void qtray_set_status_color(QTray *t,bool connected,bool tun,bool hotspot) {
    if(!t) return;
    unsigned color=hotspot ? 0xff4242 : (tun ? 0xffc928 : (connected ? 0x008aff : 0x8b929e));
    if(t->status_icon && t->status_color==color) return;
    UINT dpi=query_hwnd_dpi(t->hwnd); int side=MulDiv(24,dpi,96); if(side>64) side=64;
    uint8_t *rgba=NULL;
    if(!qsvg_render_brand_rgba(t->svg,side,&rgba) || !rgba) return;
    for(int i=0;i<side*side;i++) { rgba[i*4]=(color>>16)&255; rgba[i*4+1]=(color>>8)&255; rgba[i*4+2]=color&255; }
    HICON icon=hicon_from_rgba(rgba,side,side); free(rgba);
    if(!icon) return;
    if(t->status_icon) DestroyIcon(t->status_icon);
    t->status_icon=icon; t->status_color=color;
    if(t->icon_added) add_or_update_notify_icon(t,NIM_MODIFY);
}

void qtray_update_ex(QTray *t, bool connected, bool busy, bool has_error, const char *status_note, const char *mode_label, const char *profile_name) {
    if (!t || !t->hwnd) return;
    char new_tip[128];
    const char *ml = (mode_label && mode_label[0]) ? mode_label : "Proxy";
    if (busy) {
        if (status_note && status_note[0]) {
            snprintf(new_tip, sizeof(new_tip), "Qarch - %s (%s)", status_note, ml);
        } else {
            snprintf(new_tip, sizeof(new_tip), "Qarch - Connecting (%s)...", ml);
        }
    } else if (has_error) {
        snprintf(new_tip, sizeof(new_tip), "Qarch - Attention: %s",
                 (status_note && status_note[0]) ? status_note : "Reconnect required");
    } else if (connected) {
        if (profile_name && profile_name[0]) {
            snprintf(new_tip, sizeof(new_tip), "Qarch - Connected (%s) - %s", ml, profile_name);
        } else {
            snprintf(new_tip, sizeof(new_tip), "Qarch - Connected (%s)", ml);
        }
    } else if (status_note && status_note[0]) {
        if (profile_name && profile_name[0]) {
            snprintf(new_tip, sizeof(new_tip), "Qarch - %s - %s", status_note, profile_name);
        } else {
            snprintf(new_tip, sizeof(new_tip), "Qarch - %s", status_note);
        }
    } else {
        snprintf(new_tip, sizeof(new_tip), "Qarch - Disconnected (%s)", ml);
    }

    if (t->icon_added && t->cur_connected == connected && t->cur_busy == busy &&
        t->cur_error == has_error && q_streq(t->cur_tip, new_tip)) {
        return;
    }
    t->cur_connected = connected;
    t->cur_busy = busy;
    t->cur_error = has_error;
    q_strlcpy(t->cur_tip, new_tip, sizeof(t->cur_tip));
    if (!t->icon_added) {
        t->icon_added = add_or_update_notify_icon(t, NIM_ADD);
    } else if (!add_or_update_notify_icon(t, NIM_MODIFY)) {
        t->icon_added = add_or_update_notify_icon(t, NIM_ADD);
    }
}

void qtray_update(QTray *t, bool connected, bool busy, const char *mode_label, const char *profile_name) {
    qtray_update_ex(t, connected, busy, false, NULL, mode_label, profile_name);
}

void qtray_show_window(QTray *t) {
    if (!t || !t->hwnd) return;
    ShowWindow(t->hwnd, IsIconic(t->hwnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(t->hwnd);
    if (t->ui) cui_request_redraw(t->ui);
}

void qtray_hide_to_tray(QTray *t) {
    if (!t || !t->hwnd) return;
    ShowWindow(t->hwnd, SW_HIDE);
}
