/* Host-only W25Q64JV SPI model. Commands take effect on the rising CS edge. */
#include "enor.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define CAP (8U * 1024U * 1024U)
typedef struct {
    uint8_t bytes[CAP];
    uint8_t id[3], op;
    uint32_t now, addr, busy, latency;
    unsigned programs, erases, enables, locks, fail_at;
    bool locked, selected, wel, protected_area, deny_enable, fail_select, fail_release;
    const uint8_t *payload;
    size_t len;
} chip;

static void take(void *ctx)
{
    chip *f = ctx;
    assert(!f->locked);
    f->locked = true;
    f->locks++;
}

static void give(void *ctx)
{
    chip *f = ctx;
    assert(f->locked && !f->selected);
    f->locked = false;
}

static uint32_t now(void *ctx)
{
    chip *f = ctx;
    return f->now;
}

static void delay(void *ctx, uint32_t ms)
{
    chip *f = ctx;
    assert(f->locked && !f->selected);
    f->now += ms;
    f->busy = f->busy > ms ? f->busy - ms : 0;
}

static int select_chip(void *ctx, bool active)
{
    chip *f = ctx;
    assert(f->locked && f->selected != active);
    f->selected = active;
    if (active) {
        f->op = 0;
        f->len = 0;
        return f->fail_select ? -1 : 0;
    }
    if (f->op == 0x06) {
        f->wel = !f->deny_enable;
        f->enables++;
    }
    if ((f->op == 0x02 && f->len) || f->op == 0x20) {
        assert(f->wel);
        f->wel = false;
        if (f->protected_area)
            return 0;
        if (f->op == 0x02) {
            assert(f->addr % 256 + f->len <= 256);
            for (size_t i = 0; i < f->len; ++i)
                f->bytes[f->addr + i] &= f->payload[i];
            f->programs++;
        } else {
            assert(f->addr % 4096 == 0);
            memset(f->bytes + f->addr, 0xff, 4096);
            f->erases++;
        }
        f->busy = f->latency;
    }
    return f->fail_release ? -1 : 0;
}

static int xfer(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len)
{
    chip *f = ctx;
    assert(f->locked && f->selected && len);
    if (f->fail_at && --f->fail_at == 0)
        return -1;
    if (!f->op) {
        assert(tx && !rx);
        f->op = tx[0];
        assert(!f->busy || f->op == 0x05);
        if (f->op == 0x03 || f->op == 0x02 || f->op == 0x20) {
            assert(len == 4);
            f->addr = ((uint32_t)tx[1] << 16) | ((uint32_t)tx[2] << 8) | tx[3];
            assert(f->addr < CAP);
        } else {
            assert(len == 1 && (f->op == 0x05 || f->op == 0x06 || f->op == 0x9f));
        }
        return 0;
    }
    assert(!f->len);
    f->len = len;
    if (f->op == 0x02) {
        assert(tx && !rx && len <= CAP - f->addr);
        f->payload = tx;
        return 0;
    }
    assert(!tx && rx);
    if (f->op == 0x05) {
        assert(len == 1);
        *rx = (f->busy ? 1 : 0) | (f->wel ? 2 : 0);
    } else if (f->op == 0x9f) {
        assert(len == 3);
        memcpy(rx, f->id, 3);
    } else {
        assert(f->op == 0x03 && len <= CAP - f->addr);
        memcpy(rx, f->bytes + f->addr, len);
    }
    return 0;
}

static enor_config setup(chip *f, uint8_t type)
{
    memset(f->bytes, 0xff, CAP);
    f->id[0] = 0xef;
    f->id[1] = type;
    f->id[2] = 0x17;
    f->latency = 2;
    return (enor_config){f, select_chip, xfer, now, delay, take, give};
}

int main(void)
{
    static chip a, b;
    enor_t dev, other;
    enor_config cfg = setup(&a, 0x40);
    enor_info info;
    assert(enor_init(&dev, &cfg) == ENOR_OK);
    assert(enor_get_info(&dev, &info) == ENOR_OK && info.jedec_id == 0xef4017 && info.capacity == CAP &&
           info.page_size == 256 && info.erase_size == 4096);
    cfg = setup(&b, 0x70);
    assert(enor_init(&other, &cfg) == ENOR_OK);
    assert(enor_get_info(&other, &info) == ENOR_OK && info.jedec_id == 0xef7017);
    uint8_t data[512], out[512];
    for (size_t i = 0; i < sizeof(data); ++i)
        data[i] = (uint8_t)i;
    assert(enor_write(&dev, 0x1234f0, data, sizeof(data)) == ENOR_OK);
    assert(a.programs == 3 && a.enables == 3 && !a.erases && a.locks == 2);
    assert(enor_read(&dev, 0x1234f0, out, sizeof(out)) == ENOR_OK && !memcmp(data, out, sizeof(data)));
    assert(enor_read(&other, 0x1234f0, out, 1) == ENOR_OK && out[0] == 0xff);
    assert(enor_write(&dev, 0x1234f0, out, 1) == ENOR_EIO && !a.erases);
    a.bytes[0x124fff] = 0;
    a.bytes[0x125000] = 0;
    assert(enor_erase(&dev, 0x123000, 8192) == ENOR_OK && a.erases == 2 && a.enables == 6);
    assert(a.bytes[0x1234f0] == 0xff && a.bytes[0x124fff] == 0xff && a.bytes[0x125000] == 0);
    assert(enor_write(&dev, CAP - 1, data, 1) == ENOR_OK && a.bytes[CAP - 1] == 0);
    unsigned locks = a.locks;
    assert(enor_read(&dev, CAP, out, 1) == ENOR_EINVAL);
    assert(enor_write(&dev, 10, data, SIZE_MAX) == ENOR_EINVAL);
    assert(enor_write(&dev, CAP - 1, data, 2) == ENOR_EINVAL);
    assert(enor_read(&dev, 0, NULL, 1) == ENOR_EINVAL);
    assert(enor_erase(&dev, 1, 4096) == ENOR_EINVAL);
    assert(enor_erase(&dev, 0, 4095) == ENOR_EINVAL);
    assert(enor_erase(&dev, 0, 0) == ENOR_EINVAL && a.locks == locks);
    puts("JEDEC, isolation, page split, sectors, bounds: PASS");

    a.deny_enable = true;
    assert(enor_write(&dev, 0, data, 1) == ENOR_EIO && a.bytes[0] == 0xff);
    a.deny_enable = false;
    a.protected_area = true;
    assert(enor_write(&dev, 0, data, 1) == ENOR_EIO);
    assert(enor_erase(&dev, CAP - 4096, 4096) == ENOR_EIO);
    a.protected_area = false;
    a.now = UINT32_MAX - 3;
    a.latency = 11;
    assert(enor_write(&dev, 0, data, 1) == ENOR_ETIMEOUT && a.now == 6);
    assert(enor_read(&dev, 0, out, 1) == ENOR_OK && a.now == 7);
    a.latency = 501;
    assert(enor_erase(&dev, 0, 4096) == ENOR_ETIMEOUT && a.now == 507);
    a.busy = 0;
    for (unsigned i = 1; i <= 4; ++i) {
        a.fail_at = i;
        assert(enor_read(&dev, 0, out, 1) == ENOR_EIO && !a.locked && !a.selected);
    }
    a.fail_select = true;
    assert(enor_read(&dev, 0, out, 1) == ENOR_EIO && !a.locked && !a.selected);
    a.fail_select = false;
    a.fail_release = true;
    assert(enor_read(&dev, 0, out, 1) == ENOR_EIO && !a.locked && !a.selected);
    assert(enor_deinit(&dev) == ENOR_OK);
    assert(enor_read(&dev, 0, out, 1) == ENOR_EINVAL);
    b.id[2] = 0x18;
    assert(enor_init(&other, &cfg) == ENOR_ENOTSUP);
    assert(enor_get_info(&other, &info) == ENOR_EINVAL);
    memset(b.id, 0xff, 3);
    assert(enor_init(&other, &cfg) == ENOR_EIO);
    memset(b.id, 0, 3);
    assert(enor_init(&other, &cfg) == ENOR_EIO);
    cfg.lock = NULL;
    assert(enor_init(&other, &cfg) == ENOR_EINVAL);
    puts("write protection, timeout, wrap, SPI faults, invalid IDs: PASS");
    return 0;
}
