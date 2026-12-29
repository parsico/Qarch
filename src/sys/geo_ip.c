#include "sys/geo_ip.h"
#include "sys/win_sys.h"
#include "util/json.h"
#include "util/str_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void normalize_cc_lower(const char *raw, char out[8]) {
    out[0] = '\0';
    if (!raw) return;
    char buf[8] = "";
    int n = 0;
    for (int i = 0; raw[i] && n < 7; i++) {
        unsigned char c = (unsigned char)raw[i];
        if (isalpha(c) || c == '-') buf[n++] = (char)tolower(c);
    }
    buf[n] = '\0';
    if (strcmp(buf, "uk") == 0) q_strlcpy(buf, "gb", sizeof(buf));
    if (n == 2 && isalpha((unsigned char)buf[0]) && isalpha((unsigned char)buf[1])) {
        q_strlcpy(out, buf, 8);
    }
}

static bool valid_ip_text(const char *s) {
    if (!s || !s[0]) return false;
    size_t n = strlen(s);
    if (n < 3 || n > 45) return false;
    bool has_sep = false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '.' || c == ':') { has_sep = true; continue; }
        if (!isxdigit((unsigned char)c)) return false;
    }
    return has_sep;
}

bool qgeo_parse_response_json(const char *json_str, size_t len, QGeoLocation *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!json_str || len == 0) {
        out->unavailable = true;
        q_strlcpy(out->error, "Empty response", sizeof(out->error));
        return false;
    }

    QJsonVal *root = qj_parse(json_str, len);
    if (!root || root->type != QJSON_OBJECT) {
        qj_free(root);
        out->unavailable = true;
        q_strlcpy(out->error, "Invalid geolocation JSON", sizeof(out->error));
        return false;
    }

    /* Check provider-level failure flags cleanly */
    const QJsonVal *v_success = qj_obj_get(root, "success");
    if (v_success && v_success->type == QJSON_BOOL && !v_success->u.boolean) {
        const char *msg = qj_obj_get_str(root, "message", "Provider rejected lookup");
        out->unavailable = true;
        q_strlcpy(out->error, msg ? msg : "Provider error", sizeof(out->error));
        qj_free(root);
        return false;
    }
    const QJsonVal *v_error = qj_obj_get(root, "error");
    if (v_error && v_error->type == QJSON_BOOL && v_error->u.boolean) {
        const char *msg = qj_obj_get_str(root, "reason", NULL);
        if (!msg) msg = qj_obj_get_str(root, "message", "Provider error");
        out->unavailable = true;
        q_strlcpy(out->error, msg ? msg : "Provider error", sizeof(out->error));
        qj_free(root);
        return false;
    }
    const char *status = qj_obj_get_str(root, "status", NULL);
    if (status && q_strieq(status, "fail")) {
        const char *msg = qj_obj_get_str(root, "message", "Lookup failed");
        out->unavailable = true;
        q_strlcpy(out->error, msg ? msg : "Lookup failed", sizeof(out->error));
        qj_free(root);
        return false;
    }

    const char *ip = qj_obj_get_str(root, "ip", NULL);
    if (!ip || !ip[0]) ip = qj_obj_get_str(root, "query", NULL);

    const char *cc = qj_obj_get_str(root, "country_code", NULL);
    if (!cc || !cc[0]) cc = qj_obj_get_str(root, "countryCode", NULL);

    const char *country = qj_obj_get_str(root, "country_name", NULL);
    if (!country || !country[0]) {
        const char *c = qj_obj_get_str(root, "country", NULL);
        if (c && c[0]) {
            if (!cc && strlen(c) == 2 && isalpha((unsigned char)c[0]) && isalpha((unsigned char)c[1])) {
                cc = c; /* ipinfo.io puts ISO code in "country" */
            } else {
                country = c;
            }
        }
    }

    const char *region = qj_obj_get_str(root, "region", NULL);
    if (!region || !region[0]) region = qj_obj_get_str(root, "regionName", NULL);

    const char *city = qj_obj_get_str(root, "city", NULL);

    const char *isp = qj_obj_get_str(root, "isp", NULL);
    if (!isp || !isp[0]) isp = qj_obj_get_str(root, "org", NULL);
    if ((!isp || !isp[0])) {
        const QJsonVal *conn = qj_obj_get(root, "connection");
        if (conn && conn->type == QJSON_OBJECT) {
            isp = qj_obj_get_str(conn, "isp", NULL);
            if (!isp || !isp[0]) isp = qj_obj_get_str(conn, "org", NULL);
        }
    }

    if (ip && valid_ip_text(ip)) q_strlcpy(out->ip, ip, sizeof(out->ip));
    if (cc) normalize_cc_lower(cc, out->country_code);
    if (country && country[0] && strcmp(country, "None") != 0) q_strlcpy(out->country, country, sizeof(out->country));
    if (region && region[0] && strcmp(region, "None") != 0) q_strlcpy(out->region, region, sizeof(out->region));
    if (city && city[0] && strcmp(city, "None") != 0) q_strlcpy(out->city, city, sizeof(out->city));
    if (isp && isp[0]) q_strlcpy(out->isp, isp, sizeof(out->isp));

    qj_free(root);

    /* Fallback country display from ISO code if country name wasn't provided */
    if (!out->country[0] && out->country_code[0]) {
        char upper[4];
        upper[0] = (char)toupper((unsigned char)out->country_code[0]);
        upper[1] = (char)toupper((unsigned char)out->country_code[1]);
        upper[2] = '\0';
        q_strlcpy(out->country, upper, sizeof(out->country));
    }

    if (!out->ip[0] && !out->country[0] && !out->country_code[0]) {
        out->unavailable = true;
        q_strlcpy(out->error, "Location data unavailable", sizeof(out->error));
        return false;
    }

    out->valid = true;
    out->unavailable = false;
    return true;
}

bool qgeo_fetch_public_location(const char *proxy_server, QGeoLocation *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));

    static const char *const endpoints[] = {
        "https://ipwho.is/",
        "https://ipapi.co/json/",
        "http://ip-api.com/json/?fields=status,message,country,countryCode,regionName,city,isp,query"
    };

    char last_err[128] = "Geolocation service unavailable";
    for (size_t i = 0; i < sizeof(endpoints) / sizeof(endpoints[0]); i++) {
        QHttpResponse resp;
        char http_err[256] = "";
        if (!qsys_http_get(endpoints[i], "QarchDesktop/1.0", proxy_server, 4500, &resp, http_err, sizeof(http_err))) {
            if (http_err[0]) q_strlcpy(last_err, http_err, sizeof(last_err));
            qsys_http_response_free(&resp);
            continue;
        }
        bool ok = false;
        if (resp.status_code >= 200 && resp.status_code < 300 && resp.body && resp.body_len > 0) {
            QGeoLocation parsed;
            if (qgeo_parse_response_json(resp.body, resp.body_len, &parsed)) {
                *out = parsed;
                ok = true;
            } else if (parsed.error[0]) {
                q_strlcpy(last_err, parsed.error, sizeof(last_err));
            }
        } else if (resp.status_code > 0) {
            snprintf(last_err, sizeof(last_err), "HTTP %d from location service", resp.status_code);
        }
        qsys_http_response_free(&resp);
        if (ok) return true;
    }

    out->valid = false;
    out->unavailable = true;
    q_strlcpy(out->error, last_err, sizeof(out->error));
    return false;
}

void qgeo_format_place(const QGeoLocation *loc, char *out_buf, size_t cap) {
    if (!out_buf || cap == 0) return;
    out_buf[0] = '\0';
    if (!loc || !loc->valid) return;

    if (loc->city[0] && loc->region[0] && !q_strieq(loc->city, loc->region)) {
        snprintf(out_buf, cap, "%s, %s", loc->city, loc->region);
    } else if (loc->city[0]) {
        q_strlcpy(out_buf, loc->city, cap);
    } else if (loc->region[0]) {
        q_strlcpy(out_buf, loc->region, cap);
    }
}
