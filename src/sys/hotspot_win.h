#ifndef QARCH_HOTSPOT_WIN_H
#define QARCH_HOTSPOT_WIN_H

#include "core/models.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum QHotspotBackend {
    QHOTSPOT_NONE = 0,
    QHOTSPOT_WLAN_HOSTED,
    QHOTSPOT_MOBILE_TETHER
} QHotspotBackend;

typedef struct QHotspotCapability {
    bool probed;
    bool is_admin;
    bool has_wifi_adapter;
    bool hosted_network_supported;
    bool mobile_hotspot_available;
    bool capable;
    char adapter_name[128];
    char tun_iface_name[128];
    bool tun_iface_present;
    QHotspotBackend preferred_backend;
    char limitation_reason[256];
} QHotspotCapability;

typedef struct QHotspotClient {
    char ip[48];
    char mac[24];
    char state[32];
} QHotspotClient;

typedef struct QHotspotStatus {
    bool active;
    bool fail_closed_armed;
    QHotspotBackend backend;
    char ssid[64];
    char subnet_cidr[32];
    int client_count;
    QHotspotClient clients[32];
    char status_text[256];
    char last_error[256];
} QHotspotStatus;

/* Probe real Windows Wi-Fi adapter / Hosted Network / Mobile Hotspot capabilities. */
bool qhotspot_probe_capability(QHotspotCapability *out, bool is_admin);

/* Cheap periodic refresh: updates TUN presence only, without touching WLAN/icssvc APIs. */
bool qhotspot_refresh_capability_fast(QHotspotCapability *out, bool is_admin);

/* Validate SSID (1..32 bytes) & WPA2 Password (8..63 bytes). */
bool qhotspot_validate_config(const char *ssid, const char *password, char *out_err, size_t err_cap);

/* Start/Stop VPN-backed Wi-Fi Hotspot & manage Qarch-scoped fail-closed forwarding protection. */
bool qhotspot_start(const QSettings *s, bool vpn_connected, bool is_admin, QHotspotStatus *out_status);
bool qhotspot_stop(QHotspotStatus *out_status);
bool qhotspot_refresh_status(QHotspotStatus *st);

/* Scoped fail-closed protection for hotspot subnet 192.168.137.0/24 via WFP (only Qarch sublayer). */
bool qhotspot_set_fail_closed_block(bool enable, bool is_admin, char *out_err, size_t err_cap);
void qhotspot_cleanup_on_exit(QHotspotStatus *st);

/* Bounded non-blocking hidden PowerShell runner (-MTA + timeout). */
bool qhotspot_run_powershell_timeout(
    const char *script,
    uint32_t timeout_ms,
    char *out_text,
    size_t cap,
    uint32_t *out_exit);

#endif
