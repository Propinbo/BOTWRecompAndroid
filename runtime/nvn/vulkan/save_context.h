// Strictly read-only BOTW save-slot context extractor for Stage S19 Save-Aware Prewarm.
// Parses 0x4730 save binaries (option.sav, caption.sav, game_data.sav) via O(log N) binary search
// using ONLY O_RDONLY | O_CLOEXEC or const in-memory buffers (zero write syscalls anywhere).
// Outputs purely numeric / FNV-1a-hashed context keys (zero Nintendo IP strings persisted).
#ifndef VK_SAVE_CONTEXT_H
#define VK_SAVE_CONTEXT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SAVE_CTX_MAX_GEAR 8u

typedef enum {
    SAVE_MAP_MAINFIELD        = 0,
    SAVE_MAP_CDUNGEON         = 1,
    SAVE_MAP_MAINFIELDDUNGEON = 2,
    SAVE_MAP_AOCFIELD         = 3,
} SaveMapType;

typedef struct {
    uint8_t  valid;
    uint8_t  map_type;       /* SaveMapType */
    uint8_t  time_bucket;    /* 0=night (0..75, 285..360), 1=day (75..285) */
    uint8_t  n_gear;         /* 0..SAVE_CTX_MAX_GEAR */
    int16_t  grid_x;         /* MainField: floor((x + 5000.0f) / 500.0f), clamped [-16, 31] */
    int16_t  grid_z;         /* MainField: floor((z + 4000.0f) / 500.0f), clamped [-16, 31] */
    int32_t  slot_idx;       /* 0..7 when known, else -1 */
    uint32_t map_unit_hash;  /* FNV-1a 32-bit hash of PlayerSavePosMapName */
    uint32_t district_hash;  /* FNV-1a 32-bit hash of SaveDistrictName (from caption.sav if available) */
    uint32_t weather_hash;   /* FNV-1a 32-bit hash of climateWeather/climateWeather2 prefix */
    uint32_t gear_hashes[SAVE_CTX_MAX_GEAR]; /* Sorted unique FNV-1a 32-bit hashes of equipped PorchItem names */
    uint64_t region_key;     /* Canonical bucket ID: MainField (grid_x, grid_z) or interior (map_type, map_unit_hash) */
} SavePrewarmCtx;

/* Deterministic 32-bit FNV-1a string hash (never returns 0 for non-empty strings). */
uint32_t save_ctx_fnv1a_str(const char *s);

/* Canonical region bucket key for MainField (grid_x, grid_z) cell (enables 8-neighbor lookup). */
uint64_t save_ctx_region_key_mainfield(int16_t gx, int16_t gz);

/* Canonical region bucket key for interior stages (CDungeon / MainFieldDungeon / AocField). */
uint64_t save_ctx_region_key_interior(uint8_t map_type, uint32_t map_unit_hash);

/* Returns true iff buf[0..size) contains a complete, terminated 0x4730 BOTW save payload. */
bool save_ctx_buffer_is_complete(const uint8_t *buf, size_t size);

/* Parse an in-memory game_data.sav buffer (strictly const, zero I/O). opt_caption may be NULL. */
bool save_ctx_parse_game_buffer(const uint8_t *buf, size_t size, const SavePrewarmCtx *opt_caption,
                                SavePrewarmCtx *out);

/* Parse an in-memory caption.sav buffer to extract district_hash / timestamp / hard_mode / deleted flags. */
bool save_ctx_parse_caption_buffer(const uint8_t *buf, size_t size, uint64_t *out_save_time,
                                   bool *out_deleted, bool *out_hard_mode, uint32_t *out_district_hash);

/* Strictly O_RDONLY | O_CLOEXEC read & parse of a single game_data.sav file (plus optional sibling caption.sav). */
bool save_ctx_parse_file_ro(const char *game_sav_path, const char *opt_caption_path, SavePrewarmCtx *out);

/* Strictly O_RDONLY | O_CLOEXEC scan of save_0 directory: selects newest non-deleted slot matching
 * option.sav IsLastPlayHardMode (or newest overall if option.sav absent) and parses its game_data.sav. */
bool save_ctx_scan_dir_ro(const char *save_root, SavePrewarmCtx *out);

/* Equality helper for deciding whether a manual slot load changed the prewarm target. */
bool save_ctx_same_target(const SavePrewarmCtx *a, const SavePrewarmCtx *b);

#ifdef __cplusplus
}
#endif

#endif
