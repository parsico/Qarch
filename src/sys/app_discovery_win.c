#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include "core/policy.h"
#include "sys/app_discovery_win.h"
#include "util/str_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void wide_to_utf8(const wchar_t *w, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!w || !w[0]) return;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
}

static bool utf8_to_wide(const char *s, wchar_t *out, size_t wcap) {
    if (!out || wcap == 0) return false;
    out[0] = L'\0';
    if (!s || !s[0]) return false;
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, out, (int)wcap) > 0;
}

static const char *basename_ptr(const char *path) {
    if (!path) return "";
    const char *sl = strrchr(path, '\\');
    const char *fsl = strrchr(path, '/');
    if (fsl && (!sl || fsl > sl)) sl = fsl;
    return sl ? sl + 1 : path;
}

bool qapp_is_system_exe_path(const char *exe_path, const char *exe_name) {
    const char *base = (exe_name && exe_name[0]) ? exe_name : basename_ptr(exe_path);
    if (base && (q_strieq(base, "svchost.exe") || q_strieq(base, "csrss.exe") ||
                 q_strieq(base, "smss.exe") || q_strieq(base, "services.exe") ||
                 q_strieq(base, "lsass.exe") || q_strieq(base, "wininit.exe") ||
                 q_strieq(base, "winlogon.exe") || q_strieq(base, "dwm.exe") ||
                 q_strieq(base, "explorer.exe") || q_strieq(base, "taskhostw.exe") ||
                 q_strieq(base, "RuntimeBroker.exe") || q_strieq(base, "SearchHost.exe") ||
                 q_strieq(base, "sihost.exe") || q_strieq(base, "spoolsv.exe") ||
                 q_strieq(base, "fontdrvhost.exe") || q_strieq(base, "conhost.exe") ||
                 q_strieq(base, "cmd.exe") || q_strieq(base, "powershell.exe") ||
                 q_strieq(base, "mmc.exe") || q_strieq(base, "regedit.exe") ||
                 q_strieq(base, "msiexec.exe"))) {
        return true;
    }
    if (exe_path && exe_path[0]) {
        char low[512];
        size_t i = 0;
        for (; exe_path[i] && i + 1 < sizeof(low); i++) {
            low[i] = (char)tolower((unsigned char)(exe_path[i] == '/' ? '\\' : exe_path[i]));
        }
        low[i] = '\0';
        if (strstr(low, "\\windows\\system32\\") ||
            strstr(low, "\\windows\\syswow64\\") ||
            strstr(low, "\\windows\\winsxs\\") ||
            strstr(low, "\\windows\\systemapps\\") ||
            strstr(low, "\\windows\\servicing\\") ||
            strstr(low, "\\windows\\immersivecontrolpanel\\") ||
            q_ends_with_ci(low, "\\windows\\explorer.exe")) {
            return true;
        }
    }
    return false;
}

static bool extract_hicon_rgba(HICON hicon, int size, uint8_t **out_rgba) {
    if (!hicon || !out_rgba || size <= 0) return false;
    *out_rgba = NULL;

    HDC hdc_screen = GetDC(NULL);
    if (!hdc_screen) return false;
    HDC hdc_mem = CreateCompatibleDC(hdc_screen);
    if (!hdc_mem) {
        ReleaseDC(NULL, hdc_screen);
        return false;
    }

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size;
    bmi.bmiHeader.biHeight = -size; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    HBITMAP hbmp = CreateDIBSection(hdc_mem, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!hbmp || !bits) {
        if (hbmp) DeleteObject(hbmp);
        DeleteDC(hdc_mem);
        ReleaseDC(NULL, hdc_screen);
        return false;
    }

    HGDIOBJ old_bmp = SelectObject(hdc_mem, hbmp);
    memset(bits, 0, (size_t)size * (size_t)size * 4u);
    DrawIconEx(hdc_mem, 0, 0, hicon, size, size, 0, NULL, DI_NORMAL);
    GdiFlush();

    uint8_t *rgba = (uint8_t *)malloc((size_t)size * (size_t)size * 4u);
    bool ok = false;
    if (rgba) {
        const uint8_t *src = (const uint8_t *)bits;
        bool any_alpha = false;
        bool any_rgb = false;
        size_t px_count = (size_t)size * (size_t)size;
        for (size_t i = 0; i < px_count; i++) {
            uint8_t b = src[i * 4 + 0];
            uint8_t g = src[i * 4 + 1];
            uint8_t r = src[i * 4 + 2];
            uint8_t a = src[i * 4 + 3];
            rgba[i * 4 + 0] = r;
            rgba[i * 4 + 1] = g;
            rgba[i * 4 + 2] = b;
            rgba[i * 4 + 3] = a;
            if (a > 0) any_alpha = true;
            if (r || g || b) any_rgb = true;
        }
        if (!any_alpha && any_rgb) {
            /* Legacy GDI icons may leave alpha=0 on opaque pixels. */
            for (size_t i = 0; i < px_count; i++) {
                if (rgba[i * 4 + 0] || rgba[i * 4 + 1] || rgba[i * 4 + 2]) {
                    rgba[i * 4 + 3] = 255;
                }
            }
            any_alpha = true;
        }
        if (any_alpha) {
            *out_rgba = rgba;
            ok = true;
        } else {
            free(rgba);
        }
    }

    SelectObject(hdc_mem, old_bmp);
    DeleteObject(hbmp);
    DeleteDC(hdc_mem);
    ReleaseDC(NULL, hdc_screen);
    return ok;
}

static void clean_exe_path_string(const wchar_t *raw, char *out_path, size_t cap);

bool qapp_resolve_exe_path(const char *exe_or_path, char *out_path, size_t cap) {
    if (!out_path || cap == 0) return false;
    out_path[0] = '\0';
    if (!exe_or_path || !exe_or_path[0]) return false;

    wchar_t wsrc[512];
    if (!utf8_to_wide(exe_or_path, wsrc, 512)) return false;

    if (strchr(exe_or_path, '\\') || strchr(exe_or_path, '/')) {
        DWORD attr = GetFileAttributesW(wsrc);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            q_strlcpy(out_path, exe_or_path, cap);
            return true;
        }
        return false;
    }

    /* 1. Try PATH / system directories via SearchPathW */
    wchar_t found[512] = L"";
    if (SearchPathW(NULL, wsrc, L".exe", 512, found, NULL) > 0) {
        DWORD attr = GetFileAttributesW(found);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            wide_to_utf8(found, out_path, cap);
            return out_path[0] != '\0';
        }
    }

    /* 2. Check Windows App Paths registry under HKCU and HKLM */
    static const HKEY roots[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
    for (int r = 0; r < 2; r++) {
        wchar_t sub[320];
        _snwprintf(sub, 320, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\%ls", wsrc);
        sub[319] = L'\0';
        HKEY hk = NULL;
        if (RegOpenKeyExW(roots[r], sub, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
            wchar_t val[512] = L"";
            DWORD cb = sizeof(val), ty = 0;
            if (RegQueryValueExW(hk, L"", NULL, &ty, (LPBYTE)val, &cb) == ERROR_SUCCESS &&
                (ty == REG_SZ || ty == REG_EXPAND_SZ)) {
                clean_exe_path_string(val, out_path, cap);
            }
            RegCloseKey(hk);
            if (out_path[0]) return true;
        }
    }
    return false;
}

bool qapp_extract_exe_icon_rgba(const char *exe_path, int size, uint8_t **out_rgba) {
    if (out_rgba) *out_rgba = NULL;
    if (!exe_path || !exe_path[0] || !out_rgba || size <= 0) return false;
    wchar_t wpath[512];
    if (!utf8_to_wide(exe_path, wpath, 512)) return false;

    HICON hico = NULL;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    SHFILEINFOW sfi;
    memset(&sfi, 0, sizeof(sfi));
    if (SHGetFileInfoW(wpath, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
        hico = sfi.hIcon;
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    if (!hico) {
        HICON big_ico = NULL;
        if (ExtractIconExW(wpath, 0, &big_ico, NULL, 1) > 0 && big_ico) {
            hico = big_ico;
        }
    }
    if (!hico) return false;
    bool ok = extract_hicon_rgba(hico, size, out_rgba);
    DestroyIcon(hico);
    return ok;
}

static void clean_exe_path_string(const wchar_t *raw, char *out_path, size_t cap) {
    if (!out_path || cap == 0) return;
    out_path[0] = '\0';
    if (!raw || !raw[0]) return;

    wchar_t exp[512];
    DWORD en = ExpandEnvironmentStringsW(raw, exp, 512);
    const wchar_t *src = (en > 0 && en < 512) ? exp : raw;

    char utf8[512];
    wide_to_utf8(src, utf8, sizeof(utf8));
    q_trim_inplace(utf8);
    if (!utf8[0]) return;

    if (utf8[0] == '"') {
        char *endq = strchr(utf8 + 1, '"');
        if (endq) *endq = '\0';
        memmove(utf8, utf8 + 1, strlen(utf8 + 1) + 1);
    } else {
        /* Strip ",0" icon index suffix or arguments after .exe */
        char *comma = strrchr(utf8, ',');
        if (comma && comma[1] && (isdigit((unsigned char)comma[1]) || comma[1] == '-')) {
            *comma = '\0';
        }
        char low[512];
        size_t i = 0;
        for (; utf8[i] && i + 1 < sizeof(low); i++) low[i] = (char)tolower((unsigned char)utf8[i]);
        low[i] = '\0';
        char *exe_pos = strstr(low, ".exe");
        if (exe_pos) {
            size_t end_off = (size_t)(exe_pos - low) + 4;
            if (end_off < sizeof(utf8) && (utf8[end_off] == ' ' || utf8[end_off] == '\t')) {
                utf8[end_off] = '\0';
            }
        }
    }
    q_trim_inplace(utf8);
    if (!q_ends_with_ci(utf8, ".exe")) return;

    wchar_t wchk[512];
    if (utf8_to_wide(utf8, wchk, 512)) {
        DWORD attr = GetFileAttributesW(wchk);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            q_strlcpy(out_path, utf8, cap);
        }
    }
}

static bool find_exe_in_dir(const wchar_t *dir, char *out_path, size_t cap) {
    if (!dir || !dir[0] || !out_path || cap == 0) return false;
    out_path[0] = '\0';
    wchar_t pat[512];
    _snwprintf(pat, 512, L"%ls\\*.exe", dir);
    pat[511] = L'\0';
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;

    wchar_t best[MAX_PATH] = L"";
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        char nb[MAX_PATH];
        wide_to_utf8(fd.cFileName, nb, sizeof(nb));
        if (q_contains_ci(nb, "unins") || q_contains_ci(nb, "setup") || q_contains_ci(nb, "update")) {
            if (!best[0]) wcsncpy(best, fd.cFileName, MAX_PATH - 1);
            continue;
        }
        wcsncpy(best, fd.cFileName, MAX_PATH - 1);
        break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    if (!best[0]) return false;
    wchar_t full[512];
    _snwprintf(full, 512, L"%ls\\%ls", dir, best);
    full[511] = L'\0';
    wide_to_utf8(full, out_path, cap);
    return out_path[0] != '\0';
}

static void add_discovered_app(
    QAppDiscoveryList *list,
    const char *name,
    const char *exe_path,
    const char *exe_name,
    bool running)
{
    if (!list || (!exe_path[0] && !exe_name[0])) return;
    const char *base = (exe_name && exe_name[0]) ? exe_name : basename_ptr(exe_path);
    if (!base || !base[0]) return;
    if (q_contains_ci(base, "unins") || q_strieq(base, "QarchDesktop.exe") || q_strieq(base, "QarchCore.exe")) {
        return;
    }

    char id[128] = "";
    qpolicy_canonical_app_id(exe_path, base, id, sizeof(id));
    if (!id[0]) return;

    char disp[128] = "";
    if (name && name[0]) q_strlcpy(disp, name, sizeof(disp));
    else q_strlcpy(disp, base, sizeof(disp));
    q_trim_inplace(disp);

    for (int i = 0; i < list->count; i++) {
        QDiscoveredApp *ex = &list->items[i];
        if (q_strieq(ex->id, id) || (exe_path[0] && ex->exe_path[0] && q_strieq(ex->exe_path, exe_path))) {
            if (running) ex->running = true;
            if (!ex->exe_path[0] && exe_path[0]) q_strlcpy(ex->exe_path, exe_path, sizeof(ex->exe_path));
            if (name && name[0] && q_strieq(ex->name, ex->exe_name)) q_strlcpy(ex->name, disp, sizeof(ex->name));
            ex->is_system = qapp_is_system_exe_path(ex->exe_path, ex->exe_name);
            return;
        }
    }

    if (list->count == list->cap) {
        int ncap = list->cap ? list->cap * 2 : 64;
        QDiscoveredApp *arr = (QDiscoveredApp *)realloc(list->items, (size_t)ncap * sizeof(QDiscoveredApp));
        if (!arr) return;
        list->items = arr;
        list->cap = ncap;
    }
    QDiscoveredApp *item = &list->items[list->count++];
    memset(item, 0, sizeof(*item));
    q_strlcpy(item->id, id, sizeof(item->id));
    q_strlcpy(item->name, disp, sizeof(item->name));
    q_strlcpy(item->exe_name, base, sizeof(item->exe_name));
    q_strlcpy(item->exe_path, exe_path, sizeof(item->exe_path));
    item->is_system = qapp_is_system_exe_path(item->exe_path, item->exe_name);
    item->running = running;
}

static bool reg_read_wstr(HKEY hk, const wchar_t *val_name, wchar_t *out, DWORD wcap) {
    DWORD type = 0;
    DWORD cb = wcap * (DWORD)sizeof(wchar_t);
    if (RegQueryValueExW(hk, val_name, NULL, &type, (LPBYTE)out, &cb) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ)) {
        out[wcap - 1] = L'\0';
        return out[0] != L'\0';
    }
    out[0] = L'\0';
    return false;
}

static void scan_uninstall_key(QAppDiscoveryList *list, HKEY root, const wchar_t *subkey) {
    HKEY hkey = NULL;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hkey) != ERROR_SUCCESS) return;

    wchar_t child[256];
    for (DWORD idx = 0; ; idx++) {
        DWORD clen = 256;
        LONG rc = RegEnumKeyExW(hkey, idx, child, &clen, NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) continue;

        HKEY hsub = NULL;
        if (RegOpenKeyExW(hkey, child, 0, KEY_READ, &hsub) != ERROR_SUCCESS) continue;

        DWORD sys_comp = 0, sys_len = sizeof(sys_comp);
        bool is_sys_comp = (RegQueryValueExW(hsub, L"SystemComponent", NULL, NULL, (LPBYTE)&sys_comp, &sys_len) == ERROR_SUCCESS && sys_comp == 1);

        wchar_t wname[256], wicon[512], winst[512];
        if (!is_sys_comp && reg_read_wstr(hsub, L"DisplayName", wname, 256)) {
            char name[128] = "", exe_path[512] = "";
            wide_to_utf8(wname, name, sizeof(name));

            if (reg_read_wstr(hsub, L"DisplayIcon", wicon, 512)) {
                clean_exe_path_string(wicon, exe_path, sizeof(exe_path));
            }
            if (!exe_path[0] && reg_read_wstr(hsub, L"InstallLocation", winst, 512)) {
                size_t wl = wcslen(winst);
                if (wl > 0 && winst[wl - 1] == L'\\') winst[wl - 1] = L'\0';
                find_exe_in_dir(winst, exe_path, sizeof(exe_path));
            }
            if (exe_path[0]) {
                add_discovered_app(list, name, exe_path, basename_ptr(exe_path), false);
            }
        }
        RegCloseKey(hsub);
    }
    RegCloseKey(hkey);
}

static void scan_app_paths_key(QAppDiscoveryList *list, HKEY root, const wchar_t *subkey) {
    HKEY hkey = NULL;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hkey) != ERROR_SUCCESS) return;
    wchar_t child[256];
    for (DWORD idx = 0; ; idx++) {
        DWORD clen = 256;
        LONG rc = RegEnumKeyExW(hkey, idx, child, &clen, NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) continue;
        HKEY hsub = NULL;
        if (RegOpenKeyExW(hkey, child, 0, KEY_READ, &hsub) != ERROR_SUCCESS) continue;
        wchar_t wval[512];
        if (reg_read_wstr(hsub, NULL, wval, 512)) {
            char exe_path[512] = "";
            clean_exe_path_string(wval, exe_path, sizeof(exe_path));
            if (exe_path[0]) {
                char disp[128];
                q_strlcpy(disp, basename_ptr(exe_path), sizeof(disp));
                char *dot = strrchr(disp, '.');
                if (dot && q_strieq(dot, ".exe")) *dot = '\0';
                add_discovered_app(list, disp, exe_path, basename_ptr(exe_path), false);
            }
        }
        RegCloseKey(hsub);
    }
    RegCloseKey(hkey);
}

static void scan_running_processes(QAppDiscoveryList *list) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            char exe_name[128] = "", exe_path[512] = "";
            wide_to_utf8(pe.szExeFile, exe_name, sizeof(exe_name));
            if (!exe_name[0] || !q_ends_with_ci(exe_name, ".exe")) continue;

            HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (hp) {
                wchar_t wfull[512];
                DWORD sz = 512;
                if (QueryFullProcessImageNameW(hp, 0, wfull, &sz)) {
                    wide_to_utf8(wfull, exe_path, sizeof(exe_path));
                }
                CloseHandle(hp);
            }
            char disp[128];
            q_strlcpy(disp, exe_name, sizeof(disp));
            char *dot = strrchr(disp, '.');
            if (dot && q_strieq(dot, ".exe")) *dot = '\0';
            add_discovered_app(list, disp, exe_path, exe_name, true);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

static int cmp_discovered_app(const void *a, const void *b) {
    const QDiscoveredApp *pa = (const QDiscoveredApp *)a;
    const QDiscoveredApp *pb = (const QDiscoveredApp *)b;
    return _stricmp(pa->name, pb->name);
}

bool qapp_discover_windows_apps(QAppDiscoveryList *out, bool extract_icons) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));

    scan_uninstall_key(out, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall");
    scan_uninstall_key(out, HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall");
    scan_uninstall_key(out, HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall");
    scan_app_paths_key(out, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths");
    scan_app_paths_key(out, HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths");
    scan_running_processes(out);

    if (out->count > 1) {
        qsort(out->items, (size_t)out->count, sizeof(QDiscoveredApp), cmp_discovered_app);
    }

    if (extract_icons) {
        int extracted = 0;
        for (int i = 0; i < out->count && extracted < 160; i++) {
            if (out->items[i].exe_path[0]) {
                if (qapp_extract_exe_icon_rgba(out->items[i].exe_path, 32, &out->items[i].icon_rgba)) {
                    out->items[i].icon_w = 32;
                    out->items[i].icon_h = 32;
                    extracted++;
                }
            }
        }
    }
    return true;
}

void qapp_discovery_list_free(QAppDiscoveryList *list) {
    if (!list) return;
    for (int i = 0; i < list->count; i++) {
        free(list->items[i].icon_rgba);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

bool qapp_browse_for_exe(
    void *owner_hwnd,
    char *out_path,
    size_t path_cap,
    char *out_name,
    size_t name_cap,
    char *out_label,
    size_t label_cap)
{
    if (!out_path || path_cap == 0) return false;
    wchar_t wfile[2048] = L"";
    wchar_t winit[512] = L"C:\\Program Files";
    DWORD n = GetEnvironmentVariableW(L"ProgramFiles", winit, 512);
    if (n == 0 || n >= 512) wcscpy(winit, L"C:\\Program Files");
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = (HWND)owner_hwnd;
    ofn.lpstrFilter = L"Applications (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = wfile;
    ofn.nMaxFile = (DWORD)(sizeof(wfile) / sizeof(wfile[0]));
    ofn.lpstrInitialDir = winit;
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;

    wide_to_utf8(wfile, out_path, path_cap);
    const char *base = basename_ptr(out_path);
    if (out_name && name_cap) q_strlcpy(out_name, base, name_cap);
    if (out_label && label_cap) {
        q_strlcpy(out_label, base, label_cap);
        char *dot = strrchr(out_label, '.');
        if (dot && q_strieq(dot, ".exe")) *dot = '\0';
    }
    return out_path[0] != '\0';
}
