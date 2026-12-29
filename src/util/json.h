#ifndef QARCH_JSON_H
#define QARCH_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum QJsonType {
    QJSON_NULL = 0,
    QJSON_BOOL,
    QJSON_INT,
    QJSON_DOUBLE,
    QJSON_STRING,
    QJSON_ARRAY,
    QJSON_OBJECT
} QJsonType;

typedef struct QJsonVal QJsonVal;

typedef struct QJsonKV {
    char *key;
    QJsonVal *val;
} QJsonKV;

struct QJsonVal {
    QJsonType type;
    union {
        bool boolean;
        int64_t integer;
        double number;
        char *string;
        struct {
            QJsonVal **items;
            size_t count;
            size_t cap;
        } arr;
        struct {
            QJsonKV *items;
            size_t count;
            size_t cap;
        } obj;
    } u;
};

QJsonVal *qj_parse(const char *text, size_t len);
void qj_free(QJsonVal *v);
QJsonVal *qj_clone(const QJsonVal *v);

QJsonVal *qj_null(void);
QJsonVal *qj_bool(bool b);
QJsonVal *qj_int(int64_t i);
QJsonVal *qj_double(double d);
QJsonVal *qj_str(const char *s);
QJsonVal *qj_arr(void);
QJsonVal *qj_obj(void);

bool qj_arr_add(QJsonVal *arr, QJsonVal *item);
bool qj_arr_add_str(QJsonVal *arr, const char *s);
bool qj_arr_add_int(QJsonVal *arr, int64_t i);

bool qj_obj_set(QJsonVal *obj, const char *key, QJsonVal *val);
bool qj_obj_set_str(QJsonVal *obj, const char *key, const char *s);
bool qj_obj_set_int(QJsonVal *obj, const char *key, int64_t i);
bool qj_obj_set_bool(QJsonVal *obj, const char *key, bool b);
bool qj_obj_set_double(QJsonVal *obj, const char *key, double d);
void qj_obj_del(QJsonVal *obj, const char *key);

const QJsonVal *qj_obj_get(const QJsonVal *obj, const char *key);
QJsonVal *qj_obj_get_mut(QJsonVal *obj, const char *key);
const char *qj_obj_get_str(const QJsonVal *obj, const char *key, const char *def);
int64_t qj_obj_get_int(const QJsonVal *obj, const char *key, int64_t def);
double qj_obj_get_double(const QJsonVal *obj, const char *key, double def);
bool qj_obj_get_bool(const QJsonVal *obj, const char *key, bool def);

const char *qj_as_str(const QJsonVal *v, const char *def);
int64_t qj_as_int(const QJsonVal *v, int64_t def);
bool qj_as_bool(const QJsonVal *v, bool def);

char *qj_stringify(const QJsonVal *v, bool pretty);

#endif
