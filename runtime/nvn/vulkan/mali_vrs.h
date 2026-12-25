// ARM Mali surgical dynamic VRS (VK_KHR_fragment_shading_rate) gating and shader whitelist helpers.
// Included from runtime/nvn/vulkan/device.c, runtime/nvn/vulkan/exec.c, and tools/test_mali_vrs.c.
#pragma once

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    MALI_VRS_OFF = 0,
    MALI_VRS_WHITELIST = 1,
    MALI_VRS_DISCOVER = 2,
    MALI_VRS_LIST = 3,
} MaliVrsMode;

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
} MaliVrsDrawInfo;

// Verified Mali-G925 whitelist calibrated at same-frame replay PSNR >= 44.6 dB
// (plateau 47.07 dB / kakariko-day 45.75 dB / zora-plaza 44.68 dB, 253-254 draws/frame).
static const MaliVrsEntry k_mali_vrs_whitelist[] = {
    // Atmospheric / fog full-res shaders (ntex=8..9) at 1x2:
    {0x966dae9aeabc743aULL, 1, 2},
    {0x513a7bc28dd8faf8ULL, 1, 2},
    {0xe107910420e44c9fULL, 1, 2},
    {0x93be9efe796c375bULL, 1, 2},
    {0xa8fbe9863c41ff3bULL, 1, 2},
    // Half-res smooth blur / glow / lighting passes (872x544) at 2x2:
    {0x1517a78e1a777807ULL, 2, 2},
    {0x556d06cbf06e17ceULL, 2, 2},
    {0x89af3b414e44db92ULL, 2, 2},
    {0x613320aa5580209cULL, 2, 2},
    {0xf446db077c9aafdaULL, 2, 2},
    // Quarter-res & bloom downsample chains (<= 698x435) at 2x2:
    {0x0f2db3c5362debb1ULL, 2, 2},
    {0x134b2ad2880b2dc0ULL, 2, 2},
    {0xadf7acdfaeb7f391ULL, 2, 2},
    {0xcb54ea341e41d9c5ULL, 2, 2},
    {0xb19c72f044b00219ULL, 2, 2},
    {0x8222f280bba07b98ULL, 2, 2},
    {0x76d0ca9268564299ULL, 2, 2},
    {0x17bf3bff14a507ffULL, 2, 2},
    {0x11eb927369affaf0ULL, 2, 2},
    {0xc602d85d67ced2bfULL, 2, 2},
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
    if (why_out) *why_out = (mode == MALI_VRS_LIST) ? "LARECOMP_MALI_VRS=list" : "LARECOMP_MALI_VRS=1";
    return true;
}

static inline bool vk_mali_vrs_eligible(const MaliVrsDrawInfo *d) {
    if (!d) return false;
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
