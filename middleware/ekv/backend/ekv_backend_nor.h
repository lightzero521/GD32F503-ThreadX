#ifndef EKV_BACKEND_NOR_H
#define EKV_BACKEND_NOR_H

#include "ekv.h"
#include "enor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Caller-owned context per partition. Offset and length must align to erase blocks. */
typedef struct ekv_nor_region {
    enor_t *flash; /* Borrowed, initialized EasyNOR device. */
    uint32_t offset;
    uint32_t length;
} ekv_nor_region;

/* Keep the region unchanged and the device initialized until ekv_deinit(). */
ekv_err ekv_backend_nor_init(ekv_backend *out, ekv_nor_region *region);

#ifdef __cplusplus
}
#endif

#endif
