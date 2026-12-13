#include "ekv_backend_ram.h"

#include <string.h>

static int ram_read(void *ctx, uint32_t off, void *buf, size_t len)
{
    const ekv_ram_region *region = ctx;

    if (!region || !region->buf || !buf)
        return -1;
    if ((uint64_t)off + (uint64_t)len > (uint64_t)region->size)
        return -1;

    memcpy(buf, (const uint8_t *)region->buf + off, len);
    return 0;
}

static int ram_write(void *ctx, uint32_t off, const void *buf, size_t len)
{
    const ekv_ram_region *region = ctx;

    if (!region || !region->buf || !buf)
        return -1;
    if ((uint64_t)off + (uint64_t)len > (uint64_t)region->size)
        return -1;

    memcpy((uint8_t *)region->buf + off, buf, len);
    return 0;
}

ekv_err ekv_backend_ram_init(ekv_backend *out, ekv_ram_region *region)
{
    if (!out || !region || !region->buf || !region->size)
        return EKV_EINVAL;

    out->read = ram_read;
    out->write = ram_write;
    out->erase = NULL;
    out->size = region->size;
    out->erase_size = 1U;
    out->write_size = 1U;
    out->ctx = region;
    return EKV_OK;
}
