#ifndef QARCH_BACKUP_QARCH_H
#define QARCH_BACKUP_QARCH_H

#include "core/models.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    QARCH_BACKUP_SETTINGS = (1 << 0),
    QARCH_BACKUP_PROFILES = (1 << 1),
    QARCH_BACKUP_RULES    = (1 << 2),
    QARCH_BACKUP_ALL      = 0x07
};

/**
 * Exports selected sections of QAppData into a .qarch JSON container file.
 */
bool qarch_export_backup_file(
    const QAppData *data,
    uint32_t sections,
    const char *filepath,
    char *out_err,
    size_t err_cap);

/**
 * Imports a .qarch file and merges or replaces selected sections into QAppData.
 */
bool qarch_import_backup_file(
    QAppData *data,
    uint32_t sections,
    const char *filepath,
    char *out_err,
    size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* QARCH_BACKUP_QARCH_H */
