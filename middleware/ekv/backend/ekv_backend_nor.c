#include "ekv_backend_nor.h"

static int in_range(const ekv_nor_region *r, uint32_t off, size_t len)
{
    return len && off < r->length && len <= r->length - off;
}

static int nor_read(void *ctx, uint32_t off, void *buf, size_t len)
{
    const ekv_nor_region *r = ctx;
    if (!buf || !in_range(r, off, len))
        return -1;
    return enor_read(r->flash, r->offset + off, buf, len);
}

static int nor_write(void *ctx, uint32_t off, const void *buf, size_t len)
{
    const ekv_nor_region *r = ctx;
    if (!buf || !in_range(r, off, len))
        return -1;
    return enor_write(r->flash, r->offset + off, buf, len);
}

static int nor_erase(void *ctx, uint32_t off, size_t len)
{
    const ekv_nor_region *r = ctx;
    if (!in_range(r, off, len))
        return -1;
    return enor_erase(r->flash, r->offset + off, len);
}

ekv_err ekv_backend_nor_init(ekv_backend *out, ekv_nor_region *region)
{
    enor_info info;
    if (!out || !region || !region->flash || enor_get_info(region->flash, &info) != ENOR_OK)
        return EKV_EINVAL;
    if (!info.erase_size || !region->length || region->offset >= info.capacity ||
        region->length > info.capacity - region->offset || region->offset % info.erase_size ||
        region->length % info.erase_size)
        return EKV_EINVAL;

    /* EasyNOR handles page splitting and sector alignment internally. */
    *out = (ekv_backend){nor_read, nor_write, nor_erase, region->length, info.erase_size, 1U, region};
    return EKV_OK;
}
