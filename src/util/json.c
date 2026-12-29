#include "json.h"
#include "str_util.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static QJsonVal *alloc_val(QJsonType t) {
    QJsonVal *v = (QJsonVal *)calloc(1, sizeof(QJsonVal));
    if (v) v->type = t;
    return v;
}

QJsonVal *qj_null(void) { return alloc_val(QJSON_NULL); }

QJsonVal *qj_bool(bool b) {
    QJsonVal *v = alloc_val(QJSON_BOOL);
    if (v) v->u.boolean = b;
    return v;
}

QJsonVal *qj_int(int64_t i) {
    QJsonVal *v = alloc_val(QJSON_INT);
    if (v) v->u.integer = i;
    return v;
}

QJsonVal *qj_double(double d) {
    QJsonVal *v = alloc_val(QJSON_DOUBLE);
    if (v) v->u.number = d;
    return v;
}

QJsonVal *qj_str(const char *s) {
    QJsonVal *v = alloc_val(QJSON_STRING);
    if (!v) return NULL;
    v->u.string = q_strdup(s ? s : "");
    if (!v->u.string) {
        free(v);
        return NULL;
    }
    return v;
}

QJsonVal *qj_arr(void) { return alloc_val(QJSON_ARRAY); }
QJsonVal *qj_obj(void) { return alloc_val(QJSON_OBJECT); }

void qj_free(QJsonVal *v) {
    if (!v) return;
    switch (v->type) {
    case QJSON_STRING:
        free(v->u.string);
        break;
    case QJSON_ARRAY:
        for (size_t i = 0; i < v->u.arr.count; i++) qj_free(v->u.arr.items[i]);
        free(v->u.arr.items);
        break;
    case QJSON_OBJECT:
        for (size_t i = 0; i < v->u.obj.count; i++) {
            free(v->u.obj.items[i].key);
            qj_free(v->u.obj.items[i].val);
        }
        free(v->u.obj.items);
        break;
    default:
        break;
    }
    free(v);
}

QJsonVal *qj_clone(const QJsonVal *v) {
    if (!v) return NULL;
    switch (v->type) {
    case QJSON_NULL: return qj_null();
    case QJSON_BOOL: return qj_bool(v->u.boolean);
    case QJSON_INT: return qj_int(v->u.integer);
    case QJSON_DOUBLE: return qj_double(v->u.number);
    case QJSON_STRING: return qj_str(v->u.string);
    case QJSON_ARRAY: {
        QJsonVal *a = qj_arr();
        if (!a) return NULL;
        for (size_t i = 0; i < v->u.arr.count; i++) {
            QJsonVal *c = qj_clone(v->u.arr.items[i]);
            if (!c || !qj_arr_add(a, c)) {
                qj_free(c);
                qj_free(a);
                return NULL;
            }
        }
        return a;
    }
    case QJSON_OBJECT: {
        QJsonVal *o = qj_obj();
        if (!o) return NULL;
        for (size_t i = 0; i < v->u.obj.count; i++) {
            QJsonVal *c = qj_clone(v->u.obj.items[i].val);
            if (!c || !qj_obj_set(o, v->u.obj.items[i].key, c)) {
                qj_free(c);
                qj_free(o);
                return NULL;
            }
        }
        return o;
    }
    }
    return NULL;
}

bool qj_arr_add(QJsonVal *arr, QJsonVal *item) {
    if (!arr || arr->type != QJSON_ARRAY || !item) return false;
    if (arr->u.arr.count == arr->u.arr.cap) {
        size_t nc = arr->u.arr.cap ? arr->u.arr.cap * 2 : 8;
        QJsonVal **np = (QJsonVal **)realloc(arr->u.arr.items, nc * sizeof(QJsonVal *));
        if (!np) return false;
        arr->u.arr.items = np;
        arr->u.arr.cap = nc;
    }
    arr->u.arr.items[arr->u.arr.count++] = item;
    return true;
}

bool qj_arr_add_str(QJsonVal *arr, const char *s) {
    QJsonVal *v = qj_str(s);
    if (!v) return false;
    if (!qj_arr_add(arr, v)) {
        qj_free(v);
        return false;
    }
    return true;
}

bool qj_arr_add_int(QJsonVal *arr, int64_t i) {
    QJsonVal *v = qj_int(i);
    if (!v) return false;
    if (!qj_arr_add(arr, v)) {
        qj_free(v);
        return false;
    }
    return true;
}

bool qj_obj_set(QJsonVal *obj, const char *key, QJsonVal *val) {
    if (!obj || obj->type != QJSON_OBJECT || !key || !val) return false;
    for (size_t i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.items[i].key, key) == 0) {
            qj_free(obj->u.obj.items[i].val);
            obj->u.obj.items[i].val = val;
            return true;
        }
    }
    if (obj->u.obj.count == obj->u.obj.cap) {
        size_t nc = obj->u.obj.cap ? obj->u.obj.cap * 2 : 8;
        QJsonKV *np = (QJsonKV *)realloc(obj->u.obj.items, nc * sizeof(QJsonKV));
        if (!np) return false;
        obj->u.obj.items = np;
        obj->u.obj.cap = nc;
    }
    char *kcopy = q_strdup(key);
    if (!kcopy) return false;
    obj->u.obj.items[obj->u.obj.count].key = kcopy;
    obj->u.obj.items[obj->u.obj.count].val = val;
    obj->u.obj.count++;
    return true;
}

bool qj_obj_set_str(QJsonVal *obj, const char *key, const char *s) {
    QJsonVal *v = qj_str(s);
    if (!v) return false;
    if (!qj_obj_set(obj, key, v)) {
        qj_free(v);
        return false;
    }
    return true;
}

bool qj_obj_set_int(QJsonVal *obj, const char *key, int64_t i) {
    QJsonVal *v = qj_int(i);
    if (!v) return false;
    if (!qj_obj_set(obj, key, v)) {
        qj_free(v);
        return false;
    }
    return true;
}

bool qj_obj_set_bool(QJsonVal *obj, const char *key, bool b) {
    QJsonVal *v = qj_bool(b);
    if (!v) return false;
    if (!qj_obj_set(obj, key, v)) {
        qj_free(v);
        return false;
    }
    return true;
}

bool qj_obj_set_double(QJsonVal *obj, const char *key, double d) {
    QJsonVal *v = qj_double(d);
    if (!v) return false;
    if (!qj_obj_set(obj, key, v)) {
        qj_free(v);
        return false;
    }
    return true;
}

void qj_obj_del(QJsonVal *obj, const char *key) {
    if (!obj || obj->type != QJSON_OBJECT || !key) return;
    for (size_t i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.items[i].key, key) == 0) {
            free(obj->u.obj.items[i].key);
            qj_free(obj->u.obj.items[i].val);
            if (i + 1 < obj->u.obj.count) {
                memmove(&obj->u.obj.items[i], &obj->u.obj.items[i + 1],
                        (obj->u.obj.count - i - 1) * sizeof(QJsonKV));
            }
            obj->u.obj.count--;
            return;
        }
    }
}

const QJsonVal *qj_obj_get(const QJsonVal *obj, const char *key) {
    if (!obj || obj->type != QJSON_OBJECT || !key) return NULL;
    for (size_t i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.items[i].key, key) == 0) return obj->u.obj.items[i].val;
    }
    return NULL;
}

QJsonVal *qj_obj_get_mut(QJsonVal *obj, const char *key) {
    if (!obj || obj->type != QJSON_OBJECT || !key) return NULL;
    for (size_t i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.items[i].key, key) == 0) return obj->u.obj.items[i].val;
    }
    return NULL;
}

const char *qj_as_str(const QJsonVal *v, const char *def) {
    if (v && v->type == QJSON_STRING && v->u.string) return v->u.string;
    return def;
}

int64_t qj_as_int(const QJsonVal *v, int64_t def) {
    if (!v) return def;
    if (v->type == QJSON_INT) return v->u.integer;
    if (v->type == QJSON_DOUBLE) return (int64_t)v->u.number;
    if (v->type == QJSON_STRING && v->u.string && *v->u.string) {
        char *end = NULL;
        long long x = strtoll(v->u.string, &end, 10);
        if (end != v->u.string) return (int64_t)x;
    }
    return def;
}

bool qj_as_bool(const QJsonVal *v, bool def) {
    if (!v) return def;
    if (v->type == QJSON_BOOL) return v->u.boolean;
    if (v->type == QJSON_INT) return v->u.integer != 0;
    if (v->type == QJSON_STRING && v->u.string) {
        if (q_strieq(v->u.string, "true") || q_streq(v->u.string, "1")) return true;
        if (q_strieq(v->u.string, "false") || q_streq(v->u.string, "0")) return false;
    }
    return def;
}

const char *qj_obj_get_str(const QJsonVal *obj, const char *key, const char *def) {
    return qj_as_str(qj_obj_get(obj, key), def);
}

int64_t qj_obj_get_int(const QJsonVal *obj, const char *key, int64_t def) {
    return qj_as_int(qj_obj_get(obj, key), def);
}

double qj_obj_get_double(const QJsonVal *obj, const char *key, double def) {
    const QJsonVal *v = qj_obj_get(obj, key);
    if (!v) return def;
    if (v->type == QJSON_DOUBLE) return v->u.number;
    if (v->type == QJSON_INT) return (double)v->u.integer;
    return def;
}

bool qj_obj_get_bool(const QJsonVal *obj, const char *key, bool def) {
    return qj_as_bool(qj_obj_get(obj, key), def);
}

typedef struct JParser {
    const char *p;
    const char *end;
    int depth;
} JParser;

static void skip_ws(JParser *jp) {
    while (jp->p < jp->end && (*jp->p == ' ' || *jp->p == '\t' || *jp->p == '\r' || *jp->p == '\n')) {
        jp->p++;
    }
}

static bool parse_hex4(JParser *jp, uint32_t *out) {
    if (jp->p + 4 > jp->end) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        char c = jp->p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        else return false;
    }
    jp->p += 4;
    *out = v;
    return true;
}

static void append_utf8(QBuf *b, uint32_t cp) {
    if (cp <= 0x7F) {
        qbuf_append_byte(b, (uint8_t)cp);
    } else if (cp <= 0x7FF) {
        qbuf_append_byte(b, (uint8_t)(0xC0 | (cp >> 6)));
        qbuf_append_byte(b, (uint8_t)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        qbuf_append_byte(b, (uint8_t)(0xE0 | (cp >> 12)));
        qbuf_append_byte(b, (uint8_t)(0x80 | ((cp >> 6) & 0x3F)));
        qbuf_append_byte(b, (uint8_t)(0x80 | (cp & 0x3F)));
    } else {
        qbuf_append_byte(b, (uint8_t)(0xF0 | (cp >> 18)));
        qbuf_append_byte(b, (uint8_t)(0x80 | ((cp >> 12) & 0x3F)));
        qbuf_append_byte(b, (uint8_t)(0x80 | ((cp >> 6) & 0x3F)));
        qbuf_append_byte(b, (uint8_t)(0x80 | (cp & 0x3F)));
    }
}

static char *parse_string_raw(JParser *jp) {
    if (jp->p >= jp->end || *jp->p != '"') return NULL;
    jp->p++;
    QBuf b;
    qbuf_init(&b);
    while (jp->p < jp->end) {
        unsigned char c = (unsigned char)*jp->p++;
        if (c == '"') {
            return qbuf_detach(&b, NULL);
        }
        if (c < 0x20) {
            qbuf_free(&b);
            return NULL;
        }
        if (c == '\\') {
            if (jp->p >= jp->end) { qbuf_free(&b); return NULL; }
            char e = *jp->p++;
            switch (e) {
            case '"': qbuf_append_byte(&b, '"'); break;
            case '\\': qbuf_append_byte(&b, '\\'); break;
            case '/': qbuf_append_byte(&b, '/'); break;
            case 'b': qbuf_append_byte(&b, '\b'); break;
            case 'f': qbuf_append_byte(&b, '\f'); break;
            case 'n': qbuf_append_byte(&b, '\n'); break;
            case 'r': qbuf_append_byte(&b, '\r'); break;
            case 't': qbuf_append_byte(&b, '\t'); break;
            case 'u': {
                uint32_t cp = 0;
                if (!parse_hex4(jp, &cp)) { qbuf_free(&b); return NULL; }
                if (cp >= 0xD800 && cp <= 0xDBFF && jp->p + 2 <= jp->end && jp->p[0] == '\\' && jp->p[1] == 'u') {
                    const char *saved = jp->p;
                    jp->p += 2;
                    uint32_t lo = 0;
                    if (parse_hex4(jp, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                    } else {
                        jp->p = saved;
                    }
                }
                append_utf8(&b, cp);
                break;
            }
            default: qbuf_free(&b); return NULL;
            }
        } else {
            qbuf_append_byte(&b, c);
        }
    }
    qbuf_free(&b);
    return NULL;
}

static QJsonVal *parse_value(JParser *jp);

static QJsonVal *parse_number(JParser *jp) {
    const char *start = jp->p;
    bool is_float = false;
    if (*jp->p == '-') jp->p++;
    if (jp->p >= jp->end || !isdigit((unsigned char)*jp->p)) return NULL;
    if (*jp->p == '0') {
        jp->p++;
    } else {
        while (jp->p < jp->end && isdigit((unsigned char)*jp->p)) jp->p++;
    }
    if (jp->p < jp->end && *jp->p == '.') {
        is_float = true;
        jp->p++;
        if (jp->p >= jp->end || !isdigit((unsigned char)*jp->p)) return NULL;
        while (jp->p < jp->end && isdigit((unsigned char)*jp->p)) jp->p++;
    }
    if (jp->p < jp->end && (*jp->p == 'e' || *jp->p == 'E')) {
        is_float = true;
        jp->p++;
        if (jp->p < jp->end && (*jp->p == '+' || *jp->p == '-')) jp->p++;
        if (jp->p >= jp->end || !isdigit((unsigned char)*jp->p)) return NULL;
        while (jp->p < jp->end && isdigit((unsigned char)*jp->p)) jp->p++;
    }
    char *num_str = q_strndup(start, (size_t)(jp->p - start));
    if (!num_str) return NULL;
    QJsonVal *res = NULL;
    if (!is_float) {
        char *end = NULL;
        long long iv = strtoll(num_str, &end, 10);
        if (end && *end == '\0') res = qj_int((int64_t)iv);
    }
    if (!res) {
        double dv = strtod(num_str, NULL);
        res = qj_double(dv);
    }
    free(num_str);
    return res;
}

static QJsonVal *parse_value(JParser *jp) {
    skip_ws(jp);
    if (jp->p >= jp->end || jp->depth > 128) return NULL;
    char c = *jp->p;
    if (c == 'n' && jp->p + 4 <= jp->end && memcmp(jp->p, "null", 4) == 0) {
        jp->p += 4;
        return qj_null();
    }
    if (c == 't' && jp->p + 4 <= jp->end && memcmp(jp->p, "true", 4) == 0) {
        jp->p += 4;
        return qj_bool(true);
    }
    if (c == 'f' && jp->p + 5 <= jp->end && memcmp(jp->p, "false", 5) == 0) {
        jp->p += 5;
        return qj_bool(false);
    }
    if (c == '"') {
        char *s = parse_string_raw(jp);
        if (!s) return NULL;
        QJsonVal *v = alloc_val(QJSON_STRING);
        if (!v) { free(s); return NULL; }
        v->u.string = s;
        return v;
    }
    if (c == '-' || isdigit((unsigned char)c)) {
        return parse_number(jp);
    }
    if (c == '[') {
        jp->p++;
        jp->depth++;
        QJsonVal *arr = qj_arr();
        if (!arr) { jp->depth--; return NULL; }
        skip_ws(jp);
        if (jp->p < jp->end && *jp->p == ']') {
            jp->p++;
            jp->depth--;
            return arr;
        }
        while (jp->p < jp->end) {
            QJsonVal *elem = parse_value(jp);
            if (!elem || !qj_arr_add(arr, elem)) {
                qj_free(elem);
                qj_free(arr);
                jp->depth--;
                return NULL;
            }
            skip_ws(jp);
            if (jp->p < jp->end && *jp->p == ',') {
                jp->p++;
                continue;
            }
            if (jp->p < jp->end && *jp->p == ']') {
                jp->p++;
                jp->depth--;
                return arr;
            }
            break;
        }
        qj_free(arr);
        jp->depth--;
        return NULL;
    }
    if (c == '{') {
        jp->p++;
        jp->depth++;
        QJsonVal *obj = qj_obj();
        if (!obj) { jp->depth--; return NULL; }
        skip_ws(jp);
        if (jp->p < jp->end && *jp->p == '}') {
            jp->p++;
            jp->depth--;
            return obj;
        }
        while (jp->p < jp->end) {
            skip_ws(jp);
            char *k = parse_string_raw(jp);
            if (!k) { qj_free(obj); jp->depth--; return NULL; }
            skip_ws(jp);
            if (jp->p >= jp->end || *jp->p != ':') {
                free(k);
                qj_free(obj);
                jp->depth--;
                return NULL;
            }
            jp->p++;
            QJsonVal *val = parse_value(jp);
            if (!val || !qj_obj_set(obj, k, val)) {
                free(k);
                qj_free(val);
                qj_free(obj);
                jp->depth--;
                return NULL;
            }
            free(k);
            skip_ws(jp);
            if (jp->p < jp->end && *jp->p == ',') {
                jp->p++;
                continue;
            }
            if (jp->p < jp->end && *jp->p == '}') {
                jp->p++;
                jp->depth--;
                return obj;
            }
            break;
        }
        qj_free(obj);
        jp->depth--;
        return NULL;
    }
    return NULL;
}

QJsonVal *qj_parse(const char *text, size_t len) {
    if (!text) return NULL;
    if (len == 0) len = strlen(text);
    // Strip UTF-8 BOM if present
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text += 3;
        len -= 3;
    }
    JParser jp = { text, text + len, 0 };
    QJsonVal *v = parse_value(&jp);
    if (!v) return NULL;
    skip_ws(&jp);
    if (jp.p != jp.end) {
        qj_free(v);
        return NULL;
    }
    return v;
}

static void emit_str(QBuf *b, const char *s) {
    qbuf_append_byte(b, '"');
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            unsigned char c = *p;
            switch (c) {
            case '"': qbuf_append_cstr(b, "\\\""); break;
            case '\\': qbuf_append_cstr(b, "\\\\"); break;
            case '\b': qbuf_append_cstr(b, "\\b"); break;
            case '\f': qbuf_append_cstr(b, "\\f"); break;
            case '\n': qbuf_append_cstr(b, "\\n"); break;
            case '\r': qbuf_append_cstr(b, "\\r"); break;
            case '\t': qbuf_append_cstr(b, "\\t"); break;
            default:
                if (c < 0x20) {
                    qbuf_appendf(b, "\\u%04x", c);
                } else {
                    qbuf_append_byte(b, c);
                }
                break;
            }
        }
    }
    qbuf_append_byte(b, '"');
}

static void emit_indent(QBuf *b, int indent) {
    for (int i = 0; i < indent; i++) qbuf_append_cstr(b, "  ");
}

static void emit_val(QBuf *b, const QJsonVal *v, bool pretty, int indent) {
    if (!v) {
        qbuf_append_cstr(b, "null");
        return;
    }
    switch (v->type) {
    case QJSON_NULL: qbuf_append_cstr(b, "null"); break;
    case QJSON_BOOL: qbuf_append_cstr(b, v->u.boolean ? "true" : "false"); break;
    case QJSON_INT: qbuf_appendf(b, "%lld", (long long)v->u.integer); break;
    case QJSON_DOUBLE:
        if (isfinite(v->u.number)) qbuf_appendf(b, "%.15g", v->u.number);
        else qbuf_append_cstr(b, "null");
        break;
    case QJSON_STRING: emit_str(b, v->u.string); break;
    case QJSON_ARRAY:
        if (v->u.arr.count == 0) {
            qbuf_append_cstr(b, "[]");
            break;
        }
        qbuf_append_byte(b, '[');
        for (size_t i = 0; i < v->u.arr.count; i++) {
            if (i > 0) qbuf_append_byte(b, ',');
            if (pretty) { qbuf_append_byte(b, '\n'); emit_indent(b, indent + 1); }
            emit_val(b, v->u.arr.items[i], pretty, indent + 1);
        }
        if (pretty) { qbuf_append_byte(b, '\n'); emit_indent(b, indent); }
        qbuf_append_byte(b, ']');
        break;
    case QJSON_OBJECT:
        if (v->u.obj.count == 0) {
            qbuf_append_cstr(b, "{}");
            break;
        }
        qbuf_append_byte(b, '{');
        for (size_t i = 0; i < v->u.obj.count; i++) {
            if (i > 0) qbuf_append_byte(b, ',');
            if (pretty) { qbuf_append_byte(b, '\n'); emit_indent(b, indent + 1); }
            emit_str(b, v->u.obj.items[i].key);
            qbuf_append_cstr(b, pretty ? ": " : ":");
            emit_val(b, v->u.obj.items[i].val, pretty, indent + 1);
        }
        if (pretty) { qbuf_append_byte(b, '\n'); emit_indent(b, indent); }
        qbuf_append_byte(b, '}');
        break;
    }
}

char *qj_stringify(const QJsonVal *v, bool pretty) {
    QBuf b;
    qbuf_init(&b);
    emit_val(&b, v, pretty, 0);
    return qbuf_detach(&b, NULL);
}
