#ifndef QARCH_GEO_IP_H
#define QARCH_GEO_IP_H

#include <stdbool.h>
#include <stddef.h>

typedef struct QGeoLocation {
    bool valid;
    bool unavailable;
    char ip[64];
    char country[64];
    char country_code[8];
    char region[64];
    char city[64];
    char isp[96];
    char error[128];
} QGeoLocation;

/* Parses a geolocation JSON payload (ipwho.is, ipapi.co, ip-api.com, ipinfo.io).
 * Returns true if useful IP/country geolocation fields were extracted cleanly. */
bool qgeo_parse_response_json(const char *json_str, size_t len, QGeoLocation *out);

/* Performs a single on-demand public IP geolocation request (never polls).
 * Pass proxy_server = "direct://" to force bypass of any Windows system proxy,
 * NULL for OS default routing (such as active TUN), or "127.0.0.1:PORT" for mixed proxy. */
bool qgeo_fetch_public_location(const char *proxy_server, QGeoLocation *out);

/* Formats "City, Region" or fallback into out_buf safely. */
void qgeo_format_place(const QGeoLocation *loc, char *out_buf, size_t cap);

#endif
