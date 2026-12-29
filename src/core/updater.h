#ifndef QARCH_UPDATER_H
#define QARCH_UPDATER_H

#include "core/models.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Installed application semantic version. */
#ifndef QARCH_APP_VERSION
#define QARCH_APP_VERSION "1.1.0"
#endif

/* Internal update manifest. The URL is compiled in by the release pipeline; when it
 * is empty the updater reads QARCH_UPDATE_MANIFEST_FILE from the executable folder.
 * Expected JSON manifest schema:
 * {
 *   "version": "1.1.0",
 *   "release_date": "2026-12-01",
 *   "notes": "Release highlights...",
 *   "download_url": "https://example.com/QarchDesktop-Setup-1.1.0.exe",
 *   "sha256": "<64-hex SHA-256 of downloaded file>"
 * }
 */
#ifndef QARCH_UPDATE_MANIFEST_URL
#define QARCH_UPDATE_MANIFEST_URL ""
#endif
#ifndef QARCH_RELEASES_URL
#define QARCH_RELEASES_URL ""
#endif
#define QARCH_UPDATE_MANIFEST_FILE "update-manifest.json"

#define QARCH_UPDATE_CACHE_TTL_SEC   3600
#define QARCH_UPDATE_RATE_LIMIT_SEC  5

typedef struct QUpdateManifest {
    bool valid;
    char version[32];
    char release_date[32];
    char notes[1024];
    char download_url[512];
    char sha256[68];
} QUpdateManifest;

typedef struct QUpdateCheckResult {
    bool checked;
    bool update_available;
    bool from_cache;
    int64_t checked_at;
    QUpdateManifest manifest;
    char status_text[256];
    char error[256];
} QUpdateCheckResult;

/* Compare semantic versions including optional leading 'v' and prerelease labels (-alpha.1 < -beta < stable).
 * Returns -1 if a < b, 0 if equal, +1 if a > b; invalid versions return 0. */
bool qupdate_parse_semver(const char *s, int *major, int *minor, int *patch, char *pre, size_t pre_cap);
int  qupdate_compare_semver(const char *a, const char *b);

/* Parse & validate update JSON manifest payload strictly. */
bool qupdate_parse_manifest_json(const char *json, size_t len, QUpdateManifest *out, char *out_err, size_t err_cap);

/* Determine cache/rate-limit eligibility. */
bool qupdate_should_use_cache(int64_t last_checked, int64_t now, bool force);
bool qupdate_is_rate_limited(int64_t last_checked, int64_t now);

/* Check the internally managed manifest (compiled URL, otherwise the local manifest file). */
bool qupdate_check_now(
    QSettings *settings,
    const char *proxy_server,
    bool force,
    QUpdateCheckResult *out);

/* Compute lowercase hex SHA-256 of a local file via Windows CNG BCrypt. */
bool qupdate_compute_sha256_file(const char *path_utf8, char *out_hex65, char *out_err, size_t err_cap);

/* Verify Windows Authenticode PE digital signature via WinVerifyTrust (no unsigned launch). */
bool qupdate_verify_authenticode(const char *path_utf8, char *out_err, size_t err_cap);

/* Download update artifact, verify SHA-256 + Authenticode signature, write verified path on success. */
bool qupdate_download_and_verify(
    const QUpdateManifest *m,
    const char *proxy_server,
    char *out_verified_path,
    size_t path_cap,
    char *out_err,
    size_t err_cap);

#endif
