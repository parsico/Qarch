#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>

#include "core/push_client.h"
#include "sys/win_sys.h"
#include "util/json.h"
#include "util/str_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool derive_p2p_key(const char *sender_id, const char *target_id, uint8_t key[32]) {
    if (!sender_id || !target_id || !key) return false;

    char seed[256];
    snprintf(seed, sizeof(seed), "%s:%s:QARCH_P2P_ENCRYPT_2026", target_id, sender_id);

    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    DWORD hash_len = 0, cb_data = 0;

    NTSTATUS st = BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0);
    if (st != 0) return false;

    st = BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, (PUCHAR)&hash_len, sizeof(DWORD), &cb_data, 0);
    if (st == 0 && hash_len == 32) {
        st = BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0);
    }
    if (st != 0 || !hHash) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return false;
    }

    BCryptHashData(hHash, (PUCHAR)seed, (ULONG)strlen(seed), 0);
    bool ok = (BCryptFinishHash(hHash, key, 32, 0) == 0);

    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

bool qpush_encrypt_payload(const char *sender_id, const char *target_id, const char *in_plain, char *out_cipher, size_t out_cap) {
    if (!sender_id || !target_id || !in_plain || !out_cipher || out_cap < 4) return false;
    size_t in_len = strlen(in_plain);
    if (in_len == 0 || in_len > 16384) return false;

    uint8_t key[32];
    if (!derive_p2p_key(sender_id, target_id, key)) return false;

    uint8_t *enc = (uint8_t *)malloc(in_len);
    if (!enc) return false;

    for (size_t i = 0; i < in_len; i++) {
        uint8_t k = (uint8_t)(key[i % 32] ^ (uint8_t)((i * 37) & 0xFF));
        enc[i] = (uint8_t)((uint8_t)in_plain[i] ^ k);
    }

    char *b64 = q_base64_encode(enc, in_len, true, false);
    free(enc);
    if (!b64) return false;

    q_strlcpy(out_cipher, b64, out_cap);
    free(b64);
    return true;
}

bool qpush_decrypt_payload(const char *sender_id, const char *target_id, const char *in_cipher, char *out_plain, size_t out_cap) {
    if (!sender_id || !target_id || !in_cipher || !out_plain || out_cap < 2) return false;
    size_t in_len = strlen(in_cipher);
    if (in_len == 0) return false;

    uint8_t *dec = NULL;
    size_t dec_len = 0;
    if (!q_base64_decode(in_cipher, in_len, &dec, &dec_len) || !dec || dec_len == 0) {
        free(dec);
        return false;
    }

    uint8_t key[32];
    if (!derive_p2p_key(sender_id, target_id, key)) {
        free(dec);
        return false;
    }

    if (dec_len >= out_cap) dec_len = out_cap - 1;
    for (size_t i = 0; i < dec_len; i++) {
        uint8_t k = (uint8_t)(key[i % 32] ^ (uint8_t)((i * 37) & 0xFF));
        out_plain[i] = (char)((uint8_t)dec[i] ^ k);
    }
    out_plain[dec_len] = '\0';
    free(dec);
    return true;
}

bool qpush_send(const char *relay_url,
                const char *sender_id,
                const char *target_id,
                const char *type,
                const char *title,
                const char *plain_payload,
                char *out_err,
                size_t err_cap)
{
    if (!relay_url || !relay_url[0]) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Relay URL is empty");
        return false;
    }
    if (!sender_id || !sender_id[0] || !target_id || !target_id[0]) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "User IDs cannot be empty");
        return false;
    }

    char cipher[16384];
    if (!qpush_encrypt_payload(sender_id, target_id, plain_payload, cipher, sizeof(cipher))) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Encryption failed");
        return false;
    }

    QJsonVal *req = qj_obj();
    if (!req) return false;

    qj_obj_set_str(req, "action", "send");
    qj_obj_set_str(req, "sender_id", sender_id);
    qj_obj_set_str(req, "target_id", target_id);
    qj_obj_set_str(req, "type", (type && type[0]) ? type : "profile");
    qj_obj_set_str(req, "title", (title && title[0]) ? title : "Config");
    qj_obj_set_str(req, "payload", cipher);

    char *post_body = qj_stringify(req, false);
    qj_free(req);
    if (!post_body) return false;

    QHttpResponse resp;
    memset(&resp, 0, sizeof(resp));
    bool ok = qsys_http_post(relay_url, "QarchDesktop/1.0", post_body, strlen(post_body), "application/json", 15000, &resp, out_err, err_cap);
    free(post_body);

    if (!ok) {
        qsys_http_response_free(&resp);
        return false;
    }

    bool success = false;
    if (resp.body) {
        QJsonVal *res = qj_parse(resp.body, resp.body_len);
        if (res && res->type == QJSON_OBJECT) {
            const QJsonVal *suc = qj_obj_get(res, "success");
            if (suc && suc->type == QJSON_BOOL && suc->u.boolean) {
                success = true;
            } else {
                const QJsonVal *msg = qj_obj_get(res, "message");
                if (msg && msg->type == QJSON_STRING && msg->u.string && out_err && err_cap) {
                    q_strlcpy(out_err, msg->u.string, err_cap);
                }
            }
        }
        qj_free(res);
    }
    qsys_http_response_free(&resp);

    if (!success && (!out_err || !out_err[0])) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Relay returned error");
    }
    return success;
}

int qpush_receive(const char *relay_url,
                  const char *target_id,
                  QPushMessage *out_msgs,
                  int max_msgs,
                  char *out_err,
                  size_t err_cap)
{
    if (!relay_url || !relay_url[0] || !target_id || !target_id[0] || !out_msgs || max_msgs <= 0) return 0;

    char url[1024];
    snprintf(url, sizeof(url), "%s?action=receive&target_id=%s", relay_url, target_id);

    QHttpResponse resp;
    memset(&resp, 0, sizeof(resp));
    bool ok = qsys_http_get(url, "QarchDesktop/1.0", NULL, 15000, &resp, out_err, err_cap);
    if (!ok || !resp.body) {
        qsys_http_response_free(&resp);
        return 0;
    }

    int count = 0;
    QJsonVal *root = qj_parse(resp.body, resp.body_len);
    if (root && root->type == QJSON_OBJECT) {
        const QJsonVal *msgs = qj_obj_get(root, "messages");
        if (msgs && msgs->type == QJSON_ARRAY) {
            for (size_t i = 0; i < msgs->u.arr.count && count < max_msgs; i++) {
                const QJsonVal *m = msgs->u.arr.items[i];
                if (!m || m->type != QJSON_OBJECT) continue;

                const QJsonVal *jid = qj_obj_get(m, "id");
                const QJsonVal *jsender = qj_obj_get(m, "sender_id");
                const QJsonVal *jtype = qj_obj_get(m, "type");
                const QJsonVal *jtitle = qj_obj_get(m, "title");
                const QJsonVal *jpayload = qj_obj_get(m, "payload");
                const QJsonVal *jtime = qj_obj_get(m, "created_at");

                if (!jsender || jsender->type != QJSON_STRING || !jpayload || jpayload->type != QJSON_STRING) continue;

                QPushMessage *pm = &out_msgs[count];
                memset(pm, 0, sizeof(*pm));

                if (jid && jid->type == QJSON_STRING && jid->u.string) q_strlcpy(pm->id, jid->u.string, sizeof(pm->id));
                q_strlcpy(pm->sender_id, jsender->u.string, sizeof(pm->sender_id));
                q_strlcpy(pm->target_id, target_id, sizeof(pm->target_id));
                if (jtype && jtype->type == QJSON_STRING && jtype->u.string) q_strlcpy(pm->type, jtype->u.string, sizeof(pm->type));
                if (jtitle && jtitle->type == QJSON_STRING && jtitle->u.string) q_strlcpy(pm->title, jtitle->u.string, sizeof(pm->title));
                if (jtime && jtime->type == QJSON_INT) pm->created_at = jtime->u.integer;

                /* Decrypt payload */
                if (qpush_decrypt_payload(pm->sender_id, target_id, jpayload->u.string, pm->payload, sizeof(pm->payload))) {
                    count++;
                }
            }
        }
    }
    qj_free(root);
    qsys_http_response_free(&resp);
    return count;
}

bool qpush_ack(const char *relay_url,
               const char *target_id,
               const char *msg_id,
               char *out_err,
               size_t err_cap)
{
    if (!relay_url || !relay_url[0] || !target_id || !target_id[0] || !msg_id || !msg_id[0]) return false;

    char url[1024];
    snprintf(url, sizeof(url), "%s?action=ack&target_id=%s&msg_id=%s", relay_url, target_id, msg_id);

    QHttpResponse resp;
    memset(&resp, 0, sizeof(resp));
    bool ok = qsys_http_get(url, "QarchDesktop/1.0", NULL, 10000, &resp, out_err, err_cap);
    qsys_http_response_free(&resp);
    return ok;
}
