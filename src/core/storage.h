#ifndef QARCH_STORAGE_H
#define QARCH_STORAGE_H

#include "core/models.h"

#include <stdbool.h>
#include <stddef.h>

/* Returns "<config_dir>/qarch_desktop.json" in out_path. */
void qstorage_db_path(const char *config_dir, char *out_path, size_t cap);

/* Load QAppData from disk; if file does not exist yet, initialize defaults without error. */
bool qstorage_load(const char *config_dir, QAppData *out, char *out_err, size_t err_cap);

/* Atomically save QAppData to disk. */
bool qstorage_save(const char *config_dir, const QAppData *data, char *out_err, size_t err_cap);

#endif
