#ifndef EKV_INTERNAL_H
#define EKV_INTERNAL_H

#include "ekv.h"
#include <stdbool.h>
#include <string.h>

#if EKV_KEY_MAX < 2 || EKV_KEY_MAX > 256
#error "EKV_KEY_MAX includes the terminator and must be between 2 and 256"
#endif

/* Propagate I/O and record validation failures without continuing a mutation. */
#define EKV_TRY(expr)                                                                                                  \
    do {                                                                                                               \
        ekv_err rc_ = (expr);                                                                                          \
        if (rc_ != EKV_OK)                                                                                             \
            return rc_;                                                                                                \
    } while (0)

typedef struct {
    uint32_t off; /* Absolute backend offset of the value. */
    uint16_t len;
} ekv_value;

static inline ekv_err ekv_read(const ekv_t *db, uint32_t off, void *p, size_t n)
{
    const ekv_backend *b = &db->cfg.backend;
    return b->read(b->ctx, off, p, n) ? EKV_EIO : EKV_OK;
}

static inline ekv_err ekv_write(const ekv_t *db, uint32_t off, const void *p, size_t n)
{
    const ekv_backend *b = &db->cfg.backend;
    return b->write(b->ctx, off, p, n) ? EKV_EIO : EKV_OK;
}

ekv_err ekv_move(const ekv_t *db, uint32_t dst, uint32_t src, uint32_t n);
ekv_err ekv_compact_find(const ekv_t *db, const char *key, ekv_value *value);
ekv_err ekv_compact_change(ekv_t *db, const char *key, const void *val, uint16_t len, bool del);
ekv_err ekv_log_mount(ekv_t *db);
ekv_err ekv_log_format(ekv_t *db);
ekv_err ekv_log_find(const ekv_t *db, const char *key, ekv_value *value);
ekv_err ekv_log_change(ekv_t *db, const char *key, const void *val, uint16_t len, bool del);

#endif
