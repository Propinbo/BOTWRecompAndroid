// Content-addressed RAM staging pools (SpvProgPool + SpvPipePool) for Stage S19 Save-Aware Prewarm.
// Breaks pipeline_prewarm.inc's guest-address chicken-and-egg lock by pre-instantiating live
// VkShaderModule / VkPipelineLayout / VkPipeline handles strictly by (vs_spv_hash, fs_spv_hash, baked PipeKey)
// during Title / Loading screens, then O(1)-adopting them on first 3D gameplay draw.
//
// Enforces Reviewer Safeguards 1, 2, 3, and 5:
//  - Safeguard 1: Pass-1 VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT strictly gated on
//    has_cache_ctrl; partial-batch VK_PIPELINE_COMPILE_REQUIRED stores every non-null pPipelines[i]
//    (or destroys on abort -> zero leaks) and queues only VK_NULL_HANDLE entries to Pass 2.
//  - Safeguard 2: Shared reflection/layout builder callback + atomic build_refs preventing any UAF
//    between exec.c adoption/eviction and concurrent worker vkCreateGraphicsPipelines calls.
//  - Safeguard 3: Byte-exact (vs_spv_hash, fs_spv_hash, baked[0..baked_size)) + video_profile_epoch check
//    on adoption (never hash-only).
//  - Safeguard 5: Compact Pass-1 batch=8, Pass-2 cold batch=1, abort_burst checked before every call.
#ifndef VK_SPV_PREWARM_POOL_H
#define VK_SPV_PREWARM_POOL_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if !defined(VK_VERSION_1_0)
#include <vulkan/vulkan_core.h>
#endif

#include "pipe_manifest.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SPV_PROG_POOL_CAP     2048u /* power of 2 */
#define SPV_PIPE_POOL_MAX_CAP 4096u /* power of 2 */
#define SPV_POOL_PASS1_BATCH  8u    /* Safeguard 5: compact ~1-2 ms batch for instant burst exit */
#define SPV_POOL_PASS2_CAP    32u   /* Safeguard 5: bounded cold pre-build per load (batch=1) */

typedef struct {
    VkShaderModule        vs;
    VkShaderModule        fs;
    VkDescriptorSetLayout dsl[2];
    VkPipelineLayout      layout;
    uint32_t              vs_nwords;
    uint32_t              fs_nwords;
    /* Opaque reflection/descriptor-plan blob populated by ops->build_prog (owned by slot until adopted). */
    void                 *reflect_blob;
} SpvProgData;

/* Shared Vulkan/exec.c callbacks so SpvPrewarmPool uses the EXACT same reflection, dynamic-UBO,
 * VkPipelineLayout, and vk_exec_build_gpipe_ci() path as exec.c (and can be mocked in unit tests). */
typedef struct {
    void *user;
    /* Inflate SPIR-V from shader_cache.pack, reflect, create VkShaderModule + VkDescriptorSetLayout[2] +
     * VkPipelineLayout via exec.c's exact helper, and populate *out. Returns true on success. */
    bool (*build_prog)(void *user, uint64_t vs_spv_hash, uint64_t fs_spv_hash, SpvProgData *out);
    void (*destroy_prog)(void *user, SpvProgData *data);

    /* Build n pipelines (n <= SPV_POOL_PASS1_BATCH) using each item's prog + baked PipeKey.
     * When fail_on_compile_req is true, sets VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT.
     * Must always fill out_pipes[0..n-1] (non-null for built handles, VK_NULL_HANDLE for misses/failures). */
    VkResult (*create_pipelines)(void *user, uint32_t n, const SpvProgData *const *progs,
                                 const PipeManifestRec *const *recs, bool fail_on_compile_req,
                                 VkPipeline *out_pipes);
    void (*destroy_pipeline)(void *user, VkPipeline pipe);

    /* Optional record validator called BEFORE prog build / create_pipelines so unsupported records
     * are cleanly skipped instead of being misclassified as VK_PIPELINE_COMPILE_REQUIRED misses. */
    bool (*validate_rec)(void *user, const PipeManifestRec *rec);

    /* Optional callback when Pass 2 cold-builds a previously uncompiled record (marks compiled in manifest). */
    void (*on_cold_built)(void *user, const PipeManifestRec *rec);

    /* Optional live-counter hooks (exec.c live_programs / live_gpipes). */
    void (*note_live_prog)(void *user, int delta);
    void (*note_live_pipe)(void *user, int delta);

    /* Optional resource guard callback (returns false when MemAvailable < floor or VMAs >= ceiling). */
    bool (*resources_ok)(void *user);
} SpvPoolVkOps;

typedef struct {
    uint64_t    vs_spv_hash;
    uint64_t    fs_spv_hash;
    uint32_t    state;      /* 0=EMPTY, 1=BUILDING, 2=READY, 3=ADOPTED, 4=FAILED, 5=DESTROYING */
    int32_t     build_refs; /* Safeguard 2: active workers inside create_pipelines using this prog */
    SpvProgData data;
} SpvProgSlot;

typedef struct {
    uint64_t   rec_hash;
    uint64_t   vs_spv_hash;
    uint64_t   fs_spv_hash;
    uint32_t   state; /* 0=EMPTY, 1=READY, 2=ADOPTED */
    VkPipeline pipe;
    uint8_t    baked[PIPE_MANIFEST_BAKED_MAX];
} SpvPipeSlot;

typedef struct {
    uint32_t progs_built;
    uint32_t progs_adopted;
    uint32_t progs_swept;
    uint32_t pipes_warm_built;
    uint32_t pipes_cold_built;
    uint32_t pipes_compile_req_misses;
    uint32_t pipes_adopted;
    uint32_t pipes_swept;
    uint32_t pipes_aborted_destroyed;
} SpvPoolStats;

typedef struct {
    SpvPoolVkOps    ops;
    uint32_t        video_profile_epoch;
    uint32_t        baked_size;
    uint32_t        pipe_limit;
    uint32_t        prog_limit;
    bool            has_cache_ctrl; /* Safeguard 1: mirrors g_vk.pipe_cache_ctrl */

    pthread_mutex_t prog_lock;
    pthread_cond_t  prog_cond;
    SpvProgSlot    *progs;
    uint32_t        prog_cap;
    uint32_t        prog_live;

    pthread_mutex_t pipe_lock;
    SpvPipeSlot    *pipes;
    uint32_t        pipe_cap;
    uint32_t        pipe_live;

    _Atomic bool    abort_burst;
    _Atomic uint32_t stat_progs_built;
    _Atomic uint32_t stat_progs_adopted;
    _Atomic uint32_t stat_progs_swept;
    _Atomic uint32_t stat_pipes_warm_built;
    _Atomic uint32_t stat_pipes_cold_built;
    _Atomic uint32_t stat_pipes_compile_req_misses;
    _Atomic uint32_t stat_pipes_adopted;
    _Atomic uint32_t stat_pipes_swept;
    _Atomic uint32_t stat_pipes_aborted_destroyed;
    _Atomic uint32_t refs; /* Refcount for heap-allocated pools (spv_prewarm_pool_create/retain/release) */
    _Atomic bool     inited;
} SpvPrewarmPool;

/* Refcounted heap lifecycle (zero UAF across epoch swaps, concurrent workers, sweep, and render thread). */
SpvPrewarmPool *spv_prewarm_pool_create(const SpvPoolVkOps *ops, uint32_t video_profile_epoch,
                                        uint32_t baked_size, uint32_t prog_limit, uint32_t pipe_limit,
                                        bool has_cache_ctrl);
void spv_prewarm_pool_retain(SpvPrewarmPool *pool);
void spv_prewarm_pool_release(SpvPrewarmPool *pool);

bool spv_prewarm_pool_init(SpvPrewarmPool *pool, const SpvPoolVkOps *ops, uint32_t video_profile_epoch,
                           uint32_t baked_size, uint32_t prog_limit, uint32_t pipe_limit, bool has_cache_ctrl);

/* Destroys all unadopted Vulkan handles and frees tables. Must be called after burst workers exit. */
void spv_prewarm_pool_destroy(SpvPrewarmPool *pool);

/* Signals burst workers to stop before their next batch/call (Safeguard 5). */
void spv_prewarm_pool_set_abort(SpvPrewarmPool *pool, bool abort);

/* Worker helper: processes a slice of PipeManifestRecs in Pass 1 (batch=8, fail_on_compile_req if has_cache_ctrl).
 * Any VK_PIPELINE_COMPILE_REQUIRED misses from non-fallback recs (is_fallback[i]==0) are appended to
 * out_cold_recs[0..*io_cold_n) up to max_cold for optional Pass 2. Returns number of warm pipelines stored. */
uint32_t spv_prewarm_pool_build_pass1_slice(SpvPrewarmPool *pool, const PipeManifestRec *recs,
                                            const uint8_t *is_fallback, uint32_t n,
                                            PipeManifestRec *out_cold_recs, uint32_t *io_cold_n, uint32_t max_cold);

/* Worker helper: Pass 2 bounded cold pre-build (strictly batch=1, checking abort_burst before every call).
 * Returns number of cold pipelines built & stored. */
uint32_t spv_prewarm_pool_build_pass2_one(SpvPrewarmPool *pool, const PipeManifestRec *rec);

/* Render-thread O(1) adoption for Prog (transfers ownership ONLY when state==READY && build_refs==0; Safeguard 2). */
bool spv_prewarm_pool_adopt_prog(SpvPrewarmPool *pool, uint32_t active_epoch,
                                 uint64_t vs_spv_hash, uint64_t fs_spv_hash, SpvProgData *out);

/* Fast check whether (vs_spv_hash, fs_spv_hash) is READY & adoptable in SpvProgPool. */
bool spv_prewarm_pool_has_prog(SpvPrewarmPool *pool, uint32_t active_epoch,
                               uint64_t vs_spv_hash, uint64_t fs_spv_hash);

/* Render-thread O(1) adoption for Pipe (byte-exact match + active_epoch check; Safeguard 3). */
bool spv_prewarm_pool_adopt_pipe(SpvPrewarmPool *pool, uint32_t active_epoch,
                                 uint64_t vs_spv_hash, uint64_t fs_spv_hash,
                                 const void *baked, uint32_t baked_size, VkPipeline *out_pipe);

/* Sweeps and destroys all remaining unadopted pipes and unreferenced progs (90s TTL / memory pressure). */
uint32_t spv_prewarm_pool_sweep_unadopted(SpvPrewarmPool *pool);

void spv_prewarm_pool_get_stats(const SpvPrewarmPool *pool, SpvPoolStats *out);

#ifdef __cplusplus
}
#endif

#endif
