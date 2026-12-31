// Compact region-bucketed + resident + equipped-gear prewarm index (cache/save_prewarm_idx.bin).
// References pipe_manifest.bin records strictly by 64-bit rec_hash (zero 736-byte payload duplication).
#ifndef VK_SAVE_PREWARM_IDX_H
#define VK_SAVE_PREWARM_IDX_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "save_context.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SPW_IDX_MAGIC       "BOTWSPW1"
#define SPW_IDX_VERSION     1u
#define SPW_IDX_MAX_BUCKETS 128u
#define SPW_IDX_MAX_ENTRIES 24000u
#define SPW_IDX_RESIDENT_CAP 450u
#define SPW_IDX_REGION_CAP   1800u
#define SPW_IDX_INTERIOR_CAP 1200u
#define SPW_IDX_GEAR_CAP     64u

typedef enum {
    SPW_BKT_RESIDENT      = 0, /* Global UI / Link base / deferred lighting / sky / resident VFX */
    SPW_BKT_REGION        = 1, /* MainField 500m x 500m cell (save_ctx_region_key_mainfield) */
    SPW_BKT_INTERIOR      = 2, /* Shrine / Divine Beast / AocField stage (save_ctx_region_key_interior) */
    SPW_BKT_GEAR          = 3, /* Equipped PorchItem FNV-1a hash */
    SPW_BKT_INTERIOR_CORE = 4, /* Shared interior pipelines seen in >= 2 distinct stages of same map_type */
} SpwBucketKind;

typedef struct {
    char     magic[8];
    uint32_t version;
    uint32_t bucket_count;
    uint32_t entry_count;
    int32_t  game_version;
    uint32_t baked_size;
    uint32_t driver_epoch;
    uint32_t seq_counter;
    uint32_t reserved[5];
    uint32_t payload_crc;
    uint32_t header_crc;
} SpwIdxHdr;
_Static_assert(sizeof(SpwIdxHdr) == 64, "SpwIdxHdr must stay 64 bytes");

typedef struct {
    uint8_t  kind;
    uint8_t  map_type;
    uint16_t flags;
    uint32_t last_used_seq;
    uint64_t bucket_key;
    uint32_t entry_off;
    uint32_t entry_cnt;
} SpwDiskBucket;
_Static_assert(sizeof(SpwDiskBucket) == 24, "SpwDiskBucket must stay 24 bytes");

typedef struct {
    uint8_t   kind;
    uint8_t   map_type;
    uint16_t  flags;
    uint32_t  last_used_seq;
    uint64_t  bucket_key;
    uint64_t *hashes;
    uint32_t  count;
    uint32_t  cap;
} SpwMemBucket;

/* Tracks first region each rec_hash was seen in so pipelines appearing in >= 2 distinct regions
 * are automatically promoted to SPW_BKT_RESIDENT (or SPW_BKT_INTERIOR_CORE). */
typedef struct {
    uint64_t rec_hash;
    uint64_t first_region_key;
    uint8_t  first_map_type;
    uint8_t  promoted;
} SpwSeenEntry;

typedef struct {
    char            path[1024];
    int32_t         game_version;
    uint32_t        baked_size;
    uint32_t        driver_epoch;
    uint32_t        seq_counter;
    pthread_mutex_t lock;
    pthread_mutex_t save_lock;
    bool            locks_inited;
    SpwMemBucket    buckets[SPW_IDX_MAX_BUCKETS];
    uint32_t        bucket_count;
    uint32_t        total_entries;
    SpwSeenEntry   *seen;
    size_t          seen_cap;
    size_t          seen_count;
    uint64_t        dirty_gen;
    _Atomic bool    dirty;
    _Atomic bool    open_ok;
} SavePrewarmIdx;

/* One-time mutex initialization for long-lived/static instances (never destroyed on reset). */
void save_prewarm_idx_init_static(SavePrewarmIdx *idx);
/* Opens a fresh (uninitialized) SavePrewarmIdx instance; unconditionally initializes mutexes. */
bool save_prewarm_idx_open(SavePrewarmIdx *idx, const char *path, int32_t game_version,
                           uint32_t baked_size, uint32_t driver_epoch);
/* Re-opens a static SavePrewarmIdx previously initialized via save_prewarm_idx_init_static(). */
bool save_prewarm_idx_open_static(SavePrewarmIdx *idx, const char *path, int32_t game_version,
                                  uint32_t baked_size, uint32_t driver_epoch);
/* Resets contents under save_lock+lock without destroying mutexes (safe against concurrent event-thread flush). */
void save_prewarm_idx_reset(SavePrewarmIdx *idx);
void save_prewarm_idx_close(SavePrewarmIdx *idx);
bool save_prewarm_idx_save(SavePrewarmIdx *idx);
bool save_prewarm_idx_is_dirty(const SavePrewarmIdx *idx);

/* Records a live pipeline observation for the active SavePrewarmCtx (O(1) amortized).
 * Safe to call from render thread on new Pipe creation/adoption. */
bool save_prewarm_idx_record(SavePrewarmIdx *idx, const SavePrewarmCtx *ctx, uint64_t rec_hash,
                             bool is_resident_hint);

/* Assembles a deduplicated priority-ordered list of up to max_out rec_hashes for ctx:
 *   Tier 0: SPW_BKT_RESIDENT (up to 400)
 *   Tier 1: SPW_BKT_GEAR matching ctx->gear_hashes[] (up to 300)
 *   Tier 2: Exact region/interior bucket + 8-connected overworld neighbors (or SPW_BKT_INTERIOR_CORE). */
uint32_t save_prewarm_idx_query(SavePrewarmIdx *idx, const SavePrewarmCtx *ctx,
                                uint64_t *out_hashes, uint32_t max_out);

uint32_t save_prewarm_idx_total_entries(SavePrewarmIdx *idx);
uint32_t save_prewarm_idx_bucket_count(SavePrewarmIdx *idx);

#ifdef __cplusplus
}
#endif

#endif
