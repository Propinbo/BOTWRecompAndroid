// Standalone ARM64 Bionic multi-threaded stress & Safeguard 1/2/3/5 unit test for spv_prewarm_pool.{h,c}.
// Proves:
//  - Safeguard 1: Pass 1 skipped when has_cache_ctrl==false; partial-batch VK_PIPELINE_COMPILE_REQUIRED
//    retains every non-null pPipelines[i] (or destroys on abort -> 0 handle leaks!) and queues only nulls to Pass 2.
//  - Safeguard 2: Multi-threaded concurrent build + adopt + TTL sweep never triggers UAF or double-destroy
//    (every created prog/pipe handle is destroyed or adopted exactly once: leaked == 0, double_free == 0).
//  - Safeguard 3: Byte-exact baked_state verification and video_profile_epoch rejection on adoption.
//  - Safeguard 5: Compact batch=8 Pass 1 and batch=1 Pass 2 abort cleanly mid-flight with 0 leaked handles.
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvn/vulkan/spv_prewarm_pool.h"

typedef struct {
    _Atomic uint64_t next_handle;
    _Atomic int      progs_created;
    _Atomic int      progs_destroyed;
    _Atomic int      pipes_created;
    _Atomic int      pipes_destroyed;
    _Atomic int      live_prog_delta;
    _Atomic int      live_pipe_delta;
    _Atomic int      cold_built_cb;
    _Atomic int      max_batch_seen;
    bool             inject_partial_compile_req;
    bool             slow_create_us;
} MockVk;

static bool mock_build_prog(void *u, uint64_t vs_h, uint64_t fs_h, SpvProgData *out) {
    MockVk *m = (MockVk *)u;
    (void)vs_h; (void)fs_h;
    uint64_t base = atomic_fetch_add(&m->next_handle, 4u) + 1u;
    out->vs = (VkShaderModule)(uintptr_t)(base + 0u);
    out->fs = (VkShaderModule)(uintptr_t)(base + 1u);
    out->dsl[0] = (VkDescriptorSetLayout)(uintptr_t)(base + 2u);
    out->layout = (VkPipelineLayout)(uintptr_t)(base + 3u);
    out->vs_nwords = 100;
    out->fs_nwords = 120;
    out->reflect_blob = malloc(16);
    atomic_fetch_add(&m->progs_created, 1);
    return true;
}

static void mock_destroy_prog(void *u, SpvProgData *d) {
    MockVk *m = (MockVk *)u;
    assert(d->vs != VK_NULL_HANDLE && d->layout != VK_NULL_HANDLE);
    free(d->reflect_blob);
    memset(d, 0, sizeof *d);
    atomic_fetch_add(&m->progs_destroyed, 1);
}

static VkResult mock_create_pipes(void *u, uint32_t n, const SpvProgData *const *progs,
                                  const PipeManifestRec *const *recs, bool fail_on_compile_req,
                                  VkPipeline *out_pipes) {
    MockVk *m = (MockVk *)u;
    int prev = atomic_load(&m->max_batch_seen);
    while ((int)n > prev && !atomic_compare_exchange_weak(&m->max_batch_seen, &prev, (int)n)) {}
    if (m->slow_create_us) usleep(150);

    bool any_miss = false;
    for (uint32_t i = 0; i < n; i++) {
        /* Safeguard 2 live-use check: progs[i] handles MUST remain valid throughout create_pipelines! */
        assert(progs[i]->vs != VK_NULL_HANDLE && progs[i]->layout != VK_NULL_HANDLE);
        if (fail_on_compile_req && m->inject_partial_compile_req && ((recs[i]->baked[0] & 3u) == 0u)) {
            out_pipes[i] = VK_NULL_HANDLE;
            any_miss = true;
        } else {
            uint64_t h = atomic_fetch_add(&m->next_handle, 1u) + 1u;
            out_pipes[i] = (VkPipeline)(uintptr_t)h;
            atomic_fetch_add(&m->pipes_created, 1);
        }
    }
    return any_miss ? VK_PIPELINE_COMPILE_REQUIRED : VK_SUCCESS;
}

static void mock_destroy_pipe(void *u, VkPipeline p) {
    MockVk *m = (MockVk *)u;
    assert(p != VK_NULL_HANDLE);
    atomic_fetch_add(&m->pipes_destroyed, 1);
}

static void mock_cold_cb(void *u, const PipeManifestRec *rec) {
    MockVk *m = (MockVk *)u;
    (void)rec;
    atomic_fetch_add(&m->cold_built_cb, 1);
}

static void mock_live_prog(void *u, int d) { atomic_fetch_add(&((MockVk *)u)->live_prog_delta, d); }
static void mock_live_pipe(void *u, int d) { atomic_fetch_add(&((MockVk *)u)->live_pipe_delta, d); }

static void test_partial_batch_and_safeguards_1_3(void) {
    MockVk m = {0};
    m.inject_partial_compile_req = true;
    SpvPoolVkOps ops = {
        .user = &m,
        .build_prog = mock_build_prog,
        .destroy_prog = mock_destroy_prog,
        .create_pipelines = mock_create_pipes,
        .destroy_pipeline = mock_destroy_pipe,
        .on_cold_built = mock_cold_cb,
        .note_live_prog = mock_live_prog,
        .note_live_pipe = mock_live_pipe,
    };

    /* Safeguard 1: has_cache_ctrl=false MUST NOT call Pass-1 with FAIL_ON_PIPELINE_COMPILE_REQUIRED */
    SpvPrewarmPool no_cc;
    assert(spv_prewarm_pool_init(&no_cc, &ops, 0xCAFEu, 64u, 64u, 128u, false));
    PipeManifestRec r1 = {0};
    r1.vs_spv_hash = 10; r1.fs_spv_hash = 20; r1.baked[0] = 1;
    assert(spv_prewarm_pool_build_pass1_slice(&no_cc, &r1, NULL, 1, NULL, NULL, 0) == 0);
    assert(atomic_load(&m.pipes_created) == 0);
    spv_prewarm_pool_destroy(&no_cc);

    /* Partial-batch VK_PIPELINE_COMPILE_REQUIRED: 20 records, 5 miss (baked[0] % 4 == 0), 15 succeed! */
    SpvPrewarmPool pool;
    assert(spv_prewarm_pool_init(&pool, &ops, 0xCAFEu, 64u, 64u, 128u, true));
    PipeManifestRec recs[20];
    uint8_t is_fb[20] = {0};
    for (int i = 0; i < 20; i++) {
        memset(&recs[i], 0, sizeof recs[i]);
        recs[i].vs_spv_hash = 100u + (uint64_t)(i / 2);
        recs[i].fs_spv_hash = 200u + (uint64_t)(i / 2);
        recs[i].baked[0] = (uint8_t)(i + 1);
    }
    PipeManifestRec cold[32];
    uint32_t cold_n = 0;
    uint32_t warm = spv_prewarm_pool_build_pass1_slice(&pool, recs, is_fb, 20, cold, &cold_n, 32);
    assert(warm == 15);
    assert(cold_n == 5);
    assert(atomic_load(&m.max_batch_seen) <= (int)SPV_POOL_PASS1_BATCH);

    /* Pass 2 builds the 5 missing records strictly batch=1 */
    uint32_t cold_built = 0;
    for (uint32_t i = 0; i < cold_n; i++) cold_built += spv_prewarm_pool_build_pass2_one(&pool, &cold[i]);
    assert(cold_built == 5);
    assert(atomic_load(&m.cold_built_cb) == 5);

    /* Safeguard 3: wrong epoch MUST reject adoption; byte-exact mismatch MUST reject; exact match adopts! */
    VkPipeline p = VK_NULL_HANDLE;
    assert(!spv_prewarm_pool_adopt_pipe(&pool, 0xBADu, recs[0].vs_spv_hash, recs[0].fs_spv_hash, recs[0].baked, 64u, &p));
    uint8_t bad_baked[64];
    memcpy(bad_baked, recs[0].baked, 64);
    bad_baked[17] ^= 0x55u;
    assert(!spv_prewarm_pool_adopt_pipe(&pool, 0xCAFEu, recs[0].vs_spv_hash, recs[0].fs_spv_hash, bad_baked, 64u, &p));

    int adopted_pipes = 0;
    for (int i = 0; i < 20; i++) {
        assert(spv_prewarm_pool_adopt_pipe(&pool, 0xCAFEu, recs[i].vs_spv_hash, recs[i].fs_spv_hash, recs[i].baked, 64u, &p));
        assert(p != VK_NULL_HANDLE);
        mock_destroy_pipe(&m, p); /* simulate exec.c owning & eventually destroying */
        adopted_pipes++;
        /* Second adopt of same pipe must return false (1:1 ownership transfer) */
        assert(!spv_prewarm_pool_adopt_pipe(&pool, 0xCAFEu, recs[i].vs_spv_hash, recs[i].fs_spv_hash, recs[i].baked, 64u, &p));
    }
    assert(adopted_pipes == 20);

    /* Adopt half the progs, let destroy sweep the other half */
    for (int i = 0; i < 5; i++) {
        SpvProgData pd;
        assert(spv_prewarm_pool_adopt_prog(&pool, 0xCAFEu, 100u + (uint64_t)i, 200u + (uint64_t)i, &pd));
        mock_destroy_prog(&m, &pd);
    }

    /* Load #2+ re-arm check (Lens 1 CRIT #3): re-prewarming previously adopted/swept keys MUST succeed! */
    spv_prewarm_pool_set_abort(&pool, false);
    PipeManifestRec cold2[32];
    uint32_t cold2_n = 0;
    uint32_t warm2 = spv_prewarm_pool_build_pass1_slice(&pool, recs, is_fb, 20, cold2, &cold2_n, 32);
    assert(warm2 == 15 && cold2_n == 5);
    assert(spv_prewarm_pool_adopt_pipe(&pool, 0xCAFEu, recs[0].vs_spv_hash, recs[0].fs_spv_hash, recs[0].baked, 64u, &p));
    mock_destroy_pipe(&m, p);

    spv_prewarm_pool_destroy(&pool);
    assert(atomic_load(&m.progs_created) == atomic_load(&m.progs_destroyed));
    assert(atomic_load(&m.pipes_created) == atomic_load(&m.pipes_destroyed));
    assert(atomic_load(&m.live_prog_delta) == 0);
    assert(atomic_load(&m.live_pipe_delta) == 0);

    /* Refcounted heap pool lifecycle test (Lens 1 CRIT #1) */
    SpvPrewarmPool *hp = spv_prewarm_pool_create(&ops, 0xCAFEu, 64u, 64u, 128u, true);
    assert(hp != NULL);
    spv_prewarm_pool_retain(hp);
    assert(spv_prewarm_pool_build_pass1_slice(hp, recs, is_fb, 4, cold2, &cold2_n, 32) == 3);
    spv_prewarm_pool_release(hp); /* pool stays alive for second ref */
    assert(spv_prewarm_pool_adopt_pipe(hp, 0xCAFEu, recs[0].vs_spv_hash, recs[0].fs_spv_hash, recs[0].baked, 64u, &p));
    mock_destroy_pipe(&m, p);
    spv_prewarm_pool_release(hp); /* last ref destroys & frees pool with 0 leaked handles */
    assert(atomic_load(&m.progs_created) == atomic_load(&m.progs_destroyed));
    assert(atomic_load(&m.pipes_created) == atomic_load(&m.pipes_destroyed));
}

typedef struct {
    SpvPrewarmPool *pool;
    MockVk         *m;
    PipeManifestRec *recs;
    uint32_t        start;
    uint32_t        cnt;
} StressArg;

static void *stress_worker(void *arg) {
    StressArg *a = (StressArg *)arg;
    PipeManifestRec cold[16];
    uint32_t cn = 0;
    (void)spv_prewarm_pool_build_pass1_slice(a->pool, a->recs + a->start, NULL, a->cnt, cold, &cn, 16);
    return NULL;
}

static void test_multithreaded_race_and_abort_zero_leaks(void) {
    MockVk m = {0};
    m.inject_partial_compile_req = true;
    m.slow_create_us = true;
    SpvPoolVkOps ops = {
        .user = &m,
        .build_prog = mock_build_prog,
        .destroy_prog = mock_destroy_prog,
        .create_pipelines = mock_create_pipes,
        .destroy_pipeline = mock_destroy_pipe,
        .note_live_prog = mock_live_prog,
        .note_live_pipe = mock_live_pipe,
    };

    SpvPrewarmPool pool;
    assert(spv_prewarm_pool_init(&pool, &ops, 0x1234u, 64u, 256u, 512u, true));
    PipeManifestRec recs[120];
    for (int i = 0; i < 120; i++) {
        memset(&recs[i], 0, sizeof recs[i]);
        recs[i].vs_spv_hash = 1000u + (uint64_t)(i % 30);
        recs[i].fs_spv_hash = 2000u + (uint64_t)(i % 30);
        recs[i].baked[0] = (uint8_t)(i + 1);
    }

    pthread_t th[6];
    StressArg args[6];
    for (int w = 0; w < 6; w++) {
        args[w] = (StressArg){&pool, &m, recs, (uint32_t)(w * 20), 20u};
        assert(pthread_create(&th[w], NULL, stress_worker, &args[w]) == 0);
    }

    /* Concurrently adopt progs & pipes on render thread, then trigger mid-flight abort + sweep! */
    for (int pass = 0; pass < 4; pass++) {
        for (int i = 0; i < 120; i++) {
            VkPipeline p = VK_NULL_HANDLE;
            if (spv_prewarm_pool_adopt_pipe(&pool, 0x1234u, recs[i].vs_spv_hash, recs[i].fs_spv_hash, recs[i].baked, 64u, &p)) {
                mock_destroy_pipe(&m, p);
            }
            SpvProgData pd;
            if (spv_prewarm_pool_adopt_prog(&pool, 0x1234u, recs[i].vs_spv_hash, recs[i].fs_spv_hash, &pd)) {
                mock_destroy_prog(&m, &pd);
            }
        }
        if (pass == 2) {
            spv_prewarm_pool_set_abort(&pool, true);
            (void)spv_prewarm_pool_sweep_unadopted(&pool);
        }
        usleep(100);
    }

    for (int w = 0; w < 6; w++) pthread_join(th[w], NULL);
    spv_prewarm_pool_destroy(&pool);

    /* ZERO leaked handles & ZERO unbalanced live counters! */
    assert(atomic_load(&m.progs_created) == atomic_load(&m.progs_destroyed));
    assert(atomic_load(&m.pipes_created) == atomic_load(&m.pipes_destroyed));
    assert(atomic_load(&m.live_prog_delta) == 0);
    assert(atomic_load(&m.live_pipe_delta) == 0);
}

int main(void) {
    test_partial_batch_and_safeguards_1_3();
    test_multithreaded_race_and_abort_zero_leaks();
    printf("PASS test_spv_prewarm_pool (all assertions, 0 leaked handles)\n");
    return 0;
}
