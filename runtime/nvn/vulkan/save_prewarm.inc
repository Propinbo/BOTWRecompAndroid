// Stage S19 Save-Aware Pipeline & Shader RAM Prewarm Controller (included from runtime/nvn/vulkan/exec.c).
// Coordinates:
//  - Strictly read-only save context extraction (Title Screen O_RDONLY scan on warm lane + fs.c IFile::Read tap)
//  - Compact region/shrine/gear/resident index (cache/save_prewarm_idx.bin -> pipe_manifest.bin rec_hash)
//  - Refcounted content-addressed RAM staging pools (SpvProgPool + SpvPipePool) with O(1) render-thread adoption
//  - Persistent 6-worker loading-screen burst pool (PLAT_CPU_ROLE_WORKER_BURST = 0x3F on 4+3+1, nice 4)
//    with instant abort + explicit TID re-pin to Stage S18 0x0F on the earliest 3D world scene pass.

#include <sys/syscall.h>

#define SPW_IDX_DEFAULT_PATH "cache/save_prewarm_idx.bin"
#define SPW_BURST_MAX_MS     4500ull
#define SPW_TTL_SWEEP_S      90u
#define SPW_VMA_CEILING      32000u
#define SPW_MEM_FLOOR_MB     1600u
#define SPW_MAX_WORKERS      6

typedef struct {
    int            nbinds;
    VkBindingInfo  binds[MAX_BIND];
    DescriptorPlan plans[2];
} SpwReflectBlob;

typedef struct {
    SpvPrewarmPool  *pool; /* Retained reference owned by job until last active worker finishes */
    PipeManifestRec *recs;
    uint8_t         *is_fb;
    uint32_t         total;
    _Atomic uint32_t cursor;
    uint64_t         deadline_ns;
    bool             allow_pass2;
    int              nworkers;
    uint64_t         t0_ns;
    /* Abort-aware Pass-1 completion barrier before Pass 2 (prevents Pass-2 cold_cursor race). */
    pthread_mutex_t  barrier_lock;
    pthread_cond_t   barrier_cond;
    int              pass1_remaining;
    /* Pass-2 cold queue popped strictly under cold_lock. */
    pthread_mutex_t  cold_lock;
    PipeManifestRec  cold_recs[SPV_POOL_PASS2_CAP];
    uint32_t         cold_n;
    uint32_t         cold_pos;
    _Atomic int      remaining; /* decremented when each active worker finishes; last frees job */
} SpwBurstJob;

static pthread_mutex_t  g_spw_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t  g_spw_pool_ref_lock = PTHREAD_MUTEX_INITIALIZER;
static SpvPrewarmPool  *g_spw_pool;
static uint32_t         g_spw_pool_epoch;

static SavePrewarmIdx   g_spw_idx;
static pthread_once_t   g_spw_idx_once = PTHREAD_ONCE_INIT;
static bool             g_spw_idx_tried;

static SavePrewarmCtx   g_spw_ctx;
static SavePrewarmCtx   g_spw_pending_ctx;
static bool             g_spw_pending_ctx_valid;
static bool             g_spw_pending_load_burst;
static SavePrewarmCtx   g_spw_pending_title_ctx;
static bool             g_spw_pending_title_burst;
static char             g_spw_save_root[1024];
static bool             g_spw_mount_scan_pending;
static bool             g_spw_mount_scan_inflight;
static bool             g_spw_title_burst_started;
static bool             g_spw_last_burst_was_loading;

static _Atomic bool     g_spw_in_scene;
static _Atomic uint32_t g_spw_scene_enter_s;
static _Atomic uint64_t g_spw_last_scene_frame;
static _Atomic bool     g_spw_burst_active_fast;
static _Atomic bool     g_spw_swept_this_load;
static _Atomic bool     g_spw_sweep_inflight;

/* Fixed persistent burst worker pool (registers 6 watchdog slots once; zero slot leak / detached-thread UAF). */
static pthread_mutex_t  g_spw_workers_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t   g_spw_workers_cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t   g_spw_workers_idle_cond = PTHREAD_COND_INITIALIZER;
static bool             g_spw_workers_started;
static int              g_spw_workers_alive;
static _Atomic int32_t  g_spw_worker_tids[SPW_MAX_WORKERS];
static SpwBurstJob     *g_spw_active_job;
static uint64_t         g_spw_job_gen;
static int              g_spw_job_nworkers;
static _Atomic int      g_spw_running_workers;

static _Atomic int      g_spw_env = -2;
static _Atomic uint64_t g_spw_last_burst_ms;
static _Atomic uint32_t g_spw_last_burst_built;
static _Atomic uint32_t g_spw_last_burst_target;
static _Atomic uint32_t g_spw_burst_count;
static uint64_t         g_spw_last_save_ns;

static void spw_idx_init_once(void) {
    save_prewarm_idx_init_static(&g_spw_idx);
}

static inline int32_t spw_cur_tid(void) {
    return (int32_t)syscall(__NR_gettid);
}

static SpvPrewarmPool *spw_pool_get_ref(void) {
    pthread_mutex_lock(&g_spw_pool_ref_lock);
    SpvPrewarmPool *p = g_spw_pool;
    if (p) spv_prewarm_pool_retain(p);
    pthread_mutex_unlock(&g_spw_pool_ref_lock);
    return p;
}

static void spw_pool_replace(SpvPrewarmPool *next_pool, uint32_t next_epoch) {
    pthread_mutex_lock(&g_spw_pool_ref_lock);
    SpvPrewarmPool *old = g_spw_pool;
    g_spw_pool = next_pool;
    g_spw_pool_epoch = next_pool ? next_epoch : 0u;
    pthread_mutex_unlock(&g_spw_pool_ref_lock);
    if (old) spv_prewarm_pool_release(old);
}

static void spw_repin_all_workers_to_default(void) {
    for (int i = 0; i < SPW_MAX_WORKERS; i++) {
        int32_t tid = atomic_load_explicit(&g_spw_worker_tids[i], memory_order_acquire);
        if (tid > 0) (void)plat_thread_pin_role(tid, PLAT_CPU_ROLE_WORKER);
    }
}

static void spw_signal_active_job_abort(void) {
    SpvPrewarmPool *pool = spw_pool_get_ref();
    if (pool) {
        spv_prewarm_pool_set_abort(pool, true);
        spv_prewarm_pool_release(pool);
    }
    /* Wake any worker blocked at the Pass-1 -> Pass-2 barrier immediately. */
    pthread_mutex_lock(&g_spw_workers_lock);
    SpwBurstJob *job = g_spw_active_job;
    if (job) {
        pthread_mutex_lock(&job->barrier_lock);
        pthread_cond_broadcast(&job->barrier_cond);
        pthread_mutex_unlock(&job->barrier_lock);
    }
    pthread_mutex_unlock(&g_spw_workers_lock);
}

/* Read process VMA count from /proc/self/maps (cached at most once every 5 s; CAS prevents concurrent opens). */
static uint32_t vk_proc_vma_count(void) {
    static _Atomic uint64_t at_ns;
    static _Atomic uint32_t cached;
    uint64_t now = plat_now_ns();
    uint64_t last = atomic_load_explicit(&at_ns, memory_order_relaxed);
    if (last && now - last < 5000000000ull)
        return atomic_load_explicit(&cached, memory_order_relaxed);
    if (!atomic_compare_exchange_strong_explicit(&at_ns, &last, now,
                                                 memory_order_acq_rel, memory_order_relaxed)) {
        return atomic_load_explicit(&cached, memory_order_relaxed);
    }
    FILE *f = fopen("/proc/self/maps", "re");
    if (!f) return atomic_load_explicit(&cached, memory_order_relaxed);
    uint32_t lines = 0;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        for (size_t i = 0; i < n; i++) {
            if (buf[i] == '\n') lines++;
        }
    }
    fclose(f);
    atomic_store_explicit(&cached, lines, memory_order_relaxed);
    return lines;
}

static bool spw_resources_ok(void *user) {
    (void)user;
    uint32_t floor_mb = warm_mem_floor_mb();
    if (floor_mb < SPW_MEM_FLOOR_MB) floor_mb = SPW_MEM_FLOOR_MB;
    if (warm_mem_avail_mb() < floor_mb) return false;
    uint32_t vmas = vk_proc_vma_count();
    if (vmas >= SPW_VMA_CEILING) return false;
    return true;
}

/* Decision #1: Automatically upgrade pipe_prewarm=1 to Stage S19 Save-Aware Prewarm,
 * with independent debug override LARECOMP_SAVE_PREWARM=0/1. */
static bool save_prewarm_enabled(void) {
    int e = atomic_load_explicit(&g_spw_env, memory_order_relaxed);
    if (e == -2) {
        const char *v = getenv("LARECOMP_SAVE_PREWARM");
        e = (v && *v) ? (atoi(v) != 0) : -1;
        atomic_store_explicit(&g_spw_env, e, memory_order_relaxed);
    }
    if (e == 0) return false;
    if (!prewarm_supported() || !g_vk.pcache || !g_vk.pipe_cache_ctrl || vk_low_ram()) return false;
    return e > 0 ? true : prewarm_enabled();
}

static uint32_t spw_target_pipes(void) {
    const char *e = getenv("LARECOMP_SAVE_PREWARM_MAX");
    if (e && *e) {
        long v = strtol(e, NULL, 10);
        if (v >= 128 && v <= 3600) return (uint32_t)v;
    }
    long total_mb = 0;
    (void)vk_low_ram_auto(&total_mb);
    if (total_mb >= 10240) return 2600u; /* >= 10 GiB (SM-X730 12 GB, PLG110 16 GB) */
    if (total_mb >= 7168) return 1200u;  /* 8 GiB */
    return 600u;                         /* 6 GiB */
}

static uint32_t spw_target_progs(uint32_t pipe_lim) {
    uint32_t p = (pipe_lim * 2u) / 3u;
    if (p < 400u) p = 400u;
    if (p > 1800u) p = 1800u;
    return p;
}

static uint32_t spw_active_epoch(void) {
    PipeManifest *pm = vk_pipe_manifest_global();
    return pm ? atomic_load_explicit(&pm->cur_epoch, memory_order_acquire) : 0u;
}

/* ------------------------------------------------------------------ Shared SpvPoolVkOps (Safeguards 1, 2, 3, 5) */
static bool spw_vk_validate_rec(void *user, const PipeManifestRec *rec) {
    (void)user;
    if (!rec || !rec->vs_spv_hash || !rec->fs_spv_hash) return false;
    PipeKey k;
    memset(&k, 0, sizeof k);
    memcpy(&k.color, rec->baked, PW_BAKED_SIZE);
    if (k.ncolor > 8u || k.samples == 0 || k.samples > 64u || (k.samples & (k.samples - 1u)) != 0 ||
        !vk_rp_key_valid(k.rp_roaa_mode, k.rp_subpass) ||
        (!g_vk.classic_roaa && (k.rp_roaa_mode != VK_RP_ROAA_NONE || k.rp_subpass != 0)))
        return false;
    return true;
}

static bool spw_vk_build_prog(void *user, uint64_t vs_spv_hash, uint64_t fs_spv_hash, SpvProgData *out) {
    (void)user;
    memset(out, 0, sizeof *out);
    size_t nv = 0, nf = 0;
    uint32_t *sv = vk_spirv_load_cached(vs_spv_hash, &nv);
    if (!sv || !nv) { free(sv); return false; }
    uint32_t *sf = vk_spirv_load_cached(fs_spv_hash, &nf);
    if (!sf || !nf) { free(sv); free(sf); return false; }

    SpwReflectBlob *blob = (SpwReflectBlob *)calloc(1, sizeof *blob);
    if (!blob) { free(sv); free(sf); return false; }

    blob->nbinds = vk_reflect(sv, nv, blob->binds, MAX_BIND);
    blob->nbinds += vk_reflect(sf, nf, blob->binds + blob->nbinds, MAX_BIND - blob->nbinds);

    out->vs = vk_module(sv, nv);
    out->fs = out->vs ? vk_module(sf, nf) : VK_NULL_HANDLE;
    out->vs_nwords = (uint32_t)nv;
    out->fs_nwords = (uint32_t)nf;
    free(sv);
    free(sf);

    if (!out->vs || !out->fs) {
        if (out->vs) vkDestroyShaderModule(g_vk.dev, out->vs, NULL);
        if (out->fs) vkDestroyShaderModule(g_vk.dev, out->fs, NULL);
        free(blob);
        memset(out, 0, sizeof *out);
        return false;
    }

    /* Safeguard 2: build VkDescriptorSetLayout[2] + VkPipelineLayout through the EXACT shared exec.c helper! */
    if (!vk_exec_create_layout_from_binds(blob->binds, blob->nbinds, out->dsl, &out->layout)) {
        vkDestroyShaderModule(g_vk.dev, out->vs, NULL);
        vkDestroyShaderModule(g_vk.dev, out->fs, NULL);
        free(blob);
        memset(out, 0, sizeof *out);
        return false;
    }
    for (uint32_t set = 0; set < 2u; set++) {
        descriptor_plan(blob->binds, blob->nbinds, set, &blob->plans[set]);
    }
    out->reflect_blob = blob;
    return true;
}

static void spw_vk_destroy_prog(void *user, SpvProgData *d) {
    (void)user;
    if (!d) return;
    if (d->vs) vkDestroyShaderModule(g_vk.dev, d->vs, NULL);
    if (d->fs) vkDestroyShaderModule(g_vk.dev, d->fs, NULL);
    if (d->layout) vkDestroyPipelineLayout(g_vk.dev, d->layout, NULL);
    if (d->dsl[0]) vkDestroyDescriptorSetLayout(g_vk.dev, d->dsl[0], NULL);
    if (d->dsl[1]) vkDestroyDescriptorSetLayout(g_vk.dev, d->dsl[1], NULL);
    free(d->reflect_blob);
    memset(d, 0, sizeof *d);
}

static VkResult spw_vk_create_pipelines(void *user, uint32_t n, const SpvProgData *const *progs,
                                        const PipeManifestRec *const *recs, bool fail_on_compile_req,
                                        VkPipeline *out_pipes) {
    (void)user;
    if (!n || n > SPV_POOL_PASS1_BATCH || !g_vk.dev || !g_vk.pcache) return VK_ERROR_INITIALIZATION_FAILED;
    for (uint32_t i = 0; i < n; i++) out_pipes[i] = VK_NULL_HANDLE;

    VkGpipeState gsts[SPV_POOL_PASS1_BATCH];
    VkGraphicsPipelineCreateInfo cis[SPV_POOL_PASS1_BATCH];
    VkPipeline built[SPV_POOL_PASS1_BATCH];
    uint32_t orig_idx[SPV_POOL_PASS1_BATCH];
    uint32_t nvalid = 0;

    for (uint32_t i = 0; i < n; i++) {
        PipeKey k;
        memset(&k, 0, sizeof k);
        memcpy(&k.color, recs[i]->baked, PW_BAKED_SIZE);
        if (!vk_exec_build_gpipe_ci(&k, progs[i]->vs, progs[i]->fs, progs[i]->layout, &gsts[nvalid], &cis[nvalid]))
            continue;
        /* Safeguard 1: pass FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT strictly when pipelineCreationCacheControl enabled. */
        if (fail_on_compile_req && g_vk.pipe_cache_ctrl)
            cis[nvalid].flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
        orig_idx[nvalid] = i;
        built[nvalid] = VK_NULL_HANDLE;
        nvalid++;
    }
    if (!nvalid) return VK_SUCCESS;

    VkResult r = vkCreateGraphicsPipelines(g_vk.dev, g_vk.pcache, nvalid, cis, NULL, built);
    for (uint32_t j = 0; j < nvalid; j++) {
        out_pipes[orig_idx[j]] = built[j];
    }
    return r;
}

static void spw_vk_destroy_pipeline(void *user, VkPipeline pipe) {
    (void)user;
    if (pipe != VK_NULL_HANDLE) vkDestroyPipeline(g_vk.dev, pipe, NULL);
}

static void spw_vk_on_cold_built(void *user, const PipeManifestRec *rec) {
    (void)user;
    PipeManifest *pm = vk_pipe_manifest_global();
    if (!pm || !rec) return;
    uint32_t ep = atomic_load_explicit(&pm->cur_epoch, memory_order_acquire);
    uint64_t rh = pipe_manifest_rec_hash(rec->vs_spv_hash, rec->fs_spv_hash, rec->baked, PW_BAKED_SIZE);
    pipe_manifest_mark_hash_compiled(pm, rh, ep);
}

/* ------------------------------------------------------------------ Persistent 6-Worker Burst Pool */
static void spw_job_free(SpwBurstJob *job) {
    if (!job) return;
    if (job->pool) spv_prewarm_pool_release(job->pool);
    pthread_cond_destroy(&job->barrier_cond);
    pthread_mutex_destroy(&job->barrier_lock);
    pthread_mutex_destroy(&job->cold_lock);
    free(job->recs);
    free(job->is_fb);
    free(job);
}

static void spw_run_job_on_worker(SpwBurstJob *job, int wd_slot) {
    SpvPrewarmPool *pool = job->pool;
    /* Keep persistent worker nice at 4 always (unrooted Android cannot lower nice from 8 back to 4).
     * Skip brief 0x3F excursion if scene start already aborted this job before wake. */
    if (!atomic_load_explicit(&pool->abort_burst, memory_order_acquire))
        plat_worker_thread_pin_burst(true, 4);

    uint32_t built_local = 0;

    /* Pass 1: Compact batch=8 warm-only deserialization (Safeguards 1 & 5). */
    while (!atomic_load_explicit(&pool->abort_burst, memory_order_acquire) &&
           !atomic_load_explicit(&jobs_abort, memory_order_acquire)) {
        if (plat_now_ns() >= job->deadline_ns) break;
        if (!spw_resources_ok(NULL)) break;

        uint32_t start = atomic_fetch_add_explicit(&job->cursor, SPV_POOL_PASS1_BATCH, memory_order_relaxed);
        if (start >= job->total) break;
        uint32_t cnt = job->total - start;
        if (cnt > SPV_POOL_PASS1_BATCH) cnt = SPV_POOL_PASS1_BATCH;

        PipeManifestRec local_cold[SPV_POOL_PASS1_BATCH];
        uint32_t local_cold_n = 0;
        vk_wd_job_begin(wd_slot, (void *)spw_run_job_on_worker);
        built_local += spv_prewarm_pool_build_pass1_slice(pool, &job->recs[start], &job->is_fb[start],
                                                          cnt, local_cold, &local_cold_n, SPV_POOL_PASS1_BATCH);
        vk_wd_job_end(wd_slot);

        if (job->allow_pass2 && local_cold_n > 0) {
            pthread_mutex_lock(&job->cold_lock);
            for (uint32_t i = 0; i < local_cold_n && job->cold_n < SPV_POOL_PASS2_CAP; i++) {
                job->cold_recs[job->cold_n++] = local_cold[i];
            }
            pthread_mutex_unlock(&job->cold_lock);
        }
    }

    /* Abort-aware Pass-1 completion barrier before entering Pass 2 (prevents cold queue race). */
    if (job->allow_pass2) {
        pthread_mutex_lock(&job->barrier_lock);
        job->pass1_remaining--;
        if (job->pass1_remaining <= 0) {
            pthread_cond_broadcast(&job->barrier_cond);
        } else {
            while (job->pass1_remaining > 0 &&
                   !atomic_load_explicit(&pool->abort_burst, memory_order_acquire) &&
                   !atomic_load_explicit(&jobs_abort, memory_order_acquire) &&
                   plat_now_ns() < job->deadline_ns) {
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                ts.tv_nsec += 10000000L; /* 10 ms poll cap */
                if (ts.tv_nsec >= 1000000000L) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000L; }
                pthread_cond_timedwait(&job->barrier_cond, &job->barrier_lock, &ts);
            }
        }
        pthread_mutex_unlock(&job->barrier_lock);

        /* Pass 2: Bounded batch=1 cold pre-build strictly during Loading Screen before deadline (Safeguard 5). */
        while (!atomic_load_explicit(&pool->abort_burst, memory_order_acquire) &&
               !atomic_load_explicit(&jobs_abort, memory_order_acquire) &&
               !atomic_load_explicit(&g_spw_in_scene, memory_order_acquire)) {
            if (plat_now_ns() >= job->deadline_ns) break;
            if (!spw_resources_ok(NULL)) break;

            pthread_mutex_lock(&job->cold_lock);
            bool have = job->cold_pos < job->cold_n;
            PipeManifestRec rec;
            if (have) rec = job->cold_recs[job->cold_pos++];
            pthread_mutex_unlock(&job->cold_lock);
            if (!have) break;

            vk_wd_job_begin(wd_slot, (void *)spw_run_job_on_worker);
            built_local += spv_prewarm_pool_build_pass2_one(pool, &rec);
            vk_wd_job_end(wd_slot);
        }
    }

    /* Immediately restore strict Stage S18 0x0F A720 worker affinity before parking on condvar. */
    plat_worker_thread_pin_burst(false, 4);

    if (built_local > 0) atomic_fetch_add_explicit(&g_spw_last_burst_built, built_local, memory_order_relaxed);
    uint64_t elapsed_ms = (plat_now_ns() - job->t0_ns) / 1000000ull;
    uint64_t prev_ms = atomic_load_explicit(&g_spw_last_burst_ms, memory_order_relaxed);
    while (elapsed_ms > prev_ms &&
           !atomic_compare_exchange_weak_explicit(&g_spw_last_burst_ms, &prev_ms, elapsed_ms,
                                                  memory_order_relaxed, memory_order_relaxed)) {}

    bool last_of_job = atomic_fetch_sub_explicit(&job->remaining, 1, memory_order_acq_rel) == 1;
    if (last_of_job) {
        SpvPoolStats st;
        spv_prewarm_pool_get_stats(pool, &st);
        LOG("[save-prewarm] burst #%u done in %llu ms: target=%u warm=%u cold=%u misses=%u progs=%u (aborted=%d)\n",
            atomic_load_explicit(&g_spw_burst_count, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&g_spw_last_burst_ms, memory_order_relaxed),
            atomic_load_explicit(&g_spw_last_burst_target, memory_order_relaxed),
            st.pipes_warm_built, st.pipes_cold_built, st.pipes_compile_req_misses, st.progs_built,
            atomic_load_explicit(&pool->abort_burst, memory_order_acquire) ? 1 : 0);
        pthread_mutex_lock(&g_spw_workers_lock);
        if (g_spw_active_job == job) g_spw_active_job = NULL;
        pthread_mutex_unlock(&g_spw_workers_lock);
        spw_job_free(job);
    }

    pthread_mutex_lock(&g_spw_workers_lock);
    int left = atomic_fetch_sub_explicit(&g_spw_running_workers, 1, memory_order_acq_rel) - 1;
    if (left <= 0) {
        atomic_store_explicit(&g_spw_burst_active_fast, false, memory_order_release);
        plat_worker_set_burst(false);
        pthread_cond_broadcast(&g_spw_workers_idle_cond);
    }
    pthread_mutex_unlock(&g_spw_workers_lock);
}

static void *spw_persistent_worker_fn(void *arg) {
    int idx = (int)(intptr_t)arg;
    plat_set_thread_name("vk-prewarm");
    vk_fp_thread("vk-prewarm");
    int wd_slot = vk_wd_job_slot("vk-prewarm");
    atomic_store_explicit(&g_spw_worker_tids[idx], spw_cur_tid(), memory_order_release);
    /* Start parked on strict 0x0F A720 worker cluster at nice 4. */
    plat_worker_thread_pin_burst(false, 4);

    uint64_t seen_gen = 0;
    for (;;) {
        pthread_mutex_lock(&g_spw_workers_lock);
        while (g_spw_job_gen == seen_gen || !g_spw_active_job || idx >= g_spw_job_nworkers) {
            if (g_spw_job_gen != seen_gen && idx >= g_spw_job_nworkers) {
                seen_gen = g_spw_job_gen;
            }
            pthread_cond_wait(&g_spw_workers_cond, &g_spw_workers_lock);
        }
        seen_gen = g_spw_job_gen;
        SpwBurstJob *job = g_spw_active_job;
        pthread_mutex_unlock(&g_spw_workers_lock);

        spw_run_job_on_worker(job, wd_slot);
    }
    return NULL;
}

static void spw_ensure_worker_threads_locked(void) {
    if (g_spw_workers_started) return;
    g_spw_workers_started = true;
    g_spw_workers_alive = 0;
    for (int i = 0; i < SPW_MAX_WORKERS; i++) {
        pthread_t th;
        int slot = g_spw_workers_alive;
        if (pthread_create(&th, NULL, spw_persistent_worker_fn, (void *)(intptr_t)slot) == 0) {
            pthread_detach(th);
            g_spw_workers_alive++;
        }
    }
}

static void spw_wait_burst_workers(void) {
    spw_signal_active_job_abort();
    atomic_store_explicit(&g_spw_burst_active_fast, false, memory_order_release);
    plat_worker_set_burst(false);
    spw_repin_all_workers_to_default();

    if (atomic_load_explicit(&g_spw_running_workers, memory_order_acquire) <= 0) return;

    WdMark wm = vk_wd_enter(WD_R_BUILD_WAIT, 0);
    const uint64_t t0 = plat_now_ns();
    const int64_t max_ns = build_wait_max_ns();

    pthread_mutex_lock(&g_spw_workers_lock);
    while (atomic_load_explicit(&g_spw_running_workers, memory_order_acquire) > 0) {
        if (max_ns > 0 && plat_now_ns() - t0 >= (uint64_t)max_ns) break;
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 50000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000L; }
        pthread_cond_timedwait(&g_spw_workers_idle_cond, &g_spw_workers_lock, &ts);
    }
    pthread_mutex_unlock(&g_spw_workers_lock);
    vk_wd_leave(wm);
}

static SpvPrewarmPool *spw_create_new_pool(uint32_t cur_epoch) {
    uint32_t pipe_lim = spw_target_pipes();
    uint32_t prog_lim = spw_target_progs(pipe_lim);
    SpvPoolVkOps ops = {
        .user = NULL,
        .build_prog = spw_vk_build_prog,
        .destroy_prog = spw_vk_destroy_prog,
        .create_pipelines = spw_vk_create_pipelines,
        .destroy_pipeline = spw_vk_destroy_pipeline,
        .validate_rec = spw_vk_validate_rec,
        .on_cold_built = spw_vk_on_cold_built,
        /* Staging pool tracks its own bounded limits; live_programs/live_gpipes reflect adopted gameplay caches. */
        .note_live_prog = NULL,
        .note_live_pipe = NULL,
        .resources_ok = spw_resources_ok,
    };
    return spv_prewarm_pool_create(&ops, cur_epoch, PW_BAKED_SIZE, prog_lim, pipe_lim, g_vk.pipe_cache_ctrl);
}

static void spw_ensure_idx_and_pool_locked(uint32_t cur_epoch, bool force_fresh_pool) {
    pthread_once(&g_spw_idx_once, spw_idx_init_once);
    if (!g_spw_idx_tried && cur_epoch) {
        g_spw_idx_tried = true;
        mkdir("cache", 0755);
        const char *env_p = getenv("LARECOMP_SAVE_PREWARM_IDX_PATH");
        const char *ipath = (env_p && *env_p) ? env_p : SPW_IDX_DEFAULT_PATH;
        (void)save_prewarm_idx_open_static(&g_spw_idx, ipath, g_game_version ? g_game_version : rt_game_version(),
                                           PW_BAKED_SIZE, cur_epoch);
    }
    if (!cur_epoch) return;

    bool need_new = force_fresh_pool;
    pthread_mutex_lock(&g_spw_pool_ref_lock);
    if (!g_spw_pool || g_spw_pool_epoch != cur_epoch) need_new = true;
    pthread_mutex_unlock(&g_spw_pool_ref_lock);

    if (need_new) {
        SpvPrewarmPool *np = spw_create_new_pool(cur_epoch);
        if (np) spw_pool_replace(np, cur_epoch);
    }
}

static void spw_launch_burst(const SavePrewarmCtx *ctx, bool is_loading) {
    if (!save_prewarm_enabled() || !ctx || !ctx->valid) return;
    PipeManifest *pm = vk_pipe_manifest_global();
    if (!pm) return;
    uint32_t cur_epoch = atomic_load_explicit(&pm->cur_epoch, memory_order_acquire);
    if (!cur_epoch) return;

    /* Abort and drain any prior burst before launching a new one so workers never overlap. */
    if (atomic_load_explicit(&g_spw_running_workers, memory_order_acquire) > 0) {
        spw_wait_burst_workers();
    }
    /* If a previous burst timed out (hung driver), do not start overlapping jobs. */
    if (atomic_load_explicit(&g_spw_running_workers, memory_order_acquire) > 0) return;

    pthread_mutex_lock(&g_spw_lock);
    /* Refresh pool on new loading burst if prior load's pool was already swept (zero tombstone carryover). */
    bool fresh_pool = (is_loading && atomic_load_explicit(&g_spw_swept_this_load, memory_order_acquire));
    spw_ensure_idx_and_pool_locked(cur_epoch, fresh_pool);
    SpvPrewarmPool *pool = spw_pool_get_ref();
    if (!pool) {
        pthread_mutex_unlock(&g_spw_lock);
        return;
    }

    uint32_t target = spw_target_pipes();
    if (!is_loading && target > 1200u) target = 1200u; /* Title Screen stays quiet and cool */

    uint64_t *qhashes = (uint64_t *)malloc((size_t)target * sizeof *qhashes);
    PipeManifestRec *recs = (PipeManifestRec *)malloc((size_t)target * sizeof *recs);
    uint8_t *is_fb = (uint8_t *)calloc(target, 1u);
    if (!qhashes || !recs || !is_fb) {
        free(qhashes); free(recs); free(is_fb);
        spv_prewarm_pool_release(pool);
        pthread_mutex_unlock(&g_spw_lock);
        return;
    }

    /* Tiers 0-2: Resident + Equipped Gear + Target Region/Interior + 8 Neighbors */
    uint32_t nh = save_prewarm_idx_query(&g_spw_idx, ctx, qhashes, target);
    uint32_t resolved = nh ? pipe_manifest_resolve_hashes(pm, qhashes, nh, cur_epoch, recs, target) : 0u;

    /* Tier 3: First-visit unvisited biome fallback from pipe_manifest.bin (Tier-1 live first, then AOT v4) */
    uint32_t fb_cnt = 0;
    if (resolved < target) {
        fb_cnt = pipe_manifest_fallback_snapshot(pm, cur_epoch, ctx->map_type, qhashes, nh,
                                                 recs + resolved, target - resolved);
        if (fb_cnt > 0) memset(is_fb + resolved, 1u, fb_cnt);
    }
    free(qhashes);

    uint32_t total = resolved + fb_cnt;
    if (total == 0) {
        free(recs); free(is_fb);
        spv_prewarm_pool_release(pool);
        pthread_mutex_unlock(&g_spw_lock);
        return;
    }

    int nworkers = is_loading ? SPW_MAX_WORKERS : 3;
    const char *ew = getenv("LARECOMP_PREWARM_WORKERS");
    if (ew && *ew) {
        int v = atoi(ew);
        if (v >= 1 && v <= SPW_MAX_WORKERS) nworkers = is_loading ? v : (v < 3 ? v : 3);
    }
    if ((uint32_t)nworkers * SPV_POOL_PASS1_BATCH > total) {
        nworkers = (int)((total + SPV_POOL_PASS1_BATCH - 1u) / SPV_POOL_PASS1_BATCH);
        if (nworkers < 1) nworkers = 1;
    }

    /* Ensure persistent worker pool is spawned and clamp nworkers to actual alive threads (zero leak/livelock). */
    pthread_mutex_lock(&g_spw_workers_lock);
    spw_ensure_worker_threads_locked();
    int alive = g_spw_workers_alive;
    pthread_mutex_unlock(&g_spw_workers_lock);
    if (alive <= 0) {
        free(recs); free(is_fb);
        spv_prewarm_pool_release(pool);
        pthread_mutex_unlock(&g_spw_lock);
        return;
    }
    if (nworkers > alive) nworkers = alive;

    SpwBurstJob *job = (SpwBurstJob *)calloc(1, sizeof *job);
    if (!job) {
        free(recs); free(is_fb);
        spv_prewarm_pool_release(pool);
        pthread_mutex_unlock(&g_spw_lock);
        return;
    }
    job->pool = pool; /* transfers our retained ref to job */
    job->recs = recs;
    job->is_fb = is_fb;
    job->total = total;
    job->t0_ns = plat_now_ns();
    job->deadline_ns = job->t0_ns + (is_loading ? SPW_BURST_MAX_MS : 2500ull) * 1000000ull;
    job->allow_pass2 = is_loading;
    job->nworkers = nworkers;
    job->pass1_remaining = nworkers;
    pthread_mutex_init(&job->barrier_lock, NULL);
    pthread_cond_init(&job->barrier_cond, NULL);
    pthread_mutex_init(&job->cold_lock, NULL);
    atomic_store_explicit(&job->remaining, nworkers, memory_order_release);

    spv_prewarm_pool_set_abort(pool, false);
    atomic_store_explicit(&g_spw_in_scene, false, memory_order_release);
    atomic_store_explicit(&g_spw_last_burst_ms, 0, memory_order_relaxed);
    atomic_store_explicit(&g_spw_last_burst_built, 0, memory_order_relaxed);
    atomic_store_explicit(&g_spw_last_burst_target, total, memory_order_relaxed);
    uint32_t bnum = atomic_fetch_add_explicit(&g_spw_burst_count, 1u, memory_order_relaxed) + 1u;
    g_spw_last_burst_was_loading = is_loading;
    atomic_store_explicit(&g_spw_swept_this_load, false, memory_order_release);

    pthread_mutex_lock(&g_spw_workers_lock);
    g_spw_active_job = job;
    g_spw_job_nworkers = nworkers;
    atomic_store_explicit(&g_spw_running_workers, nworkers, memory_order_release);
    atomic_store_explicit(&g_spw_burst_active_fast, true, memory_order_release);
    plat_worker_set_burst(true);
    g_spw_job_gen++;
    pthread_cond_broadcast(&g_spw_workers_cond);
    pthread_mutex_unlock(&g_spw_workers_lock);

    LOG("[save-prewarm] burst #%u started (%s): slot=%d map=%u cell=(%d,%d) gear=%u total=%u (idx=%u fb=%u) workers=%d\n",
        bnum, is_loading ? "loading" : "title", ctx->slot_idx, (unsigned)ctx->map_type,
        (int)ctx->grid_x, (int)ctx->grid_z, (unsigned)ctx->n_gear, total, resolved, fb_cnt, nworkers);
    pthread_mutex_unlock(&g_spw_lock);

    /* Pre-create the BC4 GPU compute shadow decoder pipeline while on the Loading Screen (vk-render owned). */
    if (is_loading) vk_bc4_gpu_prewarm();
}

/* ------------------------------------------------------------------ Public HLE / fs.c Hooks (Safeguard 4) */
void vk_save_prewarm_on_mount(const char *save_root) {
    if (!save_root || !*save_root) return;
    pthread_mutex_lock(&g_spw_lock);
    bool changed = strcmp(g_spw_save_root, save_root) != 0;
    snprintf(g_spw_save_root, sizeof g_spw_save_root, "%s", save_root);
    if (!g_spw_title_burst_started || changed) {
        g_spw_mount_scan_pending = true;
    }
    pthread_mutex_unlock(&g_spw_lock);
}

void vk_save_prewarm_on_save_read(const char *path, const uint8_t *buf, size_t n, bool save_pending) {
    if (!path || !*path || !save_prewarm_enabled()) return;
    SavePrewarmCtx ctx;
    bool parsed = false;
    bool in_mem = (buf && save_ctx_buffer_is_complete(buf, n));

    /* Safeguard 4: parse in-memory tap directly only when it covers the complete 0x4730 payload.
     * On chunked/partial reads, safely acquire fs_save_lock() and read strictly O_RDONLY | O_CLOEXEC. */
    if (in_mem) {
        parsed = save_ctx_parse_game_buffer(buf, n, NULL, &ctx);
    } else if (!save_pending && fs_save_lock()) {
        char cap_path[1200] = "";
        size_t plen = strlen(path);
        if (plen >= 14 && strcmp(path + plen - 14, "/game_data.sav") == 0 && plen < sizeof cap_path) {
            snprintf(cap_path, sizeof cap_path, "%.*s/caption.sav", (int)(plen - 14), path);
        }
        parsed = save_ctx_parse_file_ro(path, cap_path[0] ? cap_path : NULL, &ctx);
        fs_save_unlock();
    }
    if (!parsed || !ctx.valid) return;

    /* Extract slot number strictly when path ends with /<digit>/game_data.sav. */
    size_t plen = strlen(path);
    if (plen >= 16 && strcmp(path + plen - 14, "/game_data.sav") == 0 &&
        path[plen - 16] == '/' && path[plen - 15] >= '0' && path[plen - 15] <= '9') {
        ctx.slot_idx = path[plen - 15] - '0';
    }

    bool duplicate_skip = false;
    pthread_mutex_lock(&g_spw_lock);
    /* Avoid restarting an identical LOADING burst if the guest re-reads game_data.sav at off==0 twice,
     * while NEVER skipping the upgrade from a 3-worker Title burst to the full 6-worker Loading burst! */
    if ((g_spw_pending_load_burst && g_spw_pending_ctx_valid && save_ctx_same_target(&g_spw_pending_ctx, &ctx)) ||
        (!atomic_load_explicit(&g_spw_in_scene, memory_order_acquire) && g_spw_last_burst_was_loading &&
         save_ctx_same_target(&g_spw_ctx, &ctx) &&
         !atomic_load_explicit(&g_spw_swept_this_load, memory_order_acquire))) {
        duplicate_skip = true;
    } else {
        g_spw_pending_ctx = ctx;
        g_spw_pending_ctx_valid = true;
        g_spw_pending_load_burst = true;
        atomic_store_explicit(&g_spw_swept_this_load, false, memory_order_release);
        atomic_store_explicit(&g_spw_in_scene, false, memory_order_release);
    }
    pthread_mutex_unlock(&g_spw_lock);

    if (!duplicate_skip) {
        LOG("[save-prewarm] save-read tap: slot=%d map=%u cell=(%d,%d) unit=0x%08x time=%u gear=%u (%s)\n",
            ctx.slot_idx, (unsigned)ctx.map_type, (int)ctx.grid_x, (int)ctx.grid_z,
            ctx.map_unit_hash, (unsigned)ctx.time_bucket, (unsigned)ctx.n_gear,
            in_mem ? "in-memory" : "O_RDONLY");
    }
}

/* Safeguard 5: Earliest 3D world scene pass trigger — immediately aborts burst and explicitly re-pins
 * all burst worker TIDs to Stage S18 0x0F A720 (immune to in-flight reload frame races). */
static void vk_save_prewarm_on_scene_start(void) {
    atomic_store_explicit(&g_spw_last_scene_frame, renderer_present_count(), memory_order_relaxed);
    bool was_in_scene = atomic_exchange_explicit(&g_spw_in_scene, true, memory_order_acq_rel);
    if (!was_in_scene) {
        atomic_store_explicit(&g_spw_scene_enter_s, g_exec_s, memory_order_release);
    }
    if (atomic_load_explicit(&g_spw_burst_active_fast, memory_order_acquire) ||
        atomic_load_explicit(&g_spw_running_workers, memory_order_acquire) > 0 ||
        plat_worker_burst_active()) {
        atomic_store_explicit(&g_spw_burst_active_fast, false, memory_order_release);
        spw_signal_active_job_abort();
        plat_worker_set_burst(false);
        spw_repin_all_workers_to_default();
    }
}

static void spw_mount_scan_job_fn(void *arg) {
    char *root = (char *)arg;
    SavePrewarmCtx scanned;
    bool ok = false;
    if (root && *root && fs_save_lock()) {
        ok = save_ctx_scan_dir_ro(root, &scanned) && scanned.valid;
        fs_save_unlock();
    }
    free(root);
    pthread_mutex_lock(&g_spw_lock);
    g_spw_mount_scan_inflight = false;
    if (ok && !g_spw_pending_load_burst && !g_spw_title_burst_started) {
        g_spw_pending_title_ctx = scanned;
        g_spw_pending_title_burst = true;
    }
    pthread_mutex_unlock(&g_spw_lock);
}

static void spw_sweep_job_fn(void *arg) {
    SpvPrewarmPool *pool = (SpvPrewarmPool *)arg;
    uint32_t swept = pool ? spv_prewarm_pool_sweep_unadopted(pool) : 0u;
    atomic_store_explicit(&g_spw_sweep_inflight, false, memory_order_release);
    if (pool) {
        if (swept > 0) {
            SpvPoolStats st;
            spv_prewarm_pool_get_stats(pool, &st);
            LOG("[save-prewarm] TTL/mem sweep freed %u unadopted handles (adopted: %u progs, %u pipes)\n",
                swept, st.progs_adopted, st.pipes_adopted);
        }
        spv_prewarm_pool_release(pool);
    }
}

static void save_prewarm_sweep_now_async(void) {
    if (atomic_load_explicit(&g_spw_running_workers, memory_order_acquire) > 0) return;
    if (atomic_exchange_explicit(&g_spw_sweep_inflight, true, memory_order_acq_rel)) return;
    SpvPrewarmPool *pool = spw_pool_get_ref();
    if (!pool) {
        atomic_store_explicit(&g_spw_sweep_inflight, false, memory_order_release);
        return;
    }
    atomic_store_explicit(&g_spw_swept_this_load, true, memory_order_release);
    if (!warm_lane_enqueue(spw_sweep_job_fn, pool)) {
        spw_sweep_job_fn(pool);
    }
}

static void spw_save_idx_job_fn(void *arg) {
    (void)arg;
    (void)save_prewarm_idx_save(&g_spw_idx);
}

static void save_prewarm_tick(void) {
    if (!save_prewarm_enabled() || rt_reboot_requested()) return;

    /* 1. Handle pending load-screen burst, warm-lane title scan completion, or schedule title scan off render thread. */
    SavePrewarmCtx run_ctx;
    bool start_loading = false, start_title = false;
    char *scan_root_dup = NULL;

    pthread_mutex_lock(&g_spw_lock);
    if (g_spw_pending_load_burst && g_spw_pending_ctx_valid) {
        /* If reloading from live gameplay, wait 1 frame if an old in-flight 3D frame just ran. */
        uint64_t cur_f = renderer_present_count();
        uint64_t last_sf = atomic_load_explicit(&g_spw_last_scene_frame, memory_order_relaxed);
        if (!atomic_load_explicit(&g_spw_in_scene, memory_order_acquire) || cur_f > last_sf) {
            run_ctx = g_spw_pending_ctx;
            g_spw_ctx = run_ctx;
            g_spw_pending_load_burst = false;
            g_spw_pending_title_burst = false;
            g_spw_mount_scan_pending = false;
            g_spw_title_burst_started = true;
            start_loading = true;
        }
    } else if (g_spw_pending_title_burst && !g_spw_title_burst_started && framepace_on_title()) {
        run_ctx = g_spw_pending_title_ctx;
        g_spw_ctx = run_ctx;
        g_spw_pending_title_burst = false;
        g_spw_title_burst_started = true;
        start_title = true;
    } else if (g_spw_mount_scan_pending && !g_spw_mount_scan_inflight && !g_spw_title_burst_started &&
               framepace_on_title() && !fs_save_pending() && g_spw_save_root[0]) {
        scan_root_dup = strdup(g_spw_save_root);
        if (scan_root_dup) {
            g_spw_mount_scan_pending = false;
            g_spw_mount_scan_inflight = true;
        }
    }
    pthread_mutex_unlock(&g_spw_lock);

    if (scan_root_dup) {
        if (!warm_lane_enqueue(spw_mount_scan_job_fn, scan_root_dup)) {
            spw_mount_scan_job_fn(scan_root_dup);
        }
    }

    if (start_loading) {
        spw_launch_burst(&run_ctx, true);
        return;
    }
    if (start_title) {
        spw_launch_burst(&run_ctx, false);
        return;
    }

    /* 2. Post-gameplay 90s TTL / resource-pressure sweep of unadopted pool handles on warm lane. */
    if (atomic_load_explicit(&g_spw_in_scene, memory_order_acquire) &&
        !atomic_load_explicit(&g_spw_swept_this_load, memory_order_acquire) &&
        !atomic_load_explicit(&g_spw_sweep_inflight, memory_order_acquire) &&
        atomic_load_explicit(&g_spw_running_workers, memory_order_acquire) == 0) {
        uint32_t enter_s = atomic_load_explicit(&g_spw_scene_enter_s, memory_order_acquire);
        bool ttl_due = (g_exec_s >= enter_s + SPW_TTL_SWEEP_S);
        bool mem_due = !spw_resources_ok(NULL);
        if (ttl_due || mem_due) {
            save_prewarm_sweep_now_async();
        }
    }

    /* 3. Periodic async flush of save_prewarm_idx.bin (at most every 30 s when dirty & not loading). */
    uint64_t now = plat_now_ns();
    if (atomic_load_explicit(&g_spw_idx.open_ok, memory_order_acquire) &&
        save_prewarm_idx_is_dirty(&g_spw_idx) &&
        atomic_load_explicit(&g_spw_in_scene, memory_order_acquire) &&
        now - g_spw_last_save_ns >= 30000000000ull) {
        g_spw_last_save_ns = now;
        (void)warm_lane_enqueue(spw_save_idx_job_fn, NULL);
    }
}

/* ------------------------------------------------------------------ O(1) Render-Thread Adoption (Safeguards 2 & 3) */
static bool save_prewarm_has_prog(uint64_t vs_spv_h, uint64_t fs_spv_h) {
    if (!vs_spv_h || !fs_spv_h) return false;
    SpvPrewarmPool *pool = spw_pool_get_ref();
    if (!pool) return false;
    bool ok = spv_prewarm_pool_has_prog(pool, spw_active_epoch(), vs_spv_h, fs_spv_h);
    spv_prewarm_pool_release(pool);
    return ok;
}

static bool save_prewarm_try_adopt_prog(Prog *p, ShaderInfo *vi, ShaderInfo *fi, uint64_t fs_h1, uint64_t fs_h2,
                                        uint64_t vs_spv_h, uint64_t fs_spv_h, bool vs_uses_vid, uint8_t fs_gather) {
    if (!p || !vi || !fi || !vs_spv_h || !fs_spv_h) return false;
    SpvPrewarmPool *pool = spw_pool_get_ref();
    if (!pool) return false;
    SpvProgData pd;
    bool adopted = spv_prewarm_pool_adopt_prog(pool, spw_active_epoch(), vs_spv_h, fs_spv_h, &pd);
    spv_prewarm_pool_release(pool);
    if (!adopted) return false;

    SpwReflectBlob *blob = (SpwReflectBlob *)pd.reflect_blob;
    p->meta_key_ok[1] = true;
    p->meta_h1[1] = fs_h1;
    p->meta_h2[1] = fs_h2;
    p->vi = vi;
    p->fi = fi;
    p->fkey.vs_out_mask = vi->out_mask;
    p->fs_out_mask = fi->out_mask;
    p->vs_uses_vid = vs_uses_vid;
    p->fs_gather = fs_gather;
    p->vs_spv_hash = vs_spv_h;
    p->fs_spv_hash = fs_spv_h;
    p->vs_nwords = pd.vs_nwords;
    p->fs_nwords = pd.fs_nwords;
    p->vs = pd.vs;
    p->fs = pd.fs;
    p->set_layout[0] = pd.dsl[0];
    p->set_layout[1] = pd.dsl[1];
    p->layout = pd.layout;
    if (blob) {
        p->nbinds = blob->nbinds;
        memcpy(p->binds, blob->binds, (size_t)blob->nbinds * sizeof(VkBindingInfo));
        p->descriptor_plans[0] = blob->plans[0];
        p->descriptor_plans[1] = blob->plans[1];
        free(blob);
    }
    atomic_fetch_add(&live_programs, 1);
    atomic_fetch_add_explicit(&stat_meta_hits, 1, memory_order_relaxed);
    signal_build_done(&p->state, 1);
    return true;
}

static bool save_prewarm_try_adopt_pipe(Pipe *pp) {
    if (!pp || !pp->k.prog || pp->k.prog->fetch_n) return false;
    Prog *pr = pp->k.prog;
    if (!pr->vs_spv_hash || !pr->fs_spv_hash) return false;

    SpvPrewarmPool *pool = spw_pool_get_ref();
    if (!pool) return false;
    VkPipeline adopted = VK_NULL_HANDLE;
    bool ok = spv_prewarm_pool_adopt_pipe(pool, spw_active_epoch(), pr->vs_spv_hash, pr->fs_spv_hash,
                                          &pp->k.color, PW_BAKED_SIZE, &adopted);
    spv_prewarm_pool_release(pool);
    if (!ok) return false;

    pp->pipe = adopted;
    pp->used_s = g_exec_s;
    pp->seq = vk_pending_seq();
    pp->oom_tries = 0;
    atomic_fetch_add(&live_gpipes, 1);
    atomic_store_explicit(&pp->state, 1, memory_order_release);

    /* Promote adopted Tier-2 AOT records to Tier-1 live in pipe_manifest.bin (exact parity with build_pipeline). */
    uint32_t pm_flags = PM_FLAG_TIER_LIVE;
    const PipeKey *k = &pp->k;
    if (pp->rt0_promo_role == 1u) {
        pm_flags |= PM_FLAG_HDR_OUT_BIT | (1u << PM_FLAG_HDR_RT_SHIFT);
    } else if (pp->rt0_promo_role == 2u) {
        pm_flags |= PM_FLAG_HDR_RGB10_BIT | (1u << PM_FLAG_HDR_RT_SHIFT);
    } else if (g_vk.hdr_active || (g_vk.wcg_sdr_active && !g_vk.wcg_sdr_10bit_rt)) {
        for (uint32_t ci = 0; ci < k->ncolor && ci < 8u; ci++)
            if (k->color[ci] == VK_FORMAT_R16G16B16A16_SFLOAT)
                pm_flags |= (1u << (PM_FLAG_HDR_RT_SHIFT + ci));
    }
    if (k->rp_roaa_mode != VK_RP_ROAA_NONE) pm_flags |= PM_FLAG_ROAA;
    vk_pipe_manifest_record_live_ex(pr->vs_spv_hash, pr->fs_spv_hash, pr->vs_nwords, pr->fs_nwords,
                                    &k->color, PW_BAKED_SIZE, pm_flags);
    return true;
}

static void save_prewarm_record_live(const PipeKey *key) {
    if (!save_prewarm_enabled() || !key || !key->prog || key->prog->fetch_n) return;
    Prog *pr = key->prog;
    if (!pr->vs_spv_hash || !pr->fs_spv_hash) return;
    if (!atomic_load_explicit(&g_spw_idx.open_ok, memory_order_acquire)) {
        uint32_t cur_epoch = spw_active_epoch();
        if (!cur_epoch) return;
        pthread_mutex_lock(&g_spw_lock);
        spw_ensure_idx_and_pool_locked(cur_epoch, false);
        pthread_mutex_unlock(&g_spw_lock);
        if (!atomic_load_explicit(&g_spw_idx.open_ok, memory_order_acquire)) return;
    }
    uint64_t rh = pipe_manifest_rec_hash(pr->vs_spv_hash, pr->fs_spv_hash, &key->color, PW_BAKED_SIZE);
    bool is_res = framepace_on_title() || framepace_in_menu() || !atomic_load_explicit(&g_spw_in_scene, memory_order_acquire);
    pthread_mutex_lock(&g_spw_lock);
    SavePrewarmCtx ctx = g_spw_ctx;
    pthread_mutex_unlock(&g_spw_lock);
    (void)save_prewarm_idx_record(&g_spw_idx, &ctx, rh, is_res);
}

static void save_prewarm_flush_now(void) {
    pthread_once(&g_spw_idx_once, spw_idx_init_once);
    if (atomic_load_explicit(&g_spw_idx.open_ok, memory_order_acquire) &&
        save_prewarm_idx_is_dirty(&g_spw_idx)) {
        (void)save_prewarm_idx_save(&g_spw_idx);
    }
}

static void save_prewarm_report(const char *where) {
    SpvPrewarmPool *pool = spw_pool_get_ref();
    bool idx_open = atomic_load_explicit(&g_spw_idx.open_ok, memory_order_acquire);
    if (!pool && !idx_open) return;
    SpvPoolStats st;
    memset(&st, 0, sizeof st);
    if (pool) {
        spv_prewarm_pool_get_stats(pool, &st);
        spv_prewarm_pool_release(pool);
    }
    LOG("[save-prewarm] (%s): bursts=%u last=%llu ms (target=%u) progs(built=%u adopted=%u swept=%u) "
        "pipes(warm=%u cold=%u miss=%u adopted=%u swept=%u abort_drop=%u) idx=%u/%u vmas=%u\n",
        where ? where : "?",
        atomic_load_explicit(&g_spw_burst_count, memory_order_relaxed),
        (unsigned long long)atomic_load_explicit(&g_spw_last_burst_ms, memory_order_relaxed),
        atomic_load_explicit(&g_spw_last_burst_target, memory_order_relaxed),
        st.progs_built, st.progs_adopted, st.progs_swept,
        st.pipes_warm_built, st.pipes_cold_built, st.pipes_compile_req_misses,
        st.pipes_adopted, st.pipes_swept, st.pipes_aborted_destroyed,
        idx_open ? save_prewarm_idx_bucket_count(&g_spw_idx) : 0u,
        idx_open ? save_prewarm_idx_total_entries(&g_spw_idx) : 0u,
        vk_proc_vma_count());
}

static void save_prewarm_reset(void) {
    spw_wait_burst_workers();
    save_prewarm_flush_now();
    /* Replace pool pointer -> old pool destroys safely only when last ref (worker/sweep) drops. */
    spw_pool_replace(NULL, 0u);
    pthread_mutex_lock(&g_spw_lock);
    if (atomic_load_explicit(&g_spw_idx.open_ok, memory_order_acquire)) {
        /* Reset contents without destroying mutexes -> safe against concurrent event-thread flush. */
        save_prewarm_idx_reset(&g_spw_idx);
    }
    g_spw_idx_tried = false;
    g_spw_title_burst_started = false;
    g_spw_last_burst_was_loading = false;
    g_spw_pending_load_burst = false;
    g_spw_pending_ctx_valid = false;
    g_spw_pending_title_burst = false;
    g_spw_mount_scan_pending = (g_spw_save_root[0] != '\0');
    atomic_store_explicit(&g_spw_swept_this_load, false, memory_order_release);
    memset(&g_spw_ctx, 0, sizeof g_spw_ctx);
    atomic_store_explicit(&g_spw_in_scene, false, memory_order_release);
    atomic_store_explicit(&g_spw_env, -2, memory_order_relaxed);
    pthread_mutex_unlock(&g_spw_lock);
}
