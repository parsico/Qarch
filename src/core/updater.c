#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>

#include "core/updater.h"
#include "sys/win_sys.h"
#include "util/json.h"
#include "util/str_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool is_all_digits(const char *s, size_t len) {
    if (!s || len == 0) return false;
    for (size_t i = 0; i < len; i++) {
        if (!isdigit((unsigned char)s[i])) return false;
    }
    return true;
}

bool qupdate_parse_semver(const char *s, int *major, int *minor, int *patch, char *pre, size_t pre_cap) {
    if (major) *major = 0;
    if (minor) *minor = 0;
    if (patch) *patch = 0;
    if (pre && pre_cap) pre[0] = '\0';
    if (!s || !s[0]) return false;

    while (*s && isspace((unsigned char)*s)) s++;
    if (*s == 'v' || *s == 'V') s++;
    if (!isdigit((unsigned char)*s)) return false;

    char *end1 = NULL;
    long ma = strtol(s, &end1, 10);
    if (!end1 || *end1 != '.' || ma < 0) return false;
    s = end1 + 1;
    if (!isdigit((unsigned char)*s)) return false;
    long mi = strtol(s, &end1, 10);
    if (!end1 || mi < 0) return false;

    long pa = 0;
    const char *rest = end1;
    if (*rest == '.') {
        s = rest + 1;
        if (!isdigit((unsigned char)*s)) return false;
        pa = strtol(s, &end1, 10);
        if (pa < 0) return false;
        rest = end1;
    }

    char tmp_pre[64] = "";
    if (*rest == '-') {
        rest++;
        const char *plus = strchr(rest, '+');
        size_t plen = plus ? (size_t)(plus - rest) : strlen(rest);
        if (plen == 0) return false;
        if (plen >= sizeof(tmp_pre)) plen = sizeof(tmp_pre) - 1;
        memcpy(tmp_pre, rest, plen);
        tmp_pre[plen] = '\0';
    } else if (*rest != '\0' && *rest != '+' && !isspace((unsigned char)*rest)) {
        return false;
    }

    if (major) *major = (int)ma;
    if (minor) *minor = (int)mi;
    if (patch) *patch = (int)pa;
    if (pre && pre_cap) q_strlcpy(pre, tmp_pre, pre_cap);
    return true;
}

static int compare_prerelease(const char *a, const char *b) {
    bool a_empty = (!a || !a[0]);
    bool b_empty = (!b || !b[0]);
    if (a_empty && b_empty) return 0;
    if (a_empty) return 1;  /* Normal release > prerelease */
    if (b_empty) return -1;

    const char *pa = a;
    const char *pb = b;
    while (*pa || *pb) {
        if (!*pa) return -1;
        if (!*pb) return 1;
        const char *da = strchr(pa, '.');
        const char *db = strchr(pb, '.');
        size_t la = da ? (size_t)(da - pa) : strlen(pa);
        size_t lb = db ? (size_t)(db - pb) : strlen(pb);

        bool na = is_all_digits(pa, la);
        bool nb = is_all_digits(pb, lb);
        if (na && nb) {
            long va = strtol(pa, NULL, 10);
            long vb = strtol(pb, NULL, 10);
            if (va != vb) return (va < vb) ? -1 : 1;
        } else if (na != nb) {
            /* Numeric identifiers always have lower precedence than non-numeric. */
            return na ? -1 : 1;
        } else {
            size_t m = la < lb ? la : lb;
            int cmp = strncmp(pa, pb, m);
            if (cmp != 0) return (cmp < 0) ? -1 : 1;
            if (la != lb) return (la < lb) ? -1 : 1;
        }
        pa = da ? da + 1 : pa + la;
        pb = db ? db + 1 : pb + lb;
    }
    return 0;
}

int qupdate_compare_semver(const char *a, const char *b) {
    int ma1, mi1, pa1, ma2, mi2, pa2;
    char pre1[64], pre2[64];
    if (!qupdate_parse_semver(a, &ma1, &mi1, &pa1, pre1, sizeof(pre1))) return 0;
    if (!qupdate_parse_semver(b, &ma2, &mi2, &pa2, pre2, sizeof(pre2))) return 0;
    if (ma1 != ma2) return (ma1 < ma2) ? -1 : 1;
    if (mi1 != mi2) return (mi1 < mi2) ? -1 : 1;
    if (pa1 != pa2) return (pa1 < pa2) ? -1 : 1;
    return compare_prerelease(pre1, pre2);
}

static bool is_valid_hex64(const char *s, char *out_lower, size_t cap) {
    if (!s || strlen(s) != 64) return false;
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)s[i])) return false;
        if (out_lower && (size_t)i + 1 < cap) {
            out_lower[i] = (char)tolower((unsigned char)s[i]);
        }
    }
    if (out_lower && cap >= 65) out_lower[64] = '\0';
    return true;
}

bool qupdate_parse_manifest_json(const char *json, size_t len, QUpdateManifest *out, char *out_err, size_t err_cap) {
    if (out_err && err_cap) out_err[0] = '\0';
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!json || len == 0) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Empty update manifest payload");
        return false;
    }

    QJsonVal *root = qj_parse(json, len);
    if (!root || root->type != QJSON_OBJECT) {
        qj_free(root);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid update manifest JSON");
        return false;
    }

    const char *ver = qj_obj_get_str(root, "version", "");
    const char *rdate = qj_obj_get_str(root, "release_date", "");
    const char *notes = qj_obj_get_str(root, "notes", "");
    const char *dl = qj_obj_get_str(root, "download_url", "");
    const char *sha = qj_obj_get_str(root, "sha256", "");

    int ma, mi, pa;
    char pre[64];
    if (!qupdate_parse_semver(ver, &ma, &mi, &pa, pre, sizeof(pre))) {
        qj_free(root);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Manifest 'version' is missing or not valid semver");
        return false;
    }
    if (!dl[0] || (!q_starts_with_ci(dl, "https://") && !q_starts_with_ci(dl, "http://127.0.0.1") && !q_starts_with_ci(dl, "http://localhost"))) {
        qj_free(root);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Manifest 'download_url' must be a valid HTTPS URL");
        return false;
    }
    char sha_low[68] = "";
    if (!is_valid_hex64(sha, sha_low, sizeof(sha_low))) {
        qj_free(root);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Manifest 'sha256' must be a 64-character hex digest");
        return false;
    }

    out->valid = true;
    q_strlcpy(out->version, ver, sizeof(out->version));
    q_strlcpy(out->release_date, rdate, sizeof(out->release_date));
    q_strlcpy(out->notes, notes, sizeof(out->notes));
    q_strlcpy(out->download_url, dl, sizeof(out->download_url));
    q_strlcpy(out->sha256, sha_low, sizeof(out->sha256));
    qj_free(root);
    return true;
}

bool qupdate_should_use_cache(int64_t last_checked, int64_t now, bool force) {
    if (force || last_checked <= 0 || now <= 0) return false;
    int64_t age = now - last_checked;
    return (age >= 0 && age < QARCH_UPDATE_CACHE_TTL_SEC);
}

bool qupdate_is_rate_limited(int64_t last_checked, int64_t now) {
    if (last_checked <= 0 || now <= 0) return false;
    int64_t age = now - last_checked;
    return (age >= 0 && age < QARCH_UPDATE_RATE_LIMIT_SEC);
}

bool qupdate_check_now(
    QSettings *settings,
    const char *proxy_server,
    bool force,
    QUpdateCheckResult *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    int64_t now = (int64_t)time(NULL);

    /* The feed is owned by the release pipeline, never by the Settings UI. A compile-time
     * URL wins; otherwise a manifest file pushed beside the executable is used. */
    const char *url = QARCH_UPDATE_MANIFEST_URL;
    char *local_json = NULL;
    size_t local_len = 0;

    if (!url || !url[0]) {
        wchar_t manifest_w[1200] = L"";
        wchar_t exe_path[1024];
        DWORD n = GetModuleFileNameW(NULL, exe_path, 1024);
        if (n > 0 && n < 1024) {
            wchar_t *slash = wcsrchr(exe_path, L'\\');
            if (slash) {
                slash[1] = L'\0';
                if (wcslen(exe_path) + wcslen(L"update-manifest.json") + 1 < 1200) {
                    wcscpy(manifest_w, exe_path);
                    wcscat(manifest_w, L"update-manifest.json");
                }
            }
        }
        if (manifest_w[0]) {
            FILE *f = _wfopen(manifest_w, L"rb");
            if (f) {
                if (fseek(f, 0, SEEK_END) == 0) {
                    long sz = ftell(f);
                    if (sz > 0 && sz < 1024 * 1024) {
                        rewind(f);
                        local_json = (char *)malloc((size_t)sz + 1);
                        if (local_json && fread(local_json, 1, (size_t)sz, f) == (size_t)sz) {
                            local_json[sz] = '\0';
                            local_len = (size_t)sz;
                        } else {
                            free(local_json);
                            local_json = NULL;
                        }
                    }
                }
                fclose(f);
            }
        }
        if (!local_json) {
            q_strlcpy(out->error,
                      "No internal update manifest is available. Push update-manifest.json next to "
                      "QarchDesktop.exe or compile QARCH_UPDATE_MANIFEST_URL into the release.",
                      sizeof(out->error));
            q_strlcpy(out->status_text, "Not configured", sizeof(out->status_text));
            return false;
        }
    }

    if (url && url[0] &&
        !q_starts_with_ci(url, "https://") && !q_starts_with_ci(url, "http://127.0.0.1") && !q_starts_with_ci(url, "http://localhost")) {
        q_strlcpy(out->error, "Manifest URL must use HTTPS (except localhost testing).", sizeof(out->error));
        q_strlcpy(out->status_text, "Invalid feed URL", sizeof(out->status_text));
        return false;
    }

    if (url && url[0] && settings && !force && qupdate_should_use_cache(settings->update_last_checked, now, false) &&
        settings->update_cached_version[0]) {
        out->checked = true;
        out->from_cache = true;
        out->checked_at = settings->update_last_checked;
        out->manifest.valid = true;
        q_strlcpy(out->manifest.version, settings->update_cached_version, sizeof(out->manifest.version));
        q_strlcpy(out->manifest.release_date, settings->update_cached_date, sizeof(out->manifest.release_date));
        q_strlcpy(out->manifest.sha256, settings->update_cached_sha256, sizeof(out->manifest.sha256));
        q_strlcpy(out->manifest.download_url, settings->update_cached_download_url, sizeof(out->manifest.download_url));
        q_strlcpy(out->manifest.notes, settings->update_cached_notes, sizeof(out->manifest.notes));
        out->update_available = (qupdate_compare_semver(QARCH_APP_VERSION, out->manifest.version) < 0);
        snprintf(out->status_text, sizeof(out->status_text),
                 out->update_available ? "Update available: v%s (cached)" : "Up to date (v%s cached)",
                 out->manifest.version);
        return true;
    }

    if (url && url[0] && settings && force && qupdate_is_rate_limited(settings->update_last_checked, now)) {
        q_strlcpy(out->error, "Update recheck rate-limited; please wait a few seconds before trying again.", sizeof(out->error));
        q_strlcpy(out->status_text, "Rate-limited", sizeof(out->status_text));
        return false;
    }

    bool parsed = false;
    if (local_json) {
        parsed = qupdate_parse_manifest_json(local_json, local_len, &out->manifest, out->error, sizeof(out->error));
        free(local_json);
        local_json = NULL;
    } else {
        QHttpResponse resp;
        memset(&resp, 0, sizeof(resp));
        char err[256] = "";
        if (!qsys_http_get(url, "QarchDesktop-Updater/1.0", proxy_server, 12000, &resp, err, sizeof(err))) {
            qsys_http_response_free(&resp);
            q_strlcpy(out->error, err[0] ? err : "Failed to fetch update manifest", sizeof(out->error));
            q_strlcpy(out->status_text, "Check failed", sizeof(out->status_text));
            return false;
        }
        if (resp.status_code < 200 || resp.status_code >= 300) {
            snprintf(out->error, sizeof(out->error), "Update server returned HTTP %d", resp.status_code);
            q_strlcpy(out->status_text, "Check failed", sizeof(out->status_text));
            qsys_http_response_free(&resp);
            return false;
        }
        parsed = qupdate_parse_manifest_json(resp.body, resp.body_len, &out->manifest, out->error, sizeof(out->error));
        qsys_http_response_free(&resp);
    }
    if (!parsed) {
        q_strlcpy(out->status_text, "Invalid manifest", sizeof(out->status_text));
        return false;
    }

    out->checked = true;
    out->checked_at = now;
    out->update_available = (qupdate_compare_semver(QARCH_APP_VERSION, out->manifest.version) < 0);
    snprintf(out->status_text, sizeof(out->status_text),
             out->update_available ? "Update v%s available" : "You are running the latest version (v%s)",
             out->update_available ? out->manifest.version : QARCH_APP_VERSION);

    if (settings) {
        settings->update_last_checked = now;
        q_strlcpy(settings->update_cached_version, out->manifest.version, sizeof(settings->update_cached_version));
        q_strlcpy(settings->update_cached_date, out->manifest.release_date, sizeof(settings->update_cached_date));
        q_strlcpy(settings->update_cached_sha256, out->manifest.sha256, sizeof(settings->update_cached_sha256));
        q_strlcpy(settings->update_cached_download_url, out->manifest.download_url, sizeof(settings->update_cached_download_url));
        q_strlcpy(settings->update_cached_notes, out->manifest.notes, sizeof(settings->update_cached_notes));
    }
    return true;
}

bool qupdate_compute_sha256_file(const char *path_utf8, char *out_hex65, char *out_err, size_t err_cap) {
    if (out_err && err_cap) out_err[0] = '\0';
    if (!path_utf8 || !path_utf8[0] || !out_hex65) return false;
    out_hex65[0] = '\0';

    wchar_t wpath[512];
    if (MultiByteToWideChar(CP_UTF8, 0, path_utf8, -1, wpath, 512) <= 0) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid file path");
        return false;
    }

    HANDLE hf = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Cannot open file for SHA-256 verification");
        return false;
    }

    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    DWORD hash_len = 0, cb_data = 0;
    NTSTATUS st = BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0);
    if (st != 0) {
        CloseHandle(hf);
        if (out_err && err_cap) snprintf(out_err, err_cap, "BCrypt SHA256 provider failed");
        return false;
    }
    st = BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, (PUCHAR)&hash_len, sizeof(DWORD), &cb_data, 0);
    if (st == 0 && hash_len == 32) {
        st = BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0);
    }
    if (st != 0 || !hHash) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        CloseHandle(hf);
        if (out_err && err_cap) snprintf(out_err, err_cap, "BCryptCreateHash failed");
        return false;
    }

    uint8_t buf[16384];
    DWORD rd = 0;
    bool io_ok = true;
    while (ReadFile(hf, buf, sizeof(buf), &rd, NULL)) {
        if (rd == 0) break;
        if (BCryptHashData(hHash, buf, rd, 0) != 0) {
            io_ok = false;
            break;
        }
    }
    CloseHandle(hf);

    uint8_t digest[32];
    if (io_ok && BCryptFinishHash(hHash, digest, sizeof(digest), 0) == 0) {
        static const char hex[] = "0123456789abcdef";
        for (int i = 0; i < 32; i++) {
            out_hex65[i * 2 + 0] = hex[(digest[i] >> 4) & 0xF];
            out_hex65[i * 2 + 1] = hex[digest[i] & 0xF];
        }
        out_hex65[64] = '\0';
    } else {
        io_ok = false;
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed computing SHA-256 digest");
    }

    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return io_ok;
}

/* ---- Dynamic WinVerifyTrust (Authenticode) ABI without extra MinGW import lib ---- */
typedef struct Q_WINTRUST_FILE_INFO {
    DWORD cbStruct;
    LPCWSTR pcwszFilePath;
    HANDLE hFile;
    GUID *pgKnownSubject;
} Q_WINTRUST_FILE_INFO;

typedef struct Q_WINTRUST_DATA {
    DWORD cbStruct;
    LPVOID pPolicyCallbackData;
    LPVOID pSIPClientData;
    DWORD dwUIChoice;
    DWORD fdwRevocationChecks;
    DWORD dwUnionChoice;
    Q_WINTRUST_FILE_INFO *pFile;
    DWORD dwStateAction;
    HANDLE hWVTStateData;
    WCHAR *pwszURLReference;
    DWORD dwProvFlags;
    DWORD dwUIContext;
} Q_WINTRUST_DATA;

typedef LONG (WINAPI *PFN_WinVerifyTrust)(HWND, GUID *, LPVOID);

bool qupdate_verify_authenticode(const char *path_utf8, char *out_err, size_t err_cap) {
    if (out_err && err_cap) out_err[0] = '\0';
    if (!path_utf8 || !path_utf8[0]) return false;

    wchar_t wpath[512];
    if (MultiByteToWideChar(CP_UTF8, 0, path_utf8, -1, wpath, 512) <= 0) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid installer path");
        return false;
    }

    HMODULE wt = LoadLibraryW(L"wintrust.dll");
    if (!wt) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "wintrust.dll unavailable");
        return false;
    }
    PFN_WinVerifyTrust pVerify = (PFN_WinVerifyTrust)(void *)GetProcAddress(wt, "WinVerifyTrust");
    if (!pVerify) {
        FreeLibrary(wt);
        if (out_err && err_cap) snprintf(out_err, err_cap, "WinVerifyTrust entry point missing");
        return false;
    }

    GUID action = { 0xaac56b, 0xcd44, 0x11d0, { 0x8c, 0xc2, 0x00, 0xc0, 0x4f, 0xc2, 0x95, 0xee } };
    Q_WINTRUST_FILE_INFO fi;
    memset(&fi, 0, sizeof(fi));
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = wpath;

    Q_WINTRUST_DATA wd;
    memset(&wd, 0, sizeof(wd));
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = 2; /* WTD_UI_NONE */
    wd.fdwRevocationChecks = 0; /* WTD_REVOKE_NONE */
    wd.dwUnionChoice = 1; /* WTD_CHOICE_FILE */
    wd.pFile = &fi;
    wd.dwStateAction = 1; /* WTD_STATEACTION_VERIFY */

    LONG st = pVerify((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    wd.dwStateAction = 2; /* WTD_STATEACTION_CLOSE */
    pVerify((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    FreeLibrary(wt);

    if (st != ERROR_SUCCESS) {
        if (out_err && err_cap) {
            snprintf(out_err, err_cap,
                     "Authenticode digital signature verification failed (0x%08lx); installation blocked.",
                     (unsigned long)st);
        }
        return false;
    }
    return true;
}

bool qupdate_download_and_verify(
    const QUpdateManifest *m,
    const char *proxy_server,
    char *out_verified_path,
    size_t path_cap,
    char *out_err,
    size_t err_cap)
{
    if (out_err && err_cap) out_err[0] = '\0';
    if (out_verified_path && path_cap) out_verified_path[0] = '\0';
    if (!m || !m->valid || !m->download_url[0] || !m->sha256[0]) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "No valid update manifest to download");
        return false;
    }

    QHttpResponse resp;
    memset(&resp, 0, sizeof(resp));
    if (!qsys_http_get(m->download_url, "QarchDesktop-Updater/1.0", proxy_server, 60000, &resp, out_err, err_cap)) {
        qsys_http_response_free(&resp);
        return false;
    }
    if (resp.status_code < 200 || resp.status_code >= 300 || !resp.body || resp.body_len == 0) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Download failed with HTTP %d", resp.status_code);
        qsys_http_response_free(&resp);
        return false;
    }

    char tmp_dir[MAX_PATH] = "";
    GetTempPathA(MAX_PATH, tmp_dir);
    char pkg_path[512];
    snprintf(pkg_path, sizeof(pkg_path), "%sQarchDesktop-update-%s.exe", tmp_dir, m->version);
    bool wrote = qsys_write_file_atomic(pkg_path, resp.body, resp.body_len);
    qsys_http_response_free(&resp);
    if (!wrote) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed writing update package to temp folder");
        return false;
    }

    char actual_sha[68] = "";
    if (!qupdate_compute_sha256_file(pkg_path, actual_sha, out_err, err_cap)) {
        DeleteFileA(pkg_path);
        return false;
    }
    if (!q_strieq(actual_sha, m->sha256)) {
        DeleteFileA(pkg_path);
        if (out_err && err_cap) {
            snprintf(out_err, err_cap, "SHA-256 checksum mismatch (expected %s, got %s)", m->sha256, actual_sha);
        }
        return false;
    }

    if (!qupdate_verify_authenticode(pkg_path, out_err, err_cap)) {
        DeleteFileA(pkg_path);
        return false;
    }

    if (out_verified_path && path_cap) q_strlcpy(out_verified_path, pkg_path, path_cap);
    return true;
}
