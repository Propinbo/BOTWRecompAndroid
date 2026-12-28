// Standalone unit tests for Zero-IP Tier-2 PSO Synthesizer (pso_synth.c).
// Verifies zero-failure validation gate, ROAA subpass synthesis, EDS3 depth-clamp/blend collapse,
// HDR10 <-> SDR re-hydration, integer-RT blend rejection, and RAM-tiered budget scaling.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/nvn/vulkan/pso_synth.h"

static bool mock_format_ok(VkFormat fmt, bool is_depth, bool need_blend) {
    if (is_depth) {
        return fmt == VK_FORMAT_D32_SFLOAT_S8_UINT || fmt == VK_FORMAT_D32_SFLOAT ||
               fmt == VK_FORMAT_D24_UNORM_S8_UINT;
    }
    if (fmt == VK_FORMAT_R8G8B8A8_UINT || fmt == VK_FORMAT_R16G16B16A16_UINT ||
        fmt == VK_FORMAT_R8_UINT || fmt == VK_FORMAT_R32_UINT)
        return !need_blend;
    return fmt == VK_FORMAT_R8G8B8A8_UNORM || fmt == VK_FORMAT_R8G8B8A8_SRGB ||
           fmt == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
           fmt == VK_FORMAT_R16G16B16A16_SFLOAT || fmt == VK_FORMAT_B10G11R11_UFLOAT_PACK32 ||
           fmt == VK_FORMAT_R16G16_UNORM || fmt == VK_FORMAT_R16G16_SNORM ||
           fmt == VK_FORMAT_R8_UNORM || fmt == VK_FORMAT_R16_SFLOAT;
}

static PsoSynthProfile make_mali_g1_profile(bool fp16_scene) {
    PsoSynthProfile p;
    memset(&p, 0, sizeof p);
    p.fp16_scene = fp16_scene;
    p.classic_roaa = true;
    p.dyn_vi = true;
    p.eds = true;
    p.eds2 = true;
    p.eds3_depth_clamp = true;
    p.eds3_blend = false;
    p.eds3_poly_a2c = false;
    p.baked_size = (uint32_t)sizeof(PsoBakedPipeKey);
    p.max_synth_psos = pso_synth_budget_from_pcache_limit(192u * 1024u * 1024u);
    p.format_ok = mock_format_ok;
    return p;
}

static void test_budget_scaling(void) {
    uint32_t zero = pso_synth_budget_from_pcache_limit(0u);
    uint32_t tiny = pso_synth_budget_from_pcache_limit(16u * 1024u * 1024u);
    uint32_t low  = pso_synth_budget_from_pcache_limit(64u * 1024u * 1024u);
    uint32_t mid  = pso_synth_budget_from_pcache_limit(128u * 1024u * 1024u);
    uint32_t high = pso_synth_budget_from_pcache_limit(192u * 1024u * 1024u);
    assert(zero == 0u);
    assert(tiny >= 64u && tiny < low);
    assert(low >= 1200u && low < mid);
    assert(mid < high && high <= 8000u);
    printf("  [OK] budget scaling: tiny=%u low=%u mid=%u high=%u\n", tiny, low, mid, high);
}

static void test_zero_failure_and_roaa_synthesis(void) {
    PsoSynthProfile prof = make_mali_g1_profile(true);
    PsoMaterialHints hints = {.fres_scanned = 12, .opaque_count = 40, .mask_count = 15, .translucent_count = 18};

    /* 1. Resident VFX (Link teleport ribbon): must emit additive + alpha templates on RGBA16F scene RT */
    PsoShaderMeta vfx = {0};
    vfx.vs_spv_hash = 0x1111222233334444ull;
    vfx.fs_spv_hash = 0x5555666677778888ull;
    vfx.fs_out_mask = 0xFu; /* RT0 */
    vfx.archive_role = PSO_ROLE_RESIDENT_VFX;
    vfx.fs_uses_discard = true;

    PipeManifestRec recs[16];
    uint32_t n = pso_synth_emit_for_pair(&vfx, &prof, &hints, recs, 16);
    assert(n >= 2u);
    bool saw_fp16 = false, saw_blend = false;
    for (uint32_t i = 0; i < n; i++) {
        assert(pso_synth_validate_rec(&recs[i], &prof));
        assert((recs[i].flags & PM_FLAG_TIER_MASK) == PM_FLAG_TIER_SYNTH);
        const PsoBakedPipeKey *bk = (const PsoBakedPipeKey *)recs[i].baked;
        assert(bk->depth_clamp == 0u); /* EDS3 DepthClamp collapsed to dynamic state */
        if (bk->color[0] == VK_FORMAT_R16G16B16A16_SFLOAT) saw_fp16 = true;
        if (bk->blend_on) saw_blend = true;
    }
    assert(saw_fp16 && saw_blend);

    /* 2. Multi-MRT uking_mat (4 RTs): must include ROAA classic subpass templates on Mali */
    PsoShaderMeta mat = {0};
    mat.vs_spv_hash = 0xAAAABBBBCCCCDDDDull;
    mat.fs_spv_hash = 0x123456789ABCDEF0ull;
    mat.fs_out_mask = 0xFFFFu; /* 4 RTs */
    mat.archive_role = PSO_ROLE_UKING_MAT;
    n = pso_synth_emit_for_pair(&mat, &prof, &hints, recs, 16);
    assert(n >= 1u);
    bool saw_roaa = false;
    for (uint32_t i = 0; i < n; i++) {
        assert(pso_synth_validate_rec(&recs[i], &prof));
        const PsoBakedPipeKey *bk = (const PsoBakedPipeKey *)recs[i].baked;
        if (bk->rp_roaa_mode != 0u) saw_roaa = true;
    }
    assert(saw_roaa);

    /* 3. Integer output shader: must NEVER emit blend-enabled record (VUID-06041 safety) */
    PsoShaderMeta ishd = {0};
    ishd.vs_spv_hash = 0x2222333344445555ull;
    ishd.fs_spv_hash = 0x6666777788889999ull;
    ishd.fs_out_mask = 0xFu;
    ishd.fs_int_out_mask = 0x1u;
    ishd.archive_role = PSO_ROLE_AGL_SYS;
    n = pso_synth_emit_for_pair(&ishd, &prof, &hints, recs, 16);
    assert(n >= 1u);
    for (uint32_t i = 0; i < n; i++) {
        assert(pso_synth_validate_rec(&recs[i], &prof));
        const PsoBakedPipeKey *bk = (const PsoBakedPipeKey *)recs[i].baked;
        assert(bk->blend_on == 0u);
    }

    /* 4. Turnip EDS3 blend collapse: fewer permutations when eds3_blend=true */
    PsoSynthProfile turnip = prof;
    turnip.classic_roaa = false;
    turnip.eds3_blend = true;
    turnip.eds3_poly_a2c = true;
    uint32_t n_mali = pso_synth_emit_for_pair(&vfx, &prof, &hints, recs, 16);
    PipeManifestRec trecs[16];
    uint32_t n_turnip = pso_synth_emit_for_pair(&vfx, &turnip, &hints, trecs, 16);
    assert(n_turnip >= 1u && n_turnip < n_mali);
    for (uint32_t i = 0; i < n_turnip; i++) {
        assert(pso_synth_validate_rec(&trecs[i], &turnip));
        const PsoBakedPipeKey *bk = (const PsoBakedPipeKey *)trecs[i].baked;
        assert(bk->blend_on == 0u && bk->rp_roaa_mode == 0u);
    }
    printf("  [OK] zero-failure & ROAA/EDS3 synthesis (vfx mali=%u turnip=%u)\n", n_mali, n_turnip);
}

static void test_hdr_sdr_rehydration(void) {
    PsoSynthProfile prof_sdr = make_mali_g1_profile(false);
    PsoShaderMeta vfx = {0};
    vfx.vs_spv_hash = 0xCAFEBABE11112222ull;
    vfx.fs_spv_hash = 0xDEADBEEF33334444ull;
    vfx.fs_out_mask = 0xFu;
    vfx.archive_role = PSO_ROLE_RESIDENT_VFX;

    PipeManifestRec recs[16];
    uint32_t n = pso_synth_emit_for_pair(&vfx, &prof_sdr, NULL, recs, 16);
    assert(n >= 1u);
    /* Mark slot 0 as HDR-promoted RT and re-hydrate SDR -> HDR10/P3 */
    recs[0].flags |= (1u << PM_FLAG_HDR_RT_SHIFT);
    PsoBakedPipeKey *bk = (PsoBakedPipeKey *)recs[0].baked;
    bk->color[0] = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    bk->depth_clamp = 1u;

    bool changed = pso_synth_rehydrate_record(&recs[0], true, true, true, (uint32_t)sizeof(PsoBakedPipeKey));
    assert(changed);
    assert(bk->color[0] == VK_FORMAT_R16G16B16A16_SFLOAT);
    assert(bk->depth_clamp == 0u);

    /* Re-hydrate back HDR10 -> SDR */
    changed = pso_synth_rehydrate_record(&recs[0], false, true, true, (uint32_t)sizeof(PsoBakedPipeKey));
    assert(changed);
    assert(bk->color[0] == VK_FORMAT_B10G11R11_UFLOAT_PACK32);
    printf("  [OK] HDR10 <-> SDR record re-hydration\n");
}

static void test_fres_hint_scanner(void) {
    const char buf[] = "FRES\0dummy\0gsys_render_state_mode\0gsys_alpha_test_enable\0"
                       "gsys_render_state_blend_mode\0padding_tail_bytes_0123456789";
    PsoMaterialHints h = {0};
    pso_synth_scan_fres_hints((const uint8_t *)buf, sizeof buf, &h);
    assert(h.fres_scanned == 1u);
    assert(h.opaque_count == 1u && h.translucent_count == 1u && h.mask_count == 1u && h.blend_mode_count == 1u);
    printf("  [OK] FRES material hint scanner\n");
}

int main(void) {
    printf("test_pso_synth: running...\n");
    test_budget_scaling();
    test_zero_failure_and_roaa_synthesis();
    test_hdr_sdr_rehydration();
    test_fres_hint_scanner();
    printf("test_pso_synth: ALL PASSED\n");
    return 0;
}
