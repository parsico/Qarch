#include "ipc/libcore_pb.h"
#include "util/str_util.h"

#include <stdlib.h>
#include <string.h>

enum {
    PB_WIRE_VARINT = 0,
    PB_WIRE_64BIT  = 1,
    PB_WIRE_LEN    = 2,
    PB_WIRE_32BIT  = 5
};

static bool pb_write_varint(QBuf *b, uint64_t v) {
    while (v >= 0x80u) {
        if (!qbuf_append_byte(b, (uint8_t)((v & 0x7Fu) | 0x80u))) return false;
        v >>= 7;
    }
    return qbuf_append_byte(b, (uint8_t)v);
}

static bool pb_write_tag(QBuf *b, uint32_t field, uint8_t wire) {
    return pb_write_varint(b, ((uint64_t)field << 3) | (uint64_t)(wire & 7u));
}

static bool pb_write_bool(QBuf *b, uint32_t field, bool v) {
    return pb_write_tag(b, field, PB_WIRE_VARINT) &&
           pb_write_varint(b, v ? 1u : 0u);
}

static bool pb_write_i32(QBuf *b, uint32_t field, int32_t v) {
    return pb_write_tag(b, field, PB_WIRE_VARINT) &&
           pb_write_varint(b, (uint64_t)(int64_t)v);
}

static bool pb_write_str(QBuf *b, uint32_t field, const char *s) {
    const char *p = s ? s : "";
    size_t len = strlen(p);
    if (!pb_write_tag(b, field, PB_WIRE_LEN)) return false;
    if (!pb_write_varint(b, (uint64_t)len)) return false;
    return len == 0 || qbuf_append(b, p, len);
}

typedef struct QPbReader {
    const uint8_t *p;
    const uint8_t *end;
} QPbReader;

static void pb_reader_init(QPbReader *r, const uint8_t *buf, size_t len) {
    r->p = buf;
    r->end = buf ? (buf + len) : NULL;
}

static bool pb_read_varint(QPbReader *r, uint64_t *out) {
    uint64_t v = 0;
    int shift = 0;
    while (r->p < r->end && shift < 64) {
        uint8_t b = *r->p++;
        v |= (uint64_t)(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0) {
            *out = v;
            return true;
        }
        shift += 7;
    }
    return false;
}

static bool pb_read_tag(QPbReader *r, uint32_t *field, uint8_t *wire) {
    if (r->p >= r->end) return false;
    uint64_t key = 0;
    if (!pb_read_varint(r, &key)) return false;
    *field = (uint32_t)(key >> 3);
    *wire = (uint8_t)(key & 7u);
    return *field != 0;
}

static bool pb_read_len(QPbReader *r, const uint8_t **data, size_t *len) {
    uint64_t n = 0;
    if (!pb_read_varint(r, &n)) return false;
    if (n > (uint64_t)(r->end - r->p)) return false;
    *data = r->p;
    *len = (size_t)n;
    r->p += n;
    return true;
}

static char *pb_dup_slice(const uint8_t *data, size_t len) {
    return q_strndup((const char *)data, len);
}

static void pb_replace_str(char **dst, const uint8_t *data, size_t len) {
    free(*dst);
    *dst = pb_dup_slice(data, len);
}

static bool pb_skip(QPbReader *r, uint8_t wire) {
    uint64_t dummy = 0;
    const uint8_t *d = NULL;
    size_t l = 0;
    switch (wire) {
    case PB_WIRE_VARINT:
        return pb_read_varint(r, &dummy);
    case PB_WIRE_64BIT:
        if ((size_t)(r->end - r->p) < 8) return false;
        r->p += 8;
        return true;
    case PB_WIRE_LEN:
        return pb_read_len(r, &d, &l);
    case PB_WIRE_32BIT:
        if ((size_t)(r->end - r->p) < 4) return false;
        r->p += 4;
        return true;
    default:
        return false;
    }
}

/* ---- Request Encoders ---- */

bool qpb_encode_load_config_req_ex(
    const char *core_config,
    bool disable_stats,
    const char *tun_ipv4_cidr,
    bool need_xray,
    const char *xray_config,
    const char *xray_outbound_dns_strategy,
    uint8_t **out_buf,
    size_t *out_len)
{
    QBuf b;
    qbuf_init(&b);
    bool ok = pb_write_str(&b, 1, core_config ? core_config : "") &&
              pb_write_bool(&b, 2, disable_stats) &&
              pb_write_bool(&b, 3, false) &&
              pb_write_str(&b, 4, "") &&
              pb_write_str(&b, 5, "") &&
              pb_write_str(&b, 6, "") &&
              pb_write_bool(&b, 8, false) &&
              pb_write_bool(&b, 9, need_xray) &&
              pb_write_str(&b, 10, xray_config ? xray_config : "");
    if (ok && tun_ipv4_cidr && tun_ipv4_cidr[0]) {
        ok = pb_write_str(&b, 11, tun_ipv4_cidr);
    }
    if (ok && xray_outbound_dns_strategy && xray_outbound_dns_strategy[0]) {
        ok = pb_write_str(&b, 13, xray_outbound_dns_strategy);
    }
    if (!ok) {
        qbuf_free(&b);
        return false;
    }
    *out_buf = (uint8_t *)qbuf_detach(&b, out_len);
    return *out_buf != NULL;
}

bool qpb_encode_load_config_req(
    const char *core_config,
    bool disable_stats,
    const char *tun_ipv4_cidr,
    uint8_t **out_buf,
    size_t *out_len)
{
    return qpb_encode_load_config_req_ex(
        core_config, disable_stats, tun_ipv4_cidr, false, "", "", out_buf, out_len);
}

bool qpb_encode_test_req_ex(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    const char *url,
    bool test_current,
    int32_t max_concurrency,
    int32_t test_timeout_ms,
    bool need_xray,
    const char *xray_config,
    const char *xray_outbound_dns_strategy,
    uint8_t **out_buf,
    size_t *out_len)
{
    QBuf b;
    qbuf_init(&b);
    bool ok = pb_write_str(&b, 1, config ? config : "");
    for (int i = 0; ok && i < tag_count; i++) {
        ok = pb_write_str(&b, 2, outbound_tags[i]);
    }
    ok = ok &&
         pb_write_bool(&b, 3, use_default_outbound) &&
         pb_write_str(&b, 4, url ? url : "") &&
         pb_write_bool(&b, 5, test_current) &&
         pb_write_i32(&b, 6, max_concurrency) &&
         pb_write_i32(&b, 7, test_timeout_ms) &&
         pb_write_bool(&b, 8, need_xray) &&
         pb_write_str(&b, 9, xray_config ? xray_config : "") &&
         pb_write_str(&b, 14, xray_outbound_dns_strategy ? xray_outbound_dns_strategy : "");
    if (!ok) {
        qbuf_free(&b);
        return false;
    }
    *out_buf = (uint8_t *)qbuf_detach(&b, out_len);
    return *out_buf != NULL;
}

bool qpb_encode_test_req(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    const char *url,
    bool test_current,
    int32_t max_concurrency,
    int32_t test_timeout_ms,
    uint8_t **out_buf,
    size_t *out_len)
{
    return qpb_encode_test_req_ex(
        config, outbound_tags, tag_count, use_default_outbound,
        url, test_current, max_concurrency, test_timeout_ms,
        false, "", "", out_buf, out_len);
}

bool qpb_encode_ip_test_req_ex(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    int32_t max_concurrency,
    int32_t test_timeout_ms,
    bool need_xray,
    const char *xray_config,
    const char *xray_outbound_dns_strategy,
    uint8_t **out_buf,
    size_t *out_len)
{
    QBuf b;
    qbuf_init(&b);
    bool ok = pb_write_str(&b, 1, config ? config : "");
    for (int i = 0; ok && i < tag_count; i++) {
        ok = pb_write_str(&b, 2, outbound_tags[i]);
    }
    ok = ok &&
         pb_write_bool(&b, 3, use_default_outbound) &&
         pb_write_i32(&b, 4, max_concurrency) &&
         pb_write_i32(&b, 5, test_timeout_ms) &&
         pb_write_bool(&b, 6, need_xray) &&
         pb_write_str(&b, 7, xray_config ? xray_config : "") &&
         pb_write_str(&b, 10, xray_outbound_dns_strategy ? xray_outbound_dns_strategy : "");
    if (!ok) {
        qbuf_free(&b);
        return false;
    }
    *out_buf = (uint8_t *)qbuf_detach(&b, out_len);
    return *out_buf != NULL;
}

bool qpb_encode_ip_test_req(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool use_default_outbound,
    int32_t max_concurrency,
    int32_t test_timeout_ms,
    uint8_t **out_buf,
    size_t *out_len)
{
    return qpb_encode_ip_test_req_ex(
        config, outbound_tags, tag_count, use_default_outbound,
        max_concurrency, test_timeout_ms, false, "", "", out_buf, out_len);
}

bool qpb_encode_speed_test_req_ex(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool test_current,
    bool use_default_outbound,
    bool test_download,
    bool test_upload,
    bool simple_download,
    const char *simple_download_addr,
    int32_t timeout_ms,
    bool only_country,
    int32_t country_concurrency,
    bool need_xray,
    const char *xray_config,
    const char *xray_outbound_dns_strategy,
    uint8_t **out_buf,
    size_t *out_len)
{
    QBuf b;
    qbuf_init(&b);
    bool ok = pb_write_str(&b, 1, config ? config : "");
    for (int i = 0; ok && i < tag_count; i++) {
        ok = pb_write_str(&b, 2, outbound_tags[i]);
    }
    ok = ok &&
         pb_write_bool(&b, 3, test_current) &&
         pb_write_bool(&b, 4, use_default_outbound) &&
         pb_write_bool(&b, 5, test_download) &&
         pb_write_bool(&b, 6, test_upload) &&
         pb_write_bool(&b, 7, simple_download) &&
         pb_write_str(&b, 8, simple_download_addr ? simple_download_addr : "") &&
         pb_write_i32(&b, 9, timeout_ms) &&
         pb_write_bool(&b, 10, only_country) &&
         pb_write_i32(&b, 11, country_concurrency) &&
         pb_write_bool(&b, 12, need_xray) &&
         pb_write_str(&b, 13, xray_config ? xray_config : "") &&
         pb_write_str(&b, 16, xray_outbound_dns_strategy ? xray_outbound_dns_strategy : "");
    if (!ok) {
        qbuf_free(&b);
        return false;
    }
    *out_buf = (uint8_t *)qbuf_detach(&b, out_len);
    return *out_buf != NULL;
}

bool qpb_encode_speed_test_req(
    const char *config,
    const char *const *outbound_tags,
    int tag_count,
    bool test_current,
    bool use_default_outbound,
    bool test_download,
    bool test_upload,
    bool simple_download,
    const char *simple_download_addr,
    int32_t timeout_ms,
    bool only_country,
    int32_t country_concurrency,
    uint8_t **out_buf,
    size_t *out_len)
{
    return qpb_encode_speed_test_req_ex(
        config, outbound_tags, tag_count, test_current, use_default_outbound,
        test_download, test_upload, simple_download, simple_download_addr,
        timeout_ms, only_country, country_concurrency, false, "", "", out_buf, out_len);
}

bool qpb_encode_close_connections_req(
    const char *const *ids,
    int id_count,
    uint8_t **out_buf,
    size_t *out_len)
{
    QBuf b;
    qbuf_init(&b);
    bool ok = true;
    for (int i = 0; ok && i < id_count; i++) {
        ok = pb_write_str(&b, 1, ids[i]);
    }
    if (!ok) {
        qbuf_free(&b);
        return false;
    }
    *out_buf = (uint8_t *)qbuf_detach(&b, out_len);
    return *out_buf != NULL;
}

bool qpb_encode_warp_register_req(
    const char *tunnel_type,
    const char *proxy,
    const char *const *api_hosts,
    int api_host_count,
    uint8_t **out_buf,
    size_t *out_len)
{
    QBuf b;
    qbuf_init(&b);
    bool ok = pb_write_str(&b, 1, tunnel_type ? tunnel_type : "wireguard") &&
              pb_write_str(&b, 2, proxy ? proxy : "");
    for (int i = 0; ok && i < api_host_count; i++) {
        ok = pb_write_str(&b, 3, api_hosts[i]);
    }
    ok = ok &&
         pb_write_bool(&b, 4, false) &&
         pb_write_bool(&b, 5, false) &&
         pb_write_str(&b, 6, "");
    if (!ok) {
        qbuf_free(&b);
        return false;
    }
    *out_buf = (uint8_t *)qbuf_detach(&b, out_len);
    return *out_buf != NULL;
}

bool qpb_encode_resolve_domains_req(
    const char *const *domains,
    int domain_count,
    const char *config,
    uint8_t **out_buf,
    size_t *out_len)
{
    QBuf b;
    qbuf_init(&b);
    bool ok = true;
    for (int i = 0; ok && i < domain_count; i++) {
        ok = pb_write_str(&b, 1, domains[i]);
    }
    ok = ok && pb_write_str(&b, 2, config ? config : "");
    if (!ok) {
        qbuf_free(&b);
        return false;
    }
    *out_buf = (uint8_t *)qbuf_detach(&b, out_len);
    return *out_buf != NULL;
}

/* ---- Response Decoders ---- */

bool qpb_decode_error_resp(const uint8_t *buf, size_t len, char **out_error) {
    *out_error = NULL;
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d;
            size_t l;
            if (!pb_read_len(&r, &d, &l)) { free(*out_error); *out_error = NULL; return false; }
            pb_replace_str(out_error, d, l);
        } else if (!pb_skip(&r, w)) {
            free(*out_error);
            *out_error = NULL;
            return false;
        }
    }
    return r.p == r.end;
}

static bool decode_map_str_i64(const uint8_t *buf, size_t len, QPbStatEntry *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d;
            size_t l;
            if (!pb_read_len(&r, &d, &l)) { free(out->tag); return false; }
            pb_replace_str(&out->tag, d, l);
        } else if (f == 2 && w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { free(out->tag); return false; }
            out->bytes = (int64_t)v;
        } else if (!pb_skip(&r, w)) {
            free(out->tag);
            return false;
        }
    }
    if (!out->tag) out->tag = q_strdup("");
    return r.p == r.end;
}

static bool append_stat_entry(QPbStatEntry **arr, int *cnt, int *cap, const QPbStatEntry *e) {
    if (*cnt == *cap) {
        int ncap = *cap ? (*cap * 2) : 8;
        QPbStatEntry *p = (QPbStatEntry *)realloc(*arr, (size_t)ncap * sizeof(QPbStatEntry));
        if (!p) return false;
        *arr = p;
        *cap = ncap;
    }
    (*arr)[(*cnt)++] = *e;
    return true;
}

bool qpb_decode_stats_resp(const uint8_t *buf, size_t len, QPbStatsResp *out) {
    memset(out, 0, sizeof(*out));
    int up_cap = 0, dn_cap = 0;
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if ((f == 1 || f == 2) && w == PB_WIRE_LEN) {
            const uint8_t *d;
            size_t l;
            QPbStatEntry e;
            if (!pb_read_len(&r, &d, &l) || !decode_map_str_i64(d, l, &e)) {
                qpb_stats_resp_free(out);
                return false;
            }
            bool ok = (f == 1)
                ? append_stat_entry(&out->ups, &out->up_count, &up_cap, &e)
                : append_stat_entry(&out->downs, &out->down_count, &dn_cap, &e);
            if (!ok) {
                free(e.tag);
                qpb_stats_resp_free(out);
                return false;
            }
        } else if (!pb_skip(&r, w)) {
            qpb_stats_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_stats_resp_free(QPbStatsResp *r) {
    if (!r) return;
    for (int i = 0; i < r->up_count; i++) free(r->ups[i].tag);
    for (int i = 0; i < r->down_count; i++) free(r->downs[i].tag);
    free(r->ups);
    free(r->downs);
    memset(r, 0, sizeof(*r));
}

static void conn_meta_free(QPbConnMeta *c) {
    if (!c) return;
    free(c->id);
    free(c->outbound);
    free(c->network);
    free(c->dest);
    free(c->protocol);
    free(c->domain);
    free(c->process);
    free(c->process_path);
    free(c->source);
    free(c->rule);
    free(c->rule_item);
}

static bool decode_conn_meta(const uint8_t *buf, size_t len, QPbConnMeta *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (w == PB_WIRE_LEN) {
            const uint8_t *d;
            size_t l;
            if (!pb_read_len(&r, &d, &l)) { conn_meta_free(out); return false; }
            switch (f) {
            case 1:  pb_replace_str(&out->id, d, l); break;
            case 5:  pb_replace_str(&out->outbound, d, l); break;
            case 6:  pb_replace_str(&out->network, d, l); break;
            case 7:  pb_replace_str(&out->dest, d, l); break;
            case 8:  pb_replace_str(&out->protocol, d, l); break;
            case 9:  pb_replace_str(&out->domain, d, l); break;
            case 10: pb_replace_str(&out->process, d, l); break;
            case 11: pb_replace_str(&out->process_path, d, l); break;
            case 14: pb_replace_str(&out->source, d, l); break;
            case 15: pb_replace_str(&out->rule, d, l); break;
            case 16: pb_replace_str(&out->rule_item, d, l); break;
            default: break;
            }
        } else if (w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { conn_meta_free(out); return false; }
            switch (f) {
            case 2:  out->created_at = (int64_t)v; break;
            case 3:  out->upload = (int64_t)v; break;
            case 4:  out->download = (int64_t)v; break;
            case 13: out->closed_at = (int64_t)v; break;
            default: break;
            }
        } else if (!pb_skip(&r, w)) {
            conn_meta_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

static bool append_conn(QPbConnMeta **arr, int *cnt, int *cap, const QPbConnMeta *item) {
    if (*cnt == *cap) {
        int ncap = *cap ? (*cap * 2) : 16;
        QPbConnMeta *p = (QPbConnMeta *)realloc(*arr, (size_t)ncap * sizeof(QPbConnMeta));
        if (!p) return false;
        *arr = p;
        *cap = ncap;
    }
    (*arr)[(*cnt)++] = *item;
    return true;
}

bool qpb_decode_connections_resp(const uint8_t *buf, size_t len, QPbConnectionsResp *out) {
    memset(out, 0, sizeof(*out));
    int act_cap = 0, cls_cap = 0;
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if ((f == 1 || f == 2) && w == PB_WIRE_LEN) {
            const uint8_t *d;
            size_t l;
            QPbConnMeta c;
            if (!pb_read_len(&r, &d, &l) || !decode_conn_meta(d, l, &c)) {
                qpb_connections_resp_free(out);
                return false;
            }
            bool ok = (f == 1)
                ? append_conn(&out->active, &out->active_count, &act_cap, &c)
                : append_conn(&out->closed, &out->closed_count, &cls_cap, &c);
            if (!ok) {
                conn_meta_free(&c);
                qpb_connections_resp_free(out);
                return false;
            }
        } else if (!pb_skip(&r, w)) {
            qpb_connections_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_connections_resp_free(QPbConnectionsResp *r) {
    if (!r) return;
    for (int i = 0; i < r->active_count; i++) conn_meta_free(&r->active[i]);
    for (int i = 0; i < r->closed_count; i++) conn_meta_free(&r->closed[i]);
    free(r->active);
    free(r->closed);
    memset(r, 0, sizeof(*r));
}

static bool decode_url_test_item(const uint8_t *buf, size_t len, QPbURLTestResult *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) goto fail;
            pb_replace_str(&out->outbound_tag, d, l);
        } else if (f == 2 && w == PB_WIRE_VARINT) {
            uint64_t v;
            if (!pb_read_varint(&r, &v)) goto fail;
            out->latency_ms = (int32_t)v;
        } else if (f == 3 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) goto fail;
            pb_replace_str(&out->error, d, l);
        } else if (!pb_skip(&r, w)) {
            goto fail;
        }
    }
    return r.p == r.end;
fail:
    free(out->outbound_tag);
    free(out->error);
    memset(out, 0, sizeof(*out));
    return false;
}

bool qpb_decode_url_test_resp(const uint8_t *buf, size_t len, QPbURLTestResp *out) {
    memset(out, 0, sizeof(*out));
    int cap = 0;
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            QPbURLTestResult item;
            if (!pb_read_len(&r, &d, &l) || !decode_url_test_item(d, l, &item)) {
                qpb_url_test_resp_free(out);
                return false;
            }
            if (out->count == cap) {
                int ncap = cap ? (cap * 2) : 8;
                QPbURLTestResult *p = (QPbURLTestResult *)realloc(out->results, (size_t)ncap * sizeof(QPbURLTestResult));
                if (!p) { free(item.outbound_tag); free(item.error); qpb_url_test_resp_free(out); return false; }
                out->results = p;
                cap = ncap;
            }
            out->results[out->count++] = item;
        } else if (!pb_skip(&r, w)) {
            qpb_url_test_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_url_test_resp_free(QPbURLTestResp *r) {
    if (!r) return;
    for (int i = 0; i < r->count; i++) {
        free(r->results[i].outbound_tag);
        free(r->results[i].error);
    }
    free(r->results);
    memset(r, 0, sizeof(*r));
}

static bool decode_ip_test_item(const uint8_t *buf, size_t len, QPbIPTestResult *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) goto fail;
            switch (f) {
            case 1: pb_replace_str(&out->outbound_tag, d, l); break;
            case 2: pb_replace_str(&out->ip, d, l); break;
            case 3: pb_replace_str(&out->country_code, d, l); break;
            case 4: pb_replace_str(&out->error, d, l); break;
            default: break;
            }
        } else if (!pb_skip(&r, w)) {
            goto fail;
        }
    }
    return r.p == r.end;
fail:
    free(out->outbound_tag);
    free(out->ip);
    free(out->country_code);
    free(out->error);
    memset(out, 0, sizeof(*out));
    return false;
}

bool qpb_decode_ip_test_resp(const uint8_t *buf, size_t len, QPbIPTestResp *out) {
    memset(out, 0, sizeof(*out));
    int cap = 0;
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            QPbIPTestResult item;
            if (!pb_read_len(&r, &d, &l) || !decode_ip_test_item(d, l, &item)) {
                qpb_ip_test_resp_free(out);
                return false;
            }
            if (out->count == cap) {
                int ncap = cap ? (cap * 2) : 8;
                QPbIPTestResult *p = (QPbIPTestResult *)realloc(out->results, (size_t)ncap * sizeof(QPbIPTestResult));
                if (!p) {
                    free(item.outbound_tag); free(item.ip); free(item.country_code); free(item.error);
                    qpb_ip_test_resp_free(out);
                    return false;
                }
                out->results = p;
                cap = ncap;
            }
            out->results[out->count++] = item;
        } else if (!pb_skip(&r, w)) {
            qpb_ip_test_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_ip_test_resp_free(QPbIPTestResp *r) {
    if (!r) return;
    for (int i = 0; i < r->count; i++) {
        free(r->results[i].outbound_tag);
        free(r->results[i].ip);
        free(r->results[i].country_code);
        free(r->results[i].error);
    }
    free(r->results);
    memset(r, 0, sizeof(*r));
}

static void speed_item_free(QPbSpeedTestResult *s) {
    if (!s) return;
    free(s->dl_speed);
    free(s->ul_speed);
    free(s->outbound_tag);
    free(s->error);
    free(s->server_name);
    free(s->server_country);
}

static bool decode_speed_item(const uint8_t *buf, size_t len, QPbSpeedTestResult *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { speed_item_free(out); return false; }
            switch (f) {
            case 1: pb_replace_str(&out->dl_speed, d, l); break;
            case 2: pb_replace_str(&out->ul_speed, d, l); break;
            case 4: pb_replace_str(&out->outbound_tag, d, l); break;
            case 5: pb_replace_str(&out->error, d, l); break;
            case 6: pb_replace_str(&out->server_name, d, l); break;
            case 7: pb_replace_str(&out->server_country, d, l); break;
            default: break;
            }
        } else if (w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { speed_item_free(out); return false; }
            switch (f) {
            case 3:  out->latency = (int32_t)v; break;
            case 8:  out->cancelled = (v != 0); break;
            case 9:  out->dl_bytes = (int64_t)v; break;
            case 10: out->ul_bytes = (int64_t)v; break;
            default: break;
            }
        } else if (!pb_skip(&r, w)) {
            speed_item_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

bool qpb_decode_speed_test_resp(const uint8_t *buf, size_t len, QPbSpeedTestResp *out) {
    memset(out, 0, sizeof(*out));
    int cap = 0;
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            QPbSpeedTestResult item;
            if (!pb_read_len(&r, &d, &l) || !decode_speed_item(d, l, &item)) {
                qpb_speed_test_resp_free(out);
                return false;
            }
            if (out->count == cap) {
                int ncap = cap ? (cap * 2) : 8;
                QPbSpeedTestResult *p = (QPbSpeedTestResult *)realloc(out->results, (size_t)ncap * sizeof(QPbSpeedTestResult));
                if (!p) { speed_item_free(&item); qpb_speed_test_resp_free(out); return false; }
                out->results = p;
                cap = ncap;
            }
            out->results[out->count++] = item;
        } else if (!pb_skip(&r, w)) {
            qpb_speed_test_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_speed_test_resp_free(QPbSpeedTestResp *r) {
    if (!r) return;
    for (int i = 0; i < r->count; i++) speed_item_free(&r->results[i]);
    free(r->results);
    memset(r, 0, sizeof(*r));
}

bool qpb_decode_query_speed_test_resp(const uint8_t *buf, size_t len, QPbQuerySpeedTestResp *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { qpb_query_speed_test_resp_free(out); return false; }
            speed_item_free(&out->result);
            if (!decode_speed_item(d, l, &out->result)) { qpb_query_speed_test_resp_free(out); return false; }
            out->has_result = true;
        } else if (f == 2 && w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { qpb_query_speed_test_resp_free(out); return false; }
            out->is_running = (v != 0);
        } else if (!pb_skip(&r, w)) {
            qpb_query_speed_test_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_query_speed_test_resp_free(QPbQuerySpeedTestResp *r) {
    if (!r) return;
    speed_item_free(&r->result);
    memset(r, 0, sizeof(*r));
}

bool qpb_decode_is_privileged_resp(const uint8_t *buf, size_t len, QPbIsPrivilegedResp *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { qpb_is_privileged_resp_free(out); return false; }
            switch (f) {
            case 1: out->has_privilege = (v != 0); break;
            case 2: out->tun_device = (v != 0); break;
            case 3: out->net_admin = (v != 0); break;
            case 4: out->kill_switch_privilege = (v != 0); break;
            case 6: out->core_pid = (int32_t)v; break;
            default: break;
            }
        } else if (f == 5 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { qpb_is_privileged_resp_free(out); return false; }
            pb_replace_str(&out->detail, d, l);
        } else if (!pb_skip(&r, w)) {
            qpb_is_privileged_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_is_privileged_resp_free(QPbIsPrivilegedResp *r) {
    if (!r) return;
    free(r->detail);
    memset(r, 0, sizeof(*r));
}

bool qpb_decode_default_interface_resp(const uint8_t *buf, size_t len, QPbDefaultInterfaceResp *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { qpb_default_interface_resp_free(out); return false; }
            pb_replace_str(&out->name, d, l);
        } else if (f == 2 && w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { qpb_default_interface_resp_free(out); return false; }
            out->index = (int32_t)v;
        } else if (!pb_skip(&r, w)) {
            qpb_default_interface_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_default_interface_resp_free(QPbDefaultInterfaceResp *r) {
    if (!r) return;
    free(r->name);
    memset(r, 0, sizeof(*r));
}

bool qpb_decode_wg_keypair_resp(const uint8_t *buf, size_t len, QPbWgKeyPairResp *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { qpb_wg_keypair_resp_free(out); return false; }
            switch (f) {
            case 1: pb_replace_str(&out->private_key, d, l); break;
            case 2: pb_replace_str(&out->public_key, d, l); break;
            case 3: pb_replace_str(&out->error, d, l); break;
            default: break;
            }
        } else if (!pb_skip(&r, w)) {
            qpb_wg_keypair_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_wg_keypair_resp_free(QPbWgKeyPairResp *r) {
    if (!r) return;
    free(r->private_key);
    free(r->public_key);
    free(r->error);
    memset(r, 0, sizeof(*r));
}

bool qpb_decode_warp_register_resp(const uint8_t *buf, size_t len, QPbWarpRegisterResp *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 10 && w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { qpb_warp_register_resp_free(out); return false; }
            if (out->reserved_count < 8) out->reserved[out->reserved_count++] = (int32_t)v;
        } else if (f == 10 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { qpb_warp_register_resp_free(out); return false; }
            QPbReader sub;
            pb_reader_init(&sub, d, l);
            while (sub.p < sub.end) {
                uint64_t v = 0;
                if (!pb_read_varint(&sub, &v)) { qpb_warp_register_resp_free(out); return false; }
                if (out->reserved_count < 8) out->reserved[out->reserved_count++] = (int32_t)v;
            }
        } else if (w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { qpb_warp_register_resp_free(out); return false; }
            switch (f) {
            case 1: pb_replace_str(&out->error, d, l); break;
            case 2: pb_replace_str(&out->device_id, d, l); break;
            case 3: pb_replace_str(&out->token, d, l); break;
            case 4: pb_replace_str(&out->license, d, l); break;
            case 5: pb_replace_str(&out->ipv4, d, l); break;
            case 6: pb_replace_str(&out->ipv6, d, l); break;
            case 7: pb_replace_str(&out->private_key, d, l); break;
            case 8: pb_replace_str(&out->peer_public_key, d, l); break;
            case 9: pb_replace_str(&out->endpoint, d, l); break;
            default: break;
            }
        } else if (!pb_skip(&r, w)) {
            qpb_warp_register_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_warp_register_resp_free(QPbWarpRegisterResp *r) {
    if (!r) return;
    free(r->error);
    free(r->device_id);
    free(r->token);
    free(r->license);
    free(r->ipv4);
    free(r->ipv6);
    free(r->private_key);
    free(r->peer_public_key);
    free(r->endpoint);
    memset(r, 0, sizeof(*r));
}

static void resolved_domain_free(QPbResolvedDomain *rd) {
    if (!rd) return;
    free(rd->domain);
    for (int i = 0; i < rd->address_count; i++) free(rd->addresses[i]);
    free(rd->addresses);
    free(rd->error);
}

static bool decode_resolved_domain(const uint8_t *buf, size_t len, QPbResolvedDomain *out) {
    memset(out, 0, sizeof(*out));
    int acap = 0;
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { resolved_domain_free(out); return false; }
            if (f == 1) pb_replace_str(&out->domain, d, l);
            else if (f == 3) pb_replace_str(&out->error, d, l);
            else if (f == 2) {
                if (out->address_count == acap) {
                    int ncap = acap ? (acap * 2) : 4;
                    char **p = (char **)realloc(out->addresses, (size_t)ncap * sizeof(char *));
                    if (!p) { resolved_domain_free(out); return false; }
                    out->addresses = p;
                    acap = ncap;
                }
                out->addresses[out->address_count++] = pb_dup_slice(d, l);
            }
        } else if (!pb_skip(&r, w)) {
            resolved_domain_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

bool qpb_decode_resolve_domains_resp(const uint8_t *buf, size_t len, QPbResolveDomainsResp *out) {
    memset(out, 0, sizeof(*out));
    int cap = 0;
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            QPbResolvedDomain item;
            if (!pb_read_len(&r, &d, &l) || !decode_resolved_domain(d, l, &item)) {
                qpb_resolve_domains_resp_free(out);
                return false;
            }
            if (out->count == cap) {
                int ncap = cap ? (cap * 2) : 8;
                QPbResolvedDomain *p = (QPbResolvedDomain *)realloc(out->results, (size_t)ncap * sizeof(QPbResolvedDomain));
                if (!p) { resolved_domain_free(&item); qpb_resolve_domains_resp_free(out); return false; }
                out->results = p;
                cap = ncap;
            }
            out->results[out->count++] = item;
        } else if (!pb_skip(&r, w)) {
            qpb_resolve_domains_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_resolve_domains_resp_free(QPbResolveDomainsResp *r) {
    if (!r) return;
    for (int i = 0; i < r->count; i++) resolved_domain_free(&r->results[i]);
    free(r->results);
    memset(r, 0, sizeof(*r));
}

bool qpb_decode_update_rule_sets_resp(const uint8_t *buf, size_t len, QPbUpdateRuleSetsResp *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { qpb_update_rule_sets_resp_free(out); return false; }
            out->updated = (int32_t)v;
        } else if (f == 2 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { qpb_update_rule_sets_resp_free(out); return false; }
            pb_replace_str(&out->error, d, l);
        } else if (!pb_skip(&r, w)) {
            qpb_update_rule_sets_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_update_rule_sets_resp_free(QPbUpdateRuleSetsResp *r) {
    if (!r) return;
    free(r->error);
    memset(r, 0, sizeof(*r));
}

bool qpb_decode_close_connections_resp(const uint8_t *buf, size_t len, QPbCloseConnectionsResp *out) {
    memset(out, 0, sizeof(*out));
    QPbReader r;
    pb_reader_init(&r, buf, len);
    uint32_t f;
    uint8_t w;
    while (pb_read_tag(&r, &f, &w)) {
        if (f == 1 && w == PB_WIRE_VARINT) {
            uint64_t v = 0;
            if (!pb_read_varint(&r, &v)) { qpb_close_connections_resp_free(out); return false; }
            out->closed = (int32_t)v;
        } else if (f == 2 && w == PB_WIRE_LEN) {
            const uint8_t *d; size_t l;
            if (!pb_read_len(&r, &d, &l)) { qpb_close_connections_resp_free(out); return false; }
            pb_replace_str(&out->error, d, l);
        } else if (!pb_skip(&r, w)) {
            qpb_close_connections_resp_free(out);
            return false;
        }
    }
    return r.p == r.end;
}

void qpb_close_connections_resp_free(QPbCloseConnectionsResp *r) {
    if (!r) return;
    free(r->error);
    memset(r, 0, sizeof(*r));
}
