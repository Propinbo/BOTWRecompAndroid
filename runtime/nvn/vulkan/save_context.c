// Strictly read-only BOTW 0x4730 save-slot context extractor for Stage S19 Save-Aware Prewarm.
// HARD INVARIANT: This translation unit contains ZERO write/create/truncate/rename/unlink syscalls.
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "save_context.h"

#define SAV_VERSION      0x4730u
#define SAV_MAGIC1       0xFFFFFFFFu
#define SAV_MAGIC2       1u
#define SAV_MAX_GAME_SZ  (4u << 20)
#define SAV_MAX_CAP_SZ   (256u << 10)
#define SAV_HDR_BYTES    12u
#define SAV_PAIR_BYTES   8u
#define SAV_SLOTS        8

/* Standard IEEE 802.3 CRC32 (matches botw_name_hash / zlib.crc32). */
static uint32_t sav_crc32_str(const char *s) {
    uint32_t crc = 0xFFFFFFFFu;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        crc ^= (uint32_t)(*p);
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

uint32_t save_ctx_fnv1a_str(const char *s) {
    if (!s || !*s) return 0u;
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= (uint32_t)(*p);
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static uint32_t sav_fnv1a_u32s(const uint32_t *vals, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        uint32_t v = vals[i];
        for (int b = 0; b < 4; b++) {
            h ^= (v >> (b * 8)) & 0xFFu;
            h *= 16777619u;
        }
    }
    return h ? h : 1u;
}

uint64_t save_ctx_region_key_mainfield(int16_t gx, int16_t gz) {
    uint16_t ux = (uint16_t)(gx + 128);
    uint16_t uz = (uint16_t)(gz + 128);
    return ((uint64_t)SAVE_MAP_MAINFIELD << 56) | ((uint64_t)ux << 16) | (uint64_t)uz;
}

uint64_t save_ctx_region_key_interior(uint8_t map_type, uint32_t map_unit_hash) {
    return ((uint64_t)map_type << 56) | (uint64_t)map_unit_hash;
}

static inline uint32_t rd_le32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

static inline float u32_to_f32(uint32_t u) {
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

bool save_ctx_buffer_is_complete(const uint8_t *buf, size_t size) {
    if (!buf || size < SAV_HDR_BYTES + 4u || size > SAV_MAX_GAME_SZ) return false;
    if (rd_le32(buf + 0) != SAV_VERSION || rd_le32(buf + 4) != SAV_MAGIC1 || rd_le32(buf + 8) != SAV_MAGIC2)
        return false;
    /* Body after 12-byte header consists of N 8-byte {crc, val} pairs followed by a 4-byte 0xffffffff terminator
     * (some tools pad to 8 bytes with an extra 0xffffffff word). Verify terminator sits at the end. */
    size_t body = size - SAV_HDR_BYTES;
    if (body < 4u) return false;
    if ((body % SAV_PAIR_BYTES) == 4u) {
        return rd_le32(buf + size - 4u) == SAV_MAGIC1;
    }
    if ((body % SAV_PAIR_BYTES) == 0u && body >= 8u) {
        uint32_t w0 = rd_le32(buf + size - 8u);
        uint32_t w1 = rd_le32(buf + size - 4u);
        return w0 == SAV_MAGIC1 && (w1 == SAV_MAGIC1 || w1 == 0u);
    }
    return false;
}

static size_t sav_pair_count(const uint8_t *buf, size_t size) {
    if (!save_ctx_buffer_is_complete(buf, size)) return 0;
    size_t body = size - SAV_HDR_BYTES;
    size_t n = (body - 4u) / SAV_PAIR_BYTES;
    while (n > 0 && rd_le32(buf + SAV_HDR_BYTES + (n - 1u) * SAV_PAIR_BYTES) == SAV_MAGIC1) n--;
    return n;
}

/* O(log N) binary search for the FIRST occurrence of crc in sorted {u32 crc, u32 val} table,
 * with linear fallback if a modded/edited save happens to be unsorted. */
static bool sav_find_range(const uint8_t *buf, size_t npairs, uint32_t crc, size_t *out_first, size_t *out_count) {
    if (!npairs) return false;
    size_t lo = 0, hi = npairs;
    while (lo < hi) {
        size_t mid = lo + ((hi - lo) >> 1);
        uint32_t mc = rd_le32(buf + SAV_HDR_BYTES + mid * SAV_PAIR_BYTES);
        if (mc < crc) lo = mid + 1u;
        else hi = mid;
    }
    if (lo < npairs && rd_le32(buf + SAV_HDR_BYTES + lo * SAV_PAIR_BYTES) == crc) {
        size_t end = lo + 1u;
        while (end < npairs && rd_le32(buf + SAV_HDR_BYTES + end * SAV_PAIR_BYTES) == crc) end++;
        *out_first = lo;
        *out_count = end - lo;
        return true;
    }
    /* Linear fallback for unsorted / modded saves. */
    for (size_t i = 0; i < npairs; i++) {
        if (rd_le32(buf + SAV_HDR_BYTES + i * SAV_PAIR_BYTES) == crc) {
            size_t end = i + 1u;
            while (end < npairs && rd_le32(buf + SAV_HDR_BYTES + end * SAV_PAIR_BYTES) == crc) end++;
            *out_first = i;
            *out_count = end - i;
            return true;
        }
    }
    return false;
}

static bool sav_read_u32(const uint8_t *buf, size_t npairs, uint32_t crc, uint32_t *out) {
    size_t first = 0, cnt = 0;
    if (!sav_find_range(buf, npairs, crc, &first, &cnt) || cnt < 1u) return false;
    *out = rd_le32(buf + SAV_HDR_BYTES + first * SAV_PAIR_BYTES + 4u);
    return true;
}

static bool sav_read_str(const uint8_t *buf, size_t npairs, uint32_t crc, size_t word_off, size_t max_words,
                         char *out, size_t out_cap) {
    if (!out || !out_cap) return false;
    out[0] = '\0';
    size_t first = 0, cnt = 0;
    if (!sav_find_range(buf, npairs, crc, &first, &cnt)) return false;
    if (word_off >= cnt) return false;
    size_t nwords = cnt - word_off;
    if (nwords > max_words) nwords = max_words;
    size_t pos = 0;
    for (size_t i = 0; i < nwords && pos + 1u < out_cap; i++) {
        uint32_t w = rd_le32(buf + SAV_HDR_BYTES + (first + word_off + i) * SAV_PAIR_BYTES + 4u);
        for (int b = 0; b < 4 && pos + 1u < out_cap; b++) {
            char ch = (char)((w >> (b * 8)) & 0xFFu);
            if (ch == '\0') {
                out[pos] = '\0';
                return true;
            }
            if ((unsigned char)ch < 0x20u || (unsigned char)ch >= 0x7Fu) {
                out[pos] = '\0';
                return pos > 0;
            }
            out[pos++] = ch;
        }
    }
    out[pos] = '\0';
    return pos > 0;
}

static uint8_t *sav_read_file_ro(const char *path, size_t max_bytes, size_t *out_size) {
    if (!path || !*path || !out_size) return NULL;
    *out_size = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat sb;
    if (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_size < (off_t)(SAV_HDR_BYTES + 4u) ||
        (uint64_t)sb.st_size > max_bytes) {
        close(fd);
        return NULL;
    }
    size_t sz = (size_t)sb.st_size;
    uint8_t *buf = (uint8_t *)malloc(sz);
    if (!buf) {
        close(fd);
        return NULL;
    }
    size_t got = 0;
    while (got < sz) {
        ssize_t n = read(fd, buf + got, sz - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(fd);
    if (got != sz) {
        free(buf);
        return NULL;
    }
    *out_size = sz;
    return buf;
}

typedef struct {
    uint32_t del, hard, tlo, thi, dist;
    uint32_t pos, mtype, mname, time, day, cw1, cw2, pitem, peq;
    uint32_t opt_hard;
} SavCrcTable;

static SavCrcTable g_sav_crcs;
static pthread_once_t g_sav_crcs_once = PTHREAD_ONCE_INIT;

static void sav_crcs_init(void) {
    g_sav_crcs.del      = sav_crc32_str("IsLogicalDelete");
    g_sav_crcs.hard     = sav_crc32_str("AoC_HardMode_Enabled");
    g_sav_crcs.tlo      = sav_crc32_str("LastSaveTime_Lower");
    g_sav_crcs.thi      = sav_crc32_str("LastSaveTime_Upper");
    g_sav_crcs.dist     = sav_crc32_str("SaveDistrictName");
    g_sav_crcs.pos      = sav_crc32_str("PlayerSavePos");
    g_sav_crcs.mtype    = sav_crc32_str("PlayerSavePosMapType");
    g_sav_crcs.mname    = sav_crc32_str("PlayerSavePosMapName");
    g_sav_crcs.time     = sav_crc32_str("WM_Time");
    g_sav_crcs.day      = sav_crc32_str("WM_DaytimeFlag");
    g_sav_crcs.cw1      = sav_crc32_str("climateWeather");
    g_sav_crcs.cw2      = sav_crc32_str("climateWeather2");
    g_sav_crcs.pitem    = sav_crc32_str("PorchItem");
    g_sav_crcs.peq      = sav_crc32_str("PorchItem_EquipFlag");
    g_sav_crcs.opt_hard = sav_crc32_str("IsLastPlayHardMode");
}

bool save_ctx_parse_caption_buffer(const uint8_t *buf, size_t size, uint64_t *out_save_time,
                                   bool *out_deleted, bool *out_hard_mode, uint32_t *out_district_hash) {
    size_t npairs = sav_pair_count(buf, size);
    if (!npairs) return false;
    pthread_once(&g_sav_crcs_once, sav_crcs_init);
    uint32_t del = 0, hard = 0, tlo = 0, thi = 0;
    (void)sav_read_u32(buf, npairs, g_sav_crcs.del, &del);
    (void)sav_read_u32(buf, npairs, g_sav_crcs.hard, &hard);
    (void)sav_read_u32(buf, npairs, g_sav_crcs.tlo, &tlo);
    (void)sav_read_u32(buf, npairs, g_sav_crcs.thi, &thi);
    if (out_save_time) *out_save_time = ((uint64_t)thi << 32) | (uint64_t)tlo;
    if (out_deleted) *out_deleted = (del != 0u);
    if (out_hard_mode) *out_hard_mode = (hard != 0u);
    if (out_district_hash) {
        char dist[64] = "";
        if (sav_read_str(buf, npairs, g_sav_crcs.dist, 0, 16, dist, sizeof dist))
            *out_district_hash = save_ctx_fnv1a_str(dist);
        else
            *out_district_hash = 0u;
    }
    return true;
}

static void sav_add_gear_hash(SavePrewarmCtx *ctx, uint32_t h) {
    if (!h) return;
    for (uint8_t i = 0; i < ctx->n_gear; i++) {
        if (ctx->gear_hashes[i] == h) return;
    }
    if (ctx->n_gear >= SAVE_CTX_MAX_GEAR) return;
    /* Insert sorted ascending for deterministic comparison. */
    uint8_t pos = ctx->n_gear++;
    while (pos > 0 && ctx->gear_hashes[pos - 1u] > h) {
        ctx->gear_hashes[pos] = ctx->gear_hashes[pos - 1u];
        pos--;
    }
    ctx->gear_hashes[pos] = h;
}

bool save_ctx_parse_game_buffer(const uint8_t *buf, size_t size, const SavePrewarmCtx *opt_caption,
                                SavePrewarmCtx *out) {
    if (!out) return false;
    memset(out, 0, sizeof *out);
    out->slot_idx = -1;
    if (opt_caption) {
        out->slot_idx = opt_caption->slot_idx;
        out->district_hash = opt_caption->district_hash;
    }
    size_t npairs = sav_pair_count(buf, size);
    if (!npairs) return false;

    pthread_once(&g_sav_crcs_once, sav_crcs_init);

    /* 1. Map type & map unit name */
    char mtype[32] = "";
    char mname[64] = "";
    (void)sav_read_str(buf, npairs, g_sav_crcs.mtype, 0, 8, mtype, sizeof mtype);
    (void)sav_read_str(buf, npairs, g_sav_crcs.mname, 0, 16, mname, sizeof mname);
    if (strcmp(mtype, "CDungeon") == 0) out->map_type = SAVE_MAP_CDUNGEON;
    else if (strcmp(mtype, "MainFieldDungeon") == 0) out->map_type = SAVE_MAP_MAINFIELDDUNGEON;
    else if (strcmp(mtype, "AocField") == 0) out->map_type = SAVE_MAP_AOCFIELD;
    else out->map_type = SAVE_MAP_MAINFIELD;
    out->map_unit_hash = save_ctx_fnv1a_str(mname);

    /* 2. PlayerSavePos (3x f32) -> coarse 500m grid cell (gx, gz) */
    size_t pos_first = 0, pos_cnt = 0;
    bool have_pos = false;
    if (sav_find_range(buf, npairs, g_sav_crcs.pos, &pos_first, &pos_cnt) && pos_cnt >= 3u) {
        float px = u32_to_f32(rd_le32(buf + SAV_HDR_BYTES + (pos_first + 0u) * SAV_PAIR_BYTES + 4u));
        float pz = u32_to_f32(rd_le32(buf + SAV_HDR_BYTES + (pos_first + 2u) * SAV_PAIR_BYTES + 4u));
        if (isfinite(px) && isfinite(pz) && fabsf(px) <= 100000.0f && fabsf(pz) <= 100000.0f) {
            int gx = (int)floorf((px + 5000.0f) / 500.0f);
            int gz = (int)floorf((pz + 4000.0f) / 500.0f);
            if (gx < -16) gx = -16;
            if (gx > 31) gx = 31;
            if (gz < -16) gz = -16;
            if (gz > 31) gz = 31;
            out->grid_x = (int16_t)gx;
            out->grid_z = (int16_t)gz;
            have_pos = true;
        }
    }
    if (out->map_type == SAVE_MAP_MAINFIELD ? !have_pos : !out->map_unit_hash) return false;

    /* Canonical region key */
    if (out->map_type == SAVE_MAP_MAINFIELD) {
        out->region_key = save_ctx_region_key_mainfield(out->grid_x, out->grid_z);
    } else {
        out->region_key = save_ctx_region_key_interior(out->map_type, out->map_unit_hash);
    }

    /* 3. Time of day & weather */
    uint32_t raw_t = 0, raw_day = 0;
    if (sav_read_u32(buf, npairs, g_sav_crcs.time, &raw_t)) {
        float t = u32_to_f32(raw_t);
        out->time_bucket = (isfinite(t) && t >= 75.0f && t <= 285.0f) ? 1u : 0u;
    } else if (sav_read_u32(buf, npairs, g_sav_crcs.day, &raw_day)) {
        out->time_bucket = raw_day ? 1u : 0u;
    }

    uint32_t wvals[8] = {0};
    size_t wn = 0, wf = 0, wc = 0;
    if (sav_find_range(buf, npairs, g_sav_crcs.cw1, &wf, &wc)) {
        for (size_t i = 0; i < wc && i < 4u; i++)
            wvals[wn++] = rd_le32(buf + SAV_HDR_BYTES + (wf + i) * SAV_PAIR_BYTES + 4u);
    }
    if (sav_find_range(buf, npairs, g_sav_crcs.cw2, &wf, &wc)) {
        for (size_t i = 0; i < wc && i < 4u; i++)
            wvals[wn++] = rd_le32(buf + SAV_HDR_BYTES + (wf + i) * SAV_PAIR_BYTES + 4u);
    }
    if (wn > 0) out->weather_hash = sav_fnv1a_u32s(wvals, wn);

    /* 4. Equipped gear hashes from PorchItem (Str64 = 16 u32/entry) + PorchItem_EquipFlag */
    size_t eq_first = 0, eq_cnt = 0, it_first = 0, it_cnt = 0;
    if (sav_find_range(buf, npairs, g_sav_crcs.peq, &eq_first, &eq_cnt) &&
        sav_find_range(buf, npairs, g_sav_crcs.pitem, &it_first, &it_cnt) &&
        eq_cnt > 0 && it_cnt >= eq_cnt) {
        size_t stride = it_cnt / eq_cnt;
        if (stride >= 4u && stride <= 64u) {
            for (size_t idx = 0; idx < eq_cnt && out->n_gear < SAVE_CTX_MAX_GEAR; idx++) {
                uint32_t ef = rd_le32(buf + SAV_HDR_BYTES + (eq_first + idx) * SAV_PAIR_BYTES + 4u);
                if (!ef) continue;
                char item[64] = "";
                if (sav_read_str(buf, npairs, g_sav_crcs.pitem, idx * stride, stride, item, sizeof item) && item[0]) {
                    /* Skip non-visual passive/key items (e.g. Champion orbs) when prioritizing equipment,
                     * keeping weapons, bows, arrows, shields, and armor. */
                    if (strncmp(item, "Weapon_", 7) == 0 || strncmp(item, "Armor_", 6) == 0 ||
                        strstr(item, "Arrow") != NULL) {
                        sav_add_gear_hash(out, save_ctx_fnv1a_str(item));
                    }
                }
            }
        }
    }

    out->valid = 1u;
    return true;
}

bool save_ctx_parse_file_ro(const char *game_sav_path, const char *opt_caption_path, SavePrewarmCtx *out) {
    if (!game_sav_path || !*game_sav_path || !out) return false;
    SavePrewarmCtx cap_ctx;
    memset(&cap_ctx, 0, sizeof cap_ctx);
    cap_ctx.slot_idx = -1;
    if (opt_caption_path && *opt_caption_path) {
        size_t csz = 0;
        uint8_t *cbuf = sav_read_file_ro(opt_caption_path, SAV_MAX_CAP_SZ, &csz);
        if (cbuf) {
            (void)save_ctx_parse_caption_buffer(cbuf, csz, NULL, NULL, NULL, &cap_ctx.district_hash);
            free(cbuf);
        }
    }
    size_t gsz = 0;
    uint8_t *gbuf = sav_read_file_ro(game_sav_path, SAV_MAX_GAME_SZ, &gsz);
    if (!gbuf) return false;
    bool ok = save_ctx_parse_game_buffer(gbuf, gsz, &cap_ctx, out);
    free(gbuf);
    return ok;
}

bool save_ctx_scan_dir_ro(const char *save_root, SavePrewarmCtx *out) {
    if (!save_root || !*save_root || !out) return false;
    memset(out, 0, sizeof *out);
    out->slot_idx = -1;

    /* 1. Read option.sav (if present) for IsLastPlayHardMode (0=Normal, 1=Master Mode). */
    pthread_once(&g_sav_crcs_once, sav_crcs_init);
    int want_hard = -1;
    char path[1200];
    if (snprintf(path, sizeof path, "%s/option.sav", save_root) < (int)sizeof path) {
        size_t osz = 0;
        uint8_t *obuf = sav_read_file_ro(path, SAV_MAX_CAP_SZ, &osz);
        if (obuf) {
            size_t np = sav_pair_count(obuf, osz);
            uint32_t hard = 0;
            if (np && sav_read_u32(obuf, np, g_sav_crcs.opt_hard, &hard))
                want_hard = hard ? 1 : 0;
            free(obuf);
        }
    }

    /* 2. Scan slots 0..7 caption.sav strictly O_RDONLY to pick the exact Continue slot. */
    int best_slot = -1;
    uint64_t best_time = 0;
    uint32_t best_dist = 0;
    for (int pass = (want_hard >= 0) ? 0 : 1; pass < 2 && best_slot < 0; pass++) {
        int mode_filter = (pass == 0) ? want_hard : -1;
        for (int s = 0; s < SAV_SLOTS; s++) {
            if (snprintf(path, sizeof path, "%s/%d/caption.sav", save_root, s) >= (int)sizeof path) continue;
            size_t csz = 0;
            uint8_t *cbuf = sav_read_file_ro(path, SAV_MAX_CAP_SZ, &csz);
            if (!cbuf) continue;
            uint64_t stime = 0;
            bool deleted = false, hard = false;
            uint32_t dist = 0;
            bool parsed = save_ctx_parse_caption_buffer(cbuf, csz, &stime, &deleted, &hard, &dist);
            free(cbuf);
            if (!parsed || deleted) continue;
            if (mode_filter >= 0 && (hard ? 1 : 0) != mode_filter) continue;
            if (best_slot < 0 || stime > best_time) {
                best_slot = s;
                best_time = stime;
                best_dist = dist;
            }
        }
    }
    if (best_slot < 0) return false;

    /* 3. Parse newest slot's game_data.sav strictly O_RDONLY. */
    if (snprintf(path, sizeof path, "%s/%d/game_data.sav", save_root, best_slot) >= (int)sizeof path) return false;
    SavePrewarmCtx cap_ctx;
    memset(&cap_ctx, 0, sizeof cap_ctx);
    cap_ctx.slot_idx = best_slot;
    cap_ctx.district_hash = best_dist;

    size_t gsz = 0;
    uint8_t *gbuf = sav_read_file_ro(path, SAV_MAX_GAME_SZ, &gsz);
    if (!gbuf) return false;
    bool ok = save_ctx_parse_game_buffer(gbuf, gsz, &cap_ctx, out);
    free(gbuf);
    return ok;
}

bool save_ctx_same_target(const SavePrewarmCtx *a, const SavePrewarmCtx *b) {
    if (!a || !b || !a->valid || !b->valid) return false;
    if (a->map_type != b->map_type || a->region_key != b->region_key || a->n_gear != b->n_gear)
        return false;
    if (a->n_gear > 0 && memcmp(a->gear_hashes, b->gear_hashes, (size_t)a->n_gear * sizeof(uint32_t)) != 0)
        return false;
    return true;
}
