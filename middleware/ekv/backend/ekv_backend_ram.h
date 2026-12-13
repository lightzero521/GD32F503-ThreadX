#ifndef EKV_BACKEND_RAM_H
#define EKV_BACKEND_RAM_H

#include "ekv.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Caller owns the buffer for the lifetime of the backend. */
typedef struct ekv_ram_region {
    void *buf;
    uint32_t size;
} ekv_ram_region;

/* Byte-writable media: erase == NULL, erase_size == write_size == 1. */
ekv_err ekv_backend_ram_init(ekv_backend *out, ekv_ram_region *region);

#ifdef __cplusplus
}
#endif

#endif
