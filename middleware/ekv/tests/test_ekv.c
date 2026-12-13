/* Host-only tests. The firmware does not link this file. */
#include "ekv_backend_ram.h"
#include "ekv_backend_nor.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void expect(ekv_t *db, const char *key, const void *data, size_t len)
{
    uint8_t buf[256];
    size_t n = 0;
    assert(ekv_get(db, key, NULL, &n) == EKV_OK && n == len);
    if (len) {
        buf[0] = 0xab;
        n--;
        assert(ekv_get(db, key, buf, &n) == EKV_EBUFSIZE && n == len && buf[0] == 0xab);
    }
    assert(ekv_get(db, key, buf, &n) == EKV_OK && n == len && !memcmp(buf, data, n));
}

static void missing(ekv_t *db, const char *key)
{
    size_t n;
    assert(ekv_get(db, key, NULL, &n) == EKV_ENOENT);
}

static void compact(void)
{
    uint8_t a[137], b[137], data[120];
    memset(data, 0x55, sizeof(data));
    ekv_ram_region ra = {a, sizeof(a)}, rb = {b, sizeof(b)};
    ekv_config cfg = {0};
    ekv_t x, y;
    assert(ekv_backend_ram_init(&cfg.backend, &ra) == EKV_OK);
    assert(ekv_init(&x, &cfg) == EKV_OK);
    assert(ekv_backend_ram_init(&cfg.backend, &rb) == EKV_OK);
    assert(ekv_init(&y, &cfg) == EKV_OK);
    assert(ekv_set(&x, "a", NULL, 0) == EKV_OK);
    assert(ekv_set(&x, "b", data, 100) == EKV_OK);
    assert(ekv_set(&x, "a", data, 29) == EKV_OK && x.used == sizeof(a));
    assert(ekv_set(&x, "a", data, 30) == EKV_ENOSPC);
    expect(&x, "a", data, 29);
    expect(&x, "b", data, 100);
    assert(ekv_set(&x, "a", "x", 1) == EKV_OK);
    assert(ekv_set(&x, "a", "y", 1) == EKV_OK);
    expect(&x, "a", "y", 1);
    assert(ekv_del(&x, "a") == EKV_OK);
    expect(&x, "b", data, 100);
    missing(&y, "b");
    assert(ekv_format(&x) == EKV_OK);
    missing(&x, "b");
    assert(ekv_set(&x, "z", NULL, 0) == EKV_OK);
    expect(&x, "z", "", 0);
    assert(ekv_deinit(&x) == EKV_OK);
    assert(ekv_set(&x, "z", NULL, 0) == EKV_EINVAL);
}

/* Link these EasyNOR test doubles instead of enor.c for byte-level fault injection. */
static uint8_t flash[512];
static int budget = -1, erases, writes;
static enor_t device;

enor_err enor_get_info(const enor_t *dev, enor_info *info)
{
    if (dev != &device)
        return ENOR_EINVAL;
    *info = (enor_info){.capacity = sizeof(flash), .erase_size = 128, .page_size = 32};
    return ENOR_OK;
}

enor_err enor_read(enor_t *dev, uint32_t off, void *buf, size_t n)
{
    assert(dev == &device && off >= 128 && n <= 384 && off <= 384 - n);
    memcpy(buf, flash + off, n);
    return ENOR_OK;
}

enor_err enor_write(enor_t *dev, uint32_t off, const void *buf, size_t n)
{
    assert(dev == &device && off >= 128 && n <= 384 && off <= 384 - n);
    writes++;
    for (size_t i = 0; i < n; i++) {
        if (budget == 0)
            return ENOR_EIO;
        if (budget > 0)
            --budget;
        uint8_t byte = ((const uint8_t *)buf)[i];
        assert((flash[off + i] & byte) == byte);
        flash[off + i] = byte;
    }
    return ENOR_OK;
}

enor_err enor_erase(enor_t *dev, uint32_t off, size_t n)
{
    assert(dev == &device && off >= 128 && n <= 384 && off <= 384 - n);
    if (off % 128 || n % 128)
        return ENOR_EINVAL;
    erases++;
    for (size_t i = 0; i < n; i++) {
        if (budget == 0)
            return ENOR_EIO;
        if (budget > 0)
            --budget;
        flash[off + i] = 0xff;
    }
    return ENOR_OK;
}

static ekv_config cfg;

static void cuts(ekv_t *db, const char *op, int format)
{
    uint8_t saved[sizeof(flash)];
    memcpy(saved, flash, sizeof(saved));
    for (int i = 0; i < 300; i++) {
        memcpy(flash, saved, sizeof(saved));
        assert(ekv_init(db, &cfg) == EKV_OK && db->mounted);
        budget = i;
        ekv_err rc = format ? ekv_format(db) : ekv_set(db, "a", "new!", 4);
        budget = -1;
        assert(ekv_init(db, &cfg) == EKV_OK && db->mounted);
        if (rc == EKV_OK) {
            if (format) {
                missing(db, "a");
                missing(db, "b");
            } else {
                expect(db, "a", "new!", 4);
                expect(db, "b", "keep", 4);
            }
            printf("%s: %d interruptions passed\n", op, i);
            return;
        }
        assert(rc == EKV_EIO);
        expect(db, "a", "old!", 4);
        expect(db, "b", "keep", 4);
        assert(ekv_set(db, "a", "next", 4) == EKV_OK);
        assert(ekv_init(db, &cfg) == EKV_OK);
        expect(db, "a", "next", 4);
    }
    assert(0);
}

int main(void)
{
    compact();
    ekv_nor_region region = {&device, 128, 256};
    ekv_t db;
    memset(flash, 0xff, sizeof(flash));
    enor_t offline = {0};
    assert(ekv_backend_nor_init(&cfg.backend, &(ekv_nor_region){&offline, 128, 256}) == EKV_EINVAL);
    assert(ekv_backend_nor_init(&cfg.backend, &(ekv_nor_region){&device, 1, 256}) == EKV_EINVAL);
    assert(ekv_backend_nor_init(&cfg.backend, &(ekv_nor_region){&device, 128, 255}) == EKV_EINVAL);
    assert(ekv_backend_nor_init(&cfg.backend, &(ekv_nor_region){&device, 384, 256}) == EKV_EINVAL);
    assert(ekv_backend_nor_init(&cfg.backend, &region) == EKV_OK);
    assert(cfg.backend.size == 256 && cfg.backend.erase_size == 128 && cfg.backend.write_size == 1);
    assert(cfg.backend.erase(cfg.backend.ctx, 1, 128) != 0);
    assert(cfg.backend.erase(cfg.backend.ctx, 128, 256) != 0);
    assert(cfg.backend.write(cfg.backend.ctx, 254, "abc", 3) != 0);
    uint8_t byte;
    assert(cfg.backend.read(cfg.backend.ctx, UINT32_MAX, &byte, 1) != 0);
    assert(cfg.backend.write(cfg.backend.ctx, 255, "x", 1) == 0 && flash[383] == 'x');
    assert(cfg.backend.read(cfg.backend.ctx, 255, &byte, 1) == 0 && byte == 'x');
    flash[383] = 0xff;
    assert(ekv_init(&db, &cfg) == EKV_OK && !db.mounted && !erases);
    assert(ekv_set(&db, "a", "old!", 4) == EKV_ECORRUPT);
    assert(ekv_format(&db) == EKV_OK);
    assert(ekv_set(&db, "a", "old!", 4) == EKV_OK);
    assert(ekv_set(&db, "b", "keep", 4) == EKV_OK);
    int before = writes;
    assert(ekv_set(&db, "b", "keep", 4) == EKV_OK && writes == before && erases == 1);
    cuts(&db, "append", 0);
    assert(ekv_set(&db, "a", "old!", 4) == EKV_OK);
    assert(ekv_set(&db, "c", "temp", 4) == EKV_OK);
    cuts(&db, "bank switch", 0);
    expect(&db, "c", "temp", 4);
    assert(ekv_del(&db, "c") == EKV_OK);
    assert(ekv_del(&db, "c") == EKV_ENOENT);
    assert(ekv_set(&db, "a", "old!", 4) == EKV_OK);
    missing(&db, "c");
    cuts(&db, "format", 1);
    assert(ekv_set(&db, "z", NULL, 0) == EKV_OK);
    expect(&db, "z", "", 0);
    uint8_t data[100] = {0};
    assert(ekv_set(&db, "big", data, 100) == EKV_ENOSPC);
    assert(ekv_set(&db, "big", data, 80) == EKV_OK);
    assert(ekv_set(&db, "q", data, 10) == EKV_ENOSPC);
    expect(&db, "big", data, 80);
    assert(ekv_del(&db, "big") == EKV_OK);
    assert(ekv_init(&db, &cfg) == EKV_OK);
    missing(&db, "big");
    expect(&db, "z", "", 0);
    flash[128 + db.base + 16 + 4] ^= 1;
    assert(ekv_init(&db, &cfg) == EKV_ECORRUPT && !db.mounted);

    for (unsigned unit = 1; unit <= 4; unit *= 2) {
        memset(flash, 0xff, sizeof(flash));
        /* Exercise the log layout's stricter alignment options as well. */
        cfg.backend.write_size = unit;
        assert(ekv_init(&db, &cfg) == EKV_OK);
        assert(ekv_format(&db) == EKV_OK);
        assert(ekv_set(&db, "gone", "1", 1) == EKV_OK);
        assert(ekv_del(&db, "gone") == EKV_OK);
        assert(ekv_set(&db, "k", "1", 1) == EKV_OK);
        assert(ekv_set(&db, "k", "2", 1) == EKV_OK);
        for (uint8_t i = 0; i < 40; ++i) {
            memset(data, i, 49);
            assert(ekv_set(&db, "var", data, 49) == EKV_OK);
            assert(ekv_init(&db, &cfg) == EKV_OK);
            missing(&db, "gone");
            expect(&db, "k", "2", 1);
            expect(&db, "var", data, 49);
        }
    }
    puts("EKV PASS");
    return 0;
}
