#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include "sys/win_sys.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static WCHAR *http_utf8_to_wide(const char *s) {
    if (!s) return NULL;
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    WCHAR *w = (WCHAR *)malloc((size_t)n * sizeof(WCHAR));
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

static char *http_wide_to_utf8(const WCHAR *w) {
    if (!w) return NULL;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char *s = (char *)malloc((size_t)n);
    if (!s) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

static void parse_subscription_userinfo(const char *hdr, QHttpResponse *r) {
    if (!hdr) return;
    char *copy = q_strdup(hdr);
    if (!copy) return;

    char *tok = copy;
    while (tok && *tok) {
        char *semi = strchr(tok, ';');
        if (semi) *semi = 0;
        char *eq = strchr(tok, '=');
        if (eq) {
            *eq = 0;
            char *k = q_trim_inplace(tok);
            char *v = q_trim_inplace(eq + 1);
            int64_t val = _strtoi64(v, NULL, 10);
            if (q_strieq(k, "upload")) { r->sub_upload = val; r->has_sub_info = true; }
            else if (q_strieq(k, "download")) { r->sub_download = val; r->has_sub_info = true; }
            else if (q_strieq(k, "total")) { r->sub_total = val; r->has_sub_info = true; }
            else if (q_strieq(k, "expire")) { r->sub_expire = val; r->has_sub_info = true; }
        }
        tok = semi ? (semi + 1) : NULL;
    }
    free(copy);
}

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef WINHTTP_OPTION_DECOMPRESSION
#define WINHTTP_OPTION_DECOMPRESSION 118
#endif
#ifndef WINHTTP_DECOMPRESSION_FLAG_ALL
#define WINHTTP_DECOMPRESSION_FLAG_ALL (0x00000001u | 0x00000002u)
#endif
#ifndef WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS
#define WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS 2
#endif

static const char *winhttp_err_hint(DWORD code) {
    switch (code) {
    case 12002: return "Request timed out";
    case 12007: return "Host name could not be resolved (DNS)";
    case 12029: return "Could not connect to server";
    case 12030: return "Connection aborted by peer";
    case 12152: return "Invalid HTTP server response";
    case 12175: return "TLS security / certificate error";
    default:    return "HTTP error";
    }
}

static char *decode_profile_title(const char *raw) {
    if (!raw || !*raw) return NULL;
    if (q_starts_with_ci(raw, "base64:")) {
        const char *b64 = raw + 7;
        uint8_t *dec = NULL;
        size_t dlen = 0;
        if (q_base64_decode(b64, strlen(b64), &dec, &dlen) && dlen > 0) {
            char *s = q_strndup((const char *)dec, dlen);
            free(dec);
            if (s) { q_trim_inplace(s); return s; }
        }
        free(dec);
    }
    return q_strdup(raw);
}

bool qsys_http_get(
    const char *url_utf8,
    const char *user_agent,
    const char *proxy_server,
    uint32_t timeout_ms,
    QHttpResponse *out_resp,
    char *out_err,
    size_t err_cap)
{
    memset(out_resp, 0, sizeof(*out_resp));
    if (!url_utf8 || !url_utf8[0]) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Empty URL");
        return false;
    }

    WCHAR *wurl = http_utf8_to_wide(url_utf8);
    if (!wurl) return false;

    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    WCHAR host[256] = L"";
    WCHAR path[4096] = L"";
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 4096;

    if (!WinHttpCrackUrl(wurl, (DWORD)wcslen(wurl), 0, &uc)) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid URL (%lu)", (unsigned long)GetLastError());
        free(wurl);
        return false;
    }
    free(wurl);

    bool force_direct = (proxy_server && strcmp(proxy_server, "direct://") == 0);
    WCHAR *wua = http_utf8_to_wide((user_agent && user_agent[0]) ? user_agent : "QarchDesktop/1.0 (sing-box)");
    WCHAR *wproxy = (!force_direct && proxy_server && proxy_server[0]) ? http_utf8_to_wide(proxy_server) : NULL;

    HINTERNET hSession = WinHttpOpen(
        wua ? wua : L"QarchDesktop/1.0",
        force_direct ? WINHTTP_ACCESS_TYPE_NO_PROXY :
                       (wproxy ? WINHTTP_ACCESS_TYPE_NAMED_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY),
        wproxy ? wproxy : WINHTTP_NO_PROXY_NAME,
        wproxy ? L"<local>" : WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession && !wproxy) {
        hSession = WinHttpOpen(
            wua ? wua : L"QarchDesktop/1.0",
            WINHTTP_ACCESS_TYPE_NO_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
    }
    free(wua);
    free(wproxy);

    if (!hSession) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "WinHttpOpen failed (%lu)", (unsigned long)GetLastError());
        return false;
    }

    DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(hSession, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    int to = (int)(timeout_ms ? timeout_ms : 20000);
    WinHttpSetTimeouts(hSession, to, to, to, to);

    HINTERNET hConn = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConn) {
        DWORD ec = GetLastError();
        if (out_err && err_cap) snprintf(out_err, err_cap, "%s (%lu)", winhttp_err_hint(ec), (unsigned long)ec);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD flags = WINHTTP_FLAG_REFRESH;
    if (uc.nScheme == INTERNET_SCHEME_HTTPS) flags |= WINHTTP_FLAG_SECURE;

    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", path[0] ? path : L"/", NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        DWORD ec = GetLastError();
        if (out_err && err_cap) snprintf(out_err, err_cap, "WinHttpOpenRequest failed (%lu)", (unsigned long)ec);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSession);
        return false;
    }

    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(hReq, NULL);
    if (!ok) {
        DWORD ec = GetLastError();
        if (out_err && err_cap) snprintf(out_err, err_cap, "%s (%lu)", winhttp_err_hint(ec), (unsigned long)ec);
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD status = 0;
    DWORD sz = sizeof(status);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX)) {
        out_resp->status_code = (int)status;
    }

    WCHAR wsub[512];
    sz = sizeof(wsub);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CUSTOM, L"Subscription-Userinfo", wsub, &sz, WINHTTP_NO_HEADER_INDEX)) {
        char *sub = http_wide_to_utf8(wsub);
        parse_subscription_userinfo(sub, out_resp);
        free(sub);
    }

    WCHAR wtitle[512];
    sz = sizeof(wtitle);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CUSTOM, L"Profile-Title", wtitle, &sz, WINHTTP_NO_HEADER_INDEX)) {
        char *raw_t = http_wide_to_utf8(wtitle);
        out_resp->profile_title = decode_profile_title(raw_t);
        free(raw_t);
    }

    QBuf body;
    qbuf_init(&body);
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hReq, &avail)) break;
        if (avail == 0) break;
        if (avail > 1024 * 1024) avail = 1024 * 1024;
        if (!qbuf_reserve(&body, avail + 1)) { ok = FALSE; break; }
        DWORD got = 0;
        if (!WinHttpReadData(hReq, body.data + body.len, avail, &got) || got == 0) break;
        body.len += got;
        body.data[body.len] = '\0';
        if (body.len > 32 * 1024 * 1024) break;
    }
    if (body.data) body.data[body.len] = '\0';

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSession);

    if (!ok || out_resp->status_code < 200 || out_resp->status_code >= 300) {
        if (out_err && err_cap) {
            snprintf(out_err, err_cap, "HTTP %d fetching subscription", out_resp->status_code);
        }
        qbuf_free(&body);
        qsys_http_response_free(out_resp);
        return false;
    }

    out_resp->body = qbuf_detach(&body, &out_resp->body_len);
    return out_resp->body != NULL;
}

bool qsys_http_post(
    const char *url_utf8,
    const char *user_agent,
    const char *post_data,
    size_t post_data_len,
    const char *content_type,
    uint32_t timeout_ms,
    QHttpResponse *out_resp,
    char *out_err,
    size_t err_cap)
{
    memset(out_resp, 0, sizeof(*out_resp));
    if (!url_utf8 || !url_utf8[0]) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Empty URL");
        return false;
    }

    WCHAR *wurl = http_utf8_to_wide(url_utf8);
    if (!wurl) return false;

    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    WCHAR host[256] = L"";
    WCHAR path[4096] = L"";
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 4096;

    if (!WinHttpCrackUrl(wurl, (DWORD)wcslen(wurl), 0, &uc)) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid URL (%lu)", (unsigned long)GetLastError());
        free(wurl);
        return false;
    }
    free(wurl);

    WCHAR *wua = http_utf8_to_wide((user_agent && user_agent[0]) ? user_agent : "QarchDesktop/1.0");
    HINTERNET hSession = WinHttpOpen(
        wua ? wua : L"QarchDesktop/1.0",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        hSession = WinHttpOpen(
            wua ? wua : L"QarchDesktop/1.0",
            WINHTTP_ACCESS_TYPE_NO_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
    }
    free(wua);

    if (!hSession) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "WinHttpOpen failed (%lu)", (unsigned long)GetLastError());
        return false;
    }

    DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(hSession, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    int to = (int)(timeout_ms ? timeout_ms : 20000);
    WinHttpSetTimeouts(hSession, to, to, to, to);

    HINTERNET hConn = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConn) {
        DWORD ec = GetLastError();
        if (out_err && err_cap) snprintf(out_err, err_cap, "%s (%lu)", winhttp_err_hint(ec), (unsigned long)ec);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD flags = WINHTTP_FLAG_REFRESH;
    if (uc.nScheme == INTERNET_SCHEME_HTTPS) flags |= WINHTTP_FLAG_SECURE;

    HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", path[0] ? path : L"/", NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        DWORD ec = GetLastError();
        if (out_err && err_cap) snprintf(out_err, err_cap, "WinHttpOpenRequest failed (%lu)", (unsigned long)ec);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSession);
        return false;
    }

    char hdrs[256];
    snprintf(hdrs, sizeof(hdrs), "Content-Type: %s\r\n", (content_type && content_type[0]) ? content_type : "application/json");
    WCHAR *whdrs = http_utf8_to_wide(hdrs);

    BOOL ok = WinHttpSendRequest(hReq, whdrs ? whdrs : WINHTTP_NO_ADDITIONAL_HEADERS, -1L,
                                 (LPVOID)post_data, (DWORD)post_data_len, (DWORD)post_data_len, 0) &&
              WinHttpReceiveResponse(hReq, NULL);
    free(whdrs);

    if (!ok) {
        DWORD ec = GetLastError();
        if (out_err && err_cap) snprintf(out_err, err_cap, "%s (%lu)", winhttp_err_hint(ec), (unsigned long)ec);
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD status = 0;
    DWORD sz = sizeof(status);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX)) {
        out_resp->status_code = (int)status;
    }

    QBuf body;
    qbuf_init(&body);
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hReq, &avail)) break;
        if (avail == 0) break;
        if (avail > 1024 * 1024) avail = 1024 * 1024;
        if (!qbuf_reserve(&body, avail + 1)) { ok = FALSE; break; }
        DWORD got = 0;
        if (!WinHttpReadData(hReq, body.data + body.len, avail, &got) || got == 0) break;
        body.len += got;
        body.data[body.len] = '\0';
        if (body.len > 16 * 1024 * 1024) break;
    }
    if (body.data) body.data[body.len] = '\0';

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSession);

    if (!ok || out_resp->status_code < 200 || out_resp->status_code >= 300) {
        if (out_err && err_cap) {
            snprintf(out_err, err_cap, "HTTP %d returned by relay", out_resp->status_code);
        }
        qbuf_free(&body);
        qsys_http_response_free(out_resp);
        return false;
    }

    out_resp->body = qbuf_detach(&body, &out_resp->body_len);
    return out_resp->body != NULL;
}

void qsys_http_response_free(QHttpResponse *r) {
    if (!r) return;
    free(r->body);
    free(r->profile_title);
    memset(r, 0, sizeof(*r));
}
