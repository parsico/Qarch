#include "core/backup_qarch.h"
#include "core/storage.h"
#include "sys/win_sys.h"
#include "util/json.h"
#include "util/str_util.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

bool qarch_export_backup_file(
    const QAppData *data,
    uint32_t sections,
    const char *filepath,
    char *out_err,
    size_t err_cap)
{
    if (!data || !filepath || !filepath[0]) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid file path or null data");
        return false;
    }

    /* Convert QAppData to JSON using existing storage serialization logic */
    char *full_json = NULL;
    char temp_dir[MAX_PATH] = ".";
    DWORD tlen = GetTempPathA(sizeof(temp_dir), temp_dir);
    if (tlen > 0 && temp_dir[tlen - 1] == '\\') {
        temp_dir[tlen - 1] = '\0';
    }

    char save_err[256] = "";
    if (!qstorage_save(temp_dir, data, save_err, sizeof(save_err))) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Serialization failed: %s", save_err);
        return false;
    }

    char saved_path[512] = "";
    snprintf(saved_path, sizeof(saved_path), "%s\\qarch_desktop.json", temp_dir);

    size_t flen = 0;
    if (!qsys_read_file(saved_path, &full_json, &flen) || !full_json) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to read serialized snapshot");
        DeleteFileA(saved_path);
        return false;
    }
    DeleteFileA(saved_path);

    QJsonVal *full_doc = qj_parse(full_json, flen);
    free(full_json);
    if (!full_doc || full_doc->type != QJSON_OBJECT) {
        qj_free(full_doc);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Corrupt snapshot JSON structure");
        return false;
    }

    /* Build output selective .qarch container */
    QJsonVal *root = qj_obj();
    qj_obj_set_str(root, "format", "qarch_backup");
    qj_obj_set_str(root, "version", "1.0.0");
    qj_obj_set_int(root, "timestamp", (int64_t)time(NULL));
    qj_obj_set_int(root, "sections_mask", (int64_t)sections);

    QJsonVal *sec_arr = qj_arr();
    if (sections & QARCH_BACKUP_SETTINGS) qj_arr_add_str(sec_arr, "settings");
    if (sections & QARCH_BACKUP_PROFILES) qj_arr_add_str(sec_arr, "profiles");
    if (sections & QARCH_BACKUP_RULES)    qj_arr_add_str(sec_arr, "rules");
    qj_obj_set(root, "sections", sec_arr);

    if (sections & QARCH_BACKUP_SETTINGS) {
        const QJsonVal *st = qj_obj_get(full_doc, "settings");
        if (st) qj_obj_set(root, "settings", qj_clone(st));
    }
    if (sections & QARCH_BACKUP_PROFILES) {
        const QJsonVal *groups = qj_obj_get(full_doc, "groups");
        const QJsonVal *profs  = qj_obj_get(full_doc, "profiles");
        if (groups) qj_obj_set(root, "groups", qj_clone(groups));
        if (profs)  qj_obj_set(root, "profiles", qj_clone(profs));
    }
    if (sections & QARCH_BACKUP_RULES) {
        const QJsonVal *rules = qj_obj_get(full_doc, "rules");
        const QJsonVal *split = qj_obj_get(full_doc, "split");
        const QJsonVal *ai    = qj_obj_get(full_doc, "ai_targets");
        const QJsonVal *dns   = qj_obj_get(full_doc, "dns");
        if (rules) qj_obj_set(root, "rules", qj_clone(rules));
        if (split) qj_obj_set(root, "split", qj_clone(split));
        if (ai)    qj_obj_set(root, "ai_targets", qj_clone(ai));
        if (dns)   qj_obj_set(root, "dns", qj_clone(dns));
    }

    qj_free(full_doc);

    char *out_json = qj_stringify(root, true);
    qj_free(root);
    if (!out_json) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Out of memory formatting .qarch file");
        return false;
    }

    bool ok = qsys_write_file_atomic(filepath, out_json, strlen(out_json));
    free(out_json);

    if (!ok && out_err && err_cap) {
        snprintf(out_err, err_cap, "Failed to write file to disk: %s", filepath);
    }
    return ok;
}

bool qarch_import_backup_file(
    QAppData *data,
    uint32_t sections,
    const char *filepath,
    char *out_err,
    size_t err_cap)
{
    if (!data || !filepath || !filepath[0]) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid file path or data");
        return false;
    }

    char *json_content = NULL;
    size_t flen = 0;
    if (!qsys_read_file(filepath, &json_content, &flen) || !json_content) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to open or read .qarch file");
        return false;
    }

    QJsonVal *root = qj_parse(json_content, flen);
    free(json_content);
    if (!root || root->type != QJSON_OBJECT) {
        qj_free(root);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Invalid .qarch file format");
        return false;
    }

    /* We write the imported partials onto a temporary desktop JSON and load it back with qstorage_load */
    char temp_dir[MAX_PATH] = ".";
    DWORD tlen = GetTempPathA(sizeof(temp_dir), temp_dir);
    if (tlen > 0 && temp_dir[tlen - 1] == '\\') {
        temp_dir[tlen - 1] = '\0';
    }

    /* First save current state */
    qstorage_save(temp_dir, data, NULL, 0);
    char cur_path[512] = "";
    snprintf(cur_path, sizeof(cur_path), "%s\\qarch_desktop.json", temp_dir);

    char *cur_json = NULL;
    size_t cur_len = 0;
    if (!qsys_read_file(cur_path, &cur_json, &cur_len) || !cur_json) {
        qj_free(root);
        DeleteFileA(cur_path);
        if (out_err && err_cap) snprintf(out_err, err_cap, "Failed to stage import");
        return false;
    }
    DeleteFileA(cur_path);

    QJsonVal *merged = qj_parse(cur_json, cur_len);
    free(cur_json);
    if (!merged) {
        qj_free(root);
        return false;
    }

    /* Merge imported sections into merged */
    if (sections & QARCH_BACKUP_SETTINGS) {
        const QJsonVal *st = qj_obj_get(root, "settings");
        if (st) qj_obj_set(merged, "settings", qj_clone(st));
    }
    if (sections & QARCH_BACKUP_PROFILES) {
        const QJsonVal *groups = qj_obj_get(root, "groups");
        const QJsonVal *profs  = qj_obj_get(root, "profiles");
        if (groups) qj_obj_set(merged, "groups", qj_clone(groups));
        if (profs)  qj_obj_set(merged, "profiles", qj_clone(profs));
    }
    if (sections & QARCH_BACKUP_RULES) {
        const QJsonVal *rules = qj_obj_get(root, "rules");
        const QJsonVal *split = qj_obj_get(root, "split");
        const QJsonVal *ai    = qj_obj_get(root, "ai_targets");
        const QJsonVal *dns   = qj_obj_get(root, "dns");
        if (rules) qj_obj_set(merged, "rules", qj_clone(rules));
        if (split) qj_obj_set(merged, "split", qj_clone(split));
        if (ai)    qj_obj_set(merged, "ai_targets", qj_clone(ai));
        if (dns)   qj_obj_set(merged, "dns", qj_clone(dns));
    }

    qj_free(root);

    char *merged_json = qj_stringify(merged, true);
    qj_free(merged);
    if (!merged_json) return false;

    qsys_write_file_atomic(cur_path, merged_json, strlen(merged_json));
    free(merged_json);

    char load_err[256] = "";
    bool ok = qstorage_load(temp_dir, data, load_err, sizeof(load_err));
    DeleteFileA(cur_path);

    if (!ok && out_err && err_cap) {
        snprintf(out_err, err_cap, "Import parsing error: %s", load_err);
    }
    return ok;
}
