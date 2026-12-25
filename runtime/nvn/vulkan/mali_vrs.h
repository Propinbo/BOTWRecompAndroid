// ARM Mali surgical static pipeline VRS (VK_KHR_fragment_shading_rate) gating and high-area shader whitelist.
// Zero attachment VRS, zero dynamic vkCmdSetFragmentShadingRateKHR transitions: static shading rate is encoded
// as a 2-bit field in PipeKey (0=1x1, 1=1x2, 2=2x2, 3=2x1) so ~99% of pipelines keep 1x1 warm cache hits and
// AFBC + EXT_ROAA multi-subpass merging remain 100% untouched.
// Included from runtime/nvn/vulkan/device.c, runtime/nvn/vulkan/exec.c, and tools/test_mali_vrs.c.
#pragma once

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MALI_VRS_MIN_W 640u
#define MALI_VRS_MIN_H 360u

typedef enum {
    MALI_VRS_OFF = 0,
    MALI_VRS_WHITELIST = 1,
    MALI_VRS_DISCOVER = 2,
    MALI_VRS_LIST = 3,
} MaliVrsMode;

typedef enum {
    MALI_VRS_RATE_1X1 = 0,
    MALI_VRS_RATE_1X2 = 1,
    MALI_VRS_RATE_2X2 = 2,
    MALI_VRS_RATE_2X1 = 3,
} MaliVrsRate;

typedef struct {
    uint64_t fs_hash;
    uint8_t rate_w;
    uint8_t rate_h;
} MaliVrsEntry;

typedef struct {
    bool writes_depth;
    bool stencil_write;
    bool uses_discard;
    bool has_local_read;
    bool presented;
    uint32_t ncolor;
    uint32_t samples;
    bool has_ntex;
    uint32_t pass_w;
    uint32_t pass_h;
} MaliVrsDrawInfo;

// Curated high-area (>= 640x360) Mali-G925 whitelist calibrated at same-frame replay PSNR >= 44.6 dB
// (plateau 47.07 dB / kakariko-day 45.75 dB / zora-plaza 44.68 dB). Excludes tiny <= 400x225 targets
// (e.g. 0x0f2db3c5362debb1 at 109x68) that generated ~242 draws/frame of frontend overhead in Stage S2.4.
// Total: ~11 high-pixel-area draws/frame capturing >92% of low-frequency shaded area at 0 dynamic transitions.
static const MaliVrsEntry k_mali_vrs_whitelist[] = {
    // Full-res atmospheric / volumetric fog passes (1920x1200, ntex=8..9) at 1x2:
    {0x966dae9aeabc743aULL, 1, 2},
    {0x513a7bc28dd8faf8ULL, 1, 2},
    {0xe107910420e44c9fULL, 1, 2},
    {0x93be9efe796c375bULL, 1, 2},
    {0xa8fbe9863c41ff3bULL, 1, 2},
    // Half-res smooth blur / glow / lighting passes (960x600) at 2x2:
    {0x1517a78e1a777807ULL, 2, 2},
    {0x556d06cbf06e17ceULL, 2, 2},
    {0x89af3b414e44db92ULL, 2, 2},
    {0x613320aa5580209cULL, 2, 2},
    {0xf446db077c9aafdaULL, 2, 2},
    // Medium bloom / blur pass (768x480) at 2x2:
    {0x134b2ad2880b2dc0ULL, 2, 2},
};

static inline size_t vk_mali_vrs_whitelist_count(void) {
    return sizeof(k_mali_vrs_whitelist) / sizeof(k_mali_vrs_whitelist[0]);
}

static inline MaliVrsMode vk_mali_vrs_parse_mode(const char *env_val) {
    if (!env_val || !*env_val) return MALI_VRS_OFF;
    if (!strcmp(env_val, "0")) return MALI_VRS_OFF;
    if (!strcmp(env_val, "discover")) return MALI_VRS_DISCOVER;
    if (!strncmp(env_val, "list:", 5)) return MALI_VRS_LIST;
    return atoi(env_val) != 0 ? MALI_VRS_WHITELIST : MALI_VRS_OFF;
}

static inline MaliVrsMode vk_mali_vrs_resolve_mode(const char *env_val, bool default_on_mali) {
    if (env_val && *env_val) return vk_mali_vrs_parse_mode(env_val);
    return default_on_mali ? MALI_VRS_WHITELIST : MALI_VRS_OFF;
}

// Default policy gate: stays opt-in (false, LARECOMP_MALI_VRS=1) after SM-X730 Gate 2 isolation showed
// clean visual/ROAA/AFBC parity across Kakariko/Zora/Korok without consistent cross-scene GPU/thermal gain.
static inline bool vk_mali_vrs_default_enabled(bool is_mali_r49plus) {
    (void)is_mali_r49plus;
    return false;
}

static inline void vk_mali_vrs_parse_default_rate(const char *rate_env, uint8_t *w_out, uint8_t *h_out) {
    uint8_t w = 2, h = 2;
    if (rate_env && *rate_env) {
        if (!strcmp(rate_env, "1x2")) { w = 1; h = 2; }
        else if (!strcmp(rate_env, "2x1")) { w = 2; h = 1; }
        else if (!strcmp(rate_env, "1x1")) { w = 1; h = 1; }
    }
    if (w_out) *w_out = w;
    if (h_out) *h_out = h;
}

static inline uint32_t vk_mali_vrs_parse_list(const char *env_val, uint8_t def_w, uint8_t def_h,
                                              MaliVrsEntry *out, uint32_t cap) {
    if (!env_val || strncmp(env_val, "list:", 5) != 0 || !out || !cap) return 0;
    const char *p = env_val + 5;
    uint32_t n = 0;
    while (*p && n < cap) {
        while (*p == ',' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *end = NULL;
        uint64_t h = strtoull(p, &end, 16);
        uint8_t rw = def_w, rh = def_h;
        if (end == p) {
            while (*p && *p != ',') p++;
            continue;
        }
        p = end;
        if (*p == '@') {
            p++;
            if (!strncmp(p, "1x2", 3)) { rw = 1; rh = 2; p += 3; }
            else if (!strncmp(p, "2x1", 3)) { rw = 2; rh = 1; p += 3; }
            else if (!strncmp(p, "2x2", 3)) { rw = 2; rh = 2; p += 3; }
            else if (!strncmp(p, "1x1", 3)) { rw = 1; rh = 1; p += 3; }
        }
        while (*p && *p != ',') p++;
        if (h) out[n++] = (MaliVrsEntry){h, rw, rh};
    }
    return n;
}

static inline bool vk_mali_vrs_can_enable(MaliVrsMode mode, bool have_vrs_ext, bool pipeline_vrs_feat,
                                          uint32_t max_w, uint32_t max_h, const char **why_out) {
    if (mode != MALI_VRS_WHITELIST && mode != MALI_VRS_LIST) {
        if (why_out) *why_out = (mode == MALI_VRS_DISCOVER) ? "discover log only" : "LARECOMP_MALI_VRS=0";
        return false;
    }
    if (!have_vrs_ext) {
        if (why_out) *why_out = "missing VK_KHR_fragment_shading_rate";
        return false;
    }
    if (!pipeline_vrs_feat) {
        if (why_out) *why_out = "pipelineFragmentShadingRate unsupported";
        return false;
    }
    if (max_w < 1u || max_h < 1u || (max_w < 2u && max_h < 2u)) {
        if (why_out) *why_out = "maxFragmentSize <= 1x1";
        return false;
    }
    if (why_out) *why_out = (mode == MALI_VRS_LIST) ? "LARECOMP_MALI_VRS=list" : "static pipeline VRS";
    return true;
}

static inline bool vk_mali_vrs_eligible(const MaliVrsDrawInfo *d) {
    if (!d) return false;
    if (d->pass_w < MALI_VRS_MIN_W || d->pass_h < MALI_VRS_MIN_H) return false;
    return !d->writes_depth && !d->stencil_write && !d->uses_discard && !d->has_local_read &&
           !d->presented && d->ncolor > 0u && d->ncolor <= 2u && d->samples == 1u && d->has_ntex;
}

static inline void vk_mali_vrs_clamp_rate(uint8_t rw, uint8_t rh, uint32_t max_w, uint32_t max_h,
                                          uint8_t *w_out, uint8_t *h_out) {
    if (rw > 1u && max_w < rw) rw = (max_w >= 2u) ? 2u : 1u;
    if (rh > 1u && max_h < rh) rh = (max_h >= 2u) ? 2u : 1u;
    if (!rw) rw = 1u;
    if (!rh) rh = 1u;
    if (w_out) *w_out = rw;
    if (h_out) *h_out = rh;
}

static inline uint8_t vk_mali_vrs_encode_rate(uint8_t w, uint8_t h) {
    if (w == 1u && h == 2u) return MALI_VRS_RATE_1X2;
    if (w == 2u && h == 2u) return MALI_VRS_RATE_2X2;
    if (w == 2u && h == 1u) return MALI_VRS_RATE_2X1;
    return MALI_VRS_RATE_1X1;
}

static inline void vk_mali_vrs_decode_rate(uint8_t code, uint32_t *w_out, uint32_t *h_out) {
    uint32_t w = 1u, h = 1u;
    switch (code) {
    case MALI_VRS_RATE_1X2: w = 1u; h = 2u; break;
    case MALI_VRS_RATE_2X2: w = 2u; h = 2u; break;
    case MALI_VRS_RATE_2X1: w = 2u; h = 1u; break;
    default: break;
    }
    if (w_out) *w_out = w;
    if (h_out) *h_out = h;
}

static inline uint64_t vk_mali_vrs_hash_bit(uint64_t fs_hash) {
    uint64_t mixed = fs_hash ^ (fs_hash >> 32);
    return 1ull << (mixed & 63u);
}

static inline uint64_t vk_mali_vrs_build_bloom(MaliVrsMode mode, const MaliVrsEntry *list_ents, uint32_t list_n) {
    uint64_t bloom = 0;
    if (mode == MALI_VRS_LIST && list_ents) {
        for (uint32_t i = 0; i < list_n; i++) bloom |= vk_mali_vrs_hash_bit(list_ents[i].fs_hash);
    } else if (mode == MALI_VRS_WHITELIST) {
        size_t n = sizeof(k_mali_vrs_whitelist) / sizeof(k_mali_vrs_whitelist[0]);
        for (size_t i = 0; i < n; i++) bloom |= vk_mali_vrs_hash_bit(k_mali_vrs_whitelist[i].fs_hash);
    }
    return bloom;
}

static inline bool vk_mali_vrs_lookup(uint64_t fs_hash, MaliVrsMode mode, const MaliVrsEntry *list_ents,
                                      uint32_t list_n, uint32_t max_w, uint32_t max_h,
                                      uint8_t *w_out, uint8_t *h_out) {
    if (w_out) *w_out = 1;
    if (h_out) *h_out = 1;
    if (!fs_hash) return false;
    if (mode == MALI_VRS_LIST) {
        for (uint32_t i = 0; i < list_n; i++) {
            if (list_ents[i].fs_hash == fs_hash) {
                vk_mali_vrs_clamp_rate(list_ents[i].rate_w, list_ents[i].rate_h, max_w, max_h, w_out, h_out);
                return (*w_out > 1u || *h_out > 1u);
            }
        }
        return false;
    }
    if (mode == MALI_VRS_WHITELIST) {
        size_t n = sizeof(k_mali_vrs_whitelist) / sizeof(k_mali_vrs_whitelist[0]);
        for (size_t i = 0; i < n; i++) {
            if (k_mali_vrs_whitelist[i].fs_hash == fs_hash) {
                vk_mali_vrs_clamp_rate(k_mali_vrs_whitelist[i].rate_w, k_mali_vrs_whitelist[i].rate_h,
                                       max_w, max_h, w_out, h_out);
                return (*w_out > 1u || *h_out > 1u);
            }
        }
    }
    return false;
}
