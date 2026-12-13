#include "enor.h"

/* W25Q64JV, standard SPI, 24-bit addresses. */
enum {
    READ_ID = 0x9f,
    READ_STATUS = 0x05,
    WRITE_ENABLE = 0x06,
    READ_DATA = 0x03,
    PAGE_PROGRAM = 0x02,
    SECTOR_ERASE = 0x20,
    BUSY = 1,
    WEL = 2,
    PROGRAM_MS = 10,
    ERASE_MS = 500
};

static void lock(const enor_config *c)
{
    if (c->lock)
        c->lock(c->ctx);
}

static void unlock(const enor_config *c)
{
    if (c->unlock)
        c->unlock(c->ctx);
}

/* A command and its optional payload share one CS assertion. Always try to release CS. */
static enor_err command(const enor_config *c, uint8_t op, uint32_t addr, const uint8_t *tx, uint8_t *rx, size_t len)
{
    uint8_t header[] = {op, (uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr};
    bool addressed = op == READ_DATA || op == PAGE_PROGRAM || op == SECTOR_ERASE;
    int rc = c->select(c->ctx, true);
    if (!rc)
        rc = c->transfer(c->ctx, header, NULL, addressed ? sizeof(header) : 1U);
    if (!rc && len)
        rc = c->transfer(c->ctx, tx, rx, len);
    if (c->select(c->ctx, false) || rc)
        return ENOR_EIO;
    return ENOR_OK;
}

static enor_err wait_ready(const enor_config *c, uint32_t timeout, bool after_write)
{
    uint32_t start = c->time_ms(c->ctx);
    for (;;) {
        uint8_t status;
        if (command(c, READ_STATUS, 0, NULL, &status, 1) != ENOR_OK)
            return ENOR_EIO;
        if (!(status & BUSY))
            return after_write && (status & WEL) ? ENOR_EIO : ENOR_OK;
        if (c->time_ms(c->ctx) - start >= timeout)
            return status == 0xff ? ENOR_EIO : ENOR_ETIMEOUT;
        if (c->delay_ms)
            c->delay_ms(c->ctx, 1);
    }
}

static enor_err probe(enor_t *dev)
{
    const enor_config *c = &dev->cfg;
    enor_err rc = wait_ready(c, ERASE_MS, false);
    if (rc != ENOR_OK)
        return rc;
    uint8_t id[3];
    rc = command(c, READ_ID, 0, NULL, id, sizeof(id));
    if (rc != ENOR_OK)
        return rc;
    uint32_t jedec = ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2];
    if (jedec == 0 || jedec == 0xffffffU)
        return ENOR_EIO;
    if (jedec != 0xef4017U && jedec != 0xef7017U)
        return ENOR_ENOTSUP;
    dev->info = (enor_info){jedec, 8U * 1024U * 1024U, 256U, 4096U};
    return ENOR_OK;
}

enor_err enor_init(enor_t *dev, const enor_config *cfg)
{
    if (!dev || !cfg || !cfg->select || !cfg->transfer || !cfg->time_ms)
        return ENOR_EINVAL;
    if ((cfg->lock == NULL) != (cfg->unlock == NULL))
        return ENOR_EINVAL;

    *dev = (enor_t){.cfg = *cfg};
    lock(&dev->cfg);
    enor_err rc = probe(dev);
    unlock(&dev->cfg);
    if (rc != ENOR_OK)
        *dev = (enor_t){0};
    return rc;
}

enor_err enor_deinit(enor_t *dev)
{
    if (!dev)
        return ENOR_EINVAL;
    *dev = (enor_t){0};
    return ENOR_OK;
}

enor_err enor_get_info(const enor_t *dev, enor_info *info)
{
    if (!dev || !dev->info.capacity || !info)
        return ENOR_EINVAL;
    *info = dev->info;
    return ENOR_OK;
}

static bool in_range(const enor_t *dev, uint32_t off, size_t len)
{
    return dev && len && off < dev->info.capacity && len <= dev->info.capacity - off;
}

enor_err enor_read(enor_t *dev, uint32_t off, void *buf, size_t len)
{
    if (!buf || !in_range(dev, off, len))
        return ENOR_EINVAL;
    const enor_config *c = &dev->cfg;
    lock(c);
    enor_err rc = wait_ready(c, ERASE_MS, false);
    if (rc == ENOR_OK)
        rc = command(c, READ_DATA, off, NULL, buf, len);
    unlock(c);
    return rc;
}

/* Protected regions may ignore a command. Verify in small chunks without a sector buffer. */
static enor_err verify(const enor_config *c, uint32_t off, const uint8_t *data, uint32_t len)
{
    uint8_t buf[64];
    while (len) {
        uint32_t n = len < sizeof(buf) ? len : sizeof(buf);
        if (command(c, READ_DATA, off, NULL, buf, n) != ENOR_OK)
            return ENOR_EIO;
        for (uint32_t i = 0; i < n; ++i)
            if (buf[i] != (data ? data[i] : 0xff))
                return ENOR_EIO;
        if (data)
            data += n;
        off += n;
        len -= n;
    }
    return ENOR_OK;
}

static enor_err write_enable(const enor_config *c)
{
    uint8_t status;
    if (command(c, WRITE_ENABLE, 0, NULL, NULL, 0) != ENOR_OK ||
        command(c, READ_STATUS, 0, NULL, &status, 1) != ENOR_OK)
        return ENOR_EIO;
    return (status & (BUSY | WEL)) == WEL ? ENOR_OK : ENOR_EIO;
}

/* NULL data selects sector erase. Each physical operation consumes one WEL. */
static enor_err modify(enor_t *dev, uint32_t off, const uint8_t *data, size_t len)
{
    const enor_config *c = &dev->cfg;
    lock(c);
    enor_err rc = wait_ready(c, ERASE_MS, false);
    while (rc == ENOR_OK && len) {
        uint32_t n = data ? dev->info.page_size - off % dev->info.page_size : dev->info.erase_size;
        if (n > len)
            n = (uint32_t)len;
        rc = write_enable(c);
        if (rc == ENOR_OK)
            rc = command(c, data ? PAGE_PROGRAM : SECTOR_ERASE, off, data, NULL, data ? n : 0);
        if (rc == ENOR_OK)
            rc = wait_ready(c, data ? PROGRAM_MS : ERASE_MS, true);
        if (rc == ENOR_OK)
            rc = verify(c, off, data, n);
        if (data)
            data += n;
        off += n;
        len -= n;
    }
    unlock(c);
    return rc;
}

enor_err enor_write(enor_t *dev, uint32_t off, const void *buf, size_t len)
{
    if (!buf || !in_range(dev, off, len))
        return ENOR_EINVAL;
    return modify(dev, off, buf, len);
}

enor_err enor_erase(enor_t *dev, uint32_t off, size_t len)
{
    if (!in_range(dev, off, len) || off % dev->info.erase_size || len % dev->info.erase_size)
        return ENOR_EINVAL;
    return modify(dev, off, NULL, len);
}
