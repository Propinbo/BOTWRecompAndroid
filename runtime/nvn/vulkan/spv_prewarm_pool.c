// Content-addressed RAM staging pools (SpvProgPool + SpvPipePool) for Stage S19 Save-Aware Prewarm.
#include <stdlib.h>
#include <string.h>

#include "pack_crc32c.h"
#include "spv_prewarm_pool.h"

enum {
    PROG_ST_EMPTY      = 0u,
    PROG_ST_BUILDING   = 1u,
    PROG_ST_READY      = 2u,
    PROG_ST_ADOPTED    = 3u,
    PROG_ST_FAILED     = 4u,
    PROG_ST_DESTROYING = 5u,
};

enum {
    PIPE_ST_EMPTY   = 0u,
    PIPE_ST_READY   = 1u,
    PIPE_ST_ADOPTED = 2u,
};

static inline uint64_t spv_prog_hash(uint64_t vs_h, uint64_t fs_h) {
    uint64_t h = vs_h ^ (fs_h * 0x9E3779B97F4A7C15ull);
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 27;
    h *= 0x94D049BB133111EBull;
    h ^= h >> 31;
    return h ? h : 1ull;
}

static inline uint64_t spv_pipe_hash(uint64_t vs_h, uint64_t fs_h, const void *baked, uint32_t baked_size) {
    uint32_t c1 = vk_pack_crc32c(baked, baked_size);
    uint64_t h = vs_h ^ (fs_h * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)c1 << 32) ^ baked_size;
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 27;
    h *= 0x94D049BB133111EBull;
    h ^= h >> 31;
    return h ? h : 1ull;
}

bool spv_prewarm_pool_init(SpvPrewarmPool *pool, const SpvPoolVkOps *ops, uint32_t video_profile_epoch,
                           uint32_t baked_size, uint32_t prog_limit, uint32_t pipe_limit, bool has_cache_ctrl) {
    if (!pool || !ops || !ops->build_prog || !ops->destroy_prog || !ops->create_pipelines || !ops->destroy_pipeline)
        return false;
    if (!baked_size || baked_size > PIPE_MANIFEST_BAKED_MAX || !prog_limit || !pipe_limit) return false;

    memset(pool, 0, sizeof *pool);
    pool->ops = *ops;
    pool->video_profile_epoch = video_profile_epoch;
    pool->baked_size = baked_size;
    pool->has_cache_ctrl = has_cache_ctrl;

    uint32_t prog_cap = SPV_PROG_POOL_CAP;
    while (prog_cap < prog_limit * 2u && prog_cap < 8192u) prog_cap *= 2u;
    uint32_t pipe_cap = 2048u;
    while (pipe_cap < pipe_limit * 2u && pipe_cap < SPV_PIPE_POOL_MAX_CAP * 2u) pipe_cap *= 2u;

    pool->progs = (SpvProgSlot *)calloc(prog_cap, sizeof *pool->progs);
    pool->pipes = (SpvPipeSlot *)calloc(pipe_cap, sizeof *pool->pipes);
    if (!pool->progs || !pool->pipes) {
        free(pool->progs);
        free(pool->pipes);
        pool->progs = NULL;
        pool->pipes = NULL;
        return false;
    }
    pool->prog_cap = prog_cap;
    pool->pipe_cap = pipe_cap;
    pool->prog_limit = prog_limit < (prog_cap * 3u) / 4u ? prog_limit : (prog_cap * 3u) / 4u;
    pool->pipe_limit = pipe_limit < (pipe_cap * 3u) / 4u ? pipe_limit : (pipe_cap * 3u) / 4u;

    pthread_mutex_init(&pool->prog_lock, NULL);
    pthread_cond_init(&pool->prog_cond, NULL);
    pthread_mutex_init(&pool->pipe_lock, NULL);
    atomic_store_explicit(&pool->abort_burst, false, memory_order_release);
    atomic_store_explicit(&pool->refs, 1u, memory_order_release);
    atomic_store_explicit(&pool->inited, true, memory_order_release);
    return true;
}

SpvPrewarmPool *spv_prewarm_pool_create(const SpvPoolVkOps *ops, uint32_t video_profile_epoch,
                                        uint32_t baked_size, uint32_t prog_limit, uint32_t pipe_limit,
                                        bool has_cache_ctrl) {
    SpvPrewarmPool *p = (SpvPrewarmPool *)calloc(1, sizeof *p);
    if (!p) return NULL;
    if (!spv_prewarm_pool_init(p, ops, video_profile_epoch, baked_size, prog_limit, pipe_limit, has_cache_ctrl)) {
        free(p);
        return NULL;
    }
    return p;
}

void spv_prewarm_pool_retain(SpvPrewarmPool *pool) {
    if (!pool) return;
    atomic_fetch_add_explicit(&pool->refs, 1u, memory_order_relaxed);
}

void spv_prewarm_pool_release(SpvPrewarmPool *pool) {
    if (!pool) return;
    if (atomic_fetch_sub_explicit(&pool->refs, 1u, memory_order_acq_rel) == 1u) {
        spv_prewarm_pool_destroy(pool);
        free(pool);
    }
}

void spv_prewarm_pool_set_abort(SpvPrewarmPool *pool, bool abort) {
    if (!pool) return;
    atomic_store_explicit(&pool->abort_burst, abort, memory_order_release);
    if (abort && atomic_load_explicit(&pool->inited, memory_order_acquire)) {
        pthread_mutex_lock(&pool->prog_lock);
        pthread_cond_broadcast(&pool->prog_cond);
        pthread_mutex_unlock(&pool->prog_lock);
    }
}

static bool spv_pipe_exists(SpvPrewarmPool *pool, uint64_t rhash, uint64_t vs_h, uint64_t fs_h,
                            const void *baked) {
    pthread_mutex_lock(&pool->pipe_lock);
    size_t mask = pool->pipe_cap - 1u;
    size_t pos = (size_t)(rhash & mask);
    bool found = false;
    for (size_t probe = 0; probe < pool->pipe_cap; probe++) {
        const SpvPipeSlot *s = &pool->pipes[pos];
        if (s->state == PIPE_ST_EMPTY) break;
        if (s->rec_hash == rhash && s->vs_spv_hash == vs_h && s->fs_spv_hash == fs_h &&
            memcmp(s->baked, baked, pool->baked_size) == 0) {
            /* Only report present when READY (ADOPTED/swept tombstones can be re-prewarmed on Load #2+). */
            found = (s->state == PIPE_ST_READY && s->pipe != VK_NULL_HANDLE);
            break;
        }
        pos = (pos + 1u) & mask;
    }
    pthread_mutex_unlock(&pool->pipe_lock);
    return found;
}

/* Acquire a build reference (build_refs++) on a READY SpvProgSlot (building it on demand if absent).
 * Returns slot index >= 0 on success (caller MUST call spv_prog_release_ref), or -1 on failure/abort. */
static int spv_prog_acquire_ref(SpvPrewarmPool *pool, uint64_t vs_h, uint64_t fs_h, SpvProgData *out_view) {
    if (!vs_h || !fs_h || atomic_load_explicit(&pool->abort_burst, memory_order_acquire)) return -1;
    uint64_t h = spv_prog_hash(vs_h, fs_h);
    size_t mask = pool->prog_cap - 1u;

    pthread_mutex_lock(&pool->prog_lock);
    size_t pos = (size_t)(h & mask);
    int slot_idx = -1;
    for (size_t probe = 0; probe < pool->prog_cap; probe++) {
        SpvProgSlot *s = &pool->progs[pos];
        if (s->state == PROG_ST_EMPTY) {
            if (pool->prog_live >= pool->prog_limit) {
                pthread_mutex_unlock(&pool->prog_lock);
                return -1;
            }
            s->vs_spv_hash = vs_h;
            s->fs_spv_hash = fs_h;
            s->state = PROG_ST_BUILDING;
            s->build_refs = 0;
            slot_idx = (int)pos;
            break;
        }
        if (s->vs_spv_hash == vs_h && s->fs_spv_hash == fs_h) {
            while (s->state == PROG_ST_BUILDING) {
                if (atomic_load_explicit(&pool->abort_burst, memory_order_acquire)) {
                    pthread_mutex_unlock(&pool->prog_lock);
                    return -1;
                }
                pthread_cond_wait(&pool->prog_cond, &pool->prog_lock);
            }
            if (s->state == PROG_ST_READY) {
                s->build_refs++;
                *out_view = s->data;
                pthread_mutex_unlock(&pool->prog_lock);
                return (int)pos;
            }
            if ((s->state == PROG_ST_ADOPTED || s->state == PROG_ST_FAILED) && s->build_refs == 0) {
                /* Re-arm tombstoned slot on Load #2+ instead of permanently poisoning it. */
                if (pool->prog_live >= pool->prog_limit) {
                    pthread_mutex_unlock(&pool->prog_lock);
                    return -1;
                }
                s->state = PROG_ST_BUILDING;
                slot_idx = (int)pos;
                break;
            }
            /* DESTROYING (build_refs > 0): cannot build against it safely. */
            pthread_mutex_unlock(&pool->prog_lock);
            return -1;
        }
        pos = (pos + 1u) & mask;
    }
    if (slot_idx < 0) {
        pthread_mutex_unlock(&pool->prog_lock);
        return -1;
    }
    pthread_mutex_unlock(&pool->prog_lock);

    /* Build outside lock so sibling burst workers run concurrently! */
    SpvProgData built;
    memset(&built, 0, sizeof built);
    bool ok = !atomic_load_explicit(&pool->abort_burst, memory_order_acquire) &&
              pool->ops.build_prog(pool->ops.user, vs_h, fs_h, &built);

    bool need_destroy = false;
    pthread_mutex_lock(&pool->prog_lock);
    SpvProgSlot *s = &pool->progs[slot_idx];
    if (ok && !atomic_load_explicit(&pool->abort_burst, memory_order_acquire) && s->state == PROG_ST_BUILDING) {
        s->data = built;
        s->state = PROG_ST_READY;
        s->build_refs = 1;
        pool->prog_live++;
        *out_view = built;
        atomic_fetch_add_explicit(&pool->stat_progs_built, 1, memory_order_relaxed);
        if (pool->ops.note_live_prog) pool->ops.note_live_prog(pool->ops.user, 1);
        pthread_cond_broadcast(&pool->prog_cond);
        pthread_mutex_unlock(&pool->prog_lock);
        return slot_idx;
    }
    /* Aborted or failed: mark FAILED under lock, then destroy outside lock (zero render-thread lock stall). */
    s->state = PROG_ST_FAILED;
    need_destroy = ok;
    pthread_cond_broadcast(&pool->prog_cond);
    pthread_mutex_unlock(&pool->prog_lock);
    if (need_destroy) pool->ops.destroy_prog(pool->ops.user, &built);
    return -1;
}

static void spv_prog_release_ref(SpvPrewarmPool *pool, int slot_idx) {
    if (slot_idx < 0) return;
    SpvProgData to_destroy;
    bool need_destroy = false;
    pthread_mutex_lock(&pool->prog_lock);
    SpvProgSlot *s = &pool->progs[slot_idx];
    if (s->build_refs > 0) s->build_refs--;
    if (s->build_refs == 0 && s->state == PROG_ST_DESTROYING) {
        to_destroy = s->data;
        memset(&s->data, 0, sizeof s->data);
        s->state = PROG_ST_FAILED; /* tombstone keeps linear-probe chain intact */
        if (pool->prog_live > 0) pool->prog_live--;
        need_destroy = true;
    }
    pthread_mutex_unlock(&pool->prog_lock);
    if (need_destroy) {
        pool->ops.destroy_prog(pool->ops.user, &to_destroy);
        atomic_fetch_add_explicit(&pool->stat_progs_swept, 1, memory_order_relaxed);
        if (pool->ops.note_live_prog) pool->ops.note_live_prog(pool->ops.user, -1);
    }
}

static bool spv_pipe_store(SpvPrewarmPool *pool, uint64_t rhash, const PipeManifestRec *rec, VkPipeline pipe) {
    if (!pipe || atomic_load_explicit(&pool->abort_burst, memory_order_acquire)) return false;
    pthread_mutex_lock(&pool->pipe_lock);
    if (pool->pipe_live >= pool->pipe_limit) {
        pthread_mutex_unlock(&pool->pipe_lock);
        return false;
    }
    size_t mask = pool->pipe_cap - 1u;
    size_t pos = (size_t)(rhash & mask);
    for (size_t probe = 0; probe < pool->pipe_cap; probe++) {
        SpvPipeSlot *s = &pool->pipes[pos];
        if (s->state == PIPE_ST_EMPTY) {
            s->rec_hash = rhash;
            s->vs_spv_hash = rec->vs_spv_hash;
            s->fs_spv_hash = rec->fs_spv_hash;
            memcpy(s->baked, rec->baked, pool->baked_size);
            s->pipe = pipe;
            s->state = PIPE_ST_READY;
            pool->pipe_live++;
            if (pool->ops.note_live_pipe) pool->ops.note_live_pipe(pool->ops.user, 1);
            pthread_mutex_unlock(&pool->pipe_lock);
            return true;
        }
        if (s->rec_hash == rhash && s->vs_spv_hash == rec->vs_spv_hash &&
            s->fs_spv_hash == rec->fs_spv_hash && memcmp(s->baked, rec->baked, pool->baked_size) == 0) {
            if (s->state == PIPE_ST_ADOPTED && s->pipe == VK_NULL_HANDLE) {
                /* Re-arm tombstoned slot cleanly on Load #2+. */
                s->pipe = pipe;
                s->state = PIPE_ST_READY;
                pool->pipe_live++;
                if (pool->ops.note_live_pipe) pool->ops.note_live_pipe(pool->ops.user, 1);
                pthread_mutex_unlock(&pool->pipe_lock);
                return true;
            }
            /* Already READY (duplicate built concurrently by sibling worker): caller destroys extra handle. */
            pthread_mutex_unlock(&pool->pipe_lock);
            return false;
        }
        pos = (pos + 1u) & mask;
    }
    pthread_mutex_unlock(&pool->pipe_lock);
    return false;
}

uint32_t spv_prewarm_pool_build_pass1_slice(SpvPrewarmPool *pool, const PipeManifestRec *recs,
                                            const uint8_t *is_fallback, uint32_t n,
                                            PipeManifestRec *out_cold_recs, uint32_t *io_cold_n, uint32_t max_cold) {
    if (!pool || !recs || !n || !atomic_load_explicit(&pool->inited, memory_order_acquire)) return 0;
    /* Safeguard 1: Pass-1 FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT requires pipelineCreationCacheControl! */
    if (!pool->has_cache_ctrl) return 0;

    uint32_t total_stored = 0;
    uint32_t off = 0;
    while (off < n) {
        if (atomic_load_explicit(&pool->abort_burst, memory_order_acquire)) break;
        if (pool->ops.resources_ok && !pool->ops.resources_ok(pool->ops.user)) break;

        /* Compact batch=8 (Safeguard 5) */
        SpvProgData prog_views[SPV_POOL_PASS1_BATCH];
        const SpvProgData *prog_ptrs[SPV_POOL_PASS1_BATCH];
        const PipeManifestRec *rec_ptrs[SPV_POOL_PASS1_BATCH];
        int prog_slots[SPV_POOL_PASS1_BATCH];
        uint64_t rhashes[SPV_POOL_PASS1_BATCH];
        uint8_t fb_flags[SPV_POOL_PASS1_BATCH];
        uint32_t bn = 0;

        while (off < n && bn < SPV_POOL_PASS1_BATCH) {
            if (atomic_load_explicit(&pool->abort_burst, memory_order_acquire)) break;
            const PipeManifestRec *rec = &recs[off++];
            if (!rec->vs_spv_hash || !rec->fs_spv_hash) continue;
            if (pool->ops.validate_rec && !pool->ops.validate_rec(pool->ops.user, rec)) continue;
            uint64_t rh = spv_pipe_hash(rec->vs_spv_hash, rec->fs_spv_hash, rec->baked, pool->baked_size);
            if (spv_pipe_exists(pool, rh, rec->vs_spv_hash, rec->fs_spv_hash, rec->baked)) continue;

            int pslot = spv_prog_acquire_ref(pool, rec->vs_spv_hash, rec->fs_spv_hash, &prog_views[bn]);
            if (pslot < 0) continue;
            prog_slots[bn] = pslot;
            prog_ptrs[bn] = &prog_views[bn];
            rec_ptrs[bn] = rec;
            rhashes[bn] = rh;
            fb_flags[bn] = is_fallback ? is_fallback[off - 1u] : 0u;
            bn++;
        }

        if (bn == 0) continue;

        /* Re-check abort BEFORE calling vkCreateGraphicsPipelines (Safeguard 5). */
        if (atomic_load_explicit(&pool->abort_burst, memory_order_acquire)) {
            for (uint32_t i = 0; i < bn; i++) spv_prog_release_ref(pool, prog_slots[i]);
            break;
        }

        VkPipeline pipes[SPV_POOL_PASS1_BATCH];
        memset(pipes, 0, sizeof pipes);
        VkResult r = pool->ops.create_pipelines(pool->ops.user, bn, prog_ptrs, rec_ptrs, true, pipes);

        /* Release prog build_refs immediately after vkCreateGraphicsPipelines returns (Safeguard 2). */
        for (uint32_t i = 0; i < bn; i++) spv_prog_release_ref(pool, prog_slots[i]);

        /* Safeguard 1: ALWAYS iterate all i in 0..bn-1 even when r == VK_PIPELINE_COMPILE_REQUIRED!
         * Store every non-null handle (or destroy immediately if aborting/duplicate -> ZERO handle leaks),
         * and queue only VK_NULL_HANDLE slots into Pass 2. */
        bool aborting = atomic_load_explicit(&pool->abort_burst, memory_order_acquire);
        for (uint32_t i = 0; i < bn; i++) {
            if (pipes[i] != VK_NULL_HANDLE) {
                if (!aborting && spv_pipe_store(pool, rhashes[i], rec_ptrs[i], pipes[i])) {
                    total_stored++;
                    atomic_fetch_add_explicit(&pool->stat_pipes_warm_built, 1, memory_order_relaxed);
                } else {
                    pool->ops.destroy_pipeline(pool->ops.user, pipes[i]);
                    atomic_fetch_add_explicit(&pool->stat_pipes_aborted_destroyed, 1, memory_order_relaxed);
                }
            } else if (r == VK_PIPELINE_COMPILE_REQUIRED) {
                atomic_fetch_add_explicit(&pool->stat_pipes_compile_req_misses, 1, memory_order_relaxed);
                if (!aborting && !fb_flags[i] && out_cold_recs && io_cold_n && *io_cold_n < max_cold) {
                    out_cold_recs[(*io_cold_n)++] = *rec_ptrs[i];
                }
            }
        }
    }
    return total_stored;
}

uint32_t spv_prewarm_pool_build_pass2_one(SpvPrewarmPool *pool, const PipeManifestRec *rec) {
    if (!pool || !rec || !rec->vs_spv_hash || !rec->fs_spv_hash ||
        !atomic_load_explicit(&pool->inited, memory_order_acquire))
        return 0;
    /* Safeguard 5: check abort & resource guards BEFORE every single batch=1 cold compile. */
    if (atomic_load_explicit(&pool->abort_burst, memory_order_acquire)) return 0;
    if (pool->ops.resources_ok && !pool->ops.resources_ok(pool->ops.user)) return 0;
    if (pool->ops.validate_rec && !pool->ops.validate_rec(pool->ops.user, rec)) return 0;

    uint64_t rh = spv_pipe_hash(rec->vs_spv_hash, rec->fs_spv_hash, rec->baked, pool->baked_size);
    if (spv_pipe_exists(pool, rh, rec->vs_spv_hash, rec->fs_spv_hash, rec->baked)) return 0;

    SpvProgData pview;
    int pslot = spv_prog_acquire_ref(pool, rec->vs_spv_hash, rec->fs_spv_hash, &pview);
    if (pslot < 0) return 0;

    if (atomic_load_explicit(&pool->abort_burst, memory_order_acquire)) {
        spv_prog_release_ref(pool, pslot);
        return 0;
    }

    const SpvProgData *pptr = &pview;
    const PipeManifestRec *rptr = rec;
    VkPipeline pipe = VK_NULL_HANDLE;
    VkResult r = pool->ops.create_pipelines(pool->ops.user, 1u, &pptr, &rptr, false, &pipe);
    spv_prog_release_ref(pool, pslot);

    if (r == VK_SUCCESS && pipe != VK_NULL_HANDLE) {
        if (pool->ops.on_cold_built) pool->ops.on_cold_built(pool->ops.user, rec);
        if (!atomic_load_explicit(&pool->abort_burst, memory_order_acquire) &&
            spv_pipe_store(pool, rh, rec, pipe)) {
            atomic_fetch_add_explicit(&pool->stat_pipes_cold_built, 1, memory_order_relaxed);
            return 1u;
        }
        pool->ops.destroy_pipeline(pool->ops.user, pipe);
        atomic_fetch_add_explicit(&pool->stat_pipes_aborted_destroyed, 1, memory_order_relaxed);
    } else if (pipe != VK_NULL_HANDLE) {
        pool->ops.destroy_pipeline(pool->ops.user, pipe);
        atomic_fetch_add_explicit(&pool->stat_pipes_aborted_destroyed, 1, memory_order_relaxed);
    }
    return 0;
}

bool spv_prewarm_pool_adopt_prog(SpvPrewarmPool *pool, uint32_t active_epoch,
                                 uint64_t vs_spv_hash, uint64_t fs_spv_hash, SpvProgData *out) {
    if (!pool || !out || !vs_spv_hash || !fs_spv_hash ||
        !atomic_load_explicit(&pool->inited, memory_order_acquire) ||
        active_epoch != pool->video_profile_epoch)
        return false;

    uint64_t h = spv_prog_hash(vs_spv_hash, fs_spv_hash);
    size_t mask = pool->prog_cap - 1u;
    bool adopted = false;

    pthread_mutex_lock(&pool->prog_lock);
    size_t pos = (size_t)(h & mask);
    for (size_t probe = 0; probe < pool->prog_cap; probe++) {
        SpvProgSlot *s = &pool->progs[pos];
        if (s->state == PROG_ST_EMPTY) break;
        if (s->vs_spv_hash == vs_spv_hash && s->fs_spv_hash == fs_spv_hash) {
            /* Safeguard 2: transfer ownership ONLY when state==READY && build_refs==0 (zero UAF). */
            if (s->state == PROG_ST_READY && s->build_refs == 0) {
                *out = s->data;
                memset(&s->data, 0, sizeof s->data);
                s->state = PROG_ST_ADOPTED;
                if (pool->prog_live > 0) pool->prog_live--;
                adopted = true;
                atomic_fetch_add_explicit(&pool->stat_progs_adopted, 1, memory_order_relaxed);
                /* Live count now transfers to exec.c's Prog (which increments live_programs when ready). */
                if (pool->ops.note_live_prog) pool->ops.note_live_prog(pool->ops.user, -1);
            }
            break;
        }
        pos = (pos + 1u) & mask;
    }
    pthread_mutex_unlock(&pool->prog_lock);
    return adopted;
}

bool spv_prewarm_pool_has_prog(SpvPrewarmPool *pool, uint32_t active_epoch,
                               uint64_t vs_spv_hash, uint64_t fs_spv_hash) {
    if (!pool || !vs_spv_hash || !fs_spv_hash ||
        !atomic_load_explicit(&pool->inited, memory_order_acquire) ||
        active_epoch != pool->video_profile_epoch)
        return false;
    uint64_t h = spv_prog_hash(vs_spv_hash, fs_spv_hash);
    size_t mask = pool->prog_cap - 1u;
    bool ready = false;
    pthread_mutex_lock(&pool->prog_lock);
    size_t pos = (size_t)(h & mask);
    for (size_t probe = 0; probe < pool->prog_cap; probe++) {
        const SpvProgSlot *s = &pool->progs[pos];
        if (s->state == PROG_ST_EMPTY) break;
        if (s->vs_spv_hash == vs_spv_hash && s->fs_spv_hash == fs_spv_hash) {
            ready = (s->state == PROG_ST_READY && s->build_refs == 0);
            break;
        }
        pos = (pos + 1u) & mask;
    }
    pthread_mutex_unlock(&pool->prog_lock);
    return ready;
}

bool spv_prewarm_pool_adopt_pipe(SpvPrewarmPool *pool, uint32_t active_epoch,
                                 uint64_t vs_spv_hash, uint64_t fs_spv_hash,
                                 const void *baked, uint32_t baked_size, VkPipeline *out_pipe) {
    if (!pool || !baked || !out_pipe || !vs_spv_hash || !fs_spv_hash ||
        !atomic_load_explicit(&pool->inited, memory_order_acquire) ||
        active_epoch != pool->video_profile_epoch ||
        baked_size != pool->baked_size)
        return false;

    uint64_t rh = spv_pipe_hash(vs_spv_hash, fs_spv_hash, baked, baked_size);
    size_t mask = pool->pipe_cap - 1u;
    bool adopted = false;

    pthread_mutex_lock(&pool->pipe_lock);
    size_t pos = (size_t)(rh & mask);
    for (size_t probe = 0; probe < pool->pipe_cap; probe++) {
        SpvPipeSlot *s = &pool->pipes[pos];
        if (s->state == PIPE_ST_EMPTY) break;
        /* Safeguard 3: byte-exact match on (vs_spv_hash, fs_spv_hash, baked[0..baked_size)). */
        if (s->rec_hash == rh && s->vs_spv_hash == vs_spv_hash && s->fs_spv_hash == fs_spv_hash &&
            memcmp(s->baked, baked, baked_size) == 0) {
            if (s->state == PIPE_ST_READY && s->pipe != VK_NULL_HANDLE) {
                *out_pipe = s->pipe;
                s->pipe = VK_NULL_HANDLE;
                s->state = PIPE_ST_ADOPTED;
                if (pool->pipe_live > 0) pool->pipe_live--;
                adopted = true;
                atomic_fetch_add_explicit(&pool->stat_pipes_adopted, 1, memory_order_relaxed);
                /* Live count now transfers to exec.c's Pipe (caller increments live_gpipes). */
                if (pool->ops.note_live_pipe) pool->ops.note_live_pipe(pool->ops.user, -1);
            }
            break;
        }
        pos = (pos + 1u) & mask;
    }
    pthread_mutex_unlock(&pool->pipe_lock);
    return adopted;
}

uint32_t spv_prewarm_pool_sweep_unadopted(SpvPrewarmPool *pool) {
    if (!pool || !atomic_load_explicit(&pool->inited, memory_order_acquire)) return 0;
    uint32_t swept = 0;

    /* 1. Sweep unadopted pipes first (collect handles under lock, destroy outside lock). */
    VkPipeline *dead_pipes = NULL;
    uint32_t n_dead_pipes = 0;
    pthread_mutex_lock(&pool->pipe_lock);
    if (pool->pipe_live > 0) {
        dead_pipes = (VkPipeline *)malloc((size_t)pool->pipe_live * sizeof *dead_pipes);
        for (uint32_t i = 0; i < pool->pipe_cap; i++) {
            SpvPipeSlot *s = &pool->pipes[i];
            if (s->state == PIPE_ST_READY && s->pipe != VK_NULL_HANDLE) {
                if (dead_pipes && n_dead_pipes < pool->pipe_live) {
                    dead_pipes[n_dead_pipes++] = s->pipe;
                } else {
                    pool->ops.destroy_pipeline(pool->ops.user, s->pipe);
                    swept++;
                    atomic_fetch_add_explicit(&pool->stat_pipes_swept, 1, memory_order_relaxed);
                }
                s->pipe = VK_NULL_HANDLE;
                s->state = PIPE_ST_ADOPTED; /* tombstone */
            }
        }
        uint32_t old_live = pool->pipe_live;
        pool->pipe_live = 0;
        if (pool->ops.note_live_pipe && old_live > 0)
            pool->ops.note_live_pipe(pool->ops.user, -(int)old_live);
    }
    pthread_mutex_unlock(&pool->pipe_lock);

    for (uint32_t i = 0; i < n_dead_pipes; i++) {
        pool->ops.destroy_pipeline(pool->ops.user, dead_pipes[i]);
        swept++;
        atomic_fetch_add_explicit(&pool->stat_pipes_swept, 1, memory_order_relaxed);
    }
    free(dead_pipes);

    /* 2. Sweep unadopted progs (Safeguard 2: defer destruction if build_refs > 0!). */
    SpvProgData *dead_progs = NULL;
    uint32_t n_dead_progs = 0;
    pthread_mutex_lock(&pool->prog_lock);
    if (pool->prog_live > 0) {
        dead_progs = (SpvProgData *)malloc((size_t)pool->prog_live * sizeof *dead_progs);
        uint32_t max_dead = pool->prog_live;
        for (uint32_t i = 0; i < pool->prog_cap; i++) {
            SpvProgSlot *s = &pool->progs[i];
            if (s->state != PROG_ST_READY) continue;
            if (s->build_refs > 0) {
                /* Worker still inside create_pipelines: mark DESTROYING so spv_prog_release_ref frees it safely. */
                s->state = PROG_ST_DESTROYING;
                continue;
            }
            if (dead_progs && n_dead_progs < max_dead) {
                dead_progs[n_dead_progs++] = s->data;
            } else {
                pool->ops.destroy_prog(pool->ops.user, &s->data);
                swept++;
                atomic_fetch_add_explicit(&pool->stat_progs_swept, 1, memory_order_relaxed);
            }
            memset(&s->data, 0, sizeof s->data);
            s->state = PROG_ST_FAILED;
            if (pool->prog_live > 0) pool->prog_live--;
            if (pool->ops.note_live_prog) pool->ops.note_live_prog(pool->ops.user, -1);
        }
    }
    pthread_mutex_unlock(&pool->prog_lock);

    for (uint32_t i = 0; i < n_dead_progs; i++) {
        pool->ops.destroy_prog(pool->ops.user, &dead_progs[i]);
        swept++;
        atomic_fetch_add_explicit(&pool->stat_progs_swept, 1, memory_order_relaxed);
    }
    free(dead_progs);
    return swept;
}

void spv_prewarm_pool_destroy(SpvPrewarmPool *pool) {
    if (!pool || !atomic_load_explicit(&pool->inited, memory_order_acquire)) return;
    atomic_store_explicit(&pool->abort_burst, true, memory_order_release);
    (void)spv_prewarm_pool_sweep_unadopted(pool);
    atomic_store_explicit(&pool->inited, false, memory_order_release);
    free(pool->progs);
    free(pool->pipes);
    pool->progs = NULL;
    pool->pipes = NULL;
    pool->prog_cap = pool->pipe_cap = 0;
    pthread_mutex_destroy(&pool->pipe_lock);
    pthread_cond_destroy(&pool->prog_cond);
    pthread_mutex_destroy(&pool->prog_lock);
}

void spv_prewarm_pool_get_stats(const SpvPrewarmPool *pool, SpvPoolStats *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!pool) return;
    out->progs_built = atomic_load_explicit(&pool->stat_progs_built, memory_order_relaxed);
    out->progs_adopted = atomic_load_explicit(&pool->stat_progs_adopted, memory_order_relaxed);
    out->progs_swept = atomic_load_explicit(&pool->stat_progs_swept, memory_order_relaxed);
    out->pipes_warm_built = atomic_load_explicit(&pool->stat_pipes_warm_built, memory_order_relaxed);
    out->pipes_cold_built = atomic_load_explicit(&pool->stat_pipes_cold_built, memory_order_relaxed);
    out->pipes_compile_req_misses = atomic_load_explicit(&pool->stat_pipes_compile_req_misses, memory_order_relaxed);
    out->pipes_adopted = atomic_load_explicit(&pool->stat_pipes_adopted, memory_order_relaxed);
    out->pipes_swept = atomic_load_explicit(&pool->stat_pipes_swept, memory_order_relaxed);
    out->pipes_aborted_destroyed = atomic_load_explicit(&pool->stat_pipes_aborted_destroyed, memory_order_relaxed);
}
