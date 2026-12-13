#ifndef ENOR_H
#define ENOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ENOR_OK = 0,
    ENOR_EINVAL = -1,
    ENOR_EIO = -2,
    ENOR_ETIMEOUT = -3,
    ENOR_ENOTSUP = -4
} enor_err;

typedef struct enor_config {
    void *ctx;
    /* Both SPI callbacks return zero on success. Only select controls CS. */
    int (*select)(void *ctx, bool active); /* true asserts CS */
    /* NULL tx sends 0xff. NULL rx discards incoming bytes. */
    int (*transfer)(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len);
    uint32_t (*time_ms)(void *ctx); /* Must advance during polling. Wrap is OK. */

    /* Optional. Supply lock and unlock together for whole-device operations. */
    void (*delay_ms)(void *ctx, uint32_t ms);
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
} enor_config;

typedef struct enor_info {
    uint32_t jedec_id; /* Manufacturer, type and capacity in the low 24 bits. */
    uint32_t capacity; /* All sizes in bytes. */
    uint32_t page_size;
    uint32_t erase_size;
} enor_info;

/* Caller-owned storage, one instance per device. Treat fields as private. */
typedef struct enor {
    enor_config cfg;
    enor_info info;
} enor_t;

/* Probe a powered, awake W25Q64JV in standard SPI mode with CS initially high.
 * The caller owns bus/GPIO setup and serializes init/deinit. Keep ctx alive
 * until deinit. A failed probe leaves the instance unusable until reinit. */
enor_err enor_init(enor_t *dev, const enor_config *cfg);
enor_err enor_deinit(enor_t *dev);

/* Cached identification. All I/O is synchronous, with nonzero byte lengths.
 * A failed mutation may already have modified part of the requested region. */
enor_err enor_get_info(const enor_t *dev, enor_info *info);
enor_err enor_read(enor_t *dev, uint32_t off, void *buf, size_t len);
/* Program erased bytes, split at page boundaries and verify. No implicit erase. */
enor_err enor_write(enor_t *dev, uint32_t off, const void *buf, size_t len);
/* Both offset and length must be multiples of erase_size. */
enor_err enor_erase(enor_t *dev, uint32_t off, size_t len);

#ifdef __cplusplus
}
#endif

#endif
