// Compact region-bucketed + resident + equipped-gear prewarm index (cache/save_prewarm_idx.bin).
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "pack_crc32c.h"
#include "save_prewarm_idx.h"

#if defined(__ANDROID__) && !defined(LARECOMP_STANDALONE_TEST)
#include "../../rt.h"
#define SPW_LOG(...) LOG(__VA_ARGS__)
#else
#define SPW_LOG(...) ((void)0)
#endif

static uint32_t spw_bucket_cap(uint8_t kind) {
    switch (kind) {
    case SPW_BKT_RESIDENT:      return SPW_IDX_RESIDENT_CAP;
    case SPW_BKT_REGION:        return SPW_IDX_REGION_CAP;
    case SPW_BKT_INTERIOR:      return SPW_IDX_INTERIOR_CAP;
    case SPW_BKT_INTERIOR_CORE: return SPW_IDX_RESIDENT_CAP;
    case SPW_BKT_GEAR:          return SPW_IDX_GEAR_CAP;
    default:                    return 256u;
    }
}

static bool spw_bucket_contains(const SpwMemBucket *b, uint64_t h) {
    for (uint32_t i = 0; i < b->count; i++) {
        if (b->hashes[i] == h) return true;
    }
    return false;
}

static int spw_find_bucket_locked(const SavePrewarmIdx *idx, uint8_t kind, uint64_t key) {
    for (uint32_t i = 0; i < idx->bucket_count; i++) {
        if (idx->buckets[i].kind == kind && idx->buckets[i].bucket_key == key) return (int)i;
    }
    return -1;
}

/* Evicts the oldest non-resident, non-interior-core bucket (optionally excluding exclude_bi and empty buckets). */
static int spw_evict_lru_bucket_locked(SavePrewarmIdx *idx, int exclude_bi, bool require_non_empty) {
    int victim = -1;
    uint32_t best_seq = 0;
    for (uint32_t i = 0; i < idx->bucket_count; i++) {
        if ((int)i == exclude_bi) continue;
        if (idx->buckets[i].kind == SPW_BKT_RESIDENT || idx->buckets[i].kind == SPW_BKT_INTERIOR_CORE) continue;
        if (require_non_empty && idx->buckets[i].count == 0) continue;
        if (victim < 0 || idx->buckets[i].last_used_seq < best_seq) {
            best_seq = idx->buckets[i].last_used_seq;
            victim = (int)i;
        }
    }
    if (victim < 0) return -1;
    idx->total_entries -= idx->buckets[victim].count;
    free(idx->buckets[victim].hashes);
    idx->buckets[victim].hashes = NULL;
    idx->buckets[victim].count = 0;
    idx->buckets[victim].cap = 0;
    atomic_store_explicit(&idx->dirty, true, memory_order_release);
    idx->dirty_gen++;
    return victim;
}

static int spw_get_or_create_bucket_locked(SavePrewarmIdx *idx, uint8_t kind, uint8_t map_type, uint64_t key) {
    int bi = spw_find_bucket_locked(idx, kind, key);
    if (bi >= 0) {
        idx->buckets[bi].last_used_seq = ++idx->seq_counter;
        return bi;
    }
    if (idx->bucket_count < SPW_IDX_MAX_BUCKETS) {
        bi = (int)(idx->bucket_count++);
        memset(&idx->buckets[bi], 0, sizeof idx->buckets[bi]);
        idx->buckets[bi].kind = kind;
        idx->buckets[bi].map_type = map_type;
        idx->buckets[bi].bucket_key = key;
        idx->buckets[bi].last_used_seq = ++idx->seq_counter;
        return bi;
    }
    /* LRU evict oldest non-resident bucket. */
    int victim = spw_evict_lru_bucket_locked(idx, -1, false);
    if (victim < 0) return -1;
    memset(&idx->buckets[victim], 0, sizeof idx->buckets[victim]);
    idx->buckets[victim].kind = kind;
    idx->buckets[victim].map_type = map_type;
    idx->buckets[victim].bucket_key = key;
    idx->buckets[victim].last_used_seq = ++idx->seq_counter;
    return victim;
}

static bool spw_bucket_add_locked(SavePrewarmIdx *idx, int bi, uint64_t h) {
    if (bi < 0 || !h) return false;
    SpwMemBucket *b = &idx->buckets[bi];
    if (spw_bucket_contains(b, h)) return false;
    uint32_t bcap = spw_bucket_cap(b->kind);
    if (b->count >= bcap) return false;
    /* Reclaim space from oldest non-resident populated bucket if total_entries hit SPW_IDX_MAX_ENTRIES. */
    while (idx->total_entries >= SPW_IDX_MAX_ENTRIES) {
        if (spw_evict_lru_bucket_locked(idx, bi, true) < 0) return false;
    }
    if (b->count >= b->cap) {
        uint32_t nc = b->cap ? b->cap * 2u : 64u;
        if (nc > bcap) nc = bcap;
        uint64_t *nh = (uint64_t *)realloc(b->hashes, (size_t)nc * sizeof *nh);
        if (!nh) return false;
        b->hashes = nh;
        b->cap = nc;
    }
    b->hashes[b->count++] = h;
    b->last_used_seq = ++idx->seq_counter;
    idx->total_entries++;
    atomic_store_explicit(&idx->dirty, true, memory_order_release);
    idx->dirty_gen++;
    return true;
}

static bool spw_seen_grow_locked(SavePrewarmIdx *idx, size_t min_cap) {
    size_t nc = idx->seen_cap ? idx->seen_cap * 2u : 2048u;
    while (nc < min_cap) nc *= 2u;
    SpwSeenEntry *ns = (SpwSeenEntry *)calloc(nc, sizeof *ns);
    if (!ns) return false;
    size_t mask = nc - 1u;
    for (size_t i = 0; i < idx->seen_cap; i++) {
        if (!idx->seen[i].rec_hash) continue;
        size_t pos = (size_t)(idx->seen[i].rec_hash & mask);
        while (ns[pos].rec_hash) pos = (pos + 1u) & mask;
        ns[pos] = idx->seen[i];
    }
    free(idx->seen);
    idx->seen = ns;
    idx->seen_cap = nc;
    return true;
}

static SpwSeenEntry *spw_seen_upsert_locked(SavePrewarmIdx *idx, uint64_t h, uint64_t rkey, uint8_t mtype,
                                            bool *out_is_new) {
    *out_is_new = false;
    if (!idx->seen_cap || (idx->seen_count + 1u) * 10u >= idx->seen_cap * 6u) {
        if (!spw_seen_grow_locked(idx, idx->seen_cap ? idx->seen_cap * 2u : 2048u)) return NULL;
    }
    size_t mask = idx->seen_cap - 1u;
    size_t pos = (size_t)(h & mask);
    for (size_t probe = 0; probe < idx->seen_cap; probe++) {
        if (!idx->seen[pos].rec_hash) {
            idx->seen[pos].rec_hash = h;
            idx->seen[pos].first_region_key = rkey;
            idx->seen[pos].first_map_type = mtype;
            idx->seen[pos].promoted = 0u;
            idx->seen_count++;
            *out_is_new = true;
            return &idx->seen[pos];
        }
        if (idx->seen[pos].rec_hash == h) return &idx->seen[pos];
        pos = (pos + 1u) & mask;
    }
    return NULL;
}

void save_prewarm_idx_init_static(SavePrewarmIdx *idx) {
    if (!idx || idx->locks_inited) return;
    memset(idx, 0, sizeof *idx);
    pthread_mutex_init(&idx->lock, NULL);
    pthread_mutex_init(&idx->save_lock, NULL);
    idx->locks_inited = true;
}

static bool spw_idx_open_common(SavePrewarmIdx *idx, const char *path, int32_t game_version,
                                uint32_t baked_size, uint32_t driver_epoch) {
    if (!idx || !idx->locks_inited || !path || !*path || !baked_size) return false;
    if (strlen(path) >= sizeof idx->path) return false;

    pthread_mutex_lock(&idx->save_lock);
    pthread_mutex_lock(&idx->lock);
    /* Clear any prior contents if reopening a static instance. */
    for (uint32_t i = 0; i < idx->bucket_count; i++) free(idx->buckets[i].hashes);
    memset(idx->buckets, 0, sizeof idx->buckets);
    free(idx->seen);
    idx->seen = NULL;
    idx->seen_cap = idx->seen_count = 0;
    idx->bucket_count = idx->total_entries = 0;
    idx->seq_counter = 0;
    idx->dirty_gen = 0;
    atomic_store_explicit(&idx->dirty, false, memory_order_release);
    atomic_store_explicit(&idx->open_ok, false, memory_order_release);

    snprintf(idx->path, sizeof idx->path, "%s", path);
    idx->game_version = game_version;
    idx->baked_size = baked_size;
    idx->driver_epoch = driver_epoch;

    FILE *f = fopen(path, "rb");
    if (f) {
        SpwIdxHdr hdr;
        bool ok = fread(&hdr, sizeof hdr, 1, f) == 1 &&
                  memcmp(hdr.magic, SPW_IDX_MAGIC, 8) == 0 &&
                  hdr.version == SPW_IDX_VERSION &&
                  hdr.bucket_count <= SPW_IDX_MAX_BUCKETS &&
                  hdr.entry_count <= SPW_IDX_MAX_ENTRIES &&
                  hdr.game_version == game_version &&
                  hdr.baked_size == baked_size &&
                  vk_pack_crc32c(&hdr, offsetof(SpwIdxHdr, header_crc)) == hdr.header_crc;
        if (ok && hdr.bucket_count > 0) {
            size_t b_bytes = (size_t)hdr.bucket_count * sizeof(SpwDiskBucket);
            size_t e_bytes = (size_t)hdr.entry_count * sizeof(uint64_t);
            size_t pay_sz = b_bytes + e_bytes;
            uint8_t *buf = (uint8_t *)malloc(pay_sz);
            if (buf && fread(buf, 1, pay_sz, f) == pay_sz &&
                vk_pack_crc32c(buf, pay_sz) == hdr.payload_crc) {
                const SpwDiskBucket *db = (const SpwDiskBucket *)buf;
                const uint64_t *de = (const uint64_t *)(buf + b_bytes);
                idx->seq_counter = hdr.seq_counter;
                for (uint32_t i = 0; i < hdr.bucket_count && idx->bucket_count < SPW_IDX_MAX_BUCKETS; i++) {
                    if (db[i].kind > SPW_BKT_INTERIOR_CORE) continue;
                    if (spw_find_bucket_locked(idx, db[i].kind, db[i].bucket_key) >= 0) continue;
                    if (db[i].entry_off > hdr.entry_count || db[i].entry_cnt > hdr.entry_count - db[i].entry_off)
                        continue;
                    uint32_t cap = spw_bucket_cap(db[i].kind);
                    uint32_t raw_cnt = db[i].entry_cnt < cap ? db[i].entry_cnt : cap;
                    if (!raw_cnt) continue;
                    /* Filter out any corrupt rec_hash == 0 entries before allocating/inserting. */
                    uint32_t valid_cnt = 0;
                    for (uint32_t j = 0; j < raw_cnt; j++) {
                        if (de[db[i].entry_off + j] != 0ull) valid_cnt++;
                    }
                    if (!valid_cnt || idx->total_entries + valid_cnt > SPW_IDX_MAX_ENTRIES) continue;
                    uint64_t *hashes = (uint64_t *)malloc((size_t)valid_cnt * sizeof(uint64_t));
                    if (!hashes) break;
                    uint32_t dst = 0;
                    for (uint32_t j = 0; j < raw_cnt; j++) {
                        uint64_t h = de[db[i].entry_off + j];
                        if (h) hashes[dst++] = h;
                    }
                    SpwMemBucket *mb = &idx->buckets[idx->bucket_count];
                    mb->kind = db[i].kind;
                    mb->map_type = db[i].map_type;
                    mb->flags = db[i].flags;
                    mb->last_used_seq = db[i].last_used_seq;
                    mb->bucket_key = db[i].bucket_key;
                    mb->hashes = hashes;
                    mb->count = valid_cnt;
                    mb->cap = valid_cnt;
                    idx->bucket_count++;
                    idx->total_entries += valid_cnt;
                    /* Seed cross-region seen table from REGION/INTERIOR buckets for future resident promotion. */
                    if (mb->kind == SPW_BKT_REGION || mb->kind == SPW_BKT_INTERIOR) {
                        for (uint32_t j = 0; j < valid_cnt; j++) {
                            if (!mb->hashes[j]) continue;
                            bool is_new = false;
                            (void)spw_seen_upsert_locked(idx, mb->hashes[j], mb->bucket_key, mb->map_type, &is_new);
                        }
                    }
                }
            }
            free(buf);
        }
        fclose(f);
    }

    atomic_store_explicit(&idx->open_ok, true, memory_order_release);
    uint32_t nb = idx->bucket_count, ne = idx->total_entries;
    pthread_mutex_unlock(&idx->lock);
    pthread_mutex_unlock(&idx->save_lock);
    SPW_LOG("[save-prewarm-idx] opened %s: %u buckets, %u entries (epoch=0x%08x)\n",
            path, nb, ne, driver_epoch);
    return true;
}

bool save_prewarm_idx_open(SavePrewarmIdx *idx, const char *path, int32_t game_version,
                           uint32_t baked_size, uint32_t driver_epoch) {
    if (!idx || !path || !*path || !baked_size || strlen(path) >= sizeof idx->path) return false;
    memset(idx, 0, sizeof *idx);
    pthread_mutex_init(&idx->lock, NULL);
    pthread_mutex_init(&idx->save_lock, NULL);
    idx->locks_inited = true;
    return spw_idx_open_common(idx, path, game_version, baked_size, driver_epoch);
}

bool save_prewarm_idx_open_static(SavePrewarmIdx *idx, const char *path, int32_t game_version,
                                  uint32_t baked_size, uint32_t driver_epoch) {
    if (!idx || !idx->locks_inited) return false;
    return spw_idx_open_common(idx, path, game_version, baked_size, driver_epoch);
}

bool save_prewarm_idx_is_dirty(const SavePrewarmIdx *idx) {
    return idx && atomic_load_explicit(&idx->dirty, memory_order_acquire);
}

void save_prewarm_idx_reset(SavePrewarmIdx *idx) {
    if (!idx || !idx->locks_inited) return;
    if (atomic_load_explicit(&idx->open_ok, memory_order_acquire) &&
        atomic_load_explicit(&idx->dirty, memory_order_acquire)) {
        (void)save_prewarm_idx_save(idx);
    }
    pthread_mutex_lock(&idx->save_lock);
    pthread_mutex_lock(&idx->lock);
    atomic_store_explicit(&idx->open_ok, false, memory_order_release);
    atomic_store_explicit(&idx->dirty, false, memory_order_release);
    for (uint32_t i = 0; i < idx->bucket_count; i++) free(idx->buckets[i].hashes);
    memset(idx->buckets, 0, sizeof idx->buckets);
    free(idx->seen);
    idx->seen = NULL;
    idx->seen_cap = idx->seen_count = 0;
    idx->bucket_count = idx->total_entries = 0;
    idx->seq_counter = 0;
    idx->dirty_gen = 0;
    pthread_mutex_unlock(&idx->lock);
    pthread_mutex_unlock(&idx->save_lock);
}

void save_prewarm_idx_close(SavePrewarmIdx *idx) {
    if (!idx || !idx->locks_inited) return;
    save_prewarm_idx_reset(idx);
    idx->locks_inited = false;
    pthread_mutex_destroy(&idx->save_lock);
    pthread_mutex_destroy(&idx->lock);
}

bool save_prewarm_idx_save(SavePrewarmIdx *idx) {
    if (!idx || !idx->locks_inited || !atomic_load_explicit(&idx->open_ok, memory_order_acquire)) return false;

    pthread_mutex_lock(&idx->save_lock);
    pthread_mutex_lock(&idx->lock);
    if (!atomic_load_explicit(&idx->open_ok, memory_order_acquire)) {
        pthread_mutex_unlock(&idx->lock);
        pthread_mutex_unlock(&idx->save_lock);
        return false;
    }
    if (!atomic_load_explicit(&idx->dirty, memory_order_acquire)) {
        pthread_mutex_unlock(&idx->lock);
        pthread_mutex_unlock(&idx->save_lock);
        return true;
    }
    uint32_t nb = idx->bucket_count;
    uint32_t ne = idx->total_entries;
    uint64_t snap_gen = idx->dirty_gen;
    size_t b_bytes = (size_t)nb * sizeof(SpwDiskBucket);
    size_t e_bytes = (size_t)ne * sizeof(uint64_t);
    size_t pay_sz = b_bytes + e_bytes;
    uint8_t *buf = pay_sz ? (uint8_t *)malloc(pay_sz) : NULL;
    if (pay_sz && !buf) {
        pthread_mutex_unlock(&idx->lock);
        pthread_mutex_unlock(&idx->save_lock);
        return false;
    }
    SpwDiskBucket *db = (SpwDiskBucket *)buf;
    uint64_t *de = (uint64_t *)(buf + b_bytes);
    uint32_t off = 0;
    for (uint32_t i = 0; i < nb; i++) {
        const SpwMemBucket *mb = &idx->buckets[i];
        db[i].kind = mb->kind;
        db[i].map_type = mb->map_type;
        db[i].flags = mb->flags;
        db[i].last_used_seq = mb->last_used_seq;
        db[i].bucket_key = mb->bucket_key;
        db[i].entry_off = off;
        db[i].entry_cnt = mb->count;
        if (mb->count) {
            memcpy(de + off, mb->hashes, (size_t)mb->count * sizeof(uint64_t));
            off += mb->count;
        }
    }
    SpwIdxHdr hdr;
    memset(&hdr, 0, sizeof hdr);
    memcpy(hdr.magic, SPW_IDX_MAGIC, 8);
    hdr.version = SPW_IDX_VERSION;
    hdr.bucket_count = nb;
    hdr.entry_count = off;
    hdr.game_version = idx->game_version;
    hdr.baked_size = idx->baked_size;
    hdr.driver_epoch = idx->driver_epoch;
    hdr.seq_counter = idx->seq_counter;
    hdr.payload_crc = pay_sz ? vk_pack_crc32c(buf, pay_sz) : 0u;
    hdr.header_crc = vk_pack_crc32c(&hdr, offsetof(SpwIdxHdr, header_crc));
    char path_copy[1024];
    snprintf(path_copy, sizeof path_copy, "%s", idx->path);
    pthread_mutex_unlock(&idx->lock);

    static _Atomic uint64_t s_seq;
    uint64_t seq = atomic_fetch_add_explicit(&s_seq, 1, memory_order_relaxed);
    char tmp[1088];
    if (snprintf(tmp, sizeof tmp, "%s.tmp.%llu", path_copy, (unsigned long long)seq) >= (int)sizeof tmp) {
        free(buf);
        pthread_mutex_unlock(&idx->save_lock);
        return false;
    }

    int fd = open(tmp, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        free(buf);
        pthread_mutex_unlock(&idx->save_lock);
        return false;
    }
    bool ok = true;
    const uint8_t *parts[2] = {(const uint8_t *)&hdr, buf};
    size_t lens[2] = {sizeof hdr, pay_sz};
    for (int pi = 0; pi < 2 && ok; pi++) {
        size_t rem = lens[pi];
        const uint8_t *p = parts[pi];
        while (rem) {
            ssize_t w = write(fd, p, rem);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) { ok = false; break; }
            p += (size_t)w;
            rem -= (size_t)w;
        }
    }
    if (ok && fsync(fd) != 0) ok = false;
    if (close(fd) != 0) ok = false;
    free(buf);

    if (!ok || rename(tmp, path_copy) != 0) {
        unlink(tmp);
        pthread_mutex_unlock(&idx->save_lock);
        return false;
    }

    pthread_mutex_lock(&idx->lock);
    if (idx->dirty_gen == snap_gen) atomic_store_explicit(&idx->dirty, false, memory_order_release);
    pthread_mutex_unlock(&idx->lock);
    pthread_mutex_unlock(&idx->save_lock);
    SPW_LOG("[save-prewarm-idx] saved %u buckets / %u entries to %s (%.1f KiB)\n",
            nb, off, path_copy, (sizeof hdr + pay_sz) / 1024.0);
    return true;
}

bool save_prewarm_idx_record(SavePrewarmIdx *idx, const SavePrewarmCtx *ctx, uint64_t rec_hash,
                             bool is_resident_hint) {
    if (!idx || !rec_hash || !atomic_load_explicit(&idx->open_ok, memory_order_acquire)) return false;
    pthread_mutex_lock(&idx->lock);
    bool added = false;

    if (is_resident_hint || !ctx || !ctx->valid) {
        int rbi = spw_get_or_create_bucket_locked(idx, SPW_BKT_RESIDENT, 0, 0);
        if (spw_bucket_add_locked(idx, rbi, rec_hash)) added = true;
        pthread_mutex_unlock(&idx->lock);
        return added;
    }

    uint8_t bkind = (ctx->map_type == SAVE_MAP_MAINFIELD) ? SPW_BKT_REGION : SPW_BKT_INTERIOR;
    int bi = spw_get_or_create_bucket_locked(idx, bkind, ctx->map_type, ctx->region_key);
    if (spw_bucket_add_locked(idx, bi, rec_hash)) added = true;

    /* Promote pipelines seen across >= 2 distinct regions into RESIDENT (or INTERIOR_CORE for 2 shrines). */
    bool is_new = false;
    SpwSeenEntry *se = spw_seen_upsert_locked(idx, rec_hash, ctx->region_key, ctx->map_type, &is_new);
    if (se && !is_new && !se->promoted && se->first_region_key != ctx->region_key) {
        se->promoted = 1u;
        if (ctx->map_type != SAVE_MAP_MAINFIELD && se->first_map_type == ctx->map_type) {
            int ic = spw_get_or_create_bucket_locked(idx, SPW_BKT_INTERIOR_CORE, ctx->map_type,
                                                     (uint64_t)ctx->map_type);
            if (spw_bucket_add_locked(idx, ic, rec_hash)) added = true;
        } else {
            int rb = spw_get_or_create_bucket_locked(idx, SPW_BKT_RESIDENT, 0, 0);
            if (spw_bucket_add_locked(idx, rb, rec_hash)) added = true;
        }
    }

    /* Associate non-resident-promoted pipelines with equipped gear buckets (bounded to SPW_IDX_GEAR_CAP). */
    if (!se || !se->promoted) {
        for (uint8_t g = 0; g < ctx->n_gear && g < SAVE_CTX_MAX_GEAR; g++) {
            int gbi = spw_get_or_create_bucket_locked(idx, SPW_BKT_GEAR, 0, (uint64_t)ctx->gear_hashes[g]);
            if (spw_bucket_add_locked(idx, gbi, rec_hash)) added = true;
        }
    }

    pthread_mutex_unlock(&idx->lock);
    return added;
}

typedef struct {
    uint64_t *keys;
    size_t    cap;
} SpwDedup;

static bool spw_dedup_insert(SpwDedup *d, uint64_t h) {
    if (!h || !d->keys || !d->cap) return false;
    size_t mask = d->cap - 1u;
    size_t pos = (size_t)(h & mask);
    for (size_t p = 0; p < d->cap; p++) {
        if (!d->keys[pos]) { d->keys[pos] = h; return true; }
        if (d->keys[pos] == h) return false;
        pos = (pos + 1u) & mask;
    }
    return false;
}

static uint32_t spw_emit_bucket_locked(const SavePrewarmIdx *idx, uint8_t kind, uint64_t key,
                                       SpwDedup *dd, uint64_t *out, uint32_t *io_got, uint32_t limit) {
    int bi = spw_find_bucket_locked(idx, kind, key);
    if (bi < 0) return 0;
    const SpwMemBucket *b = &idx->buckets[bi];
    uint32_t added = 0;
    for (uint32_t i = 0; i < b->count && *io_got < limit; i++) {
        if (spw_dedup_insert(dd, b->hashes[i])) {
            out[(*io_got)++] = b->hashes[i];
            added++;
        }
    }
    return added;
}

uint32_t save_prewarm_idx_query(SavePrewarmIdx *idx, const SavePrewarmCtx *ctx,
                                uint64_t *out_hashes, uint32_t max_out) {
    if (!idx || !out_hashes || !max_out || !atomic_load_explicit(&idx->open_ok, memory_order_acquire)) return 0;
    size_t dcap = 1024u;
    while (dcap < (size_t)max_out * 2u) dcap *= 2u;
    SpwDedup dd = {.keys = (uint64_t *)calloc(dcap, sizeof(uint64_t)), .cap = dcap};
    if (!dd.keys) return 0;

    uint32_t got = 0;
    pthread_mutex_lock(&idx->lock);

    /* Tier 0: Global Resident Core (cap 400 or max_out) */
    uint32_t t0_lim = max_out < 400u ? max_out : 400u;
    (void)spw_emit_bucket_locked(idx, SPW_BKT_RESIDENT, 0, &dd, out_hashes, &got, t0_lim);

    if (ctx && ctx->valid) {
        /* Tier 1: Equipped Gear Buckets (up to +300) */
        uint32_t t1_lim = got + 300u;
        if (t1_lim > max_out) t1_lim = max_out;
        for (uint8_t g = 0; g < ctx->n_gear && g < SAVE_CTX_MAX_GEAR && got < t1_lim; g++) {
            (void)spw_emit_bucket_locked(idx, SPW_BKT_GEAR, (uint64_t)ctx->gear_hashes[g],
                                         &dd, out_hashes, &got, t1_lim);
        }

        /* Tier 2: Target Region / Interior Stage + 1-Ring Neighbors */
        if (ctx->map_type == SAVE_MAP_MAINFIELD) {
            (void)spw_emit_bucket_locked(idx, SPW_BKT_REGION, ctx->region_key, &dd, out_hashes, &got, max_out);
            /* 4-connected orthogonal neighbors first, then 4 diagonals. */
            static const int8_t dx[8] = { 1, -1, 0,  0,  1,  1, -1, -1 };
            static const int8_t dz[8] = { 0,  0, 1, -1,  1, -1,  1, -1 };
            for (int n = 0; n < 8 && got < max_out; n++) {
                int16_t nx = (int16_t)(ctx->grid_x + dx[n]);
                int16_t nz = (int16_t)(ctx->grid_z + dz[n]);
                if (nx < -16 || nx > 31 || nz < -16 || nz > 31) continue;
                uint64_t nk = save_ctx_region_key_mainfield(nx, nz);
                (void)spw_emit_bucket_locked(idx, SPW_BKT_REGION, nk, &dd, out_hashes, &got, max_out);
            }
        } else {
            (void)spw_emit_bucket_locked(idx, SPW_BKT_INTERIOR, ctx->region_key, &dd, out_hashes, &got, max_out);
            (void)spw_emit_bucket_locked(idx, SPW_BKT_INTERIOR_CORE, (uint64_t)ctx->map_type,
                                         &dd, out_hashes, &got, max_out);
        }
    }

    pthread_mutex_unlock(&idx->lock);
    free(dd.keys);
    return got;
}

uint32_t save_prewarm_idx_total_entries(SavePrewarmIdx *idx) {
    if (!idx || !atomic_load_explicit(&idx->open_ok, memory_order_acquire)) return 0;
    pthread_mutex_lock(&idx->lock);
    uint32_t n = idx->total_entries;
    pthread_mutex_unlock(&idx->lock);
    return n;
}

uint32_t save_prewarm_idx_bucket_count(SavePrewarmIdx *idx) {
    if (!idx || !atomic_load_explicit(&idx->open_ok, memory_order_acquire)) return 0;
    pthread_mutex_lock(&idx->lock);
    uint32_t n = idx->bucket_count;
    pthread_mutex_unlock(&idx->lock);
    return n;
}
