#include "ekv_internal.h"

/*
 * Little-endian, 4-byte aligned. A zero seal is programmed last.
 * Bank:   magic | generation | header CRC32 | seal
 * Record: key_len:u8 | deleted:u8 | value_len:u16 | CRC32 | seal | key | value | ff padding
 * The seal has a fixed offset so a torn length is never used to locate it.
 */
#define BANK_MAGIC 0x32564b45U /* EKV2 */
#define BANK_HDR 16U
#define REC_HDR 12U

typedef struct {
    uint32_t pos;
    uint32_t next;
    ekv_value value;
    bool deleted;
    char key[EKV_KEY_MAX];
} record;

static uint32_t get32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t x)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(x >> (8U * i));
}

static uint32_t crc32(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p = data;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
    }
    return ~crc;
}

static uint32_t rec_size(uint8_t k, uint16_t len)
{
    return (REC_HDR + k + len + 3U) & ~3U;
}

/* Scan only within the supplied bank. ENOENT marks an uncommitted tail. */
static ekv_err read_record(const ekv_t *db, uint32_t pos, uint32_t end, record *r, bool verify)
{
    uint8_t h[REC_HDR];
    if (end - pos < REC_HDR)
        return EKV_ECORRUPT;
    EKV_TRY(ekv_read(db, pos, h, sizeof(h)));
    if (get32(h + 8) != 0)
        return EKV_ENOENT;
    uint8_t k = h[0];
    uint16_t len = (uint16_t)(h[2] | (h[3] << 8));
    uint32_t size = rec_size(k, len);
    if (!k || (size_t)k + 1U > sizeof(r->key) || h[1] > 1 || (h[1] && len) || size > end - pos)
        return EKV_ECORRUPT;
    r->pos = pos;
    r->next = pos + size;
    r->deleted = h[1] != 0;
    r->value = (ekv_value){pos + REC_HDR + k, len};
    EKV_TRY(ekv_read(db, pos + REC_HDR, r->key, k));
    r->key[k] = 0;
    if (verify) {
        uint32_t crc = crc32(crc32(0, h, 4), r->key, k);
        uint8_t buf[32];
        for (uint32_t i = 0; i < len;) {
            uint32_t n = len - i < sizeof(buf) ? len - i : sizeof(buf);
            EKV_TRY(ekv_read(db, r->value.off + i, buf, n));
            crc = crc32(crc, buf, n);
            i += n;
        }
        if (crc != get32(h + 4))
            return EKV_ECORRUPT;
    }
    return EKV_OK;
}

ekv_err ekv_log_mount(ekv_t *db)
{
    uint32_t half = db->cfg.backend.size / 2U;
    bool found = false;
    for (unsigned i = 0; i < 2; ++i) {
        uint8_t h[BANK_HDR];
        EKV_TRY(ekv_read(db, i * half, h, sizeof(h)));
        if (get32(h) != BANK_MAGIC || get32(h + 12) != 0 || get32(h + 8) != crc32(0, h, 8))
            continue;
        uint32_t seq = get32(h + 4);
        if (!found || seq - db->seq < 0x80000000U) {
            db->base = i * half;
            db->seq = seq;
            found = true;
        }
    }
    if (!found)
        return EKV_OK;

    db->used = BANK_HDR;
    while (half - db->used >= REC_HDR) {
        uint32_t pos = db->base + db->used;
        record r;
        ekv_err rc = read_record(db, pos, db->base + half, &r, true);
        if (rc == EKV_ENOENT) {
            /* The first word is always programmed before any other data. */
            uint8_t first[4];
            EKV_TRY(ekv_read(db, pos, first, 4));
            db->dirty = get32(first) != UINT32_MAX;
            break;
        }
        if (rc != EKV_OK)
            return rc;
        db->used = r.next - db->base;
    }
    db->mounted = 1;
    return EKV_OK;
}

/* Scan forward. A later tombstone also supersedes an earlier record. */
static ekv_err lookup(const ekv_t *db, uint32_t pos, const char *key, record *last)
{
    uint32_t end = db->base + db->used;
    ekv_err result = EKV_ENOENT;
    while (pos < end) {
        record r;
        ekv_err rc = read_record(db, pos, end, &r, false);
        if (rc != EKV_OK)
            return rc == EKV_ENOENT ? EKV_ECORRUPT : rc;
        if (!strcmp(key, r.key)) {
            if (!last)
                return EKV_OK;
            *last = r;
            result = EKV_OK;
        }
        pos = r.next;
    }
    return result;
}

ekv_err ekv_log_find(const ekv_t *db, const char *key, ekv_value *v)
{
    record r;
    EKV_TRY(lookup(db, db->base + BANK_HDR, key, &r));
    EKV_TRY(read_record(db, r.pos, db->base + db->used, &r, true));
    if (r.deleted)
        return EKV_ENOENT;
    *v = r.value;
    return EKV_OK;
}

static ekv_err append(const ekv_t *db, uint32_t pos, const char *key, const void *val, uint16_t len, bool del)
{
    uint8_t k = (uint8_t)strlen(key);
    uint8_t meta[4] = {k, del, (uint8_t)len, (uint8_t)(len >> 8)};
    uint32_t crc = crc32(0, meta, sizeof(meta));
    crc = crc32(crc, key, k);
    crc = crc32(crc, val, len);
    EKV_TRY(ekv_write(db, pos, meta, 4));

    /* Stream key and value as one aligned payload, even on word-programmed flash. */
    uint32_t total = (uint32_t)k + len;
    for (uint32_t i = 0; i < total;) {
        uint8_t buf[32];
        uint32_t n = total - i < sizeof(buf) ? total - i : sizeof(buf);
        for (uint32_t j = 0; j < n; ++j)
            buf[j] = i + j < k ? (uint8_t)key[i + j] : ((const uint8_t *)val)[i + j - k];
        uint32_t aligned = (n + 3U) & ~3U;
        memset(buf + n, 0xff, aligned - n);
        EKV_TRY(ekv_write(db, pos + REC_HDR + i, buf, aligned));
        i += n;
    }
    put32(meta, crc);
    EKV_TRY(ekv_write(db, pos + 4, meta, 4));
    const uint32_t seal = 0;
    return ekv_write(db, pos + 8, &seal, 4);
}

/* No RAM index. During collection, keep only the last live copy of each key.
 * The pending mutation replaces its old key directly, even in a full bank. */
static ekv_err rebuild(ekv_t *db, const char *key, const void *val, uint16_t len, bool del)
{
    const ekv_backend *b = &db->cfg.backend;
    uint32_t half = b->size / 2U;
    uint32_t dst = half - db->base;
    uint32_t used = BANK_HDR;
    uint32_t extra = key && !del ? rec_size((uint8_t)strlen(key), len) : 0;
    if (extra > half - used)
        return EKV_ENOSPC;
    if (b->erase(b->ctx, dst, half))
        return EKV_EIO;

    if (key) {
        uint32_t end = db->base + db->used;
        for (uint32_t pos = db->base + BANK_HDR; pos < end;) {
            record r;
            EKV_TRY(read_record(db, pos, end, &r, true));
            pos = r.next;
            if (r.deleted || !strcmp(r.key, key))
                continue;
            ekv_err rc = lookup(db, pos, r.key, NULL);
            if (rc == EKV_OK)
                continue;
            if (rc != EKV_ENOENT)
                return rc;
            uint32_t size = r.next - r.pos;
            if (size > half - used - extra)
                return EKV_ENOSPC;
            EKV_TRY(ekv_move(db, dst + used, r.pos, size));
            used += size;
        }
        if (!del) {
            EKV_TRY(append(db, dst + used, key, val, len, false));
            used += extra;
        }
    }

    /* Check the new image before publishing it. Never invalidate the old bank. */
    for (uint32_t pos = dst + BANK_HDR; pos < dst + used;) {
        record r;
        EKV_TRY(read_record(db, pos, dst + used, &r, true));
        pos = r.next;
    }
    uint8_t h[12];
    put32(h, BANK_MAGIC);
    put32(h + 4, db->seq + 1U);
    put32(h + 8, crc32(0, h, 8));
    EKV_TRY(ekv_write(db, dst, h, sizeof(h)));
    const uint32_t seal = 0;
    db->mounted = 0; /* On an ambiguous seal failure, require a fresh mount. */
    EKV_TRY(ekv_write(db, dst + 12, &seal, 4));
    db->base = dst;
    db->seq++;
    db->used = used;
    db->dirty = 0;
    db->mounted = 1;
    return EKV_OK;
}

ekv_err ekv_log_format(ekv_t *db)
{
    return rebuild(db, NULL, NULL, 0, false);
}

ekv_err ekv_log_change(ekv_t *db, const char *key, const void *val, uint16_t len, bool del)
{
    ekv_value old;
    ekv_err rc = ekv_log_find(db, key, &old);
    if (rc != EKV_OK && (rc != EKV_ENOENT || del))
        return rc;
    if (!del && rc == EKV_OK && old.len == len) {
        uint8_t buf[32];
        uint32_t i = 0;
        while (i < len) {
            uint32_t n = len - i < sizeof(buf) ? len - i : sizeof(buf);
            EKV_TRY(ekv_read(db, old.off + i, buf, n));
            if (memcmp(buf, (const uint8_t *)val + i, n))
                break;
            i += n;
        }
        if (i == len)
            return EKV_OK;
    }

    uint32_t size = rec_size((uint8_t)strlen(key), len);
    if (db->dirty || size > db->cfg.backend.size / 2U - db->used)
        return rebuild(db, key, val, len, del);
    rc = append(db, db->base + db->used, key, val, len, del);
    if (rc == EKV_OK)
        db->used += size;
    else
        db->mounted = 0;
    return rc;
}
