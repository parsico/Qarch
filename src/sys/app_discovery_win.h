#ifndef QARCH_APP_DISCOVERY_WIN_H
#define QARCH_APP_DISCOVERY_WIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct QDiscoveredApp {
    char id[128];
    char name[128];
    char exe_name[128];
    char exe_path[512];
    bool is_system;
    bool running;
    uint8_t *icon_rgba;
    int icon_w;
    int icon_h;
} QDiscoveredApp;

typedef struct QAppDiscoveryList {
    QDiscoveredApp *items;
    int count;
    int cap;
} QAppDiscoveryList;

bool qapp_is_system_exe_path(const char *exe_path, const char *exe_name);
bool qapp_resolve_exe_path(const char *exe_or_path, char *out_path, size_t cap);
bool qapp_extract_exe_icon_rgba(const char *exe_path, int size, uint8_t **out_rgba);
bool qapp_discover_windows_apps(QAppDiscoveryList *out, bool extract_icons);
void qapp_discovery_list_free(QAppDiscoveryList *list);
bool qapp_browse_for_exe(
    void *owner_hwnd,
    char *out_path,
    size_t path_cap,
    char *out_name,
    size_t name_cap,
    char *out_label,
    size_t label_cap);

#endif
