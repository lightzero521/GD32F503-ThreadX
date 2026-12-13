#include "ekv_internal.h"

/* Packed RAM record: key length, little-endian value length, key bytes, value. */
ekv_err ekv_compact_find(const ekv_t *db, const char *key, ekv_value *v)
{
    size_t k = strlen(key);
    for (uint32_t pos = 0; pos < db->used;) {
        uint8_t h[3];
        if (db->used - pos < sizeof(h))
            return EKV_ECORRUPT;
        EKV_TRY(ekv_read(db, pos, h, sizeof(h)));
        pos += sizeof(h);
        uint16_t len = (uint16_t)(h[1] | (h[2] << 8));
        if (!h[0] || (uint32_t)h[0] + len > db->used - pos)
            return EKV_ECORRUPT;
        if (k == h[0]) {
            char name[EKV_KEY_MAX];
            EKV_TRY(ekv_read(db, pos, name, k));
            if (!memcmp(name, key, k)) {
                *v = (ekv_value){pos + h[0], len};
                return EKV_OK;
            }
        }
        pos += h[0] + len;
    }
    return EKV_ENOENT;
}

ekv_err ekv_compact_change(ekv_t *db, const char *key, const void *val, uint16_t len, bool del)
{
    uint8_t k = (uint8_t)strlen(key);
    uint32_t prefix = 3U + k;
    ekv_value old;
    ekv_err rc = ekv_compact_find(db, key, &old);
    if (rc != EKV_OK && (rc != EKV_ENOENT || del))
        return rc;

    uint32_t start = rc == EKV_OK ? old.off - prefix : db->used;
    uint32_t end = rc == EKV_OK ? old.off + old.len : db->used;
    uint32_t size = del ? 0 : prefix + len;
    if (size > db->cfg.backend.size - db->used + (end - start))
        return EKV_ENOSPC;

    if (size != end - start) {
        EKV_TRY(ekv_move(db, start + size, end, db->used - end));
        if (!del) {
            uint8_t h[3] = {k, (uint8_t)len, (uint8_t)(len >> 8)};
            EKV_TRY(ekv_write(db, start, h, sizeof(h)));
            EKV_TRY(ekv_write(db, start + 3, key, k));
        }
    }
    if (len)
        EKV_TRY(ekv_write(db, start + prefix, val, len));
    db->used = db->used - (end - start) + size;
    return EKV_OK;
}
