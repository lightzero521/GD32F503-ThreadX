#include "ekv_internal.h"

static void lock(const ekv_t *db)
{
    if (db->cfg.lock)
        db->cfg.lock(db->cfg.lock_ctx);
}

static void unlock(const ekv_t *db)
{
    if (db->cfg.unlock)
        db->cfg.unlock(db->cfg.lock_ctx);
}

static bool valid_key(const char *key)
{
    if (!key || !*key)
        return false;
    for (size_t i = 1; i < EKV_KEY_MAX; ++i)
        if (!key[i])
            return true;
    return false;
}

/* Chunked memmove for compact records and bank migration. */
ekv_err ekv_move(const ekv_t *db, uint32_t dst, uint32_t src, uint32_t n)
{
    uint8_t buf[32];
    for (uint32_t done = 0; done < n;) {
        uint32_t part = n - done < sizeof(buf) ? n - done : sizeof(buf);
        uint32_t pos = dst > src && dst - src < n ? n - done - part : done;
        EKV_TRY(ekv_read(db, src + pos, buf, part));
        EKV_TRY(ekv_write(db, dst + pos, buf, part));
        done += part;
    }
    return EKV_OK;
}

ekv_err ekv_init(ekv_t *db, const ekv_config *cfg)
{
    if (!db || !cfg || (cfg->lock == NULL) != (cfg->unlock == NULL))
        return EKV_EINVAL;
    const ekv_backend *b = &cfg->backend;
    size_t max = cfg->max_value_len ? cfg->max_value_len : EKV_VALUE_MAX_DEFAULT;
    if (!b->read || !b->write || !b->size || !max || max > UINT16_MAX)
        return EKV_EINVAL;
    if (b->erase) {
        uint32_t half = b->size / 2U;
        if (b->size % 2U || half < 32U || half % 4U || !b->erase_size || half % b->erase_size || !b->write_size ||
            4U % b->write_size || b->erase_size % b->write_size)
            return EKV_EINVAL;
    } else if (b->erase_size != 1 || b->write_size != 1 || b->size < 4) {
        return EKV_EINVAL;
    }

    *db = (ekv_t){.cfg = *cfg};
    db->cfg.max_value_len = max;
    if (!db->cfg.backend.erase) {
        db->mounted = 1;
        return EKV_OK;
    }
    lock(db);
    ekv_err rc = ekv_log_mount(db);
    unlock(db);
    return rc;
}

ekv_err ekv_deinit(ekv_t *db)
{
    if (!db)
        return EKV_EINVAL;
    *db = (ekv_t){0};
    return EKV_OK;
}

ekv_err ekv_format(ekv_t *db)
{
    if (!db || !db->cfg.backend.read)
        return EKV_EINVAL;
    lock(db);
    ekv_err rc = EKV_OK;
    if (db->cfg.backend.erase)
        rc = ekv_log_format(db);
    else
        db->used = 0;
    unlock(db);
    return rc;
}

static ekv_err change(ekv_t *db, const char *key, const void *val, size_t len, bool del)
{
    if (!db || !db->cfg.backend.read || !valid_key(key) || (len && !val) || len > db->cfg.max_value_len)
        return EKV_EINVAL;
    lock(db);
    ekv_err rc = EKV_ECORRUPT;
    if (db->mounted) {
        rc = db->cfg.backend.erase ? ekv_log_change(db, key, val, (uint16_t)len, del)
                                   : ekv_compact_change(db, key, val, (uint16_t)len, del);
    }
    unlock(db);
    return rc;
}

ekv_err ekv_set(ekv_t *db, const char *key, const void *val, size_t len)
{
    return change(db, key, val, len, false);
}

ekv_err ekv_del(ekv_t *db, const char *key)
{
    return change(db, key, NULL, 0, true);
}

ekv_err ekv_get(ekv_t *db, const char *key, void *val, size_t *len_io)
{
    if (!db || !db->cfg.backend.read || !valid_key(key) || !len_io)
        return EKV_EINVAL;
    lock(db);
    ekv_value v;
    ekv_err rc = EKV_ECORRUPT;
    if (db->mounted)
        rc = db->cfg.backend.erase ? ekv_log_find(db, key, &v) : ekv_compact_find(db, key, &v);
    if (rc == EKV_OK) {
        if (val && *len_io < v.len)
            rc = EKV_EBUFSIZE;
        else if (val && v.len)
            rc = ekv_read(db, v.off, val, v.len);
        *len_io = v.len;
    }
    unlock(db);
    return rc;
}
