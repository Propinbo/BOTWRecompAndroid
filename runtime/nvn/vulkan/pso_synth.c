// Zero-IP Deterministic Tier-2 Vulkan PSO Synthesizer for Start-Screen AOT Precompilation.
// Generates canonical PipeManifestRec entries hydrated for the active GPU and video profile (SDR Rec.709,
// 10-bit SDR Display P3, or HDR10) and validates every format/attachment/ROAA invariant before compilation.
#include <string.h>

#include "local_read.h"
#include "pso_synth.h"

/* NVN blend factor & op codes matching exec.c blend_factor() / blend_op(). */
enum {
    NVN_BF_ZERO                = 1u,
    NVN_BF_ONE                 = 2u,
    NVN_BF_SRC_ALPHA           = 5u,
    NVN_BF_ONE_MINUS_SRC_ALPHA = 6u,
    NVN_BF_DST_COLOR           = 9u,
    NVN_BOP_ADD                = 1u,
    NVN_BOP_MAX                = 5u,
};

typedef enum {
    PSO_BLEND_OPAQUE    = 0,
    PSO_BLEND_ALPHA     = 1, /* SRC_ALPHA / ONE_MINUS_SRC_ALPHA, alpha SRC_ALPHA / ONE_MINUS_SRC_ALPHA (ADD) */
    PSO_BLEND_ADD       = 2, /* SRC_ALPHA / ONE, alpha SRC_ALPHA / ONE (ADD) */
    PSO_BLEND_ALPHA_Z   = 3, /* SRC_ALPHA / ONE_MINUS_SRC_ALPHA, alpha ZERO / ONE_MINUS_SRC_ALPHA (ADD) */
    PSO_BLEND_ADD_Z     = 4, /* SRC_ALPHA / ONE, alpha ZERO / ONE (ADD) */
    PSO_BLEND_PREMUL_SA = 5, /* ONE / SRC_ALPHA, alpha ONE / ZERO (ADD) */
    PSO_BLEND_UI_MAX    = 6, /* SRC_ALPHA / ONE_MINUS_SRC_ALPHA (ADD), alpha ONE / ONE (MAX) */
} PsoBlendKind;

static void set_blend_slot(PsoBakedPipeKey *bk, uint32_t slot, PsoBlendKind kind) {
    if (slot >= 8u || kind == PSO_BLEND_OPAQUE) return;
    bk->blend_on |= (uint8_t)(1u << slot);
    uint8_t *b = bk->blend[slot];
    memset(b, 0, 8);
    b[0] = (uint8_t)slot;
    b[5] = NVN_BOP_ADD;
    b[6] = NVN_BOP_ADD;
    switch (kind) {
    case PSO_BLEND_ALPHA:
        b[1] = NVN_BF_SRC_ALPHA;
        b[2] = NVN_BF_ONE_MINUS_SRC_ALPHA;
        b[3] = NVN_BF_SRC_ALPHA;
        b[4] = NVN_BF_ONE_MINUS_SRC_ALPHA;
        break;
    case PSO_BLEND_ADD:
        b[1] = NVN_BF_SRC_ALPHA;
        b[2] = NVN_BF_ONE;
        b[3] = NVN_BF_SRC_ALPHA;
        b[4] = NVN_BF_ONE;
        break;
    case PSO_BLEND_ALPHA_Z:
        b[1] = NVN_BF_SRC_ALPHA;
        b[2] = NVN_BF_ONE_MINUS_SRC_ALPHA;
        b[3] = NVN_BF_ZERO;
        b[4] = NVN_BF_ONE_MINUS_SRC_ALPHA;
        break;
    case PSO_BLEND_ADD_Z:
        b[1] = NVN_BF_SRC_ALPHA;
        b[2] = NVN_BF_ONE;
        b[3] = NVN_BF_ZERO;
        b[4] = NVN_BF_ONE;
        break;
    case PSO_BLEND_PREMUL_SA:
        b[1] = NVN_BF_ONE;
        b[2] = NVN_BF_SRC_ALPHA;
        b[3] = NVN_BF_ONE;
        b[4] = NVN_BF_ZERO;
        break;
    case PSO_BLEND_UI_MAX:
        b[1] = NVN_BF_SRC_ALPHA;
        b[2] = NVN_BF_ONE_MINUS_SRC_ALPHA;
        b[3] = NVN_BF_ONE;
        b[4] = NVN_BF_ONE;
        b[6] = NVN_BOP_MAX;
        break;
    default:
        break;
    }
}

static bool fmt_is_integer(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT:
    case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8_SINT:
    case VK_FORMAT_R8G8B8A8_UINT: case VK_FORMAT_R8G8B8A8_SINT:
    case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT:
    case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16_SINT:
    case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R16G16B16A16_SINT:
    case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SINT:
    case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT:
    case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT:
    case VK_FORMAT_A2B10G10R10_UINT_PACK32: case VK_FORMAT_A2B10G10R10_SINT_PACK32:
        return true;
    default:
        return false;
    }
}

static bool default_fmt_ok(VkFormat f, bool is_depth, bool need_blend) {
    (void)is_depth;
    if (f == VK_FORMAT_UNDEFINED) return true;
    if (need_blend && fmt_is_integer(f)) return false;
    return true;
}

void pso_synth_scan_fres_hints(const uint8_t *fres, size_t size, PsoMaterialHints *hints) {
    if (!fres || !hints || size < 64u || memcmp(fres, "FRES", 4) != 0) return;
    hints->fres_scanned++;
    for (size_t i = 0; i + 28u < size; i++) {
        if (fres[i] != 'g' || fres[i + 1] != 's' || fres[i + 2] != 'y' || fres[i + 3] != 's' || fres[i + 4] != '_')
            continue;
        if (memcmp(fres + i, "gsys_render_state_mode", 22) == 0) {
            hints->opaque_count++;
        } else if (memcmp(fres + i, "gsys_alpha_test_enable", 22) == 0) {
            hints->mask_count++;
        } else if (memcmp(fres + i, "gsys_render_state_blend_mode", 28) == 0) {
            hints->blend_mode_count++;
            hints->translucent_count++;
        }
    }
}

bool pso_synth_validate_rec(const PipeManifestRec *rec, const PsoSynthProfile *prof) {
    if (!rec || !prof || !rec->vs_spv_hash || !rec->fs_spv_hash) return false;
    if (prof->baked_size == 0 || prof->baked_size > PIPE_MANIFEST_BAKED_MAX) return false;
    if (prof->baked_size < sizeof(PsoBakedPipeKey)) return false;

    PsoBakedPipeKey bk;
    memset(&bk, 0, sizeof bk);
    memcpy(&bk, rec->baked, sizeof bk);

    if (bk.ncolor > 8u) return false;
    if (bk.samples != 1u && bk.samples != 2u && bk.samples != 4u && bk.samples != 8u) return false;
    if (bk.topo_class > 2u || bk.poly_fill > 1u || bk.depth_clamp > 1u || bk.a2c > 1u || bk.prim_restart > 1u)
        return false;
    if (prof->eds && bk.fx.on) return false;
    if (prof->eds2 && bk.prim_restart) return false;
    if (prof->eds3_depth_clamp && bk.depth_clamp) return false;
    if (prof->eds3_blend && bk.blend_on) return false;
    if (prof->eds3_poly_a2c && (bk.a2c || bk.poly_fill)) return false;
    if (prof->dyn_vi && (bk.attr_mask != 0 || bk.used_streams != 0)) return false;
    if (!vk_rp_key_valid(bk.rp_roaa_mode, bk.rp_subpass)) return false;
    if (!prof->classic_roaa && (bk.rp_roaa_mode != VK_RP_ROAA_NONE || bk.rp_subpass != 0)) return false;
    if (bk.rp_roaa_mode != VK_RP_ROAA_NONE && bk.ncolor == 0) return false;

    uint32_t c_mask = (bk.ncolor < 8u) ? ((1u << bk.ncolor) - 1u) : 0xFFu;
    if (bk.blend_on & ~c_mask) return false;

    PsoFormatCheckFn check = prof->format_ok ? prof->format_ok : default_fmt_ok;
    for (uint32_t i = 0; i < bk.ncolor; i++) {
        VkFormat cf = bk.color[i];
        bool blend_i = ((bk.blend_on >> i) & 1u) != 0;
        if (bk.write_mask[i] > 0xFu) return false;
        if (prof->eds3_blend && bk.write_mask[i] != 0) return false;
        if (cf == VK_FORMAT_UNDEFINED) {
            if (blend_i || bk.write_mask[i] != 0) return false;
            continue;
        }
        if (blend_i && fmt_is_integer(cf)) return false;
        if (!check(cf, false, blend_i)) return false;
    }
    for (uint32_t i = bk.ncolor; i < 8u; i++) {
        if (bk.color[i] != VK_FORMAT_UNDEFINED || bk.write_mask[i] != 0) return false;
    }
    if (bk.depth != VK_FORMAT_UNDEFINED && bk.stencil != VK_FORMAT_UNDEFINED && bk.stencil != bk.depth)
        return false;
    if (bk.depth != VK_FORMAT_UNDEFINED && !check(bk.depth, true, false)) return false;
    if (bk.stencil != VK_FORMAT_UNDEFINED && bk.stencil != bk.depth && !check(bk.stencil, true, false)) return false;
    return true;
}

bool pso_synth_rehydrate_record(PipeManifestRec *rec, bool fp16_scene, bool classic_roaa,
                                bool eds3_depth_clamp, uint32_t baked_size) {
    if (!rec || baked_size < sizeof(PsoBakedPipeKey) || baked_size > PIPE_MANIFEST_BAKED_MAX) return false;
    PsoBakedPipeKey bk;
    memset(&bk, 0, sizeof bk);
    memcpy(&bk, rec->baked, sizeof bk);

    bool changed = false;
    uint32_t hdr_mask = (rec->flags & PM_FLAG_HDR_RT_MASK) >> PM_FLAG_HDR_RT_SHIFT;
    bool is_hdr_out = (rec->flags & PM_FLAG_HDR_OUT_BIT) != 0;
    bool is_hdr_rgb10 = (rec->flags & PM_FLAG_HDR_RGB10_BIT) != 0;
    if (is_hdr_out || is_hdr_rgb10) {
        for (uint32_t i = 0; i < bk.ncolor && i < 8u; i++) {
            if (!((hdr_mask >> i) & 1u)) continue;
            /* Only RS_OUT (0x25 RGBA8_UNORM) and display/post RGB10A2 (0x3D) promote to RGBA16F under HDR10/SDR-P3;
             * B10G11R11_UFLOAT (0x3F RS_SCENE) and native RGBA16F lighting RTs are never mutated. */
            VkFormat sdr_fmt = (i == 0 && is_hdr_rgb10) ? VK_FORMAT_A2B10G10R10_UNORM_PACK32
                                                        : VK_FORMAT_R8G8B8A8_UNORM;
            VkFormat want = fp16_scene ? VK_FORMAT_R16G16B16A16_SFLOAT : sdr_fmt;
            if ((bk.color[i] == sdr_fmt || bk.color[i] == VK_FORMAT_R16G16B16A16_SFLOAT) && bk.color[i] != want) {
                bk.color[i] = want;
                changed = true;
            }
        }
    }
    if (eds3_depth_clamp && bk.depth_clamp != 0) {
        bk.depth_clamp = 0;
        changed = true;
    }
    if (!classic_roaa && (bk.rp_roaa_mode != VK_RP_ROAA_NONE || bk.rp_subpass != 0)) {
        bk.rp_roaa_mode = VK_RP_ROAA_NONE;
        bk.rp_subpass = 0;
        rec->flags &= ~PM_FLAG_ROAA;
        changed = true;
    }
    if (changed) {
        memcpy(rec->baked, &bk, sizeof bk);
        rec->compiled_epoch = 0; /* force delta re-bake for new profile */
    }
    return changed;
}

uint32_t pso_synth_budget_from_pcache_limit(size_t pcache_limit_bytes) {
    /* High-RAM (>= 192 MiB pcache limit: 12 GB SM-X730 / 16 GB PLG110) scales up to 18,000 PSOs,
     * strictly bounded by run_pipeline_stage()'s 90% pcache_soft_cap (172.8 MiB) so vk_pipelines.bin
     * never overshoots pcache_save_limit(). Smaller limits scale proportionally. */
    size_t mb = pcache_limit_bytes >> 20;
    if (mb == 0) return 0u;
    if (mb < 64u) {
        size_t cap = mb * 60u;
        if (cap < 64u) cap = 64u;
        if (cap > 3800u) cap = 3800u;
        return (uint32_t)cap;
    }
    if (mb <= 64u) return 3800u;
    if (mb <= 128u) return 9500u;
    return 18000u;
}

static bool emit_candidate_ex(const PsoShaderMeta *m, const PsoSynthProfile *prof,
                              uint32_t ncolor, const VkFormat color[8], VkFormat depth, VkFormat stencil,
                              PsoBlendKind blend0, bool a2c, uint8_t roaa_mode, uint8_t subpass,
                              uint8_t hdr_rt_mask, uint32_t extra_flags,
                              PipeManifestRec *out_recs, uint32_t *io_cnt, uint32_t max_out) {
    if (*io_cnt >= max_out) return false;
    if (!prof->dyn_vi || !prof->eds) return false; /* Tier-2 synthesis requires dynamic vertex input + EDS */

    PsoBakedPipeKey bk;
    memset(&bk, 0, sizeof bk);
    bk.ncolor = ncolor;
    bk.samples = 1u;
    bk.depth = depth;
    bk.stencil = stencil;
    for (uint32_t i = 0; i < ncolor && i < 8u; i++) {
        bk.color[i] = color[i];
        if (!prof->eds3_blend && color[i] != VK_FORMAT_UNDEFINED) {
            /* Match exec.c pipe_key_fill() exact write_mask rule: full 0xF when FS writes RT i, 0 otherwise. */
            uint32_t wm = (m->fs_out_mask >> (i * 4u)) & 0xFu;
            bk.write_mask[i] = wm ? 0xFu : 0u;
        }
    }
    if (!prof->eds3_blend && blend0 != PSO_BLEND_OPAQUE && ncolor > 0 && color[0] != VK_FORMAT_UNDEFINED)
        set_blend_slot(&bk, 0, blend0);
    bk.a2c = (!prof->eds3_poly_a2c && a2c) ? 1u : 0u;
    bk.topo_class = m->vs_writes_point_size ? 0u : 2u; /* 0=points, 2=triangles */
    bk.poly_fill = prof->eds3_poly_a2c ? 0u : 1u;
    bk.depth_clamp = 0u; /* collapsed when eds3_depth_clamp=1; 0 is default otherwise */
    bk.prim_restart = 0u;
    bk.rp_roaa_mode = prof->classic_roaa ? roaa_mode : VK_RP_ROAA_NONE;
    bk.rp_subpass = prof->classic_roaa ? subpass : 0u;

    PipeManifestRec rec;
    memset(&rec, 0, sizeof rec);
    rec.vs_spv_hash = m->vs_spv_hash;
    rec.fs_spv_hash = m->fs_spv_hash;
    rec.vs_nwords = m->vs_nwords;
    rec.fs_nwords = m->fs_nwords;
    rec.compiled_epoch = 0;
    rec.flags = PM_FLAG_TIER_SYNTH |
                (((uint32_t)hdr_rt_mask << PM_FLAG_HDR_RT_SHIFT) & PM_FLAG_HDR_RT_MASK) |
                extra_flags |
                ((bk.rp_roaa_mode != VK_RP_ROAA_NONE) ? PM_FLAG_ROAA : 0u);
    memcpy(rec.baked, &bk, sizeof bk);

    if (!pso_synth_validate_rec(&rec, prof)) return false;

    /* Deduplicate locally within this shader pair's emitted list (e.g. when EDS3 collapses blend variants). */
    for (uint32_t i = 0; i < *io_cnt; i++) {
        if (memcmp(out_recs[i].baked, rec.baked, sizeof bk) == 0) return false;
    }
    out_recs[(*io_cnt)++] = rec;
    return true;
}

static bool emit_candidate(const PsoShaderMeta *m, const PsoSynthProfile *prof,
                           uint32_t ncolor, const VkFormat color[8], VkFormat depth, VkFormat stencil,
                           PsoBlendKind blend0, bool a2c, uint8_t roaa_mode, uint8_t subpass,
                           uint8_t hdr_rt_mask, PipeManifestRec *out_recs, uint32_t *io_cnt, uint32_t max_out) {
    uint32_t ef = (hdr_rt_mask && m->archive_role == PSO_ROLE_LAYOUT_UI) ? PM_FLAG_HDR_OUT_BIT : 0u;
    return emit_candidate_ex(m, prof, ncolor, color, depth, stencil, blend0, a2c, roaa_mode, subpass,
                             hdr_rt_mask, ef, out_recs, io_cnt, max_out);
}

uint32_t pso_synth_emit_for_pair(const PsoShaderMeta *m, const PsoSynthProfile *prof,
                                 const PsoMaterialHints *hints,
                                 PipeManifestRec *out_recs, uint32_t max_out) {
    (void)hints;
    if (!m || !prof || !out_recs || !max_out || !m->vs_spv_hash || !m->fs_spv_hash) return 0;

    uint32_t cnt = 0;
    /* RS_SCENE (0x3F B10G11R11_UFLOAT) is NEVER promoted to RGBA16F by vk_hdr_promote_rt_target();
     * only RS_OUT (0x25 RGBA8_UNORM) and post-tonemap RGB10A2 (0x3D) promote to RGBA16F under HDR10/SDR-P3. */
    VkFormat scene_fmt = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    VkFormat out_fmt   = prof->fp16_scene ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat rgb10_fmt = prof->fp16_scene ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    VkFormat d32       = VK_FORMAT_D32_SFLOAT;
    VkFormat d16       = VK_FORMAT_D16_UNORM;
    VkFormat undef     = VK_FORMAT_UNDEFINED;
    VkFormat c[8];

    /* Count highest active RT slot and number of written RTs from reflected fs_out_mask. */
    uint32_t n_written = 0, max_rt = 0;
    for (uint32_t i = 0; i < 8u; i++) {
        if ((m->fs_out_mask >> (i * 4u)) & 0xFu) {
            n_written++;
            max_rt = i + 1u;
        }
    }

    /* 1. Depth / Shadow-only pass (fs writes zero color targets): D16_UNORM primary (shadow cascades),
     * D32F secondary, plus 6-RT G-buffer depth-prepass (write_mask=0). Skip for no_ds_write=1 variants. */
    if (n_written == 0) {
        if (m->fs_no_ds_write) return 0;
        memset(c, 0, sizeof c);
        emit_candidate(m, prof, 0, c, d16, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        emit_candidate(m, prof, 0, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        c[0] = VK_FORMAT_R8G8B8A8_UNORM;
        c[1] = VK_FORMAT_R8G8B8A8_SRGB;
        c[2] = undef;
        c[3] = VK_FORMAT_R8G8B8A8_UNORM;
        c[4] = undef;
        c[5] = scene_fmt;
        emit_candidate(m, prof, 6u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        return cnt;
    }

    /* 2. Integer color output (e.g. BC4 noise volume RGBA16_UINT; never blended). */
    if (m->fs_int_out_mask != 0) {
        memset(c, 0, sizeof c);
        for (uint32_t i = 0; i < max_rt; i++) {
            if (!((m->fs_out_mask >> (i * 4u)) & 0xFu)) { c[i] = undef; continue; }
            c[i] = ((m->fs_int_out_mask >> i) & 1u) ? VK_FORMAT_R16G16B16A16_UINT : VK_FORMAT_R8G8B8A8_UNORM;
        }
        emit_candidate(m, prof, max_rt, c, undef, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        return cnt;
    }

    /* 3. UI / Layout shaders (Bootup.pack/Layout/Common.sblarc). */
    if (m->archive_role == PSO_ROLE_LAYOUT_UI) {
        memset(c, 0, sizeof c);
        c[0] = out_fmt;
        emit_candidate_ex(m, prof, 1, c, undef, undef, PSO_BLEND_ALPHA, false,
                          VK_RP_ROAA_NONE, 0, 0x1u, PM_FLAG_HDR_OUT_BIT, out_recs, &cnt, max_out);
        emit_candidate_ex(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                          VK_RP_ROAA_NONE, 0, 0x1u, PM_FLAG_HDR_OUT_BIT, out_recs, &cnt, max_out);
        emit_candidate_ex(m, prof, 1, c, undef, undef, PSO_BLEND_UI_MAX, false,
                          VK_RP_ROAA_NONE, 0, 0x1u, PM_FLAG_HDR_OUT_BIT, out_recs, &cnt, max_out);
        emit_candidate_ex(m, prof, 1, c, undef, undef, PSO_BLEND_ADD, false,
                          VK_RP_ROAA_NONE, 0, 0x1u, PM_FLAG_HDR_OUT_BIT, out_recs, &cnt, max_out);
        if (prof->fp16_scene) {
            /* Non-display UI/icon/minimap offscreen targets remain RGBA8_UNORM even under HDR10/SDR-P3. */
            c[0] = VK_FORMAT_R8G8B8A8_UNORM;
            emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                           VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
            emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_UI_MAX, false,
                           VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        }
        return cnt;
    }

    /* 4. Deferred G-Buffer MRT pass (3+ written RTs or sparse slots 0,1,3[,5,7]: uking_mat / terrain / foliage).
     * Canonical layout: [RGBA8|RG8|R8, RGBA8_SRGB, UNDEF, RGBA8, UNDEF, B10G11R11_UFLOAT (, UNDEF, R32F)], D32F. */
    if (n_written >= 3u || max_rt >= 4u) {
        memset(c, 0, sizeof c);
        c[0] = VK_FORMAT_R8G8B8A8_UNORM;
        c[1] = VK_FORMAT_R8G8B8A8_SRGB;
        c[2] = undef;
        c[3] = VK_FORMAT_R8G8B8A8_UNORM;
        c[4] = undef;
        c[5] = scene_fmt;
        /* batch[0]: 6-RT RGBA8 primary (matches main world + skinned actor dissolve G-buffer). */
        emit_candidate(m, prof, 6u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[1]: 6-RT RG8 secondary (Wave B: high-frequency normal/spec G-buffer variant). */
        c[0] = VK_FORMAT_R8G8_UNORM;
        emit_candidate(m, prof, 6u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[2]: 6-RT RGBA8 ROAA single-subpass (classic ROAA on Mali r49+). */
        c[0] = VK_FORMAT_R8G8B8A8_UNORM;
        if (prof->classic_roaa) {
            emit_candidate(m, prof, 6u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                           VK_RP_ROAA_SINGLE, 0, 0, out_recs, &cnt, max_out);
        }
        /* batch[3]: 8-RT RGBA8 (+ R32F slot 7 linear-depth/aux). */
        c[6] = undef;
        c[7] = VK_FORMAT_R32_SFLOAT;
        emit_candidate(m, prof, 8u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[4]: 6-RT R8 variant. */
        c[0] = VK_FORMAT_R8_UNORM;
        emit_candidate(m, prof, 6u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[5]: 8-RT RG8 variant. */
        c[0] = VK_FORMAT_R8G8_UNORM;
        emit_candidate(m, prof, 8u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        if (prof->classic_roaa) {
            c[0] = VK_FORMAT_R8G8_UNORM;
            emit_candidate(m, prof, 6u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                           VK_RP_ROAA_SINGLE, 0, 0, out_recs, &cnt, max_out);
            c[0] = VK_FORMAT_R8G8B8A8_UNORM;
            emit_candidate(m, prof, 8u, c, d32, undef, PSO_BLEND_OPAQUE, false,
                           VK_RP_ROAA_SINGLE, 0, 0, out_recs, &cnt, max_out);
        }
        return cnt;
    }

    /* 5. Resident VFX (Bootup.pack/Effect/GameResident.sesetlist: warp/teleport ribbons, runes) & Effects. */
    if (m->archive_role == PSO_ROLE_RESIDENT_VFX || m->archive_role == PSO_ROLE_EFFECT) {
        memset(c, 0, sizeof c);
        c[0] = scene_fmt;
        /* batch[0]: B10G11R11F + D32F alpha blend (SA/1-SA, SA/1-SA). */
        emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_ALPHA, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[1]: B10G11R11F + D32F additive blend (SA/ONE, SA/ONE). */
        emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_ADD, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[2]: B10G11R11F + D32F opaque. */
        emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        if (m->archive_role == PSO_ROLE_RESIDENT_VFX) {
            /* Secondary VFX passes: RGBA16F depth-tested (ZERO alpha) + B10G11R11F ZERO alpha + D16 premul. */
            c[0] = VK_FORMAT_R16G16B16A16_SFLOAT;
            emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_ALPHA_Z, false,
                           VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
            emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_ADD_Z, false,
                           VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
            c[0] = scene_fmt;
            emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_ALPHA_Z, false,
                           VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
            emit_candidate(m, prof, 1, c, d16, undef, PSO_BLEND_PREMUL_SA, false,
                           VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        }
        return cnt;
    }

    /* 6. AGL System / Deferred Lighting / Post-Process (depthless + depth-tested light/bloom/AO/HUD passes). */
    if (m->archive_role == PSO_ROLE_AGL_SYS) {
        memset(c, 0, sizeof c);
        /* batch[0]: RGBA16F depthless opaque (HDR lighting/bloom/composite). */
        c[0] = VK_FORMAT_R16G16B16A16_SFLOAT;
        emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[1]: RGBA16F depthless alpha blend. */
        emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_ALPHA, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[2]: RGBA16F depthless additive blend. */
        emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_ADD, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[3]: B10G11R11F depthless opaque. */
        c[0] = scene_fmt;
        emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[4]: RGBA8 depthless opaque (SDR post/HUD/shadow masks). */
        c[0] = VK_FORMAT_R8G8B8A8_UNORM;
        emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[5]: R16_UNORM depthless opaque (shadow gather / height / AO). */
        c[0] = VK_FORMAT_R16_UNORM;
        emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[6]: R8_UNORM depthless opaque (SSAO / cloud / mask). */
        c[0] = VK_FORMAT_R8_UNORM;
        emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[7]: B10G11R11F + D32F opaque (sky/fog/light volumes). */
        c[0] = scene_fmt;
        emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[8..9]: RGBA16F + D32F depth-tested alpha/add (ZERO alpha). */
        c[0] = VK_FORMAT_R16G16B16A16_SFLOAT;
        emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_ALPHA_Z, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_ADD_Z, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        /* batch[10]: RGB10A2 depthless opaque in SDR (under fp16_scene batch[0] already emits RGBA16F). */
        if (!prof->fp16_scene) {
            c[0] = rgb10_fmt;
            emit_candidate_ex(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                              VK_RP_ROAA_NONE, 0, 0x1u, PM_FLAG_HDR_RGB10_BIT, out_recs, &cnt, max_out);
        }
        /* batch[11]: B10G11R11F + D16 premul-SA. */
        c[0] = scene_fmt;
        emit_candidate(m, prof, 1, c, d16, undef, PSO_BLEND_PREMUL_SA, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
        if (prof->classic_roaa && m->vs_screen_uv != 0) {
            c[0] = scene_fmt;
            emit_candidate(m, prof, 1, c, undef, undef, PSO_BLEND_OPAQUE, false,
                           VK_RP_ROAA_SINGLE, 0, 0, out_recs, &cnt, max_out);
            emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_OPAQUE, false,
                           VK_RP_ROAA_SPLIT2, 1, 0, out_recs, &cnt, max_out);
        }
        return cnt;
    }

    /* 7. Single/Dual-RT Forward / Translucent / Water / Dissolve (uking_mat / terrain / foliage). */
    memset(c, 0, sizeof c);
    c[0] = scene_fmt;
    if (max_rt >= 2u) c[1] = VK_FORMAT_R8G8B8A8_UNORM;
    uint32_t nc = (max_rt >= 2u) ? max_rt : 1u;
    if (nc > 2u) nc = 2u;

    /* batch[0]: B10G11R11F + D32F opaque (largest single template in BOTW: 449 PSOs). */
    emit_candidate(m, prof, nc, c, d32, undef, PSO_BLEND_OPAQUE, false,
                   VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
    /* batch[1]: B10G11R11F + D32F alpha blend (SA/1-SA, SA/1-SA). */
    emit_candidate(m, prof, nc, c, d32, undef, PSO_BLEND_ALPHA, false,
                   VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
    /* batch[2]: B10G11R11F + D32F additive blend (SA/ONE, SA/ONE). */
    emit_candidate(m, prof, nc, c, d32, undef, PSO_BLEND_ADD, false,
                   VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
    /* batch[3]: B10G11R11F + D16 premul-SA (shadow/light scatter pass). */
    emit_candidate(m, prof, 1, c, d16, undef, PSO_BLEND_PREMUL_SA, false,
                   VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
    /* batch[4]: B10G11R11F + D32F alpha-Z. */
    emit_candidate(m, prof, 1, c, d32, undef, PSO_BLEND_ALPHA_Z, false,
                   VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
    /* batch[5]: B10G11R11F + D16 opaque. */
    emit_candidate(m, prof, 1, c, d16, undef, PSO_BLEND_OPAQUE, false,
                   VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
    if (prof->classic_roaa) {
        emit_candidate(m, prof, nc, c, d32, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_SINGLE, 0, 0, out_recs, &cnt, max_out);
        emit_candidate(m, prof, nc, c, d32, undef, PSO_BLEND_ALPHA, false,
                       VK_RP_ROAA_SINGLE, 0, 0, out_recs, &cnt, max_out);
    }
    if (m->fs_uses_discard && !m->fs_no_ds_write) {
        /* Discard-masked forward/dissolve actors may also cast into D16 shadow cascades. */
        memset(c, 0, sizeof c);
        emit_candidate(m, prof, 0, c, d16, undef, PSO_BLEND_OPAQUE, false,
                       VK_RP_ROAA_NONE, 0, 0, out_recs, &cnt, max_out);
    }
    return cnt;
}
