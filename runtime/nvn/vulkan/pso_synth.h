// Zero-IP Deterministic Tier-2 Vulkan PSO Synthesizer for Start-Screen AOT Precompilation.
// Emits canonical PipeManifestRec records (never builds hand-rolled VkPipelineCreateInfo or dummy layouts)
// that are compiled strictly through exec.c's shared VkPipelineLayout + vk_rp_compat_ex2 + VkGraphicsPipelineCreateInfo path.
#ifndef VK_PSO_SYNTH_H
#define VK_PSO_SYNTH_H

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

#define PSO_SYNTH_VERSION 4u
#define PSO_SYNTH_MAX_PER_PAIR 32u

/* Video output target format profile (strictly distinguishes 8-bit Rec.709, 32-bit RGB10A2 P3, and 64-bit HDR10). */
typedef enum {
    PSO_TARGET_SDR_RGBA8   = 0, /* 8-bit SDR Rec.709: 0x25=RGBA8_UNORM, 0x3D=A2B10G10R10_UNORM */
    PSO_TARGET_WCG_RGB10A2 = 1, /* 10-bit SDR Display P3 (S17.2): 0x25=A2B10G10R10_UNORM, 0x3D=A2B10G10R10_UNORM */
    PSO_TARGET_HDR_FP16    = 2, /* HDR10 or legacy FP16 WCG: 0x25=RGBA16F, 0x3D=RGBA16F */
} PsoTargetProfile;

/* Archive-origin pass classification roles (strictly structural container categories, zero Nintendo IP). */
typedef enum {
    PSO_ROLE_UNKNOWN      = 0,
    PSO_ROLE_UKING_MAT    = 1, /* Main world / actor / character material uber-shader archive */
    PSO_ROLE_TERRAIN      = 2, /* Terrain / route / water archives */
    PSO_ROLE_FOLIAGE      = 3, /* Grass / tree / flower archives */
    PSO_ROLE_AGL_SYS      = 4, /* Post-process / deferred lighting / system archives */
    PSO_ROLE_RESIDENT_VFX = 5, /* Bootup.pack resident VFX (warp/teleport, runes, combat particles) */
    PSO_ROLE_LAYOUT_UI    = 6, /* Bootup.pack Layout/Common.sblarc HUD & menu shaders */
    PSO_ROLE_EFFECT       = 7, /* General Effect sesetlist particle archives */
} PsoArchiveRole;

/* PipeManifestRec.flags bit layout (backward-compatible with v1 records where flags == 0). */
enum {
    PM_FLAG_TIER_MASK     = 0x3u,      /* 0/1 = live harvested, 2 = AOT Tier-2 synthesized */
    PM_FLAG_TIER_LIVE     = 1u,
    PM_FLAG_TIER_SYNTH    = 2u,
    PM_FLAG_HDR_RT_SHIFT  = 2u,        /* bits[2..9]: bitmask of promoted color slots (RGBA16F in HDR10 / RGB10A2 in WCG SDR) */
    PM_FLAG_HDR_RT_MASK   = 0xFFu << 2,
    PM_FLAG_ROAA          = 1u << 10,  /* record targets a classic ROAA subpass */
    PM_FLAG_HDR_OUT_BIT   = 1u << 11,  /* promoted RT slot 0 is display 0x25 (RGBA8 in SDR, RGB10A2 in WCG SDR, RGBA16F in HDR10) */
    PM_FLAG_HDR_RGB10_BIT = 1u << 12,  /* promoted RT slot 0 is 0x3D (RGB10A2 in SDR & WCG SDR, RGBA16F in HDR10) */
};

/* Callback checking whether the live GPU supports `fmt` as color/depth (and blendable if need_blend). */
typedef bool (*PsoFormatCheckFn)(VkFormat fmt, bool is_depth, bool need_blend);

typedef struct {
    bool fp16_scene;         /* legacy bool: true under HDR10 / FP16 WCG (overridden when target_profile != 0) */
    uint8_t target_profile;  /* PsoTargetProfile: SDR_RGBA8 (0), WCG_RGB10A2 (1), HDR_FP16 (2) */
    bool classic_roaa;       /* true on Mali r49+ classic VkRenderPass + EXT_ROAA */
    bool dyn_vi;             /* true when VK_EXT_vertex_input_dynamic_state is enabled */
    bool eds;                /* true when VK_EXT_extended_dynamic_state is enabled */
    bool eds2;               /* true when VK_EXT_extended_dynamic_state2 is enabled */
    bool eds3_depth_clamp;   /* true when EDS3 DepthClampEnable + core depthClamp are enabled */
    bool eds3_blend;         /* true when EDS3 ColorBlendEnable/Equation/WriteMask are enabled (Turnip) */
    bool eds3_poly_a2c;      /* true when EDS3 PolygonMode + AlphaToCoverageEnable are enabled (Turnip) */
    uint32_t baked_size;     /* exact sizeof(PipeKey) - offsetof(PipeKey, color) */
    uint32_t max_synth_psos; /* RAM-tiered PSO count cap (e.g. 18000 high-RAM, 9500 mid, 3800 low) */
    PsoFormatCheckFn format_ok;
} PsoSynthProfile;

/* Reflected shader pair metadata (purely numeric, derived on-device from ShaderInfo). */
typedef struct {
    uint64_t vs_spv_hash;
    uint64_t fs_spv_hash;
    uint32_t vs_nwords;
    uint32_t fs_nwords;
    uint32_t fs_out_mask;      /* 4-bit channel write mask per RT 0..7 */
    uint32_t vs_screen_uv;     /* VS screen_uv_mask (non-zero => candidate for ROAA local-read pass) */
    uint8_t fs_int_out_mask;   /* bitmask of integer color outputs 0..7 */
    uint8_t archive_role;      /* PsoArchiveRole */
    bool fs_uses_discard;
    bool fs_writes_depth;
    bool vs_writes_point_size;
    bool fs_no_ds_write;       /* true for no_ds_write=1 fragment variant */
    bool vs_has_int_attr;      /* true when VS has inferred integer vertex inputs (skinned actors) */
} PsoShaderMeta;

/* Exact PipeKey tail layout matching exec.c from offsetof(PipeKey, color) onward (unit-tested via _Static_assert). */
typedef struct {
    VkFormat color[8];
    VkFormat depth;
    VkFormat stencil;
    uint32_t ncolor;
    uint32_t samples;
    uint32_t attr_fmt[32];
    uint32_t attr_off[32];
    uint32_t attr_bind[32];
    uint32_t attr_mask;
    uint32_t stride[17];
    uint32_t divisor[17];
    uint32_t used_streams;
    uint8_t blend[8][8];
    uint8_t blend_on;
    uint8_t a2c;
    uint8_t topo_class;
    uint8_t poly_fill;
    uint8_t depth_clamp;
    uint8_t prim_restart;
    uint32_t write_mask[8];
    struct {
        uint8_t on, cull, ff, topo, dt, dw, dop, sten;
        uint8_t sop[2][4];
    } fx;
    uint8_t rp_roaa_mode;
    uint8_t rp_subpass;
    uint8_t pad_tail[6]; /* matches PipeKey 8-byte struct alignment (712 - 8 = 704 bytes) */
} PsoBakedPipeKey;

/* On-device .sbfres material state histogram (scanned from user's romfs.bin; zero game data stored). */
typedef struct {
    uint32_t fres_scanned;
    uint32_t opaque_count;
    uint32_t mask_count;
    uint32_t translucent_count;
    uint32_t blend_mode_count;
} PsoMaterialHints;

/* Scan a decompressed FRES buffer for gsys_* material render-state hints. */
void pso_synth_scan_fres_hints(const uint8_t *fres, size_t size, PsoMaterialHints *hints);

/* Validate a synthesized PipeManifestRec against the live profile & Vulkan spec rules (0-failure gate). */
bool pso_synth_validate_rec(const PipeManifestRec *rec, const PsoSynthProfile *prof);

/* Re-hydrate a harvested or synthesized record's baked color formats when toggling SDR <-> HDR10/SDR-P3. */
bool pso_synth_rehydrate_record_ex(PipeManifestRec *rec, PsoTargetProfile target_profile, bool classic_roaa,
                                   bool eds3_depth_clamp, uint32_t baked_size);
bool pso_synth_rehydrate_record(PipeManifestRec *rec, bool fp16_scene, bool classic_roaa,
                                bool eds3_depth_clamp, uint32_t baked_size);

/* Compute RAM-tiered max Tier-2 PSO cap from pcache_save_limit() bytes (linear below 64 MiB). */
uint32_t pso_synth_budget_from_pcache_limit(size_t pcache_limit_bytes);

/* Synthesize canonical Tier-2 PipeManifestRec entries for one shader pair into out_recs[0..max_out).
 * Returns number of valid records written (always passes pso_synth_validate_rec). */
uint32_t pso_synth_emit_for_pair(const PsoShaderMeta *m, const PsoSynthProfile *prof,
                                 const PsoMaterialHints *hints,
                                 PipeManifestRec *out_recs, uint32_t max_out);

#ifdef __cplusplus
}
#endif

#endif
