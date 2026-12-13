#ifndef EKV_BACKEND_H
#define EKV_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * All offsets are relative to this region. Callbacks return 0 on success
 * or a negative error. Reject out-of-range or misaligned requests.
 * write handles page boundaries and must never erase implicitly.
 * Volatile RAM: erase == NULL and both units are 1.
 * NOR: erased bytes are 0xff, write_size is 1, 2 or 4, and each half of
 * the region contains whole erase units. Operations complete synchronously.
 */
typedef struct ekv_backend {
    int (*read)(void *ctx, uint32_t off, void *buf, size_t len);
    int (*write)(void *ctx, uint32_t off, const void *buf, size_t len);
    int (*erase)(void *ctx, uint32_t off, size_t len);
    uint32_t size;       /* Region capacity in bytes. */
    uint32_t erase_size; /* Erase alignment and minimum unit in bytes. */
    uint32_t write_size; /* Write alignment and minimum unit in bytes. */
    void *ctx;
} ekv_backend;

#ifdef __cplusplus
}
#endif

#endif
