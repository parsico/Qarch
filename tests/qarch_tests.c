#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "core/config_gen.h"
#include "core/link_parser.h"
#include "core/models.h"
#include "core/policy.h"
#include "core/storage.h"
#include "core/updater.h"
#include "ipc/core_manager.h"
#include "ipc/libcore_pb.h"
#include "sys/ai_enforcer_win.h"
#include "sys/app_discovery_win.h"
#include "sys/geo_ip.h"
#include "sys/hotspot_win.h"
#include "sys/power_win.h"
#include "sys/win_sys.h"
#include "ui/svg_assets.h"
#include "util/json.h"
#include "util/qr.h"
#include "util/str_util.h"

#include <cui/cui.h>
#include <cui/cui_render.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool has_destination(const QJsonVal *items, const char *key, const char *value,
                            const char *field, const char *target) {
    if (!items) return false;
    for (size_t i = 0; i < items->u.arr.count; ++i) {
        const QJsonVal *item = items->u.arr.items[i];
        if (strcmp(qj_obj_get_str(item, field, ""), target)) continue;
        const QJsonVal *a = qj_obj_get(item, key);
        if (!a) continue;
        for (size_t j = 0; j < a->u.arr.count; ++j)
            if (!strcmp(a->u.arr.items[j]->u.string, value)) return true;
    }
    return false;
}

static int g_tests_run = 0;
static int g_tests_failed = 0;

#define QTEST_ASSERT(cond, msg) do { \
    g_tests_run++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); \
        g_tests_failed++; \
        return false; \
    } \
} while (0)

static bool make_temp_dir(const char *suffix, char *out, size_t cap) {
    char tmp[MAX_PATH] = "";
    DWORD n = GetTempPathA(MAX_PATH, tmp);
    if (n == 0 || n >= MAX_PATH) return false;
    snprintf(out, cap, "%sqarch_test_%lu_%s", tmp, (unsigned long)GetCurrentProcessId(), suffix);
    return qsys_ensure_dir(out);
}

static void remove_dir_simple(const char *dir) {
    if (!dir || !dir[0]) return;
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            char full[512];
            snprintf(full, sizeof(full), "%s\\%s", dir, fd.cFileName);
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                DeleteFileA(full);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

/* ---- 1. String & Crypto Utility Tests ---- */

static bool test_str_util(void) {
    char *enc = q_url_encode("Hello World/Test?a=1+2");
    QTEST_ASSERT(enc != NULL, "q_url_encode non-null");
    char *dec = q_url_decode(enc, strlen(enc));
    QTEST_ASSERT(dec != NULL && strcmp(dec, "Hello World/Test?a=1+2") == 0, "url encode/decode roundtrip");
    free(enc);
    free(dec);

    const uint8_t raw[] = { 0x01, 0x02, 0xFB, 0xFC, 0xFF, 0x10 };
    char *b64 = q_base64_encode(raw, sizeof(raw), true, false);
    QTEST_ASSERT(b64 != NULL && strchr(b64, '+') == NULL && strchr(b64, '/') == NULL && strchr(b64, '=') == NULL,
                 "url-safe unpadded base64");
    uint8_t *bdec = NULL;
    size_t bdlen = 0;
    QTEST_ASSERT(q_base64_decode(b64, strlen(b64), &bdec, &bdlen), "base64 decode url-safe");
    QTEST_ASSERT(bdlen == sizeof(raw) && memcmp(bdec, raw, sizeof(raw)) == 0, "base64 roundtrip exact");
    free(b64);
    free(bdec);

    char u1[48], u2[48];
    q_gen_uuid(u1, sizeof(u1));
    q_gen_uuid(u2, sizeof(u2));
    QTEST_ASSERT(strlen(u1) == 36 && u1[8] == '-' && u1[13] == '-' && u1[14] == '4' && u1[18] == '-',
                 "uuid v4 format");
    QTEST_ASSERT(strcmp(u1, u2) != 0, "uuids unique");

    char fmt[32];
    q_format_bytes(1536, fmt, sizeof(fmt));
    QTEST_ASSERT(strstr(fmt, "KiB") != NULL, "format bytes KiB");

    /* q_extract_core_error */
    char ex[512] = "";
    const char *sb_err = "configure outbound[0]: decode config at {\n"
                         "  \"type\": \"wireguard\",\n"
                         "  \"peers\": [{\"note\": \"ignore } inside string\"}]\n"
                         "}: peers[0].allowed_ips: missing CIDR";
    q_extract_core_error(sb_err, ex, sizeof(ex));
    QTEST_ASSERT(strcmp(ex, "configure outbound[0]: peers[0].allowed_ips: missing CIDR") == 0,
                 "extract core error strips balanced json with strings");

    const char *trunc_err = "Start error: configure outbound[0]: decode config at {\"type\":\"vless\",\"tls\":{";
    q_extract_core_error(trunc_err, ex, sizeof(ex));
    QTEST_ASSERT(strstr(ex, "configure outbound[0]") != NULL && strchr(ex, '{') == NULL,
                 "extract core error handles truncated json");
    return true;
}

/* ---- 2. JSON Parser & Emitter Tests ---- */

static bool test_json(void) {
    const char *bom_json = "\xEF\xBB\xBF{\"name\":\"Qarch \\\"Test\\\"\",\"port\":443,\"ok\":true,\"arr\":[1,2,3]}";
    QJsonVal *v = qj_parse(bom_json, strlen(bom_json));
    QTEST_ASSERT(v != NULL && v->type == QJSON_OBJECT, "parse JSON with UTF-8 BOM");
    QTEST_ASSERT(strcmp(qj_obj_get_str(v, "name", ""), "Qarch \"Test\"") == 0, "json escaped quotes");
    QTEST_ASSERT(qj_obj_get_int(v, "port", 0) == 443, "json int");
    QTEST_ASSERT(qj_obj_get_bool(v, "ok", false) == true, "json bool");

    const QJsonVal *arr = qj_obj_get(v, "arr");
    QTEST_ASSERT(arr && arr->type == QJSON_ARRAY && arr->u.arr.count == 3, "json array");

    char *pretty = qj_stringify(v, true);
    QTEST_ASSERT(pretty != NULL, "stringify pretty");
    QJsonVal *v2 = qj_parse(pretty, strlen(pretty));
    QTEST_ASSERT(v2 != NULL && strcmp(qj_obj_get_str(v2, "name", ""), "Qarch \"Test\"") == 0, "json roundtrip");

    free(pretty);
    qj_free(v2);
    qj_free(v);
    return true;
}

/* ---- 3. Link & Subscription Parser Tests ---- */

static bool test_link_parser(void) {
    char feed[512];
    QTEST_ASSERT(qlink_subscription_url(" https://example.com/sub/token ",feed,sizeof(feed)) && strcmp(feed,"https://example.com/sub/token")==0,"detect subscription and trim whitespace");
    QTEST_ASSERT(!qlink_subscription_url("vless://id@example.com:443",feed,sizeof(feed)),"VLESS is a configuration");
    QTEST_ASSERT(!qlink_subscription_url("http://user:pass@example.com:8080",feed,sizeof(feed)),"authenticated HTTP proxy stays a configuration");
    QTEST_ASSERT(!qlink_subscription_url("http://example.com:8080",feed,sizeof(feed)),"bare HTTP proxy host and port stays a configuration");
    QTEST_ASSERT(!qlink_subscription_url("https://a/sub\nhttps://b/sub",feed,sizeof(feed)),"multiple lines are not treated as a single subscription");

    QProfile p;
    char err[128] = "";

    /* VLESS Reality */
    qprofile_init(&p);
    QTEST_ASSERT(qlink_parse_single(
        "vless://b831381d-6324-4d53-ad4f-8cda48b30811@1.2.3.4:443?encryption=none&flow=xtls-rprx-vision&security=reality&sni=www.cloudflare.com&fp=chrome&pbk=k9vX2Key&sid=6ba85179#Germany%20Reality",
        &p, err, sizeof(err)), "parse vless reality");
    QTEST_ASSERT(p.proto == QPROTO_VLESS && strcmp(p.server, "1.2.3.4") == 0 && p.port == 443, "vless server/port");
    QTEST_ASSERT(strcmp(p.flow, "xtls-rprx-vision") == 0 && p.tls.reality_enabled && strcmp(p.tls.reality_short_id, "6ba85179") == 0, "vless reality fields");
    QTEST_ASSERT(strcmp(p.name, "Germany Reality") == 0, "vless remark");
    char *vless_out = qprofile_export_link(&p);
    QTEST_ASSERT(vless_out != NULL && strstr(vless_out, "security=reality") != NULL, "export vless reality");
    free(vless_out);
    qprofile_free(&p);

    /* VMess JSON (v2rayN format) */
    const char *vmess_raw_json = "{\"v\":\"2\",\"ps\":\"Tokyo WS\",\"add\":\"jp.example.com\",\"port\":\"443\",\"id\":\"11111111-2222-3333-4444-555555555555\",\"aid\":\"0\",\"net\":\"ws\",\"type\":\"none\",\"host\":\"cdn.jp.example.com\",\"path\":\"/ws\",\"tls\":\"tls\",\"sni\":\"jp.example.com\"}";
    char *vmess_b64 = q_base64_encode((const uint8_t *)vmess_raw_json, strlen(vmess_raw_json), false, true);
    char vmess_uri[1024];
    snprintf(vmess_uri, sizeof(vmess_uri), "vmess://%s", vmess_b64);
    free(vmess_b64);
    qprofile_init(&p);
    QTEST_ASSERT(qlink_parse_single(vmess_uri, &p, err, sizeof(err)), "parse vmess json");
    QTEST_ASSERT(p.proto == QPROTO_VMESS && strcmp(p.name, "Tokyo WS") == 0 && strcmp(p.transport.type, "ws") == 0 && strcmp(p.transport.path, "/ws") == 0, "vmess fields");
    qprofile_free(&p);

    /* Trojan + WS */
    qprofile_init(&p);
    QTEST_ASSERT(qlink_parse_single(
        "trojan://secretpass@nl.example.com:8443?type=ws&path=%2Ftrojan&host=nl.example.com&allowInsecure=1#NL%20Trojan",
        &p, err, sizeof(err)), "parse trojan");
    QTEST_ASSERT(p.proto == QPROTO_TROJAN && strcmp(p.password, "secretpass") == 0 && p.port == 8443 && p.tls.insecure, "trojan fields");
    qprofile_free(&p);

    /* Shadowsocks SIP002 with '+' inside base64 userinfo + plugin */
    qprofile_init(&p);
    QTEST_ASSERT(qlink_parse_single(
        "ss://MjAyMi1ibGFrZTMtYWVzLTEyOC1nY206QUJDREVGR0hJSktMTU5PUA==@ss.example.com:8388?plugin=obfs-local%3Bobfs%3Dtls#SS2022",
        &p, err, sizeof(err)), "parse ss sip002");
    QTEST_ASSERT(p.proto == QPROTO_SS && strcmp(p.method, "2022-blake3-aes-128-gcm") == 0 && strcmp(p.password, "ABCDEFGHIJKLMNOP") == 0, "ss method/password");
    QTEST_ASSERT(strcmp(p.plugin, "obfs-local") == 0 && strcmp(p.plugin_opts, "obfs=tls") == 0, "ss plugin");
    qprofile_free(&p);

    /* Hysteria2 with mport */
    qprofile_init(&p);
    QTEST_ASSERT(qlink_parse_single(
        "hy2://hy2pass@hy.example.com:443?mport=20000-20050&obfs=salamander&obfs-password=obfspw&sni=hy.example.com&upmbps=50&downmbps=200#Hy2Hop",
        &p, err, sizeof(err)), "parse hy2");
    QTEST_ASSERT(p.proto == QPROTO_HYSTERIA2 && strcmp(p.server_ports, "20000-20050") == 0 && strcmp(p.obfs_type, "salamander") == 0 && p.down_mbps == 200, "hy2 fields");
    qprofile_free(&p);

    /* WireGuard URL preserving '+' and '/' in base64 keys */
    qprofile_init(&p);
    QTEST_ASSERT(qlink_parse_single(
        "wg://162.159.192.1:2408?privatekey=yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=&publickey=bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo=&address=172.16.0.2/32&mtu=1280&reserved=12,34,56#WARP+Edge",
        &p, err, sizeof(err)), "parse wg uri");
    QTEST_ASSERT(p.proto == QPROTO_WIREGUARD && strchr(p.wg_private_key, '+') != NULL && strchr(p.wg_peer_public_key, '/') != NULL,
                 "wg preserves + and / in base64 keys");
    QTEST_ASSERT(strcmp(p.wg_reserved, "12,34,56") == 0 && p.wg_mtu == 1280, "wg reserved & mtu");
    qprofile_free(&p);

    /* WireGuard INI batch */
    const char *wg_ini =
        "[Interface]\n"
        "PrivateKey = yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=\n"
        "Address = 10.66.66.2/32, fd42:42:42::2/128\n"
        "MTU = 1380\n"
        "[Peer]\n"
        "PublicKey = bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo=\n"
        "Endpoint = wg.example.com:51820\n"
        "PersistentKeepalive = 25\n";
    QProfile *batch = NULL;
    int bcnt = 0;
    int added = qlink_parse_batch(wg_ini, "grp1", &batch, &bcnt, err, sizeof(err));
    QTEST_ASSERT(added == 1 && bcnt == 1 && batch[0].proto == QPROTO_WIREGUARD && batch[0].port == 51820 && batch[0].wg_mtu == 1380,
                 "parse wg ini");
    qprofile_free(&batch[0]);
    free(batch);

    /* Base64 multi-line subscription */
    const char *sub_plain =
        "trojan://p1@a.example.com:443#NodeA\n"
        "socks5://user:pw@b.example.com:1080#NodeB\n"
        "anytls://secret@c.example.com:443?sni=c.example.com#NodeC\n";
    char *sub_b64 = q_base64_encode((const uint8_t *)sub_plain, strlen(sub_plain), false, true);
    batch = NULL; bcnt = 0;
    added = qlink_parse_batch(sub_b64, "sub1", &batch, &bcnt, err, sizeof(err));
    free(sub_b64);
    QTEST_ASSERT(added == 3 && bcnt == 3, "parse base64 batch subscription");
    for (int i = 0; i < bcnt; i++) qprofile_free(&batch[i]);
    free(batch);

    /* VLESS PQ (ML-KEM encryption + ML-DSA-65 pqv + gRPC authority/multi/spx) -> Xray detection + export roundtrip */
    qprofile_init(&p);
    QTEST_ASSERT(qlink_parse_single(
        "vless://b831381d-6324-4d53-ad4f-8cda48b30811@pq.example.com:443?encryption=mlkem768x25519plus.native.0rtt.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&security=reality&sni=www.cloudflare.com&fp=chrome&pbk=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&sid=6ba85179&pqv=AQEBAQEBAQEBAQEBAQ&spx=%2Frandom&type=grpc&serviceName=tun&authority=api.example.com&mode=multi#PQ_gRPC",
        &p, err, sizeof(err)), "parse vless pq grpc link");
    QTEST_ASSERT(qprofile_needs_xray(&p) == true, "pq grpc needs xray");
    QTEST_ASSERT(strcmp(p.authority, "api.example.com") == 0 && strcmp(p.transport_mode, "multi") == 0 &&
                 strcmp(p.spider_x, "/random") == 0 && p.reality_pqv != NULL && p.vless_encryption != NULL,
                 "pq grpc fields parsed");
    char *pq_link = qprofile_export_link(&p);
    QTEST_ASSERT(pq_link && strstr(pq_link, "pqv=") && strstr(pq_link, "authority=") && strstr(pq_link, "mlkem768"),
                 "export vless pq link preserves pqv/authority/encryption");
    QProfile p2;
    qprofile_init(&p2);
    QTEST_ASSERT(qlink_parse_single(pq_link, &p2, err, sizeof(err)) && strcmp(p2.authority, "api.example.com") == 0,
                 "reparse exported pq link");
    qprofile_free(&p2);
    free(pq_link);
    qprofile_free(&p);

    /* splithttp/mkcp alias normalization + extra JSON */
    qprofile_init(&p);
    QTEST_ASSERT(qlink_parse_single(
        "vless://b831381d-6324-4d53-ad4f-8cda48b30811@xh.example.com:443?type=splithttp&path=%2Fxh&mode=packet-up&extra=%7B%22scMaxEachPostBytes%22%3A1000000%7D&security=tls#XHTTP",
        &p, err, sizeof(err)), "parse splithttp link");
    QTEST_ASSERT(strcmp(p.transport.type, "xhttp") == 0 && strcmp(p.transport_mode, "packet-up") == 0 &&
                 p.xhttp_extra && strstr(p.xhttp_extra, "scMaxEachPostBytes") != NULL && qprofile_needs_xray(&p),
                 "splithttp normalized to xhttp with extra");
    qprofile_free(&p);

    /* SIP008 JSON subscription */
    const char *sip008 = "{\"version\":1,\"servers\":[{\"remarks\":\"SIP008 Node\",\"server\":\"ss1.example.com\",\"server_port\":8388,\"method\":\"aes-256-gcm\",\"password\":\"pw1\"}]}";
    batch = NULL; bcnt = 0;
    added = qlink_parse_batch(sip008, "sub1", &batch, &bcnt, err, sizeof(err));
    QTEST_ASSERT(added == 1 && bcnt == 1 && batch[0].proto == QPROTO_SS && strcmp(batch[0].name, "SIP008 Node") == 0,
                 "parse SIP008 JSON");
    qprofile_free(&batch[0]); free(batch);

    /* Xray JSON subscription (outbounds) */
    const char *xray_sub = "{\"outbounds\":[{\"tag\":\"XrayPQ\",\"protocol\":\"vless\",\"settings\":{\"address\":\"x.example.com\",\"port\":443,\"id\":\"b831381d-6324-4d53-ad4f-8cda48b30811\",\"encryption\":\"mlkem768x25519plus.native.0rtt.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\"},\"streamSettings\":{\"network\":\"xhttp\",\"xhttpSettings\":{\"path\":\"/api\",\"mode\":\"auto\"},\"security\":\"reality\",\"realitySettings\":{\"serverName\":\"www.cloudflare.com\",\"publicKey\":\"k9v\",\"shortId\":\"abcd\",\"mldsa65Verify\":\"pqv123\",\"spiderX\":\"/spx\"}}}]}";
    batch = NULL; bcnt = 0;
    added = qlink_parse_batch(xray_sub, "sub1", &batch, &bcnt, err, sizeof(err));
    QTEST_ASSERT(added == 1 && bcnt == 1 && batch[0].proto == QPROTO_VLESS &&
                 strcmp(batch[0].transport.type, "xhttp") == 0 && batch[0].reality_pqv &&
                 strcmp(batch[0].reality_pqv, "pqv123") == 0 && strcmp(batch[0].spider_x, "/spx") == 0,
                 "parse Xray JSON subscription");
    qprofile_free(&batch[0]); free(batch);

    /* Clash/Mihomo YAML subscription */
    const char *clash_yaml =
        "proxies:\n"
        "  - name: ClashVLESS\n"
        "    type: vless\n"
        "    server: cl.example.com\n"
        "    port: 443\n"
        "    uuid: b831381d-6324-4d53-ad4f-8cda48b30811\n"
        "    tls: true\n"
        "    network: grpc\n"
        "    servername: cl.example.com\n"
        "    grpc-opts:\n"
        "      grpc-service-name: mygrpc\n"
        "  - { name: ClashFlowTrojan, type: trojan, server: tr.example.com, port: 8443, password: sec, skip-cert-verify: true }\n";
    batch = NULL; bcnt = 0;
    added = qlink_parse_batch(clash_yaml, "sub1", &batch, &bcnt, err, sizeof(err));
    QTEST_ASSERT(added == 2 && bcnt == 2 && strcmp(batch[0].name, "ClashVLESS") == 0 &&
                 strcmp(batch[0].transport.type, "grpc") == 0 && strcmp(batch[0].transport.service_name, "mygrpc") == 0 &&
                 batch[1].proto == QPROTO_TROJAN && batch[1].tls.insecure == true,
                 "parse Clash YAML block and flow syntax");
    for (int i = 0; i < bcnt; i++) qprofile_free(&batch[i]);
    free(batch);

    /* HTML rejection */
    batch = NULL; bcnt = 0;
    added = qlink_parse_batch("<!DOCTYPE html><html><body>Forbidden</body></html>", "sub1", &batch, &bcnt, err, sizeof(err));
    QTEST_ASSERT(added == 0 && bcnt == 0 && err[0] != '\0', "HTML payload rejected cleanly");

    return true;
}

/* ---- 4. Storage Roundtrip Test ---- */

static bool test_storage(void) {
    char tdir[512];
    QTEST_ASSERT(make_temp_dir("store", tdir, sizeof(tdir)), "create temp dir for storage");

    QAppData d;
    qappdata_init_defaults(&d);
    QTEST_ASSERT(d.settings.auto_local_proxy == true, "auto_local_proxy defaults to true");
    d.settings.auto_local_proxy = false;
    d.settings.mixed_port = 12345;
    d.groups[0].auto_connect_best = true;
    q_strlcpy(d.dns.remote_dns, "https://1.1.1.1/dns-query", sizeof(d.dns.remote_dns));

    QProfile p;
    qprofile_init(&p);
    qlink_parse_single(
        "vless://b831381d-6324-4d53-ad4f-8cda48b30811@1.1.1.1:443?encryption=mlkem768x25519plus.native.0rtt.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&security=reality&sni=cf.example.com&pbk=pk&sid=12&pqv=pqvtest&spx=%2Fs&type=grpc&serviceName=g&authority=auth.ex&mode=multi#CFNode",
        &p, NULL, 0);
    q_strlcpy(p.group_id, d.groups[0].id, sizeof(p.group_id));
    qappdata_add_profile(&d, &p);
    q_strlcpy(d.settings.active_profile_id, p.id, sizeof(d.settings.active_profile_id));
    qprofile_free(&p);

    /* Storage roundtrip including Subscription metadata, Easy Bypass/DNS & Window Size */
    d.settings.mobile_layout = true;
    d.settings.window_width = 420;
    d.settings.window_height = 760;
    d.settings.remember_window_size = false;
    q_strlcpy(d.groups[0].sub_last_error, "HTTP 503 timeout", sizeof(d.groups[0].sub_last_error));
    d.groups[0].auto_update_minutes = 360;
    q_strlcpy(d.dns.bypass_domains, ".ir, .local, full:intra.test", sizeof(d.dns.bypass_domains));
    q_strlcpy(d.dns.bypass_ips, "192.168.0.0/16, 100.64.0.0/10", sizeof(d.dns.bypass_ips));
    q_strlcpy(d.dns.bypass_apps, "steam.exe, discord.exe", sizeof(d.dns.bypass_apps));
    d.dns.dns_routing = false;
    d.dns.disable_ipv6 = true;
    d.dns.block_ads = true;
    d.dns.dns_final_direct = true;
    q_strlcpy(d.dns.bypass_country, "ir", sizeof(d.dns.bypass_country));

    char err[128] = "";
    QTEST_ASSERT(qstorage_save(tdir, &d, err, sizeof(err)), "save storage");
    qappdata_free(&d);

    QAppData loaded;
    memset(&loaded, 0, sizeof(loaded));
    QTEST_ASSERT(qstorage_load(tdir, &loaded, err, sizeof(err)), "load storage");
    QTEST_ASSERT(loaded.settings.mixed_port == 12345 && loaded.settings.auto_local_proxy == false,
                 "loaded mixed port and auto_local_proxy");
    QTEST_ASSERT(loaded.settings.mobile_layout && loaded.settings.window_width == 420 && loaded.settings.window_height == 760 &&
                 loaded.settings.remember_window_size == false, "loaded window size fields");
    QTEST_ASSERT(loaded.groups[0].auto_connect_best == true &&
                 strcmp(loaded.groups[0].sub_last_error, "HTTP 503 timeout") == 0 &&
                 loaded.groups[0].auto_update_minutes == 360,
                 "loaded subscription fields");
    QTEST_ASSERT(loaded.profile_count == 1 && strcmp(loaded.profiles[0].name, "CFNode") == 0, "loaded profile");
    QTEST_ASSERT(loaded.profiles[0].reality_pqv && strcmp(loaded.profiles[0].reality_pqv, "pqvtest") == 0 &&
                 strcmp(loaded.profiles[0].authority, "auth.ex") == 0 &&
                 strcmp(loaded.profiles[0].transport_mode, "multi") == 0 &&
                 strcmp(loaded.profiles[0].spider_x, "/s") == 0,
                 "loaded PQ/Xray fields");
    QTEST_ASSERT(strcmp(loaded.dns.remote_dns, "https://1.1.1.1/dns-query") == 0 &&
                 strcmp(loaded.dns.bypass_domains, ".ir, .local, full:intra.test") == 0 &&
                 strcmp(loaded.dns.bypass_ips, "192.168.0.0/16, 100.64.0.0/10") == 0 &&
                 strcmp(loaded.dns.bypass_apps, "steam.exe, discord.exe") == 0 &&
                 loaded.dns.dns_routing == false && loaded.dns.disable_ipv6 == true &&
                 loaded.dns.block_ads == true && loaded.dns.dns_final_direct == true &&
                 strcmp(loaded.dns.bypass_country, "ir") == 0,
                 "loaded dns & easy bypass fields");

    /* Backward compatibility: older JSON without new fields keeps defaults (1024x606, remember=true, dns_routing=true) */
    char legacy_path[600];
    snprintf(legacy_path, sizeof(legacy_path), "%s\\qarch_desktop.json", tdir);
    FILE *lf = fopen(legacy_path, "wb");
    QTEST_ASSERT(lf != NULL, "write legacy json");
    fputs("{\"groups\":[{\"id\":\"default\",\"name\":\"Legacy\"}],\"profiles\":[],\"dns\":{\"remote_dns\":\"https://8.8.8.8/dns-query\"},\"settings\":{\"mixed_port\":2080}}", lf);
    fclose(lf);
    QAppData legacy;
    memset(&legacy, 0, sizeof(legacy));
    QTEST_ASSERT(qstorage_load(tdir, &legacy, err, sizeof(err)), "load legacy json");
    QTEST_ASSERT(legacy.settings.mobile_layout && legacy.settings.window_width == 420 && legacy.settings.window_height == 760 &&
                 legacy.settings.remember_window_size == true && legacy.dns.dns_routing == true &&
                 legacy.settings.auto_local_proxy == true,
                 "legacy json uses compact 420x760 layout and preserves DNS and proxy defaults");
    qappdata_free(&legacy);

    /* Group deletion clears dangling active_profile_id */
    QGroup g2;
    memset(&g2, 0, sizeof(g2));
    q_strlcpy(g2.id, "grp-2", sizeof(g2.id));
    q_strlcpy(g2.name, "Second", sizeof(g2.name));
    qappdata_add_group(&loaded, &g2);
    char rm_gid[48];
    q_strlcpy(rm_gid, loaded.groups[0].id, sizeof(rm_gid));
    qappdata_remove_group(&loaded, rm_gid);
    QTEST_ASSERT(loaded.settings.active_profile_id[0] == '\0' && loaded.profile_count == 0,
                 "removing group clears profiles and dangling active_profile_id");

    qappdata_free(&loaded);
    remove_dir_simple(tdir);
    return true;
}

/* ---- 5. Sing-Box Config Generator Structural Tests ---- */

static bool test_config_gen_structure(void) {
    QAppData d;
    qappdata_init_defaults(&d);
    char err[4096] = "";

    /* Check WireGuard placement in "endpoints" not "outbounds" */
    QProfile wg;
    qprofile_init(&wg);
    qlink_parse_single(
        "wg://162.159.192.1:2408?privatekey=yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=&publickey=bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo=&address=172.16.0.2/32&reserved=12,34,56#WGTest",
        &wg, err, sizeof(err));
    char *json_str = NULL;
    QTEST_ASSERT(qconfig_build_run(&d, &wg, false, &json_str, err, sizeof(err)), "build wg config");
    QJsonVal *root = qj_parse(json_str, strlen(json_str));
    QTEST_ASSERT(root != NULL, "parse generated wg json");

    const QJsonVal *eps = qj_obj_get(root, "endpoints");
    QTEST_ASSERT(eps && eps->type == QJSON_ARRAY && eps->u.arr.count == 1, "wg under endpoints array");
    const QJsonVal *ep0 = eps->u.arr.items[0];
    QTEST_ASSERT(strcmp(qj_obj_get_str(ep0, "type", ""), "wireguard") == 0 && strcmp(qj_obj_get_str(ep0, "tag", ""), "proxy") == 0,
                 "wg endpoint tag is proxy");
    const QJsonVal *svcs = qj_obj_get(root, "services");
    QTEST_ASSERT(svcs && svcs->type == QJSON_ARRAY && svcs->u.arr.count >= 1, "services api present");

    qj_free(root);
    free(json_str);
    qprofile_free(&wg);

    /* Check Hy2 port hopping array format "20000:20050" and no tls.utls */
    QProfile hy2;
    qprofile_init(&hy2);
    qlink_parse_single("hy2://pw@1.2.3.4:443?mport=20000-20050&sni=1.2.3.4#Hy2", &hy2, err, sizeof(err));
    hy2.tls.utls_enabled = true;
    q_strlcpy(hy2.tls.utls_fingerprint, "chrome", sizeof(hy2.tls.utls_fingerprint));
    QTEST_ASSERT(qconfig_build_run(&d, &hy2, false, &json_str, err, sizeof(err)), "build hy2 config");
    QTEST_ASSERT(strstr(json_str, "20000:20050") != NULL, "hy2 server_ports uses colon range");
    QTEST_ASSERT(strstr(json_str, "\"utls\"") == NULL, "quic protocol strips tls.utls");
    free(json_str);
    qprofile_free(&hy2);

    /* WireGuard bare IPv4/IPv6 CIDR normalization + WS ?ed=N + invalid VLESS flow strip */
    QProfile wg_bare;
    qprofile_init(&wg_bare);
    qlink_parse_single(
        "wg://162.159.192.1:2408?privatekey=yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=&publickey=bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo=&address=172.16.0.2,fd00::1#WGBare",
        &wg_bare, err, sizeof(err));
    QTEST_ASSERT(qconfig_build_run(&d, &wg_bare, true, &json_str, err, sizeof(err)), "build wg bare config");
    QTEST_ASSERT(strstr(json_str, "172.16.0.2/32") != NULL && strstr(json_str, "fd00::1/128") != NULL,
                 "bare wg ips normalized to CIDRs");
    free(json_str);
    qprofile_free(&wg_bare);

    QProfile bad_flow;
    qprofile_init(&bad_flow);
    qlink_parse_single(
        "vless://b831381d-6324-4d53-ad4f-8cda48b30811@ws.example.com:443?type=ws&path=/ws?ed=2048&flow=xtls-rprx-vision&security=tls#WSFlow",
        &bad_flow, err, sizeof(err));
    QTEST_ASSERT(qconfig_build_run(&d, &bad_flow, true, &json_str, err, sizeof(err)), "build ws config");
    QTEST_ASSERT(strstr(json_str, "\"flow\"") == NULL && strstr(json_str, "\"max_early_data\": 2048") != NULL,
                 "invalid flow stripped on ws and ?ed=2048 extracted");
    free(json_str);
    qprofile_free(&bad_flow);

    /* Xray PQ sidecar generation & mixed batch ports */
    QProfile pq;
    qprofile_init(&pq);
    qlink_parse_single(
        "vless://b831381d-6324-4d53-ad4f-8cda48b30811@pq.example.com:443?encryption=mlkem768x25519plus.native.0rtt.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&security=reality&sni=www.cloudflare.com&fp=chrome&pbk=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&sid=6ba85179&pqv=pqvabc&spx=%2Fx&type=grpc&serviceName=tun&authority=auth.ex&mode=multi#PQ",
        &pq, err, sizeof(err));
    q_strlcpy(d.dns.remote_dns, "8.8.8.8", sizeof(d.dns.remote_dns));
    QGeneratedConfig gen;
    QTEST_ASSERT(qconfig_build_run_ex(&d, &pq, false, &gen, err, sizeof(err)), "build xray sidecar run config");
    QTEST_ASSERT(gen.need_xray && gen.xray_json != NULL && gen.core_json != NULL, "need_xray sets xray_json");
    QTEST_ASSERT(strstr(gen.core_json, "\"type\": \"socks\"") != NULL &&
                 strstr(gen.core_json, "\"type\": \"https\"") != NULL &&
                 strstr(gen.core_json, "\"path\": \"/dns-query\"") != NULL,
                 "sing-box uses socks bridge and DoH dns for xray");
    QTEST_ASSERT(strstr(gen.xray_json, "\"mldsa65Verify\": \"pqvabc\"") != NULL &&
                 strstr(gen.xray_json, "\"authority\": \"auth.ex\"") != NULL &&
                 strstr(gen.xray_json, "\"multiMode\": true") != NULL,
                 "xray json contains pqv, grpc authority and multiMode");

    const QProfile *mix_ptrs[3] = { &pq, &pq, &hy2 };
    qprofile_init(&hy2);
    qlink_parse_single("hy2://pw@1.2.3.4:443?sni=1.2.3.4#Hy2", &hy2, err, sizeof(err));
    QGeneratedConfig bgen;
    char **btags = NULL;
    int btcnt = 0;
    QTEST_ASSERT(qconfig_build_batch_test_ex(&d, mix_ptrs, 3, &btags, &btcnt, &bgen, err, sizeof(err)),
                 "build mixed sing-box + xray batch config");
    QTEST_ASSERT(bgen.need_xray && btcnt == 3, "mixed batch needs xray and builds all 3 tags");
    QJsonVal *xdoc = qj_parse(bgen.xray_json, strlen(bgen.xray_json));
    QTEST_ASSERT(xdoc != NULL, "parse batch xray json");
    const QJsonVal *xinbs = qj_obj_get(xdoc, "inbounds");
    QTEST_ASSERT(xinbs && xinbs->type == QJSON_ARRAY && xinbs->u.arr.count == 2, "two xray socks bridge inbounds");
    int port0 = (int)qj_obj_get_int(xinbs->u.arr.items[0], "port", 0);
    int port1 = (int)qj_obj_get_int(xinbs->u.arr.items[1], "port", 0);
    QTEST_ASSERT(port0 > 0 && port1 > 0 && port0 != port1, "distinct reserved loopback ports for xray batch bridges");
    qj_free(xdoc);
    for (int i = 0; i < btcnt; i++) free(btags[i]);
    free(btags);
    qconfig_generated_free(&bgen);
    qconfig_generated_free(&gen);

    /* Single-profile JSON export helper (both Xray outbound & sing-box outbound) */
    char *single_pq_json = qconfig_build_profile_outbound_json(&pq);
    QTEST_ASSERT(single_pq_json && strstr(single_pq_json, "\"protocol\": \"vless\"") != NULL &&
                 strstr(single_pq_json, "mlkem768x25519plus") != NULL,
                 "qconfig_build_profile_outbound_json exports valid xray vless json");
    free(single_pq_json);
    char *single_hy2_json = qconfig_build_profile_outbound_json(&hy2);
    QTEST_ASSERT(single_hy2_json && strstr(single_hy2_json, "\"type\": \"hysteria2\"") != NULL,
                 "qconfig_build_profile_outbound_json exports valid sing-box hysteria2 json");
    free(single_hy2_json);

    /* Easy Bypass compilation: bypass_domains / ips / apps / block_ads / disable_ipv6 / bypass_country / rule_set + TUN route_exclude */
    q_strlcpy(d.dns.bypass_domains, ".local, full:exact.test, keyword:intranet, regex:^intra\\.", sizeof(d.dns.bypass_domains));
    q_strlcpy(d.dns.bypass_ips, "192.168.0.0/16, 100.64.0.0/10", sizeof(d.dns.bypass_ips));
    q_strlcpy(d.dns.bypass_apps, "steam.exe, discord.exe", sizeof(d.dns.bypass_apps));
    d.dns.dns_routing = true;
    d.dns.disable_ipv6 = true;
    d.dns.block_ads = true;
    d.dns.dns_final_direct = true;
    q_strlcpy(d.dns.bypass_country, "ir", sizeof(d.dns.bypass_country));
    qsettings_set_conn_mode(&d.settings, &d.dns, QMODE_TUN);

    QRouteRule rs_rule = { .enabled = true, .action = QACTION_BLOCK };
    q_strlcpy(rs_rule.name, "Custom SRS", sizeof(rs_rule.name));
    q_strlcpy(rs_rule.match_type, "rule_set", sizeof(rs_rule.match_type));
    q_strlcpy(rs_rule.match_value, "throne-adblocksingbox", sizeof(rs_rule.match_value));
    qappdata_add_rule(&d, &rs_rule);

    char *bp_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&d, &hy2, true, &bp_cfg, err, sizeof(err)), "build Easy Bypass + TUN config");
    QTEST_ASSERT(strstr(bp_cfg, "\"process_name\"") != NULL && strstr(bp_cfg, "steam.exe") != NULL,
                 "Easy Bypass compiles bypass_apps process_name rule");
    QTEST_ASSERT(strstr(bp_cfg, "\"ip_cidr\"") != NULL && strstr(bp_cfg, "100.64.0.0/10") != NULL,
                 "Easy Bypass compiles bypass_ips ip_cidr rule");
    QTEST_ASSERT(strstr(bp_cfg, "\"domain_regex\"") != NULL && strstr(bp_cfg, "exact.test") != NULL,
                 "Easy Bypass compiles bypass_domains prefix rules");
    QTEST_ASSERT(strstr(bp_cfg, "throne-adblocksingbox") != NULL && strstr(bp_cfg, "geoip-ir") != NULL &&
                 strstr(bp_cfg, "geosite-ir") != NULL,
                 "Easy Bypass compiles block_ads & bypass_country SRS rule_sets");
    QTEST_ASSERT(strstr(bp_cfg, "\"route_exclude_address\"") != NULL,
                 "Easy Bypass populates tun.route_exclude_address");
    QTEST_ASSERT(strstr(bp_cfg, "\"disable_ipv6\"") != NULL || strstr(bp_cfg, "\"predefined\"") != NULL,
                 "Easy Bypass disable_ipv6 emits DNS predefined NOERROR rule");
    QTEST_ASSERT(strstr(bp_cfg, "\"final\": \"dns-direct\"") != NULL,
                 "dns_final_direct sets dns.final to dns-direct");
    free(bp_cfg);

    qprofile_free(&hy2);
    qprofile_free(&pq);

    qappdata_free(&d);
    return true;
}

/* ---- 6. Live QarchCore.exe IPC + Sing-Box v1.15 CheckConfig & Loopback Test ---- */

static bool test_is_tunneled_stats_tag(const char *tag) {
    if (!tag || !tag[0]) return false;
    return !q_streq(tag, "direct") && !q_streq(tag, "bypass") &&
           !q_streq(tag, "dns-out") && !q_streq(tag, "dns") &&
           !q_streq(tag, "block") && !q_streq(tag, "reject");
}

static void sum_tunneled_stats(const QPbStatsResp *stats, int64_t *out_dl, int64_t *out_ul) {
    int64_t dl = 0, ul = 0;
    if (stats) {
        for (int i = 0; i < stats->down_count; i++) {
            if (stats->downs[i].bytes > 0 && test_is_tunneled_stats_tag(stats->downs[i].tag)) {
                dl += stats->downs[i].bytes;
            }
        }
        for (int i = 0; i < stats->up_count; i++) {
            if (stats->ups[i].bytes > 0 && test_is_tunneled_stats_tag(stats->ups[i].tag)) {
                ul += stats->ups[i].bytes;
            }
        }
    }
    if (out_dl) *out_dl = dl;
    if (out_ul) *out_ul = ul;
}

typedef struct QMockSocksServer {
    SOCKET listen_sock;
    int port;
    volatile LONG handled;
} QMockSocksServer;

static bool sock_recv_exact(SOCKET s, uint8_t *buf, int len) {
    int got = 0;
    while (got < len) {
        int r = recv(s, (char *)buf + got, len - got, 0);
        if (r <= 0) return false;
        got += r;
    }
    return true;
}

static DWORD WINAPI mock_socks_proc(LPVOID param) {
    QMockSocksServer *srv = (QMockSocksServer *)param;
    for (;;) {
        SOCKET c = accept(srv->listen_sock, NULL, NULL);
        if (c == INVALID_SOCKET) break;
        DWORD rcv_to = 3000;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&rcv_to, sizeof(rcv_to));

        uint8_t hdr[2];
        if (!sock_recv_exact(c, hdr, 2) || hdr[0] != 0x05) { closesocket(c); continue; }
        uint8_t methods[255];
        if (hdr[1] > 0 && !sock_recv_exact(c, methods, hdr[1])) { closesocket(c); continue; }
        const uint8_t auth_ok[2] = { 0x05, 0x00 };
        send(c, (const char *)auth_ok, 2, 0);

        uint8_t req[4];
        if (!sock_recv_exact(c, req, 4) || req[0] != 0x05 || req[1] != 0x01) { closesocket(c); continue; }
        uint8_t addr_buf[260];
        if (req[3] == 0x01) {
            if (!sock_recv_exact(c, addr_buf, 6)) { closesocket(c); continue; }
        } else if (req[3] == 0x03) {
            uint8_t dlen = 0;
            if (!sock_recv_exact(c, &dlen, 1) || !sock_recv_exact(c, addr_buf, (int)dlen + 2)) { closesocket(c); continue; }
        } else if (req[3] == 0x04) {
            if (!sock_recv_exact(c, addr_buf, 18)) { closesocket(c); continue; }
        } else {
            closesocket(c);
            continue;
        }
        const uint8_t rep_ok[10] = { 0x05, 0x00, 0x00, 0x01, 127, 0, 0, 1, 0, 80 };
        send(c, (const char *)rep_ok, 10, 0);

        char req_buf[2048];
        int req_len = 0;
        while (req_len < (int)sizeof(req_buf) - 1) {
            int n = recv(c, req_buf + req_len, (int)sizeof(req_buf) - 1 - req_len, 0);
            if (n <= 0) break;
            req_len += n;
            req_buf[req_len] = '\0';
            if (strstr(req_buf, "\r\n\r\n")) break;
        }

        const char *hdr_resp = "HTTP/1.1 200 OK\r\nContent-Length: 4096\r\nConnection: close\r\n\r\n";
        send(c, hdr_resp, (int)strlen(hdr_resp), 0);
        char payload[4096];
        memset(payload, 'Q', sizeof(payload));
        send(c, payload, (int)sizeof(payload), 0);
        shutdown(c, SD_SEND);
        closesocket(c);
        InterlockedIncrement(&srv->handled);
        break;
    }
    return 0;
}

static bool test_live_core_ipc(void) {
    char exe[512];
    snprintf(exe, sizeof(exe), "%s/runtime/QarchCore.exe", QARCH_SOURCE_DIR);
    DWORD attr = GetFileAttributesA(exe);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        fprintf(stderr, "SKIP live core IPC test: %s not found\n", exe);
        return true;
    }

    char tdir[512];
    QTEST_ASSERT(make_temp_dir("core", tdir, sizeof(tdir)), "create temp dir for core");

    QCoreManager *mgr = qcore_create();
    QTEST_ASSERT(mgr != NULL, "qcore_create");

    char err[4096] = "";
    QTEST_ASSERT(qcore_launch(mgr, exe, tdir, false, err, sizeof(err)), "qcore_launch succeeds");
    QTEST_ASSERT(qcore_is_alive(mgr) && qcore_pid(mgr) > 0, "core alive with valid pid");

    /* 6a. Privilege & Default Interface */
    QPbIsPrivilegedResp priv;
    memset(&priv, 0, sizeof(priv));
    QTEST_ASSERT(qcore_rpc_is_privileged(mgr, &priv, err, sizeof(err)), "IsPrivileged RPC");
    qpb_is_privileged_resp_free(&priv);

    QPbDefaultInterfaceResp iface;
    memset(&iface, 0, sizeof(iface));
    QTEST_ASSERT(qcore_rpc_get_default_interface(mgr, &iface, err, sizeof(err)), "GetDefaultInterface RPC");
    qpb_default_interface_resp_free(&iface);

    /* 6b. GenWgKeyPair */
    QPbWgKeyPairResp kp;
    memset(&kp, 0, sizeof(kp));
    QTEST_ASSERT(qcore_rpc_gen_wg_keypair(mgr, &kp, err, sizeof(err)), "GenWgKeyPair RPC");
    QTEST_ASSERT(kp.private_key && strlen(kp.private_key) >= 40 && kp.public_key && strlen(kp.public_key) >= 40,
                 "GenWgKeyPair returns valid keys");
    qpb_wg_keypair_resp_free(&kp);

    /* 6c. CheckConfig against sing-box v1.15 schema for VLESS+Reality, Hy2, WireGuard, TUN, BatchTest */
    QAppData app;
    qappdata_init_defaults(&app);
    app.settings.mixed_port = 48291;

    static const char *sample_uris[] = {
        "vless://b831381d-6324-4d53-ad4f-8cda48b30811@1.1.1.1:443?security=reality&sni=www.cloudflare.com&fp=chrome&pbk=AQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQE&sid=6ba85179&flow=xtls-rprx-vision#VLESS_Reality",
        "hy2://demo-pass@2.2.2.2:8443?mport=20000-20050&obfs=salamander&obfs-password=obfs&sni=example.com#Hy2_Hop",
        "wg://162.159.192.1:2408?privatekey=yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=&publickey=bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo=&address=172.16.0.2&reserved=12,34,56#WG_Endpoint"
    };

    const QProfile *batch_ptrs[4];
    QProfile profs[4];
    for (int i = 0; i < 3; i++) {
        qprofile_init(&profs[i]);
        QTEST_ASSERT(qlink_parse_single(sample_uris[i], &profs[i], err, sizeof(err)), "parse sample uri for checkconfig");
        batch_ptrs[i] = &profs[i];

        char *cfg = NULL;
        QTEST_ASSERT(qconfig_build_run(&app, &profs[i], true, &cfg, err, sizeof(err)), "build run config for checkconfig");
        bool ok = qcore_rpc_check_config(mgr, cfg, err, sizeof(err));
        if (!ok) fprintf(stderr, "CheckConfig error for %s:\n%s\nConfig:\n%s\n", profs[i].name, err, cfg);
        free(cfg);
        QTEST_ASSERT(ok, "CheckConfig accepts generated sing-box v1.15 config");
    }

    /* Check VLESS+XHTTP (Xray sidecar) CheckConfig & Start + Stop */
    qprofile_init(&profs[3]);
    QTEST_ASSERT(qlink_parse_single(
        "vless://b831381d-6324-4d53-ad4f-8cda48b30811@1.1.1.1:443?type=xhttp&path=%2Fapi&mode=auto&security=tls&sni=1.1.1.1&allowInsecure=1#VLESS_XHTTP",
        &profs[3], err, sizeof(err)), "parse xray sample uri");
    batch_ptrs[3] = &profs[3];
    QGeneratedConfig xgen;
    QTEST_ASSERT(qconfig_build_run_ex(&app, &profs[3], true, &xgen, err, sizeof(err)), "build xray run config");
    QTEST_ASSERT(xgen.need_xray, "xhttp sets need_xray");
    bool xchk_ok = qcore_rpc_check_config_ex(mgr, xgen.core_json, xgen.need_xray, xgen.xray_json, xgen.xray_dns_strategy, err, sizeof(err));
    if (!xchk_ok) fprintf(stderr, "CheckConfig Xray error:\n%s\nXray:\n%s\n", err, xgen.xray_json);
    QTEST_ASSERT(xchk_ok, "CheckConfig accepts Xray sidecar config");
    qconfig_generated_free(&xgen);

    /* Check mixed sing-box + Xray batch test config JSON */
    char **btags = NULL;
    int btcnt = 0;
    QGeneratedConfig bgen;
    QTEST_ASSERT(qconfig_build_batch_test_ex(&app, batch_ptrs, 4, &btags, &btcnt, &bgen, err, sizeof(err)), "build batch test config");
    bool batch_ok = qcore_rpc_check_config_ex(mgr, bgen.core_json, bgen.need_xray, bgen.xray_json, bgen.xray_dns_strategy, err, sizeof(err));
    if (!batch_ok) fprintf(stderr, "CheckConfig batch error:\n%s\n", err);
    qconfig_generated_free(&bgen);
    for (int i = 0; i < btcnt; i++) free(btags[i]);
    free(btags);
    QTEST_ASSERT(batch_ok, "CheckConfig accepts mixed sing-box + Xray batch test config");

    /* Check TUN config schema (includes mixed-in listener + hotspot 192.168.137.0/24 exclusion in Rule & Global) */
    qsettings_set_conn_mode(&app.settings, &app.dns, QMODE_TUN);
    char *tun_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &profs[0], true, &tun_cfg, err, sizeof(err)), "build tun config");
    QTEST_ASSERT(strstr(tun_cfg, "\"qarch-tun\"") != NULL &&
                 strstr(tun_cfg, "\"mixed-in\"") != NULL &&
                 strstr(tun_cfg, "\"route_exclude_address\"") != NULL &&
                 strstr(tun_cfg, "\"192.168.137.0/24\"") != NULL,
                 "TUN config sets qarch-tun, co-hosts mixed-in, and excludes hotspot subnet 192.168.137.0/24");
    bool tun_ok = qcore_rpc_check_config(mgr, tun_cfg, err, sizeof(err));
    if (!tun_ok) fprintf(stderr, "CheckConfig TUN error:\n%s\nConfig:\n%s\n", err, tun_cfg);
    free(tun_cfg);
    QTEST_ASSERT(tun_ok, "CheckConfig accepts TUN config with mixed-in + hotspot exclude");

    /* Check standby local HTTP/SOCKS listener override (QMODE_PROXY while settings.conn_mode == QMODE_TUN) */
    QGeneratedConfig local_gen;
    QTEST_ASSERT(qconfig_build_run_mode_ex(&app, &profs[0], QMODE_PROXY, true, &local_gen, err, sizeof(err)),
                 "build standby local proxy override while conn_mode=TUN");
    QTEST_ASSERT(local_gen.core_json != NULL &&
                 strstr(local_gen.core_json, "\"mixed-in\"") != NULL &&
                 strstr(local_gen.core_json, "\"tun-in\"") == NULL,
                 "standby local proxy override emits mixed-in without tun-in");
    bool local_ok = qcore_rpc_check_config(mgr, local_gen.core_json, err, sizeof(err));
    if (!local_ok) fprintf(stderr, "CheckConfig standby local proxy error:\n%s\nConfig:\n%s\n", err, local_gen.core_json);
    qconfig_generated_free(&local_gen);
    QTEST_ASSERT(local_ok, "CheckConfig accepts standby local HTTP/SOCKS override config");

    /* Check QMODE_TUN + QROUTE_GLOBAL still keeps hotspot subnet in route_exclude_address */
    app.dns.routing_mode = QROUTE_GLOBAL;
    app.dns.dns_routing = true;
    q_strlcpy(app.dns.bypass_ips, "217.18.94.0/24, 203.0.113.7", sizeof(app.dns.bypass_ips));
    q_strlcpy(app.dns.bypass_domains, "outside.test", sizeof(app.dns.bypass_domains));
    char *tun_global_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &profs[0], true, &tun_global_cfg, err, sizeof(err)), "build tun global config");
    QTEST_ASSERT(strstr(tun_global_cfg, "\"route_exclude_address\"") != NULL &&
                 strstr(tun_global_cfg, "\"192.168.137.0/24\"") != NULL,
                 "Global TUN config still excludes 192.168.137.0/24 from auto_route");
    QJsonVal *global_doc = qj_parse(tun_global_cfg, strlen(tun_global_cfg));
    const QJsonVal *in = qj_obj_get(global_doc, "inbounds");
    const QJsonVal *route = qj_obj_get(global_doc, "route");
    const QJsonVal *rr = qj_obj_get(route, "rules");
    const QJsonVal *dr = qj_obj_get(qj_obj_get(global_doc, "dns"), "rules");
    QTEST_ASSERT(has_destination(in, "route_exclude_address", "217.18.94.0/24", "type", "tun") &&
                 has_destination(in, "route_exclude_address", "203.0.113.7/32", "type", "tun"),
                 "Global TUN excludes manual networks and individual IPs");
    QTEST_ASSERT(has_destination(rr, "ip_cidr", "217.18.94.0/24", "outbound", "direct") &&
                 has_destination(rr, "domain_suffix", "outside.test", "outbound", "direct") &&
                 has_destination(dr, "domain_suffix", "outside.test", "server", "dns-direct") &&
                 !strcmp(qj_obj_get_str(route, "final", ""), "proxy"),
                 "Global honors direct destinations and DNS while keeping proxy default");
    qj_free(global_doc);
    bool tun_global_ok = qcore_rpc_check_config(mgr, tun_global_cfg, err, sizeof(err));
    if (!tun_global_ok) fprintf(stderr, "CheckConfig TUN Global error:\n%s\nConfig:\n%s\n", err, tun_global_cfg);
    free(tun_global_cfg);
    app.dns.routing_mode = QROUTE_RULE;
    QTEST_ASSERT(tun_global_ok, "CheckConfig accepts Global TUN config with hotspot exclude");

    /* Check full Easy Bypass + GeoIP Country + Block Ads + Disable IPv6 + TUN route_exclude_address */
    q_strlcpy(app.dns.bypass_domains, ".local, .ir, full:intra.test, keyword:corp, regex:^dev-", sizeof(app.dns.bypass_domains));
    q_strlcpy(app.dns.bypass_ips, "192.168.0.0/16, 100.64.0.0/10", sizeof(app.dns.bypass_ips));
    q_strlcpy(app.dns.bypass_apps, "steam.exe, discord.exe", sizeof(app.dns.bypass_apps));
    app.dns.dns_routing = true;
    app.dns.disable_ipv6 = true;
    app.dns.block_ads = true;
    app.dns.dns_final_direct = true;
    q_strlcpy(app.dns.bypass_country, "ir", sizeof(app.dns.bypass_country));

    char *bp_tun_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &profs[0], true, &bp_tun_cfg, err, sizeof(err)), "build easy bypass tun config");
    bool bp_tun_ok = qcore_rpc_check_config(mgr, bp_tun_cfg, err, sizeof(err));
    if (!bp_tun_ok) fprintf(stderr, "CheckConfig Easy Bypass + TUN error:\n%s\nConfig:\n%s\n", err, bp_tun_cfg);
    free(bp_tun_cfg);
    qsettings_set_conn_mode(&app.settings, &app.dns, QMODE_PROXY);
    QTEST_ASSERT(bp_tun_ok, "CheckConfig accepts full Easy Bypass + GeoIP/RuleSet + TUN config");

    /* Check DNS-only Mode (QMODE_DNS -> dns-in + hijack-dns) schema against sing-box */
    qsettings_set_conn_mode(&app.settings, &app.dns, QMODE_DNS);
    app.settings.dns_listen_port = 10553;
    char *dns_only_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &profs[0], true, &dns_only_cfg, err, sizeof(err)), "build dns-only config");
    QTEST_ASSERT(strstr(dns_only_cfg, "\"dns-in\"") != NULL &&
                 strstr(dns_only_cfg, "\"mixed-in\"") != NULL &&
                 strstr(dns_only_cfg, "\"hijack-dns\"") != NULL &&
                 strstr(dns_only_cfg, "\"listen_port\": 10553") != NULL,
                 "DNS-only mode emits dns-in on configured port, co-hosts mixed-in, + hijack-dns");
    bool dns_only_ok = qcore_rpc_check_config(mgr, dns_only_cfg, err, sizeof(err));
    if (!dns_only_ok) fprintf(stderr, "CheckConfig DNS-only error:\n%s\nConfig:\n%s\n", err, dns_only_cfg);
    free(dns_only_cfg);
    QTEST_ASSERT(dns_only_ok, "CheckConfig accepts DNS-only mode config");

    /* Check Exclusive Split Tunneling + AI Force Proxy + TUN route_exclude_address against QarchCore */
    qsettings_set_conn_mode(&app.settings, &app.dns, QMODE_TUN);
    app.split.enabled = true;
    app.split.mode = QSPLIT_EXCLUSIVE;
    app.ai_targets[2].enabled = true; /* Antigravity IDE (Antigravity.exe) */
    QSplitAppEntry sa1 = { .enabled = true };
    q_strlcpy(sa1.name, "Steam", sizeof(sa1.name));
    q_strlcpy(sa1.exe_name, "steam.exe", sizeof(sa1.exe_name));
    qpolicy_canonical_app_id(NULL, "steam.exe", sa1.id, sizeof(sa1.id));
    qappdata_upsert_split_app(&app, &sa1);
    QSplitDestRule sd1, sd2;
    QTEST_ASSERT(qpolicy_parse_dest_rule("185.125.190.0/24", &sd1, err, sizeof(err)), "parse CIDR rule");
    QTEST_ASSERT(qpolicy_parse_dest_rule("*.example.ir", &sd2, err, sizeof(err)), "parse wildcard host rule");
    qappdata_add_split_dest(&app, &sd1);
    qappdata_add_split_dest(&app, &sd2);
    QSplitAppEntry sa2 = { .enabled = true };
    q_strlcpy(sa2.name, "Adobe Photoshop", sizeof(sa2.name));
    q_strlcpy(sa2.exe_name, "convert.exe", sizeof(sa2.exe_name));
    q_strlcpy(sa2.exe_path, "C:\\Program Files\\Adobe\\Adobe Photoshop 2026\\convert.exe", sizeof(sa2.exe_path));
    qpolicy_canonical_app_id(sa2.exe_path, sa2.exe_name, sa2.id, sizeof(sa2.id));
    qappdata_upsert_split_app(&app, &sa2);
    char *split_excl_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &profs[0], true, &split_excl_cfg, err, sizeof(err)), "build exclusive split + AI config");
    bool split_excl_ok = qcore_rpc_check_config(mgr, split_excl_cfg, err, sizeof(err));
    if (!split_excl_ok) fprintf(stderr, "CheckConfig Exclusive Split error:\n%s\nConfig:\n%s\n", err, split_excl_cfg);
    QTEST_ASSERT(strstr(split_excl_cfg, "185.125.190.0/24") != NULL &&
                 strstr(split_excl_cfg, "\"steam.exe\"") != NULL &&
                 strstr(split_excl_cfg, "\"Antigravity.exe\"") != NULL &&
                 strstr(split_excl_cfg, "\"process_path_regex\"") != NULL &&
                 strstr(split_excl_cfg, "\"convert.exe\"") == NULL,
                 "exclusive split + AI config contains expected rules and scopes convert.exe by path regex only");
    free(split_excl_cfg);
    QTEST_ASSERT(split_excl_ok, "CheckConfig accepts Exclusive Split Tunneling + AI Force Proxy config");

    /* Check Inclusive Split Tunneling (route.final=direct, source_ip_cidr hotspot rule, split dest not excluded; hotspot subnet excluded) */
    app.split.mode = QSPLIT_INCLUSIVE;
    app.dns.bypass_ips[0] = '\0';
    char *split_incl_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &profs[0], true, &split_incl_cfg, err, sizeof(err)), "build inclusive split config");
    bool split_incl_ok = qcore_rpc_check_config(mgr, split_incl_cfg, err, sizeof(err));
    if (!split_incl_ok) fprintf(stderr, "CheckConfig Inclusive Split error:\n%s\nConfig:\n%s\n", err, split_incl_cfg);
    const char *inb_end = strstr(split_incl_cfg, "\"outbounds\"");
    const char *split_cidr_in_inb = strstr(split_incl_cfg, "185.125.190.0/24");
    QTEST_ASSERT(strstr(split_incl_cfg, "\"final\": \"direct\"") != NULL &&
                 strstr(split_incl_cfg, "\"source_ip_cidr\"") != NULL &&
                 strstr(split_incl_cfg, "\"route_exclude_address\"") != NULL &&
                 strstr(split_incl_cfg, "\"192.168.137.0/24\"") != NULL &&
                 (split_cidr_in_inb == NULL || (inb_end && split_cidr_in_inb > inb_end)),
                 "inclusive split emits route.final=direct + hotspot source_ip_cidr, excludes 192.168.137.0/24, and does not exclude split CIDRs from TUN");
    free(split_incl_cfg);
    QTEST_ASSERT(split_incl_ok, "CheckConfig accepts Inclusive Split Tunneling config");
    app.split.enabled = false;
    qsettings_set_conn_mode(&app.settings, &app.dns, QMODE_PROXY);

    /* Check DNS Mode OFF under Proxy Mode (enable_dns == false) omits hijack-dns and still passes CheckConfig */
    qsettings_set_conn_mode(&app.settings, &app.dns, QMODE_PROXY);
    app.dns.enable_dns = false;
    char *nodns_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &profs[0], true, &nodns_cfg, err, sizeof(err)), "build dns-off config");
    QTEST_ASSERT(strstr(nodns_cfg, "hijack-dns") == NULL, "dns-off omits hijack-dns action");
    bool nodns_ok = qcore_rpc_check_config(mgr, nodns_cfg, err, sizeof(err));
    if (!nodns_ok) fprintf(stderr, "CheckConfig DNS OFF error:\n%s\nConfig:\n%s\n", err, nodns_cfg);
    free(nodns_cfg);
    app.dns.enable_dns = true;
    QTEST_ASSERT(nodns_ok, "CheckConfig accepts DNS Mode OFF config");

    /* Reset DNS fields before live loopback start test */
    qappdata_free(&app);
    qappdata_init_defaults(&app);
    app.settings.mixed_port = 48291;

    /* 6d. Live Start -> Verify Listener -> QueryStats -> QueryConnections -> Stop on loopback port */
    char *live_cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &profs[0], false, &live_cfg, err, sizeof(err)), "build live start config");
    bool started = qcore_rpc_start(mgr, live_cfg, false, "", err, sizeof(err));
    if (!started) fprintf(stderr, "Start error: %s\nConfig:\n%s\n", err, live_cfg);
    free(live_cfg);
    QTEST_ASSERT(started, "qcore_rpc_start succeeds on loopback mixed port");
    QTEST_ASSERT(qsys_is_tcp_port_listening("127.0.0.1", app.settings.mixed_port, 2000),
                 "mixed-in TCP listener verified active on loopback port");

    QPbStatsResp stats;
    memset(&stats, 0, sizeof(stats));
    QTEST_ASSERT(qcore_rpc_query_stats(mgr, &stats, err, sizeof(err)), "QueryStats succeeds while running");
    qpb_stats_resp_free(&stats);

    QPbConnectionsResp conns;
    memset(&conns, 0, sizeof(conns));
    QTEST_ASSERT(qcore_rpc_query_connections(mgr, &conns, err, sizeof(err)), "QueryConnections succeeds while running");
    qpb_connections_resp_free(&conns);

    QTEST_ASSERT(qcore_rpc_stop(mgr, err, sizeof(err)), "qcore_rpc_stop succeeds");

    /* 6e. Real End-to-End Proxy Data Transfer + QueryStats Outbound Tag Filtering */
    {
        WSADATA wsa;
        QTEST_ASSERT(WSAStartup(MAKEWORD(2, 2), &wsa) == 0, "WSAStartup for proxy data test");

        QMockSocksServer msrv;
        memset(&msrv, 0, sizeof(msrv));
        msrv.listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        QTEST_ASSERT(msrv.listen_sock != INVALID_SOCKET, "create mock socks listen socket");

        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sa.sin_port = 0;
        QTEST_ASSERT(bind(msrv.listen_sock, (struct sockaddr *)&sa, sizeof(sa)) == 0 &&
                     listen(msrv.listen_sock, 4) == 0, "bind & listen mock socks server");
        int salen = (int)sizeof(sa);
        QTEST_ASSERT(getsockname(msrv.listen_sock, (struct sockaddr *)&sa, &salen) == 0, "getsockname mock socks");
        msrv.port = (int)ntohs(sa.sin_port);

        /* Reserve an unused mixed port */
        int proxy_port = 48391;
        SOCKET ps = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (ps != INVALID_SOCKET) {
            struct sockaddr_in psa = sa;
            psa.sin_port = 0;
            int plen = (int)sizeof(psa);
            if (bind(ps, (struct sockaddr *)&psa, sizeof(psa)) == 0 &&
                getsockname(ps, (struct sockaddr *)&psa, &plen) == 0) {
                proxy_port = (int)ntohs(psa.sin_port);
            }
            closesocket(ps);
        }

        HANDLE th = CreateThread(NULL, 0, mock_socks_proc, &msrv, 0, NULL);
        QTEST_ASSERT(th != NULL, "spawn mock socks upstream thread");

        QAppData tx_app;
        qappdata_init_defaults(&tx_app);
        qsettings_set_conn_mode(&tx_app.settings, &tx_app.dns, QMODE_PROXY);
        tx_app.settings.mixed_port = proxy_port;
        tx_app.dns.routing_mode = QROUTE_GLOBAL;
        tx_app.dns.bypass_lan = false;
        tx_app.dns.enable_dns = false;

        QProfile sp;
        qprofile_init(&sp);
        sp.proto = QPROTO_SOCKS;
        q_strlcpy(sp.name, "LoopbackSOCKS", sizeof(sp.name));
        q_strlcpy(sp.server, "127.0.0.1", sizeof(sp.server));
        sp.port = msrv.port;

        char *tx_cfg = NULL;
        QTEST_ASSERT(qconfig_build_run(&tx_app, &sp, false, &tx_cfg, err, sizeof(err)), "build proxy tx config");
        bool tx_started = qcore_rpc_start(mgr, tx_cfg, false, "", err, sizeof(err));
        free(tx_cfg);
        QTEST_ASSERT(tx_started && qsys_is_tcp_port_listening("127.0.0.1", proxy_port, 2000),
                     "proxy tx listener active");

        /* Reset QueryStats delta window */
        QPbStatsResp flush_st;
        memset(&flush_st, 0, sizeof(flush_st));
        qcore_rpc_query_stats(mgr, &flush_st, NULL, 0);
        qpb_stats_resp_free(&flush_st);

        SOCKET cs = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        QTEST_ASSERT(cs != INVALID_SOCKET, "client socket for proxy transfer");
        DWORD cto = 3000;
        setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, (const char *)&cto, sizeof(cto));
        struct sockaddr_in dst;
        memset(&dst, 0, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        dst.sin_port = htons((u_short)proxy_port);
        QTEST_ASSERT(connect(cs, (struct sockaddr *)&dst, sizeof(dst)) == 0, "connect to mixed-in proxy");

        const char *http_get = "GET http://127.0.0.1:80/test HTTP/1.1\r\nHost: 127.0.0.1:80\r\nConnection: close\r\n\r\n";
        QTEST_ASSERT(send(cs, http_get, (int)strlen(http_get), 0) == (int)strlen(http_get), "send HTTP request through proxy");

        char rbuf[8192];
        int total_rx = 0;
        while (total_rx < (int)sizeof(rbuf) - 1) {
            int r = recv(cs, rbuf + total_rx, (int)sizeof(rbuf) - 1 - total_rx, 0);
            if (r <= 0) break;
            total_rx += r;
        }
        rbuf[total_rx] = '\0';
        closesocket(cs);
        QTEST_ASSERT(total_rx >= 4096 && strstr(rbuf, "200 OK") != NULL,
                     "received full 4KB HTTP response tunneled through QarchCore proxy");

        int64_t tun_dl = 0, tun_ul = 0;
        for (int tries = 0; tries < 10; tries++) {
            QPbStatsResp st_tx;
            memset(&st_tx, 0, sizeof(st_tx));
            if (qcore_rpc_query_stats(mgr, &st_tx, NULL, 0)) {
                int64_t ddl = 0, dul = 0;
                sum_tunneled_stats(&st_tx, &ddl, &dul);
                tun_dl += ddl;
                tun_ul += dul;
                qpb_stats_resp_free(&st_tx);
            }
            if (tun_dl >= 4096 && tun_ul > 0) break;
            Sleep(50);
        }
        QTEST_ASSERT(tun_dl >= 4096 && tun_ul > 0 && msrv.handled == 1,
                     "QueryStats counted real tunneled 'proxy' outbound upload/download bytes");

        /* Synthetic exclusion test ensuring direct/bypass/dns/block tags never inflate throughput */
        QPbStatEntry fake_downs[] = {
            { "direct", 999999 }, { "bypass", 888888 }, { "dns-out", 777777 }, { "block", 666666 }, { "proxy", 4321 }
        };
        QPbStatEntry fake_ups[] = {
            { "direct", 555555 }, { "dns", 444444 }, { "reject", 333333 }, { "proxy-xray", 1234 }
        };
        QPbStatsResp synth = { .ups = fake_ups, .up_count = 4, .downs = fake_downs, .down_count = 5 };
        int64_t sdl = 0, sul = 0;
        sum_tunneled_stats(&synth, &sdl, &sul);
        QTEST_ASSERT(sdl == 4321 && sul == 1234,
                     "throughput filter excludes direct/bypass/dns/block/reject and keeps proxy/proxy-xray");

        closesocket(msrv.listen_sock);
        WaitForSingleObject(th, 2000);
        CloseHandle(th);
        qcore_rpc_stop(mgr, err, sizeof(err));
        qprofile_free(&sp);
        qappdata_free(&tx_app);
        WSACleanup();
    }

    /* 6f. Live Start with Xray sidecar -> Stop */
    QGeneratedConfig xlive;
    QTEST_ASSERT(qconfig_build_run_ex(&app, &profs[3], false, &xlive, err, sizeof(err)), "build live xray start config");
    bool xstarted = qcore_rpc_start_ex(mgr, xlive.core_json, false, "", xlive.need_xray, xlive.xray_json, xlive.xray_dns_strategy, err, sizeof(err));
    if (!xstarted) fprintf(stderr, "Xray Start error: %s\n", err);
    qconfig_generated_free(&xlive);
    QTEST_ASSERT(xstarted, "qcore_rpc_start_ex with Xray sidecar succeeds");
    QTEST_ASSERT(qcore_rpc_stop(mgr, err, sizeof(err)), "qcore_rpc_stop after Xray sidecar succeeds");

    for (int i = 0; i < 4; i++) qprofile_free(&profs[i]);
    qappdata_free(&app);
    qcore_shutdown(mgr);
    qcore_destroy(mgr);
    remove_dir_simple(tdir);
    return true;
}

/* ---- 7. QR Code Encoder & RGBA Renderer Tests ---- */

static bool test_qr_encoder(void) {
    QTEST_ASSERT(qqr_self_check_tables(), "ISO 18004 capacity/EC tables v1..v40 valid");

    QQrCode qr;
    QTEST_ASSERT(qqr_encode_text("HELLO WORLD", &qr), "encode HELLO WORLD");
    QTEST_ASSERT(qr.version == 1 && qr.size == 21, "HELLO WORLD fits QR v1 21x21");
    QTEST_ASSERT(qr.modules[0] == 1 && qr.modules[6] == 1 && qr.modules[20] == 1,
                 "top finder corners are dark modules");
    QTEST_ASSERT(qr.modules[7] == 0, "top-left finder separator is light");

    int iw = 0, ih = 0;
    uint8_t *rgba = qqr_render_rgba(&qr, 240, &iw, &ih);
    QTEST_ASSERT(rgba != NULL && iw == ih && iw >= 232 && (iw % (qr.size + 8)) == 0,
                 "qqr_render_rgba produces crisp integer-scaled quiet-zoned image");
    /* Quiet zone pixel (0,0) must be solid white (255,255,255,255) */
    QTEST_ASSERT(rgba[0] == 255 && rgba[1] == 255 && rgba[2] == 255 && rgba[3] == 255,
                 "quiet zone top-left is pure white");
    int scale = iw / (qr.size + 8);
    /* Finder module at (4,4) in padded image must be solid black (0,0,0,255) */
    size_t foff = ((size_t)(4 * scale) * (size_t)iw + (size_t)(4 * scale)) * 4;
    QTEST_ASSERT(rgba[foff] == 0 && rgba[foff + 1] == 0 && rgba[foff + 2] == 0 && rgba[foff + 3] == 255,
                 "finder module pixel is solid black");
    free(rgba);

    /* Large ~900-byte Post-Quantum VLESS URI (multi-block EC interleaving) */
    char long_uri[950];
    const char *pq_hdr = "vless://b831381d-6324-4d53-ad4f-8cda48b30811@pq.example.com:443?encryption=";
    size_t hlen = strlen(pq_hdr);
    memcpy(long_uri, pq_hdr, hlen);
    for (int i = (int)hlen; i < 890; i++) long_uri[i] = (char)('A' + (i % 26));
    memcpy(long_uri + 890, "#PQ_QR", 7);
    QTEST_ASSERT(qqr_encode_text(long_uri, &qr), "encode ~900-byte URI across higher QR version");
    QTEST_ASSERT(qr.version >= 15 && qr.ec_level == 0, "high-payload URI uses ECC-L multi-block version");
    rgba = qqr_render_rgba(&qr, 256, &iw, &ih);
    QTEST_ASSERT(rgba != NULL && iw >= qr.size + 8, "high-version QR renders to RGBA cleanly");
    free(rgba);

    /* Oversized >2953 bytes must fail cleanly rather than overflow */
    char too_big[3100];
    memset(too_big, 'x', sizeof(too_big) - 1);
    too_big[sizeof(too_big) - 1] = '\0';
    QTEST_ASSERT(!qqr_encode_text(too_big, &qr), "oversized >3000B payload rejected cleanly");

    return true;
}

/* ---- 8. Profile, Subscription & Rule Management CRUD Tests ---- */

static bool test_profile_and_group_mgmt(void) {
    QAppData d;
    qappdata_init_defaults(&d);

    QGroup g2;
    memset(&g2, 0, sizeof(g2));
    q_strlcpy(g2.id, "grp-sub", sizeof(g2.id));
    q_strlcpy(g2.name, "Cloud Sub", sizeof(g2.name));
    g2.is_subscription = true;
    qappdata_add_group(&d, &g2);
    QTEST_ASSERT(d.group_count == 2, "added second group");

    /* Move group up/down */
    QTEST_ASSERT(qappdata_move_group(&d, 1, -1) && strcmp(d.groups[0].id, "grp-sub") == 0, "move group up");
    QTEST_ASSERT(qappdata_move_group(&d, 0, 1) && strcmp(d.groups[1].id, "grp-sub") == 0, "move group down");

    /* Create profiles with duplicate endpoint + latency/usage */
    QProfile p1, p2, p_fail;
    qprofile_init(&p1);
    qlink_parse_single("vless://11111111-1111-1111-1111-111111111111@srv.ex:443?security=tls#Slow", &p1, NULL, 0);
    q_strlcpy(p1.id, "p1", sizeof(p1.id));
    q_strlcpy(p1.group_id, "grp-sub", sizeof(p1.group_id));
    p1.latency_ms = 180;
    p1.upload_bytes = 5000;
    p1.download_bytes = 9000;
    q_strlcpy(p1.exit_ip, "1.2.3.4", sizeof(p1.exit_ip));
    q_strlcpy(p1.dl_speed, "20 MB/s", sizeof(p1.dl_speed));

    qprofile_init(&p2);
    qlink_parse_single("vless://11111111-1111-1111-1111-111111111111@srv.ex:443?security=tls#Fast", &p2, NULL, 0);
    q_strlcpy(p2.id, "p2", sizeof(p2.id));
    q_strlcpy(p2.group_id, "grp-sub", sizeof(p2.group_id));
    p2.latency_ms = 24;
    p2.upload_bytes = 123;

    qprofile_init(&p_fail);
    qlink_parse_single("trojan://pw@dead.ex:443#Dead", &p_fail, NULL, 0);
    q_strlcpy(p_fail.id, "p_fail", sizeof(p_fail.id));
    q_strlcpy(p_fail.group_id, "grp-sub", sizeof(p_fail.group_id));
    p_fail.latency_ms = -1;
    q_strlcpy(p_fail.last_error, "dial tcp timeout", sizeof(p_fail.last_error));

    qappdata_add_profile(&d, &p1);
    qappdata_add_profile(&d, &p2);
    qappdata_add_profile(&d, &p_fail);
    qprofile_free(&p1);
    qprofile_free(&p2);
    qprofile_free(&p_fail);

    /* Duplicate profile copies cleanly right after source with cleared metrics */
    QProfile *dup = qappdata_duplicate_profile(&d, "p2");
    QTEST_ASSERT(dup != NULL && d.profile_count == 4 && strcmp(dup->id, "p2") != 0 &&
                 strstr(dup->name, "(Copy)") != NULL && dup->latency_ms == 0 && dup->upload_bytes == 0,
                 "duplicate profile clones config with new id and cleared runtime metrics");

    /* Remove duplicates in grp-sub keeps lowest-ping node (24ms over 180ms and 0ms copy) */
    int rm_dup = qappdata_remove_duplicates(&d, "grp-sub");
    QTEST_ASSERT(rm_dup == 2 && d.profile_count == 2 && strcmp(d.profiles[0].id, "p2") == 0,
                 "remove_duplicates keeps lowest-latency instance");

    /* Remove failed removes p_fail (-1) while leaving healthy p2 */
    int rm_fail = qappdata_remove_failed(&d, "grp-sub");
    QTEST_ASSERT(rm_fail == 1 && d.profile_count == 1 && strcmp(d.profiles[0].id, "p2") == 0,
                 "remove_failed purges unreachable node");

    /* Clear test results & reset usage */
    d.profiles[0].latency_ms = 55;
    d.profiles[0].download_bytes = 4096;
    q_strlcpy(d.profiles[0].exit_country, "DE", sizeof(d.profiles[0].exit_country));
    QTEST_ASSERT(qappdata_clear_test_results(&d, NULL, "p2") == 1 &&
                 d.profiles[0].latency_ms == 0 && d.profiles[0].exit_country[0] == '\0' &&
                 d.profiles[0].download_bytes == 4096,
                 "clear_test_results clears metrics without erasing usage bytes");
    QTEST_ASSERT(qappdata_reset_usage(&d, "grp-sub", NULL) == 1 &&
                 d.profiles[0].upload_bytes == 0 && d.profiles[0].download_bytes == 0,
                 "reset_usage zeroes upload/download counters");

    /* Move profile across groups + clear group profiles */
    QTEST_ASSERT(qappdata_move_profile(&d, "p2", "default") && strcmp(d.profiles[0].group_id, "default") == 0,
                 "move_profile reassigns group_id");
    q_strlcpy(d.settings.active_profile_id, "p2", sizeof(d.settings.active_profile_id));
    QTEST_ASSERT(qappdata_clear_group_profiles(&d, "default") == 1 &&
                 d.profile_count == 0 && d.settings.active_profile_id[0] == '\0',
                 "clear_group_profiles removes nodes and clears active_profile_id");

    /* Rule move & duplicate */
    int orig_rc = d.rule_count;
    QTEST_ASSERT(orig_rc >= 2, "expected at least 2 routing rules for move/duplicate test");
    char first_id[48];
    q_strlcpy(first_id, d.rules[0].id, sizeof(first_id));
    QTEST_ASSERT(qappdata_move_rule(&d, 0, 1) && strcmp(d.rules[1].id, first_id) == 0, "move_rule down");
    QRouteRule *rdup = qappdata_duplicate_rule(&d, 1);
    QTEST_ASSERT(rdup != NULL && d.rule_count == orig_rc + 1 && strstr(rdup->name, "(Copy)") != NULL,
                 "duplicate_rule inserts copy");

    qappdata_free(&d);
    return true;
}

/* ---- 9. Vector SVG Flags (lipis/flag-icons), Qarch Connect/Disconnect SVGs & AppleColorEmoji ---- */

static bool test_svg_assets(void) {
    QSvgAssets *svg = qsvg_init(QARCH_SOURCE_DIR);
    QTEST_ASSERT(svg != NULL, "qsvg_init succeeds");

    int fcnt = qsvg_flag_count(svg);
    QTEST_ASSERT(fcnt >= 260, "packed lipis/flag-icons catalog contains >= 260 flags");
    QTEST_ASSERT(qsvg_has_flag(svg, "us") && qsvg_has_flag(svg, "DE") &&
                 qsvg_has_flag(svg, "uk") && qsvg_has_flag(svg, "ir") && qsvg_has_flag(svg, "jp"),
                 "common country flags present including uk->gb alias");

    /* Decompress & rasterize every single packed lipis/flag-icons SVG cleanly */
    for (int i = 0; i < fcnt; i++) {
        char code[8] = "";
        QTEST_ASSERT(qsvg_flag_code_at(svg, i, code) && code[0], "valid flag entry code");
        uint8_t *rgba = NULL;
        QTEST_ASSERT(qsvg_render_flag_rgba(svg, code, 24, 18, &rgba) && rgba != NULL,
                     "every packed lipis/flag-icons SVG rasterizes to RGBA");
        uint32_t alpha_sum = 0;
        for (int p = 0; p < 24 * 18; p++) alpha_sum += rgba[p * 4 + 3];
        free(rgba);
        QTEST_ASSERT(alpha_sum > 0, "rasterized flag has non-zero alpha");
    }

    /* Connected and disconnected states use the same blue brand mark */
    uint8_t *conn_px = NULL, *disc_px = NULL;
    QTEST_ASSERT(qsvg_render_connect_rgba(svg, true, 48, &conn_px) && conn_px != NULL,
                 "connected Qarch SVG rasterizes");
    QTEST_ASSERT(qsvg_render_connect_rgba(svg, false, 48, &disc_px) && disc_px != NULL,
                 "disconnected Qarch SVG rasterizes");
    int diff_px = 0;
    for (size_t i = 0; i < 48u * 48u * 4u; i += 4u) {
        if (abs((int)conn_px[i] - (int)disc_px[i]) > 15 ||
            abs((int)conn_px[i + 1] - (int)disc_px[i + 1]) > 15 ||
            abs((int)conn_px[i + 2] - (int)disc_px[i + 2]) > 15) {
            diff_px++;
        }
    }
    free(conn_px);
    free(disc_px);
    QTEST_ASSERT(diff_px == 0, "both connection states preserve the same blue Qarch logo");

    uint8_t *brand_px = NULL;
    QTEST_ASSERT(qsvg_render_brand_rgba(svg, 48, &brand_px) && brand_px != NULL,
                 "brand Qarch SVG rasterizes");
    uint32_t brand_alpha = 0;
    for (int i = 0; i < 48 * 48; i++) brand_alpha += brand_px[i * 4 + 3];
    free(brand_px);
    QTEST_ASSERT(brand_alpha > 0, "brand Qarch SVG has non-zero alpha pixels");

    /* Regional Indicator emoji decoding & non-country token filtering */
    char cc[8] = "";
    QTEST_ASSERT(qsvg_flag_code_from_utf8("\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA", cc) && strcmp(cc, "de") == 0,
                 "flag UTF-8 RI pair decodes to 'de'");
    QTEST_ASSERT(qsvg_extract_country_code(svg, "\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8 New York", cc) && strcmp(cc, "us") == 0,
                 "extract_country_code finds US from emoji");
    QTEST_ASSERT(qsvg_extract_country_code(svg, "[UK] London Edge", cc) && strcmp(cc, "gb") == 0,
                 "extract_country_code maps UK->gb");
    QTEST_ASSERT(qsvg_extract_country_code(svg, "Tokyo Vision", cc) && strcmp(cc, "jp") == 0,
                 "extract_country_code matches Tokyo->jp");
    QTEST_ASSERT(!qsvg_extract_country_code(svg, "IP-01 WS Relay", cc),
                 "extract_country_code does not confuse IP/WS tokens with countries");

    char emoji_path[1024] = "";
    QTEST_ASSERT(qsvg_find_emoji_font_path(QARCH_SOURCE_DIR, emoji_path, sizeof(emoji_path)),
                 "AppleColorEmoji.ttf located on disk for streaming");
    char yekan_reg[1024] = "", yekan_sb[1024] = "";
    QTEST_ASSERT(qsvg_find_asset_path(QARCH_SOURCE_DIR, "assets/fonts/YekanBakh-Regular.ttf", yekan_reg, sizeof(yekan_reg)) &&
                 qsvg_find_asset_path(QARCH_SOURCE_DIR, "assets/fonts/YekanBakh-SemiBold.ttf", yekan_sb, sizeof(yekan_sb)),
                 "YekanBakh Regular & SemiBold fonts located on disk");

    qsvg_shutdown(svg, NULL);
    return true;
}

/* ---- 10. IP Geolocation Parser, Privacy & DNS Toggle Storage Tests ---- */

static bool test_geo_ip_and_dns_toggle(void) {
    QGeoLocation g;

    const char *ipwho = "{\"ip\":\"198.51.100.42\",\"success\":true,\"country\":\"Germany\","
                        "\"country_code\":\"DE\",\"region\":\"Hesse\",\"city\":\"Frankfurt am Main\","
                        "\"connection\":{\"isp\":\"Qarch Backbone GmbH\"}}";
    QTEST_ASSERT(qgeo_parse_response_json(ipwho, strlen(ipwho), &g) && g.valid && !g.unavailable,
                 "parse ipwho.is payload");
    QTEST_ASSERT(strcmp(g.ip, "198.51.100.42") == 0 && strcmp(g.country_code, "de") == 0 &&
                 strcmp(g.country, "Germany") == 0 && strcmp(g.city, "Frankfurt am Main") == 0 &&
                 strcmp(g.region, "Hesse") == 0 && strcmp(g.isp, "Qarch Backbone GmbH") == 0,
                 "ipwho.is extracted fields accurate");
    char place[128] = "";
    qgeo_format_place(&g, place, sizeof(place));
    QTEST_ASSERT(strcmp(place, "Frankfurt am Main, Hesse") == 0, "format_place combines city and region");

    const char *ipapi = "{\"ip\":\"203.0.113.9\",\"city\":\"Tokyo\",\"region\":\"Tokyo\","
                        "\"country_name\":\"Japan\",\"country_code\":\"JP\",\"org\":\"AS1234 Example\"}";
    QTEST_ASSERT(qgeo_parse_response_json(ipapi, strlen(ipapi), &g) && strcmp(g.country_code, "jp") == 0,
                 "parse ipapi.co payload");
    qgeo_format_place(&g, place, sizeof(place));
    QTEST_ASSERT(strcmp(place, "Tokyo") == 0, "format_place deduplicates identical city and region");

    const char *ipapi_com = "{\"status\":\"success\",\"country\":\"United Kingdom\",\"countryCode\":\"UK\","
                            "\"regionName\":\"England\",\"city\":\"London\",\"isp\":\"BT\",\"query\":\"192.0.2.5\"}";
    QTEST_ASSERT(qgeo_parse_response_json(ipapi_com, strlen(ipapi_com), &g) &&
                 strcmp(g.country_code, "gb") == 0 && strcmp(g.ip, "192.0.2.5") == 0,
                 "parse ip-api.com payload and normalize UK->gb");

    const char *ipinfo = "{\"ip\":\"9.9.9.9\",\"city\":\"Zurich\",\"region\":\"Zurich\","
                         "\"country\":\"CH\",\"org\":\"AS19281 Quad9\"}";
    QTEST_ASSERT(qgeo_parse_response_json(ipinfo, strlen(ipinfo), &g) &&
                 strcmp(g.country_code, "ch") == 0 && strcmp(g.country, "CH") == 0,
                 "parse ipinfo.io ISO country payload");

    const char *err1 = "{\"success\":false,\"message\":\"You've hit the monthly limit\"}";
    QTEST_ASSERT(!qgeo_parse_response_json(err1, strlen(err1), &g) && !g.valid && g.unavailable &&
                 strstr(g.error, "limit") != NULL, "provider error payload handled gracefully");

    const char *err2 = "{\"status\":\"fail\",\"message\":\"reserved range\"}";
    QTEST_ASSERT(!qgeo_parse_response_json(err2, strlen(err2), &g) && !g.valid && g.unavailable,
                 "ip-api fail payload handled gracefully");

    QTEST_ASSERT(!qgeo_parse_response_json("<html>502</html>", 14, &g) && !g.valid && g.unavailable,
                 "non-JSON HTML error handled gracefully");

    /* DNS Mode OFF persistence + ensure no public geo IP fields are stored on disk */
    char tdir[512];
    QTEST_ASSERT(make_temp_dir("dnsgeo", tdir, sizeof(tdir)), "create temp dir for dns/geo storage test");
    QAppData d;
    qappdata_init_defaults(&d);
    QTEST_ASSERT(d.dns.enable_dns == true, "enable_dns defaults to true");
    d.dns.enable_dns = false;

    QProfile p;
    qprofile_init(&p);
    qlink_parse_single("vless://b831381d-6324-4d53-ad4f-8cda48b30811@1.1.1.1:443?security=tls#Test", &p, NULL, 0);
    qappdata_add_profile(&d, &p);
    char *nodns_json = NULL;
    char cerr[256] = "";
    QTEST_ASSERT(qconfig_build_run(&d, &p, true, &nodns_json, cerr, sizeof(cerr)) &&
                 strstr(nodns_json, "hijack-dns") == NULL,
                 "config_gen omits hijack-dns when enable_dns == false");
    free(nodns_json);
    qprofile_free(&p);

    char err[128] = "";
    QTEST_ASSERT(qstorage_save(tdir, &d, err, sizeof(err)), "save enable_dns=false");
    qappdata_free(&d);

    QAppData loaded;
    memset(&loaded, 0, sizeof(loaded));
    QTEST_ASSERT(qstorage_load(tdir, &loaded, err, sizeof(err)) && loaded.dns.enable_dns == false,
                 "storage roundtrip preserves enable_dns == false");
    qappdata_free(&loaded);

    char jpath[600];
    snprintf(jpath, sizeof(jpath), "%s\\qarch_desktop.json", tdir);
    char *raw = NULL;
    size_t rlen = 0;
    QTEST_ASSERT(qsys_read_file(jpath, &raw, &rlen) && raw != NULL, "read saved json");
    QTEST_ASSERT(strstr(raw, "\"enable_dns\": false") != NULL &&
                 strstr(raw, "\"geo_") == NULL,
                 "saved json stores enable_dns without persisting geo IP location");
    free(raw);
    remove_dir_simple(tdir);
    return true;
}

/* ---- 11. Mutual Exclusivity of Connection Modes & Legacy Migration ---- */

static bool test_conn_mode_exclusivity_and_storage(void) {
    QAppData d;
    qappdata_init_defaults(&d);
    QTEST_ASSERT(d.settings.conn_mode == QMODE_PROXY &&
                 d.settings.enable_tun == false &&
                 d.settings.system_proxy_on_connect == true &&
                 d.settings.dns_listen_port == 1053 &&
                 d.settings.allow_lan == false &&
                 strcmp(d.settings.inbound_host, "127.0.0.1") == 0 &&
                 d.settings.minimize_to_tray == true,
                 "Phase 2 connection mode & tray defaults consistent");

    /* Switch Proxy -> TUN -> DNS -> Proxy verifying strict mutual exclusivity */
    d.dns.enable_dns = false;
    qsettings_set_conn_mode(&d.settings, &d.dns, QMODE_TUN);
    QTEST_ASSERT(d.settings.conn_mode == QMODE_TUN &&
                 d.settings.enable_tun == true &&
                 d.settings.system_proxy_on_connect == false &&
                 d.dns.enable_dns == true,
                 "TUN mode enables tun, disables system proxy, forces DNS");

    qsettings_set_conn_mode(&d.settings, &d.dns, QMODE_DNS);
    QTEST_ASSERT(d.settings.conn_mode == QMODE_DNS &&
                 d.settings.enable_tun == false &&
                 d.settings.system_proxy_on_connect == false &&
                 d.dns.enable_dns == true,
                 "DNS mode disables tun and system proxy exclusively");

    qsettings_set_conn_mode(&d.settings, &d.dns, QMODE_PROXY);
    QTEST_ASSERT(d.settings.conn_mode == QMODE_PROXY &&
                 d.settings.enable_tun == false &&
                 d.settings.system_proxy_on_connect == true,
                 "Proxy mode disables tun and activates system_proxy_on_connect");

    /* Allow LAN helper binds 0.0.0.0 and reverts to 127.0.0.1 */
    qsettings_set_allow_lan(&d.settings, true);
    QTEST_ASSERT(d.settings.allow_lan == true && strcmp(d.settings.inbound_host, "0.0.0.0") == 0,
                 "allow_lan=true sets inbound_host to 0.0.0.0");
    qsettings_set_allow_lan(&d.settings, false);
    QTEST_ASSERT(d.settings.allow_lan == false && strcmp(d.settings.inbound_host, "127.0.0.1") == 0,
                 "allow_lan=false reverts inbound_host to 127.0.0.1");

    /* Persistence roundtrip for DNS mode, custom dns_listen_port, allow_lan, tray options */
    char tdir[512];
    QTEST_ASSERT(make_temp_dir("modes", tdir, sizeof(tdir)), "create temp dir for conn_mode persistence");
    qsettings_set_conn_mode(&d.settings, &d.dns, QMODE_DNS);
    d.settings.dns_listen_port = 5353;
    qsettings_set_allow_lan(&d.settings, true);
    d.settings.remember_last_profile = true;
    d.settings.minimize_to_tray = false;

    char err[128] = "";
    QTEST_ASSERT(qstorage_save(tdir, &d, err, sizeof(err)), "save Phase 2 settings");
    qappdata_free(&d);

    QAppData loaded;
    memset(&loaded, 0, sizeof(loaded));
    QTEST_ASSERT(qstorage_load(tdir, &loaded, err, sizeof(err)), "load Phase 2 settings");
    QTEST_ASSERT(loaded.settings.conn_mode == QMODE_DNS &&
                 loaded.settings.enable_tun == false &&
                 loaded.settings.system_proxy_on_connect == false &&
                 loaded.settings.dns_listen_port == 5353 &&
                 loaded.settings.allow_lan == true &&
                 strcmp(loaded.settings.inbound_host, "0.0.0.0") == 0 &&
                 loaded.settings.remember_last_profile == true &&
                 loaded.settings.minimize_to_tray == false,
                 "Phase 2 settings persisted and reloaded accurately");
    qappdata_free(&loaded);

    /* Legacy JSON with enable_tun=true & no conn_mode migrates cleanly to QMODE_TUN */
    char jpath[600];
    snprintf(jpath, sizeof(jpath), "%s\\qarch_desktop.json", tdir);
    const char *legacy_tun =
        "{\"groups\":[{\"id\":\"default\",\"name\":\"Default\"}],\"profiles\":[],"
        "\"settings\":{\"enable_tun\":true,\"allow_lan\":true,\"inbound_host\":\"127.0.0.1\"}}";
    QTEST_ASSERT(qsys_write_file_atomic(jpath, legacy_tun, strlen(legacy_tun)), "write legacy enable_tun JSON");

    QAppData mig;
    memset(&mig, 0, sizeof(mig));
    QTEST_ASSERT(qstorage_load(tdir, &mig, err, sizeof(err)), "load legacy enable_tun JSON");
    QTEST_ASSERT(mig.settings.conn_mode == QMODE_TUN &&
                 mig.settings.enable_tun == true &&
                 mig.settings.system_proxy_on_connect == false &&
                 mig.settings.allow_lan == true &&
                 strcmp(mig.settings.inbound_host, "0.0.0.0") == 0,
                 "legacy enable_tun=true migrates cleanly to mutually exclusive QMODE_TUN");
    qappdata_free(&mig);
    remove_dir_simple(tdir);
    return true;
}

/* ---- 12. Real TCP/UDP Socket Probes & Disposable HKCU Autostart Helper ---- */

typedef struct QMockUdpDns {
    SOCKET sock;
    int port;
} QMockUdpDns;

static DWORD WINAPI mock_udp_dns_proc(LPVOID param) {
    QMockUdpDns *u = (QMockUdpDns *)param;
    uint8_t buf[512];
    struct sockaddr_in from;
    int fromlen = (int)sizeof(from);
    int n = recvfrom(u->sock, (char *)buf, (int)sizeof(buf), 0, (struct sockaddr *)&from, &fromlen);
    if (n >= 12) {
        buf[2] = (uint8_t)((buf[2] & 0x01) | 0x80); /* QR = 1 response */
        buf[3] = 0x80;                              /* RA = 1, RCODE = 0 */
        sendto(u->sock, (const char *)buf, n, 0, (struct sockaddr *)&from, fromlen);
    }
    return 0;
}

static bool test_net_probes_and_autostart(void) {
    WSADATA wsa;
    QTEST_ASSERT(WSAStartup(MAKEWORD(2, 2), &wsa) == 0, "WSAStartup for net probes");

    /* TCP port listener check + 0.0.0.0 normalization */
    SOCKET ts = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    QTEST_ASSERT(ts != INVALID_SOCKET, "create loopback TCP test socket");
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = 0;
    QTEST_ASSERT(bind(ts, (struct sockaddr *)&sa, sizeof(sa)) == 0 && listen(ts, 2) == 0,
                 "bind & listen loopback TCP socket");
    int salen = (int)sizeof(sa);
    QTEST_ASSERT(getsockname(ts, (struct sockaddr *)&sa, &salen) == 0, "getsockname TCP");
    int tport = (int)ntohs(sa.sin_port);

    QTEST_ASSERT(qsys_is_tcp_port_listening("127.0.0.1", tport, 500),
                 "qsys_is_tcp_port_listening detects open 127.0.0.1 socket");
    QTEST_ASSERT(qsys_is_tcp_port_listening("0.0.0.0", tport, 500),
                 "qsys_is_tcp_port_listening normalizes 0.0.0.0 to 127.0.0.1");
    closesocket(ts);
    QTEST_ASSERT(!qsys_is_tcp_port_listening("127.0.0.1", tport, 120),
                 "qsys_is_tcp_port_listening returns false after socket closes");

    /* UDP DNS probe against mock loopback responder + timeout on closed port */
    QMockUdpDns u;
    memset(&u, 0, sizeof(u));
    u.sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    QTEST_ASSERT(u.sock != INVALID_SOCKET, "create loopback UDP test socket");
    DWORD uto = 2000;
    setsockopt(u.sock, SOL_SOCKET, SO_RCVTIMEO, (const char *)&uto, sizeof(uto));
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = 0;
    QTEST_ASSERT(bind(u.sock, (struct sockaddr *)&sa, sizeof(sa)) == 0, "bind loopback UDP socket");
    salen = (int)sizeof(sa);
    QTEST_ASSERT(getsockname(u.sock, (struct sockaddr *)&sa, &salen) == 0, "getsockname UDP");
    u.port = (int)ntohs(sa.sin_port);

    HANDLE uth = CreateThread(NULL, 0, mock_udp_dns_proc, &u, 0, NULL);
    QTEST_ASSERT(uth != NULL, "spawn mock UDP DNS responder thread");

    uint8_t rcode = 0xFF;
    QTEST_ASSERT(qsys_probe_dns_udp("0.0.0.0", u.port, "example.com", 1000, &rcode) && rcode == 0,
                 "qsys_probe_dns_udp receives valid RCODE=0 response from loopback UDP responder");
    WaitForSingleObject(uth, 1500);
    CloseHandle(uth);
    closesocket(u.sock);

    QTEST_ASSERT(!qsys_probe_dns_udp("127.0.0.1", u.port, "example.com", 150, &rcode),
                 "qsys_probe_dns_udp returns false when UDP responder is down");
    WSACleanup();

    /* Disposable HKCU Run key test (strictly uses 'QarchDesktopTest' and deletes unconditionally) */
    char err[4096] = "";
    const char *test_key = "QarchDesktopTest";
    qsys_set_start_with_system_key(test_key, NULL, false, NULL, 0);
    bool k_set = qsys_set_start_with_system_key(test_key, "--minimized", true, err, sizeof(err));
    bool k_has = qsys_is_start_with_system_key(test_key);
    bool k_clr = qsys_set_start_with_system_key(test_key, NULL, false, err, sizeof(err));
    bool k_gone = !qsys_is_start_with_system_key(test_key);
    QTEST_ASSERT(k_set && k_has && k_clr && k_gone,
                 "HKCU Run disposable key enable/query/disable roundtrip clean");

    return true;
}

/* ---- 13. YekanBakh Persian Shaping & CUI Typography Test ---- */

static bool test_persian_typography(void) {
    char reg_path[1024] = "", sb_path[1024] = "";
    QTEST_ASSERT(qsvg_find_asset_path(QARCH_SOURCE_DIR, "assets/fonts/YekanBakh-Regular.ttf", reg_path, sizeof(reg_path)) &&
                 qsvg_find_asset_path(QARCH_SOURCE_DIR, "assets/fonts/YekanBakh-SemiBold.ttf", sb_path, sizeof(sb_path)),
                 "locate YekanBakh TTF assets");

    cui_sw_renderer *sw = cui_sw_create();
    QTEST_ASSERT(sw != NULL, "cui_sw_create");
    cui_ctx *ui = cui_create(&(cui_ctx_desc){
        .renderer = cui_sw_iface(sw),
        .theme = CUI_THEME_DARK,
        .accent = CUI_ACCENT_GREEN
    });
    QTEST_ASSERT(ui != NULL, "cui_create for typography check");
    cui_set_viewport(ui, 900.0f, 560.0f, 1.0f);

    cui_font f_reg = cui_font_load_file(ui, reg_path);
    cui_font f_sb = cui_font_load_file(ui, sb_path);
    QTEST_ASSERT(f_reg >= 0 && f_sb >= 0, "load YekanBakh Regular & SemiBold fonts into CUI");
    cui_font_add_fallback(ui, CUI_FONT_BODY, f_reg);
    cui_font_add_fallback(ui, CUI_FONT_MEDIUM, f_sb);
    cui_font_add_fallback(ui, CUI_FONT_DISPLAY, f_sb);

    const char *fa_tab = "بیکرانت | ۸۰٫۴گ از ۱۰۰گ | ۲ دی";
    cui_text_metrics tm = cui_measure_text(ui, CUI_FONT_MEDIUM, 13.0f, fa_tab, -1);
    QTEST_ASSERT(tm.width > 80.0f && tm.width < 520.0f,
                 "Persian tab label shapes cleanly to positive reasonable width");

    cui_begin_frame(ui, 1.0f / 60.0f);
    cui_label(ui, fa_tab);
    cui_end_frame(ui);
    const cui_draw_data *dd = cui_get_draw_data(ui);
    QTEST_ASSERT(dd != NULL && dd->command_count > 0 && dd->vertex_count > 0,
                 "Persian frame renders draw commands cleanly");

    cui_destroy(ui);
    cui_sw_destroy(sw);
    return true;
}

/* ---- 14. Unified Policy Precedence, Dest Validator, Bulk Import & Split/AI Storage ---- */

static bool test_policy_split_ai_storage(void) {
    QSplitDestRule r;
    char err[128] = "";

    /* Validation & canonicalization */
    QTEST_ASSERT(qpolicy_parse_dest_rule("  192.168.1.5  ", &r, err, sizeof(err)) &&
                 r.kind == QDEST_IPV4 && strcmp(r.value, "192.168.1.5") == 0,
                 "parse & trim IPv4");
    QTEST_ASSERT(qpolicy_parse_dest_rule("[2001:0DB8::1]", &r, err, sizeof(err)) &&
                 r.kind == QDEST_IPV6 && strcmp(r.value, "2001:db8::1") == 0,
                 "parse & canonicalize bracketed IPv6");
    QTEST_ASSERT(qpolicy_parse_dest_rule("2001:db8::/32", &r, err, sizeof(err)) &&
                 r.kind == QDEST_CIDR && strcmp(r.value, "2001:db8::/32") == 0,
                 "parse IPv6 CIDR");
    QTEST_ASSERT(qpolicy_parse_dest_rule("  *.Example.IR. ", &r, err, sizeof(err)) &&
                 r.kind == QDEST_DOMAIN && strcmp(r.value, "*.example.ir") == 0,
                 "parse & lowercase wildcard domain");

    /* Rejection cases */
    QTEST_ASSERT(!qpolicy_parse_dest_rule("https://example.com", &r, err, sizeof(err)), "reject URL scheme");
    QTEST_ASSERT(!qpolicy_parse_dest_rule("192.168.1.1/33", &r, err, sizeof(err)), "reject invalid IPv4 CIDR prefix");
    QTEST_ASSERT(!qpolicy_parse_dest_rule("010.0.0.1", &r, err, sizeof(err)), "reject ambiguous leading-zero IPv4");
    QTEST_ASSERT(!qpolicy_parse_dest_rule("999.1.1.1", &r, err, sizeof(err)), "reject out-of-range IPv4");
    QTEST_ASSERT(!qpolicy_parse_dest_rule("bad host name", &r, err, sizeof(err)), "reject whitespace");

    /* Bulk import preview & duplicate detection */
    QAppData d;
    qappdata_init_defaults(&d);
    QTEST_ASSERT(d.ai_target_count == 5, "5 built-in AI targets initialized by default");
    QTEST_ASSERT(qpolicy_parse_dest_rule("1.2.3.4", &r, err, sizeof(err)), "seed dest");
    qappdata_add_split_dest(&d, &r);

    const char *bulk =
        "# comment line\n"
        "1.2.3.4\n"
        "8.8.4.4\n"
        "8.8.4.4\n"
        "bad://url\n"
        "*.OpenAI.COM\n";
    QDestImportPreview prev;
    QTEST_ASSERT(qpolicy_preview_bulk_dest_import(&d, bulk, &prev), "preview bulk import");
    QTEST_ASSERT(prev.count == 5 && prev.valid_new_count == 2 && prev.dup_count == 2 && prev.invalid_count == 1,
                 "bulk preview accurately counts new=2, dup=2, invalid=1");
    int committed = qpolicy_commit_bulk_dest_import(&d, &prev);
    qpolicy_free_bulk_dest_preview(&prev);
    QTEST_ASSERT(committed == 2 && d.split_dest_count == 3, "bulk commit adds only valid unique new rules");

    /* Unified precedence: Loopback > AI > Split App > Split Dest > Hotspot > Default */
    d.split.enabled = true;
    d.split.mode = QSPLIT_EXCLUSIVE;
    QSplitAppEntry app_game = { .enabled = true };
    q_strlcpy(app_game.name, "Steam", sizeof(app_game.name));
    q_strlcpy(app_game.exe_name, "steam.exe", sizeof(app_game.exe_name));
    qpolicy_canonical_app_id("C:\\Program Files\\Steam\\steam.exe", "steam.exe", app_game.id, sizeof(app_game.id));
    qappdata_upsert_split_app(&d, &app_game);

    /* Bypass Antigravity in Split Tunnel, then enable AI Force Proxy -> AI must win */
    QSplitAppEntry app_ai = { .enabled = true };
    q_strlcpy(app_ai.name, "Antigravity", sizeof(app_ai.name));
    q_strlcpy(app_ai.exe_name, "Antigravity.exe", sizeof(app_ai.exe_name));
    qpolicy_canonical_app_id(NULL, "Antigravity.exe", app_ai.id, sizeof(app_ai.id));
    qappdata_upsert_split_app(&d, &app_ai);
    d.ai_targets[1].enabled = true; /* Antigravity */

    QPolicyConflictReport crep;
    qpolicy_check_conflicts(&d, &crep);
    QTEST_ASSERT(crep.has_warnings && strstr(crep.summary, "Antigravity") != NULL,
                 "conflict detector flags overlap between AI Force Proxy and Split bypass");

    QTEST_ASSERT(qpolicy_evaluate(&d, NULL, "QarchCore.exe", "1.1.1.1", false) == QPOL_DIRECT,
                 "QarchCore self outbound stays direct");
    QTEST_ASSERT(qpolicy_evaluate(&d, NULL, "Antigravity.exe", "api.openai.com", false) == QPOL_PROXY,
                 "AI Force Proxy beats Exclusive Split bypass");
    QTEST_ASSERT(qpolicy_evaluate(&d, NULL, "steam.exe", "8.8.8.8", false) == QPOL_DIRECT,
                 "Split Excluded app goes Direct");
    QTEST_ASSERT(qpolicy_evaluate(&d, NULL, "chrome.exe", "api.openai.com", false) == QPOL_DIRECT,
                 "Split Excluded wildcard domain goes Direct");
    QTEST_ASSERT(qpolicy_evaluate(&d, NULL, "chrome.exe", "github.com", false) == QPOL_PROXY,
                 "Non-excluded app/domain uses Proxy in Exclusive mode");

    /* Inclusive mode flips default to Direct and sends selected items + Hotspot clients to Proxy */
    d.split.mode = QSPLIT_INCLUSIVE;
    QTEST_ASSERT(qpolicy_evaluate(&d, NULL, "chrome.exe", "github.com", false) == QPOL_DIRECT,
                 "Unselected app/domain goes Direct in Inclusive mode");
    QTEST_ASSERT(qpolicy_evaluate(&d, NULL, "steam.exe", "github.com", false) == QPOL_PROXY,
                 "Selected app goes Proxy in Inclusive mode");
    QTEST_ASSERT(qpolicy_evaluate(&d, NULL, NULL, "github.com", true) == QPOL_PROXY,
                 "Hotspot client goes Proxy even in Inclusive mode");

    /* Storage roundtrip for Split, AI, Power, Hotspot, Update fields */
    char tdir[512];
    QTEST_ASSERT(make_temp_dir("polstore", tdir, sizeof(tdir)), "make temp dir for policy storage");
    d.settings.keep_connected_on_sleep_lid = true;
    q_strlcpy(d.settings.hotspot_ssid, "Qarch-Share", sizeof(d.settings.hotspot_ssid));
    q_strlcpy(d.settings.hotspot_password, "Secret1234", sizeof(d.settings.hotspot_password));
    d.settings.hotspot_fail_closed = true;
    d.settings.hotspot_band = 2;
    q_strlcpy(d.settings.update_manifest_url, "", sizeof(d.settings.update_manifest_url));
    d.ai_targets[0].fail_closed = true;

    QTEST_ASSERT(qstorage_save(tdir, &d, err, sizeof(err)), "save policy+split+ai+settings");
    qappdata_free(&d);

    QAppData ld;
    QTEST_ASSERT(qstorage_load(tdir, &ld, err, sizeof(err)), "load policy+split+ai+settings");
    QTEST_ASSERT(ld.split.enabled && ld.split.mode == QSPLIT_INCLUSIVE &&
                 ld.split_app_count == 2 && ld.split_dest_count == 3 &&
                 ld.ai_target_count >= 5 && ld.ai_targets[0].fail_closed && ld.ai_targets[1].enabled &&
                 ld.settings.keep_connected_on_sleep_lid &&
                 strcmp(ld.settings.hotspot_ssid, "Qarch-Share") == 0 &&
                 ld.settings.hotspot_fail_closed && ld.settings.hotspot_band == 2,
                 "storage roundtrip preserves split, AI targets, sleep/wake, hotspot & update settings");
    qappdata_free(&ld);
    remove_dir_simple(tdir);
    return true;
}

/* ---- 15. Updater SemVer, Manifest, Cache, BCrypt SHA-256 & Authenticode ---- */

static bool test_updater(void) {
    QTEST_ASSERT(qupdate_compare_semver("1.0.0-alpha", "1.0.0-alpha.1") < 0, "semver alpha < alpha.1");
    QTEST_ASSERT(qupdate_compare_semver("1.0.0-alpha.1", "1.0.0-beta") < 0, "semver alpha.1 < beta");
    QTEST_ASSERT(qupdate_compare_semver("1.0.0-beta", "1.0.0") < 0, "semver prerelease < stable");
    QTEST_ASSERT(qupdate_compare_semver("1.0.0", "v1.0.1") < 0, "semver 1.0.0 < v1.0.1");
    QTEST_ASSERT(qupdate_compare_semver("v1.2.0", "1.2.0") == 0, "semver v-prefix equal");
    QTEST_ASSERT(qupdate_compare_semver("2.0.0", "1.9.9") > 0, "semver major precedence");

    QUpdateManifest m;
    char err[4096] = "";
    const char *bad_json = "{\"version\":\"1.1.0\",\"notes\":\"missing url\"}";
    QTEST_ASSERT(!qupdate_parse_manifest_json(bad_json, strlen(bad_json), &m, err, sizeof(err)),
                 "manifest missing download_url rejected");

    const char *good_json =
        "{\"version\":\"v1.2.0\",\"release_date\":\"2026-12-01\","
        "\"notes\":\"Fixes & improvements\",\"download_url\":\"https://updates.example/Qarch-1.2.0.exe\","
        "\"sha256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\"}";
    QTEST_ASSERT(qupdate_parse_manifest_json(good_json, strlen(good_json), &m, err, sizeof(err)) &&
                 m.valid && strcmp(m.version, "v1.2.0") == 0 &&
                 strcmp(m.release_date, "2026-12-01") == 0 &&
                 strlen(m.sha256) == 64,
                 "valid update manifest JSON parses all required fields");

    /* Cache TTL and rate limit */
    QTEST_ASSERT(qupdate_should_use_cache(1000, 1000 + 60, false), "cache valid within 1h TTL");
    QTEST_ASSERT(!qupdate_should_use_cache(1000, 1000 + QARCH_UPDATE_CACHE_TTL_SEC + 1, false), "cache expired after TTL");
    QTEST_ASSERT(!qupdate_should_use_cache(1000, 1000 + 60, true), "force bypasses cache");
    QTEST_ASSERT(qupdate_is_rate_limited(1000, 1002), "rate limit triggers within 5s");
    QTEST_ASSERT(!qupdate_is_rate_limited(1000, 1006), "rate limit clears after 5s");

    /* Offline check: compiled feeds enforce throttling without making a request. */
    QSettings s;
    memset(&s, 0, sizeof(s));
    QUpdateCheckResult cr;
    if (QARCH_UPDATE_MANIFEST_URL[0]) {
        s.update_last_checked = (int64_t)time(NULL);
        QTEST_ASSERT(!qupdate_check_now(&s, NULL, true, &cr) &&
                     q_streq(cr.status_text, "Rate-limited"), "manual check is throttled offline");
    } else {
        QTEST_ASSERT(!qupdate_check_now(&s, NULL, true, &cr) && cr.error[0],
                     "unconfigured build reports missing feed");
    }

    /* BCrypt SHA-256 + WinVerifyTrust rejection on unsigned file */
    char tdir[512];
    QTEST_ASSERT(make_temp_dir("upd", tdir, sizeof(tdir)), "temp dir for updater crypto test");
    char fpath[600];
    snprintf(fpath, sizeof(fpath), "%s\\sample.bin", tdir);
    QTEST_ASSERT(qsys_write_file_atomic(fpath, "abc", 3), "write sample file for sha256");

    char hex[68] = "";
    QTEST_ASSERT(qupdate_compute_sha256_file(fpath, hex, err, sizeof(err)) &&
                 strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
                 "BCrypt SHA-256 matches known test vector for 'abc'");
    QTEST_ASSERT(!qupdate_verify_authenticode(fpath, err, sizeof(err)) && err[0] != '\0',
                 "WinVerifyTrust rejects unsigned sample file cleanly");

    DeleteFileA(fpath);
    remove_dir_simple(tdir);
    return true;
}

/* ---- 16. Power/Sleep/Wake, Hotspot, App Discovery & Force Proxy for AI ---- */

static bool test_power_hotspot_ai_discovery(void) {
    /* Power monitor state machine + bounded exponential backoff */
    QPowerMonitor pm;
    qpower_init(&pm);
    QTEST_ASSERT(pm.state == QPOWER_IDLE && pm.max_retries == 5, "power monitor initial state");

    QPowerAction act = qpower_handle_message(&pm, PBT_APMSUSPEND, 0, true, true);
    QTEST_ASSERT(act == QPOWER_ACT_SUSPEND_TEARDOWN && pm.state == QPOWER_SLEEPING && pm.desired_reconnect,
                 "suspend while keep_connected+connected triggers teardown & sets SLEEPING");

    act = qpower_handle_message(&pm, PBT_APMRESUMESUSPEND, 0, true, false);
    QTEST_ASSERT(act == QPOWER_ACT_WAKE_RECONNECT && pm.state == QPOWER_RECONNECTING && pm.retry_attempt == 0,
                 "wake resume triggers reconnect");

    QTEST_ASSERT(qpower_next_backoff_ms(0) == 1200 && qpower_next_backoff_ms(4) == 15000,
                 "backoff intervals bounded cleanly");
    ULONGLONG t = 10000;
    for (int i = 0; i < 5; i++) {
        QTEST_ASSERT(qpower_schedule_next_retry(&pm, t), "schedule retry within max_retries");
        t += 20000;
    }
    QTEST_ASSERT(!qpower_schedule_next_retry(&pm, t) && pm.state == QPOWER_NEEDS_ATTENTION,
                 "exhausting max retries transitions to QPOWER_NEEDS_ATTENTION");
    qpower_mark_recovered(&pm);
    QTEST_ASSERT(pm.state == QPOWER_CONNECTED && !pm.desired_reconnect, "mark_recovered sets QPOWER_CONNECTED");

    /* Live OS lid policy query (read-only, non-mutating) */
    QPowerLidPolicy lp;
    char err[4096] = "";
    bool lp_ok = qpower_query_lid_policy(&lp, err, sizeof(err));
    QTEST_ASSERT(lp_ok || err[0] != '\0', "qpower_query_lid_policy completes or reports structured error");

    /* Hotspot validation + non-destructive capability probe */
    QTEST_ASSERT(!qhotspot_validate_config("", "12345678", err, sizeof(err)), "hotspot rejects empty SSID");
    QTEST_ASSERT(!qhotspot_validate_config("123456789012345678901234567890123", "12345678", err, sizeof(err)),
                 "hotspot rejects >32 char SSID");
    QTEST_ASSERT(!qhotspot_validate_config("QarchHotspot", "short", err, sizeof(err)), "hotspot rejects <8 char WPA2 key");
    QTEST_ASSERT(qhotspot_validate_config("QarchHotspot", "ValidPass123", err, sizeof(err)), "hotspot accepts valid SSID+key");

    QHotspotCapability hcap;
    QTEST_ASSERT(qhotspot_probe_capability(&hcap, false) && hcap.probed, "hotspot capability probe completes cleanly");

    /* Windows app discovery + system path detection */
    QTEST_ASSERT(qapp_is_system_exe_path("C:\\Windows\\System32\\svchost.exe", "svchost.exe"),
                 "detects System32 system exe");
    QTEST_ASSERT(!qapp_is_system_exe_path("C:\\Program Files\\Mozilla Firefox\\firefox.exe", "firefox.exe"),
                 "does not flag Firefox as OS system exe");

    QAppDiscoveryList dlist;
    QTEST_ASSERT(qapp_discover_windows_apps(&dlist, false) && dlist.count >= 1,
                 "Windows app discovery enumerates >= 1 real installed/running app");
    qapp_discovery_list_free(&dlist);

    /* AI Force Proxy evaluation states */
    QAppData app;
    qappdata_init_defaults(&app);
    /* Custom missing exe -> Not detected; Antigravity w/ fail_closed while disconnected & non-admin -> Could not enforce */
    QAiAppTarget custom = { .enabled = true, .builtin = false, .fail_closed = false };
    q_strlcpy(custom.id, "ai_custom_missing", sizeof(custom.id));
    q_strlcpy(custom.label, "Missing AI IDE", sizeof(custom.label));
    q_strlcpy(custom.exe_names, "definitely_nonexistent_ai_binary_999.exe", sizeof(custom.exe_names));
    q_strlcpy(custom.exe_path, "C:\\NonExistent\\missing.exe", sizeof(custom.exe_path));
    qappdata_upsert_ai_target(&app, &custom);

    app.ai_targets[0].enabled = true; /* codex */
    app.ai_targets[0].fail_closed = true;

    QAiTargetStatus sts[16];
    QAiLeakReport leak;
    QAiWfpSession wfp;
    qai_wfp_init(&wfp);
    qai_evaluate_targets(&app, false, false, NULL, 0, &wfp, sts, 16, &leak);
    QTEST_ASSERT(sts[app.ai_target_count - 1].state == QAI_STATE_NOT_DETECTED,
                 "nonexistent AI target reported as Not detected");
    QTEST_ASSERT(sts[0].state == QAI_STATE_COULD_NOT_ENFORCE && leak.warning_count >= 1,
                 "fail-closed AI target without admin when VPN disconnected reports Could not enforce");

    /* Simulate active connection routing a running/custom cmd.exe AI target in TUN mode */
    q_strlcpy(custom.id, "ai_custom_cmd", sizeof(custom.id));
    q_strlcpy(custom.label, "Cmd Test", sizeof(custom.label));
    q_strlcpy(custom.exe_path, "C:\\Windows\\System32\\cmd.exe", sizeof(custom.exe_path));
    q_strlcpy(custom.exe_names, "cmd.exe", sizeof(custom.exe_names));
    custom.fail_closed = false;
    qappdata_upsert_ai_target(&app, &custom);
    qsettings_set_conn_mode(&app.settings, &app.dns, QMODE_TUN);
    app.dns.disable_ipv6 = false;
    QPbConnMeta fake_conn = { .id = "c1", .process = "cmd.exe", .dest = "api.anthropic.com:443", .outbound = "proxy" };
    qai_evaluate_targets(&app, true, true, &fake_conn, 1, &wfp, sts, 16, &leak);
    QTEST_ASSERT(sts[app.ai_target_count - 1].detected &&
                 sts[app.ai_target_count - 1].state == QAI_STATE_PARTIAL,
                 "TUN without disable_ipv6 reports Partially protected honestly");

    app.dns.disable_ipv6 = true;
    app.dns.block_quic = true;
    app.dns.dns_routing = true;
    qai_evaluate_targets(&app, true, true, &fake_conn, 1, &wfp, sts, 16, &leak);
    QTEST_ASSERT(sts[app.ai_target_count - 1].detected &&
                 sts[app.ai_target_count - 1].state == QAI_STATE_ROUTED,
                 "existing binary with TUN + DNS + IPv6 + QUIC hardening reports Routed through VPN");

    qappdata_free(&app);
    return true;
}

/* ---- 17. Bugfix Regressions (Hotspot Base64, System Proxy Matching, WinINet Bypass, Process Regex & Hotspot Sharing) ---- */

static bool test_bugfix_regressions(void) {
    /* 1. Hotspot -EncodedCommand Base64 must include '=' padding (length % 4 == 0) */
    static const uint8_t sample_bytes[] = { 0x41, 0x00, 0x42, 0x00, 0x43, 0x00, 0x44, 0x00 };
    for (size_t n = 1; n <= sizeof(sample_bytes); n++) {
        char *enc = q_base64_encode(sample_bytes, n, false, true);
        QTEST_ASSERT(enc != NULL && (strlen(enc) % 4) == 0,
                     "padded base64 for PowerShell -EncodedCommand is a multiple of 4");
        free(enc);
    }

    /* 2. Conflict-safe system proxy matcher must match Qarch endpoints and spare external proxies */
    QTEST_ASSERT(qsys_server_matches_proxy("127.0.0.1:2080", "127.0.0.1:2080", "127.0.0.1", 2080),
                 "matches plain 127.0.0.1:2080");
    QTEST_ASSERT(qsys_server_matches_proxy("http=127.0.0.1:2080;https=127.0.0.1:2080", NULL, "127.0.0.1", 2080),
                 "matches scheme-prefixed HTTP/HTTPS WinINet proxy string");
    QTEST_ASSERT(qsys_server_matches_proxy("socks=localhost:2080", NULL, "127.0.0.1", 2080),
                 "matches localhost variant on matching port");
    QTEST_ASSERT(qsys_server_matches_proxy("http=[::1]:2080", NULL, "127.0.0.1", 2080),
                 "matches IPv6 loopback variant on matching port");
    QTEST_ASSERT(!qsys_server_matches_proxy("127.0.0.1:7890", "127.0.0.1:2080", "127.0.0.1", 2080),
                 "does NOT match third-party proxy on another port");
    QTEST_ASSERT(!qsys_server_matches_proxy("10.0.0.2:3128", NULL, "127.0.0.1", 2080),
                 "does NOT match corporate manual proxy");
    QTEST_ASSERT(!qsys_server_matches_proxy("", NULL, "127.0.0.1", 2080),
                 "empty server string does not match");

    /* 3. WinINet proxy bypass normalization for large split-tunnel destination lists */
    char norm_bp[4096];
    QTEST_ASSERT(qsys_normalize_wininet_proxy_bypass(
                     "localhost;192.168.50.0/24;1.2.3.4/32;*.example.ir;<local>",
                     norm_bp, sizeof(norm_bp)),
                 "normalizes WinINet proxy bypass rules cleanly");
    QTEST_ASSERT(strstr(norm_bp, "192.168.50.*") != NULL &&
                 strstr(norm_bp, "1.2.3.4") != NULL &&
                 strstr(norm_bp, "*.example.ir") != NULL &&
                 strstr(norm_bp, "<local>") != NULL,
                 "normalized bypass contains expected IPv4/wildcard/<local> patterns");

    /* 4a. Case-insensitive process_path_regex + hotspot 192.168.137.0/24 forwarding in Rule TUN mode */
    QAppData app;
    qappdata_init_defaults(&app);
    qsettings_set_conn_mode(&app.settings, &app.dns, QMODE_TUN);
    app.dns.routing_mode = QROUTE_RULE;
    app.split.enabled = true;
    app.split.mode = QSPLIT_EXCLUSIVE;

    QSplitAppEntry sa = { .enabled = true };
    q_strlcpy(sa.name, "CustomTool", sizeof(sa.name));
    q_strlcpy(sa.exe_name, "CustomTool.exe", sizeof(sa.exe_name));
    q_strlcpy(sa.exe_path, "D:\\Apps\\My Tool\\CustomTool.exe", sizeof(sa.exe_path));
    qpolicy_canonical_app_id(sa.exe_path, sa.exe_name, sa.id, sizeof(sa.id));
    qappdata_upsert_split_app(&app, &sa);

    QProfile prof;
    qprofile_init(&prof);
    char err[4096] = "";
    QTEST_ASSERT(qlink_parse_single(
                     "vless://b831381d-6324-4d53-ad4f-8cda48b30811@1.1.1.1:443?security=tls&sni=example.com#RegTest",
                     &prof, err, sizeof(err)),
                 "parse sample vless profile");

    char *cfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &prof, true, &cfg, err, sizeof(err)), "build rule TUN config");
    QTEST_ASSERT(strstr(cfg, "\"process_path_regex\"") != NULL &&
                 strstr(cfg, "(?i)") != NULL &&
                 strstr(cfg, "CustomTool\\\\.exe") != NULL &&
                 strstr(cfg, "\"192.168.137.0/24\"") != NULL,
                 "rule TUN emits case-insensitive escaped process_path_regex and hotspot source_ip_cidr rule");
    free(cfg);

    /* 4b. Global TUN mode also preserves hotspot 192.168.137.0/24 forwarding */
    app.dns.routing_mode = QROUTE_GLOBAL;
    char *gcfg = NULL;
    QTEST_ASSERT(qconfig_build_run(&app, &prof, true, &gcfg, err, sizeof(err)), "build global TUN config");
    QTEST_ASSERT(strstr(gcfg, "\"192.168.137.0/24\"") != NULL,
                 "global TUN preserves hotspot source_ip_cidr rule");
    free(gcfg);
    qprofile_free(&prof);
    qappdata_free(&app);

    /* 5. Token list helpers for Quick Shield bypass apps (paths with spaces, bare-to-path upgrade, removal) */
    char bp_apps[2048] = "steam.exe, C:\\Users\\Alice Smith\\My App\\tool.exe; discord.exe";
    char toks[16][512];
    int tcnt = q_token_list_parse(bp_apps, toks, 16);
    QTEST_ASSERT(tcnt == 3 &&
                 strcmp(toks[0], "steam.exe") == 0 &&
                 strcmp(toks[1], "C:\\Users\\Alice Smith\\My App\\tool.exe") == 0 &&
                 strcmp(toks[2], "discord.exe") == 0,
                 "q_token_list_parse preserves spaces inside Windows paths");

    /* Upgrade bare steam.exe -> full picked path */
    QTEST_ASSERT(q_token_list_add_unique(bp_apps, sizeof(bp_apps), "C:\\Program Files (x86)\\Steam\\steam.exe", true),
                 "q_token_list_add_unique upgrades bare exe name to full path");
    QTEST_ASSERT(!q_token_list_add_unique(bp_apps, sizeof(bp_apps), "STEAM.EXE", true),
                 "q_token_list_add_unique ignores bare name when full path is already present");
    QTEST_ASSERT(q_token_list_remove_at(bp_apps, sizeof(bp_apps), 1),
                 "q_token_list_remove_at deletes middle entry cleanly");
    tcnt = q_token_list_parse(bp_apps, toks, 16);
    QTEST_ASSERT(tcnt == 2 &&
                 strcmp(toks[0], "C:\\Program Files (x86)\\Steam\\steam.exe") == 0 &&
                 strcmp(toks[1], "discord.exe") == 0,
                 "q_token_list_parse after upgrade and middle removal has expected 2 items");

    /* 6. Bounded PowerShell runner enforces timeout & kills stalled script */
    char ps_out[256] = "";
    uint32_t ps_exit = 0;
    ULONGLONG t0 = GetTickCount64();
    bool ps_ok = qhotspot_run_powershell_timeout("Start-Sleep -Seconds 15", 450, ps_out, sizeof(ps_out), &ps_exit);
    ULONGLONG dt = GetTickCount64() - t0;
    QTEST_ASSERT(!ps_ok && ps_exit == ERROR_TIMEOUT && dt < 5000,
                 "qhotspot_run_powershell_timeout aborts stalled script with ERROR_TIMEOUT within bound");

    ps_out[0] = '\0';
    ps_exit = 1;
    QTEST_ASSERT(qhotspot_run_powershell_timeout("Write-Output 'QARCH_PS_OK'", 8000, ps_out, sizeof(ps_out), &ps_exit) &&
                 ps_exit == 0 &&
                 strstr(ps_out, "QARCH_PS_OK") != NULL,
                 "qhotspot_run_powershell_timeout succeeds on fast script and captures stdout");

    /* 7. Always-Administrator manifest & relaunch/autostart argument helpers */
    char manifest_path[1024] = "", rc_path[1024] = "";
    snprintf(manifest_path, sizeof(manifest_path), "%s/resources/qarch.manifest", QARCH_SOURCE_DIR);
    snprintf(rc_path, sizeof(rc_path), "%s/resources/qarch.rc", QARCH_SOURCE_DIR);
    char *manifest_buf = NULL, *rc_buf = NULL;
    size_t manifest_len = 0, rc_len = 0;
    QTEST_ASSERT(qsys_read_file(manifest_path, &manifest_buf, &manifest_len) && manifest_buf != NULL,
                 "read resources/qarch.manifest");
    QTEST_ASSERT(strstr(manifest_buf, "level=\"requireAdministrator\"") != NULL &&
                 strstr(manifest_buf, "level=\"asInvoker\"") == NULL,
                 "qarch.manifest enforces requireAdministrator execution level");
    free(manifest_buf);

    QTEST_ASSERT(qsys_read_file(rc_path, &rc_buf, &rc_len) && rc_buf != NULL,
                 "read resources/qarch.rc");
    QTEST_ASSERT(strstr(rc_buf, "1 24 \"qarch.manifest\"") != NULL,
                 "qarch.rc binds qarch.manifest as resource ID 1 (RT_MANIFEST)");
    free(rc_buf);

    char rargs[512] = "";
    QTEST_ASSERT(qsys_build_relaunch_args("C:\\ProgramData\\Qarch Test", true, true, true, rargs, sizeof(rargs)) &&
                 strcmp(rargs, "--config-dir \"C:\\ProgramData\\Qarch Test\" --minimized --auto-connect --qarch-elevated-attempt") == 0,
                 "qsys_build_relaunch_args preserves config-dir, minimized, auto-connect, and elevated-attempt flag");
    QTEST_ASSERT(qsys_build_relaunch_args(NULL, false, false, true, rargs, sizeof(rargs)) &&
                 strcmp(rargs, "--qarch-elevated-attempt") == 0,
                 "qsys_build_relaunch_args formats single attempt flag cleanly");

    char ecmd[512] = "";
    QTEST_ASSERT(qsys_format_exe_command("C:\\Program Files\\Qarch\\QarchDesktop.exe", "--minimized", ecmd, sizeof(ecmd)) &&
                 strcmp(ecmd, "\"C:\\Program Files\\Qarch\\QarchDesktop.exe\" --minimized") == 0,
                 "qsys_format_exe_command quotes executable path and appends arguments");

    /* 8. TUN CIDR conflict detection, auto-selection & JSON override */
    uint32_t ip_a = 0, ip_b = 0, ip_c = 0;
    int p_a = 0, p_b = 0, p_c = 0;
    QTEST_ASSERT(qsys_parse_ipv4_cidr("172.19.0.1/28", &ip_a, &p_a) && p_a == 28 &&
                 qsys_parse_ipv4_cidr("172.19.0.1/24", &ip_b, &p_b) && p_b == 24 &&
                 qsys_parse_ipv4_cidr("172.29.10.1/30", &ip_c, &p_c) && p_c == 30,
                 "qsys_parse_ipv4_cidr parses valid TUN CIDRs");
    QTEST_ASSERT(!qsys_parse_ipv4_cidr("999.0.0.1/24", &ip_a, &p_a) &&
                 !qsys_parse_ipv4_cidr("172.19.0.1", &ip_a, &p_a) &&
                 !qsys_parse_ipv4_cidr("172.19.0.1/33", &ip_a, &p_a),
                 "qsys_parse_ipv4_cidr rejects invalid IPv4 CIDRs");
    QTEST_ASSERT(qsys_ipv4_cidrs_overlap(ip_a, p_a, ip_b, p_b) &&
                 !qsys_ipv4_cidrs_overlap(ip_c, p_c, ip_b, p_b),
                 "qsys_ipv4_cidrs_overlap detects overlapping vs disjoint TUN subnets");

    /* 127.0.0.1/30 always overlaps loopback on Windows and must auto-switch to a free /30 */
    char picked[64] = "", cdesc[128] = "";
    QTEST_ASSERT(qsys_pick_available_tun_cidr("127.0.0.1/30", "172.29.10.1/30",
                                              picked, sizeof(picked), cdesc, sizeof(cdesc)) &&
                 strcmp(picked, "127.0.0.1/30") != 0 &&
                 strcmp(picked, "172.29.10.1/30") != 0 &&
                 qsys_parse_ipv4_cidr(picked, &ip_a, &p_a) && p_a == 30,
                 "qsys_pick_available_tun_cidr avoids conflicting host IP and excluded CIDR");

    /* Override TUN address cleanly in generated sing-box JSON */
    QAppData tap;
    qappdata_init_defaults(&tap);
    QTEST_ASSERT(strcmp(tap.settings.tun_ipv4_cidr, "172.29.10.1/30") == 0,
                 "default TUN IPv4 CIDR uses non-172.19 subnet");
    tap.settings.conn_mode = QMODE_TUN;
    strcpy(tap.settings.tun_ipv4_cidr, "172.19.0.1/28");
    QProfile tprof;
    memset(&tprof, 0, sizeof(tprof));
    QTEST_ASSERT(qlink_parse_single(
                     "vless://b831381d-6324-4d53-ad4f-8cda48b30811@1.1.1.1:443?security=tls&sni=example.com#TunOverride",
                     &tprof, err, sizeof(err)),
                 "parse sample vless profile for TUN override");
    char *base_tun_json = NULL, *overridden_json = NULL;
    QTEST_ASSERT(qconfig_build_run(&tap, &tprof, false, &base_tun_json, err, sizeof(err)) &&
                 strstr(base_tun_json, "172.19.0.1/28") != NULL,
                 "base TUN config contains configured CIDR");
    QTEST_ASSERT(qconfig_override_tun_cidr(base_tun_json, "172.29.20.1/30", &overridden_json) &&
                 overridden_json != NULL &&
                 strstr(overridden_json, "172.29.20.1/30") != NULL &&
                 strstr(overridden_json, "172.19.0.1/28") == NULL,
                 "qconfig_override_tun_cidr updates tun inbound address cleanly");
    free(base_tun_json);
    free(overridden_json);
    qprofile_free(&tprof);
    qappdata_free(&tap);

    /* 9. Verify connect/disconnect button locked width based on "Disconnect" metrics */
    cui_ctx *ui = cui_create(NULL);
    QTEST_ASSERT(ui != NULL, "cui_create succeeds for UI metrics verification");
    if (ui) {
        cui_theme *thm = cui_theme_get(ui);
        float btn_fs = thm ? (thm->text_lg - 1.0f) : 14.0f;
        float disc_tw = cui_measure_text(ui, CUI_FONT_MEDIUM, btn_fs, "Disconnect", -1).width;
        float conn_tw = cui_measure_text(ui, CUI_FONT_MEDIUM, btn_fs, "Connect", -1).width;
        QTEST_ASSERT(disc_tw > conn_tw, "Disconnect label is wider than Connect label");
        float fixed_w = ceilf(18.0f + 6.0f + disc_tw + 36.0f);
        QTEST_ASSERT(fixed_w >= ceilf(18.0f + 6.0f + conn_tw + 36.0f), "Fixed button width covers both states");
        QTEST_ASSERT(fixed_w > 90.0f, "Button has substantial stable width");
        cui_destroy(ui);
    }

    return true;
}

int main(void) {
    printf("Running Qarch Desktop tests...\n");
    if (test_str_util())                        printf("  [PASS] str_util\n");
    if (test_json())                            printf("  [PASS] json\n");
    if (test_link_parser())                     printf("  [PASS] link_parser\n");
    if (test_storage())                         printf("  [PASS] storage\n");
    if (test_config_gen_structure())            printf("  [PASS] config_gen_structure\n");
    if (test_qr_encoder())                      printf("  [PASS] qr_encoder\n");
    if (test_profile_and_group_mgmt())          printf("  [PASS] profile_and_group_mgmt\n");
    if (test_svg_assets())                      printf("  [PASS] svg_assets\n");
    if (test_geo_ip_and_dns_toggle())           printf("  [PASS] geo_ip_and_dns_toggle\n");
    if (test_conn_mode_exclusivity_and_storage()) printf("  [PASS] conn_mode_exclusivity\n");
    if (test_net_probes_and_autostart())        printf("  [PASS] net_probes_and_autostart\n");
    if (test_persian_typography())              printf("  [PASS] persian_typography\n");
    if (test_policy_split_ai_storage())         printf("  [PASS] policy_split_ai_storage\n");
    if (test_updater())                         printf("  [PASS] updater\n");
    if (test_power_hotspot_ai_discovery())      printf("  [PASS] power_hotspot_ai_discovery\n");
    if (test_live_core_ipc())                   printf("  [PASS] live_core_ipc\n");
    if (test_bugfix_regressions())              printf("  [PASS] bugfix_regressions\n");

    printf("Summary: %d assertions checked, %d failures.\n", g_tests_run, g_tests_failed);
    return g_tests_failed ? 1 : 0;
}
