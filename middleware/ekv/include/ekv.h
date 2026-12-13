#ifndef EKV_H
#define EKV_H

#include "ekv_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Key capacity includes the terminating NUL. Value lengths are in bytes. */
#ifndef EKV_KEY_MAX
#define EKV_KEY_MAX 32U
#endif

#ifndef EKV_VALUE_MAX_DEFAULT
#define EKV_VALUE_MAX_DEFAULT 256U
#endif

typedef enum {
    EKV_OK = 0,
    EKV_EINVAL = -1,
    EKV_ENOENT = -2,
    EKV_ENOSPC = -3,
    EKV_EIO = -4,
    EKV_ENOTSUP = -5,
    EKV_ECORRUPT = -6,
    EKV_EBUFSIZE = -7
} ekv_err;

typedef void (*ekv_lock_fn)(void *lock_ctx);
typedef void (*ekv_unlock_fn)(void *lock_ctx);

typedef struct ekv_config {
    ekv_backend backend;
    size_t max_value_len; /* Zero selects EKV_VALUE_MAX_DEFAULT. */
    /* Supply both callbacks or neither. A lock covers one complete KV operation. */
    ekv_lock_fn lock;
    ekv_unlock_fn unlock;
    void *lock_ctx;
} ekv_config;

/*
 * Caller-owned instance. Treat the fields as private after initialization.
 * used is relative to the RAM region or the current NOR bank.
 */
typedef struct ekv {
    ekv_config cfg;
    uint32_t used;
    uint32_t base; /* Active NOR bank offset. */
    uint32_t seq;  /* NOR generation. */
    uint8_t mounted;
    uint8_t dirty; /* Interrupted NOR append. Reclaim before writing again. */
} ekv_t;

/*
 * No erase callback: volatile byte-addressable storage, empty on init.
 * With erase: mount the newest valid NOR bank. Blank media stays unmounted
 * until explicitly formatted. No automatic erase or legacy image migration.
 * The caller owns all referenced contexts and buffers until
 * deinit. Give each active instance its own region and serialize init/deinit.
 */
ekv_err ekv_init(ekv_t *db, const ekv_config *cfg);
ekv_err ekv_deinit(ekv_t *db);

/*
 * Keys are non-empty NUL-terminated strings shorter than EKV_KEY_MAX.
 * Value lengths are limited to UINT16_MAX. Keep buffers outside the store.
 * Mutations are synchronous. Success means the backend write has completed.
 * Unformatted media returns EKV_ECORRUPT until ekv_format().
 */
ekv_err ekv_set(ekv_t *db, const char *key, const void *val, size_t len);
ekv_err ekv_del(ekv_t *db, const char *key);

/* *len_io is capacity on entry and actual size on success or EKV_EBUFSIZE.
 * Pass val == NULL to query size. A short buffer receives no partial data. */
ekv_err ekv_get(ekv_t *db, const char *key, void *val, size_t *len_io);

/* Explicitly clear this instance's region. Initialization never formats it. */
ekv_err ekv_format(ekv_t *db);

#ifdef __cplusplus
}
#endif

#endif
