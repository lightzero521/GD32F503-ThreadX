#include "board_config.h"
#include "console.h"
#include "ekv.h"
#include "ekv_backend_nor.h"
#include "ekv_backend_ram.h"
#include "enor.h"
#include "enor_port.h"
#include "heap.h"
#include "system.h"
#include "tx_api.h"

#include <string.h>

/* Set to 0 to skip extra NOR erase cycles and keep the basic RAM/NOR tests. */
#ifndef EKV_GC_STRESS_ENABLE
#define EKV_GC_STRESS_ENABLE 1
#endif

static uint8_t app_heap[8192];

/* RAM and NOR tests run sequentially in one worker. */
static TX_THREAD ekv_test_thread;
static uint32_t ekv_test_stack[512];
static uint8_t ekv_ram_buf[2048];
static ekv_ram_region ekv_ram;
static ekv_t ekv_db;

static const char *ekv_err_str(ekv_err err)
{
    switch (err) {
    case EKV_OK:
        return "OK";
    case EKV_EINVAL:
        return "EINVAL";
    case EKV_ENOENT:
        return "ENOENT";
    case EKV_ENOSPC:
        return "ENOSPC";
    case EKV_EIO:
        return "EIO";
    case EKV_ENOTSUP:
        return "ENOTSUP";
    case EKV_ECORRUPT:
        return "ECORRUPT";
    case EKV_EBUFSIZE:
        return "EBUFSIZE";
    default:
        return "?";
    }
}

static void ekv_ram_test(void)
{
    ekv_config cfg;
    ekv_err err;
    char buf[64];
    size_t len;
    const char *hello = "hello-ekv";
    uint32_t boot_count = 1;

    memset(ekv_ram_buf, 0xA5, sizeof(ekv_ram_buf));
    ekv_ram.buf = ekv_ram_buf;
    ekv_ram.size = (uint32_t)sizeof(ekv_ram_buf);

    err = ekv_backend_ram_init(&cfg.backend, &ekv_ram);
    if (err != EKV_OK) {
        (void)console_print("ekv ram backend %s\r\n", ekv_err_str(err));
        return;
    }

    cfg.max_value_len = 64;
    cfg.lock = NULL;
    cfg.unlock = NULL;
    cfg.lock_ctx = NULL;

    err = ekv_init(&ekv_db, &cfg);
    (void)console_print("ekv init %s mounted=%u\r\n", ekv_err_str(err), ekv_db.mounted);

    err = ekv_format(&ekv_db);
    (void)console_print("ekv format %s\r\n", ekv_err_str(err));

    err = ekv_set(&ekv_db, "greeting", hello, strlen(hello) + 1u);
    (void)console_print("ekv set greeting %s\r\n", ekv_err_str(err));

    err = ekv_set(&ekv_db, "boot", &boot_count, sizeof(boot_count));
    (void)console_print("ekv set boot %s\r\n", ekv_err_str(err));

    len = sizeof(buf);
    memset(buf, 0, sizeof(buf));
    err = ekv_get(&ekv_db, "greeting", buf, &len);
    (void)console_print("ekv get greeting %s len=%u \"%s\"\r\n", ekv_err_str(err), (unsigned)len, buf);

    len = sizeof(boot_count);
    boot_count = 0;
    err = ekv_get(&ekv_db, "boot", &boot_count, &len);
    (void)console_print("ekv get boot %s len=%u val=%u\r\n", ekv_err_str(err), (unsigned)len,
                        (unsigned)boot_count);

    err = ekv_del(&ekv_db, "greeting");
    (void)console_print("ekv del greeting %s\r\n", ekv_err_str(err));

    len = sizeof(buf);
    err = ekv_get(&ekv_db, "greeting", buf, &len);
    (void)console_print("ekv get greeting after del %s\r\n", ekv_err_str(err));

    boot_count += 1u;
    err = ekv_set(&ekv_db, "boot", &boot_count, sizeof(boot_count));
    (void)console_print("ekv set boot+1 %s\r\n", ekv_err_str(err));

    len = sizeof(boot_count);
    boot_count = 0;
    err = ekv_get(&ekv_db, "boot", &boot_count, &len);
    (void)console_print("ekv get boot final %s val=%u\r\n", ekv_err_str(err), (unsigned)boot_count);

    (void)ekv_deinit(&ekv_db);
    (void)console_puts("ekv ram test done");
}

/* A missing EKV header alone does not establish that the partition is free. */
static ekv_err check_blank(const ekv_backend *part)
{
    uint8_t buf[128];
    for (uint32_t off = 0; off < part->size;) {
        size_t n = part->size - off < sizeof(buf) ? part->size - off : sizeof(buf);
        if (part->read(part->ctx, off, buf, n))
            return EKV_EIO;
        for (size_t i = 0; i < n; ++i)
            if (buf[i] != 0xff)
                return EKV_ECORRUPT;
        off += (uint32_t)n;
    }
    return EKV_OK;
}

static const char boot_key[] = "bringup.enor.boot.v1";

#if EKV_GC_STRESS_ENABLE
/* Bounded destructive workload in the existing bring-up partition only. */
#define GC_SWITCH_TARGET 8U
#define GC_WRITE_LIMIT 256U
#define GC_VALUE_SIZE 192U

static const char deleted_key[] = "gc.deleted";
static const char *const hot_keys[] = {"gc.a", "gc.b", "gc.c"};
#define GC_KEYS (sizeof(hot_keys) / sizeof(hot_keys[0]))

/* Keep expected values outside the database, including across remounts. */
static uint8_t expected[GC_KEYS][GC_VALUE_SIZE];

static ekv_err check_gc_data(ekv_t *db, uint32_t boot)
{
    uint32_t saved;
    size_t len = sizeof(saved);
    ekv_err rc = ekv_get(db, boot_key, &saved, &len);
    if (rc != EKV_OK || len != sizeof(saved) || saved != boot)
        return rc == EKV_OK ? EKV_ECORRUPT : rc;

    rc = ekv_get(db, deleted_key, NULL, &len);
    if (rc != EKV_ENOENT)
        return rc == EKV_OK ? EKV_ECORRUPT : rc;

    for (unsigned i = 0; i < GC_KEYS; ++i) {
        uint8_t actual[GC_VALUE_SIZE];
        len = sizeof(actual);
        rc = ekv_get(db, hot_keys[i], actual, &len);
        if (rc != EKV_OK || len != sizeof(actual) || memcmp(actual, expected[i], len)) {
            (void)console_print("ekv gc: mismatch key=%s\r\n", hot_keys[i]);
            return rc == EKV_OK ? EKV_ECORRUPT : rc;
        }
    }
    return EKV_OK;
}

static void ekv_gc_test(ekv_t *db, const ekv_config *cfg, uint32_t boot)
{
    const uint32_t half = cfg->backend.size / 2U;
    uint32_t start = system_uptime_ms();
    unsigned switches = 0, writes = 0;
    const char *stage = "seed";
    ekv_err rc;

    (void)console_print("ekv gc: start target=%u bank_size=%u\r\n", GC_SWITCH_TARGET, (unsigned)half);
    for (unsigned i = 0; i < GC_KEYS; ++i) {
        memset(expected[i], (int)i, GC_VALUE_SIZE);
        rc = ekv_set(db, hot_keys[i], expected[i], GC_VALUE_SIZE);
        if (rc != EKV_OK)
            goto failed;
    }
    rc = ekv_set(db, deleted_key, &boot, sizeof(boot));
    if (rc != EKV_OK)
        goto failed;
    stage = "delete";
    rc = ekv_del(db, deleted_key);
    if (rc != EKV_OK)
        goto failed;

    /* Observe real bank transitions, independent of the starting fill level. */
    while (switches < GC_SWITCH_TARGET && writes < GC_WRITE_LIMIT) {
        uint32_t base = db->base, seq = db->seq, used = db->used;
        unsigned k = writes % GC_KEYS;
        ++writes;
        for (unsigned j = 0; j < GC_VALUE_SIZE; ++j)
            expected[k][j] = (uint8_t)(boot + writes * 17U + j);
        stage = "write";
        rc = ekv_set(db, hot_keys[k], expected[k], GC_VALUE_SIZE);
        if (rc != EKV_OK)
            goto failed;
        if (db->base == base && db->seq == seq)
            continue;

        stage = "switch";
        uint32_t compacted = db->used;
        if (db->base != half - base || db->seq != seq + 1U || compacted >= used) {
            rc = EKV_ECORRUPT;
            goto failed;
        }
        stage = "remount";
        (void)ekv_deinit(db);
        rc = ekv_init(db, cfg);
        if (rc != EKV_OK)
            goto failed;
        if (!db->mounted || db->base != half - base || db->seq != seq + 1U || db->used != compacted) {
            rc = EKV_ECORRUPT;
            goto failed;
        }
        stage = "verify";
        rc = check_gc_data(db, boot);
        if (rc != EKV_OK)
            goto failed;
        ++switches;
        (void)console_print("ekv gc: %u/%u %c->%c seq=%u used=%u->%u remount OK\r\n", switches,
                            GC_SWITCH_TARGET, base ? 'B' : 'A', db->base ? 'B' : 'A', (unsigned)db->seq,
                            (unsigned)used, (unsigned)compacted);
    }
    if (switches < GC_SWITCH_TARGET) {
        (void)console_print("ekv gc: FAIL write limit=%u switches=%u\r\n", writes, switches);
        return;
    }
    (void)console_print("ekv gc: PASS switches=%u writes=%u time=%u ms\r\n", switches, writes,
                        (unsigned)(system_uptime_ms() - start));
    return;

failed:
    (void)console_print("ekv gc: FAIL %s (%s) switches=%u writes=%u\r\n", stage, ekv_err_str(rc), switches, writes);
}

#endif /* EKV_GC_STRESS_ENABLE */

static void ekv_nor_test(enor_t *dev)
{
    ekv_nor_region region = {dev, BOARD_FLASH_TEST_OFFSET, BOARD_FLASH_TEST_SIZE};
    ekv_config cfg = {0};
    ekv_t db;
    uint32_t count = 0;
    size_t len = sizeof(count);
    const char *stage = "partition";
    ekv_err rc = ekv_backend_nor_init(&cfg.backend, &region);
    if (rc != EKV_OK)
        goto failed;
    stage = "mount";
    rc = ekv_init(&db, &cfg);
    if (rc != EKV_OK)
        goto failed;

    if (!db.mounted) {
        stage = "blank check";
        rc = check_blank(&cfg.backend);
        if (rc == EKV_ECORRUPT)
            goto occupied;
        if (rc != EKV_OK)
            goto failed;
        stage = "format";
        rc = ekv_format(&db);
        if (rc != EKV_OK)
            goto failed;
    } else {
        stage = "read counter";
        rc = ekv_get(&db, boot_key, &count, &len);
        if (rc == EKV_ENOENT || rc == EKV_EBUFSIZE || (rc == EKV_OK && len != sizeof(count)))
            goto occupied;
        if (rc != EKV_OK)
            goto failed;
    }

    stage = "write counter";
    ++count;
    rc = ekv_set(&db, boot_key, &count, sizeof(count));
    if (rc != EKV_OK)
        goto failed;
    (void)ekv_deinit(&db);

    stage = "remount";
    rc = ekv_init(&db, &cfg);
    if (rc != EKV_OK)
        goto failed;
    stage = "verify";
    uint32_t saved = 0;
    len = sizeof(saved);
    rc = ekv_get(&db, boot_key, &saved, &len);
    if (rc == EKV_OK && (len != sizeof(saved) || saved != count))
        rc = EKV_ECORRUPT;
    if (rc != EKV_OK)
        goto failed;
    (void)console_print("ekv nor: PASS boot=%u remount OK\r\n", (unsigned)saved);
#if EKV_GC_STRESS_ENABLE
    ekv_gc_test(&db, &cfg, saved);
#endif
    (void)ekv_deinit(&db);
    return;

occupied:
    (void)console_puts("ekv nor: skipped, unknown data in test partition");
    return;
failed:
    (void)console_print("ekv nor: %s failed (%s)\r\n", stage, ekv_err_str(rc));
}

static void ekv_test_thread_entry(ULONG arg)
{
    (void)arg;
    ekv_ram_test();

    enor_err rc = enor_port_init();
    if (rc != ENOR_OK) {
        (void)console_print("enor: open failed err=%d\r\n", (int)rc);
        return;
    }
    enor_t *dev = enor_port_get(0);
    enor_info info;
    if (enor_get_info(dev, &info) == ENOR_OK) {
        (void)console_print("enor: id=0x%x size=%u KiB test=0x%x\r\n", (unsigned)info.jedec_id,
                            (unsigned)(info.capacity / 1024U), BOARD_FLASH_TEST_OFFSET);
        ekv_nor_test(dev);
    }
}

static int ekv_test_start(void)
{
    if (tx_thread_create(&ekv_test_thread, "ekv_test", ekv_test_thread_entry, 0, ekv_test_stack,
                         sizeof(ekv_test_stack), 14, 14, TX_NO_TIME_SLICE, TX_AUTO_START) != TX_SUCCESS)
        return -1;
    return 0;
}

void tx_application_define(void *first_unused_memory)
{
    (void)first_unused_memory;
    (void)heap_port_init(app_heap, sizeof(app_heap));
    (void)console_open();

    (void)console_puts("GD32F503 ThreadX KV bring-up");
    (void)console_print("sysclk %u Hz\r\n", system_core_clock_hz());
    (void)console_print("build %s\r\n", system_build_time());

    if (ekv_test_start() != 0)
        (void)console_puts("ekv test start failed");
}
