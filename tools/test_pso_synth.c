// Standalone unit tests for Zero-IP Tier-2 PSO Synthesizer (pso_synth.c).
// Verifies zero-failure validation gate, ROAA subpass synthesis, EDS3 depth-clamp/blend collapse,
// HDR10 <-> SDR re-hydration, integer-RT blend rejection, and RAM-tiered budget scaling.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/nvn/vulkan/local_read.h"
#include "../runtime/nvn/vulkan/pso_synth.h"

static bool mock_format_ok(VkFormat fmt, bool is_depth, bool need_blend) {
    if (is_depth) {
        return fmt == VK_FORMAT_D32_SFLOAT_S8_UINT || fmt == VK_FORMAT_D32_SFLOAT ||
               fmt == VK_FORMAT_D16_UNORM || fmt == VK_FORMAT_D24_UNORM_S8_UINT;
    }
    if (fmt == VK_FORMAT_R8G8B8A8_UINT || fmt == VK_FORMAT_R16G16B16A16_UINT ||
        fmt == VK_FORMAT_R8_UINT || fmt == VK_FORMAT_R32_UINT)
        return !need_blend;
    return fmt == VK_FORMAT_R8G8B8A8_UNORM || fmt == VK_FORMAT_R8G8B8A8_SRGB ||
           fmt == VK_FORMAT_R8G8_UNORM || fmt == VK_FORMAT_R16_UNORM ||
           fmt == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || fmt == VK_FORMAT_R32_SFLOAT ||
           fmt == VK_FORMAT_R16G16B16A16_SFLOAT || fmt == VK_FORMAT_B10G11R11_UFLOAT_PACK32 ||
           fmt == VK_FORMAT_R16G16_UNORM || fmt == VK_FORMAT_R16G16_SNORM ||
           fmt == VK_FORMAT_R16G16_SFLOAT || fmt == VK_FORMAT_R32G32B32A32_SFLOAT ||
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
    uint32_t xhi  = pso_synth_budget_from_pcache_limit(256u * 1024u * 1024u);
    assert(zero == 0u);
    assert(tiny >= 64u && tiny < low);
    assert(low >= 2200u && low < mid);
    assert(mid < high && high == 18000u);
    assert(xhi == 24000u);
    printf("  [OK] budget scaling: tiny=%u low=%u mid=%u high=%u xhi=%u\n", tiny, low, mid, high, xhi);
}

static void test_zero_failure_and_roaa_synthesis(void) {
    PsoSynthProfile prof = make_mali_g1_profile(true);
    PsoMaterialHints hints = {.fres_scanned = 12, .opaque_count = 40, .mask_count = 15, .translucent_count = 18};

    /* 1. Resident VFX: B10G11R11_UFLOAT scene RT (never falsely promoted to RGBA16F), D32F (zero D32S8!),
     * and real SA/1-SA, SA/1-SA alpha blend. */
    PsoShaderMeta vfx = {0};
    vfx.vs_spv_hash = 0x1111222233334444ull;
    vfx.fs_spv_hash = 0x5555666677778888ull;
    vfx.fs_out_mask = 0xFu; /* RT0 */
    vfx.archive_role = PSO_ROLE_RESIDENT_VFX;
    vfx.fs_uses_discard = true;

    PipeManifestRec recs[16];
    uint32_t n = pso_synth_emit_for_pair(&vfx, &prof, &hints, recs, 16);
    assert(n >= 3u);
    bool saw_r11g11b10 = false, saw_blend_sa_sa = false;
    for (uint32_t i = 0; i < n; i++) {
        assert(pso_synth_validate_rec(&recs[i], &prof));
        assert((recs[i].flags & PM_FLAG_TIER_MASK) == PM_FLAG_TIER_SYNTH);
        const PsoBakedPipeKey *bk = (const PsoBakedPipeKey *)recs[i].baked;
        assert(bk->depth_clamp == 0u);
        assert(bk->depth != VK_FORMAT_D32_SFLOAT_S8_UINT);
        assert(bk->stencil == VK_FORMAT_UNDEFINED);
        if (bk->color[0] == VK_FORMAT_B10G11R11_UFLOAT_PACK32) saw_r11g11b10 = true;
        if ((bk->blend_on & 1u) && bk->blend[0][1] == 5u && bk->blend[0][2] == 6u &&
            bk->blend[0][3] == 5u && bk->blend[0][4] == 6u)
            saw_blend_sa_sa = true;
    }
    assert(saw_r11g11b10 && saw_blend_sa_sa);

    /* 2. Multi-MRT uking_mat (sparse slots 0,1,3 -> 0xF0FFu): must emit 6-RT G-buffer with UNDEF holes,
     * RGBA8_SRGB on RT1, B10G11R11 on RT5, write_mask[5]=0, RG8 secondary, ROAA m1/m2, wm=0 depth-prepass, and D16 shadow. */
    PsoShaderMeta mat = {0};
    mat.vs_spv_hash = 0xAAAABBBBCCCCDDDDull;
    mat.fs_spv_hash = 0x123456789ABCDEF0ull;
    mat.fs_out_mask = 0x0000F0FFu; /* RTs 0, 1, 3 written; RT 5 not written */
    mat.archive_role = PSO_ROLE_UKING_MAT;
    mat.fs_uses_discard = true;
    PipeManifestRec grecs[24];
    n = pso_synth_emit_for_pair(&mat, &prof, &hints, grecs, 24);
    assert(n >= 8u);
    bool saw_roaa = false, saw_roaa2 = false, saw_rg8 = false, saw_gbuf6 = false, saw_wm0 = false, saw_d16 = false;
    for (uint32_t i = 0; i < n; i++) {
        assert(pso_synth_validate_rec(&grecs[i], &prof));
        const PsoBakedPipeKey *bk = (const PsoBakedPipeKey *)grecs[i].baked;
        assert(bk->stencil == VK_FORMAT_UNDEFINED);
        if (bk->ncolor == 0u && bk->depth == VK_FORMAT_D16_UNORM) { saw_d16 = true; continue; }
        assert(bk->color[1] == VK_FORMAT_R8G8B8A8_SRGB);
        assert(bk->color[2] == VK_FORMAT_UNDEFINED && bk->color[4] == VK_FORMAT_UNDEFINED);
        assert(bk->color[5] == VK_FORMAT_B10G11R11_UFLOAT_PACK32);
        if (bk->ncolor == 6u && bk->color[0] == VK_FORMAT_R8G8B8A8_UNORM && bk->write_mask[0] == 0u) {
            saw_wm0 = true;
            assert(bk->write_mask[1] == 0u && bk->write_mask[3] == 0u);
        } else {
            assert(bk->write_mask[0] == 0xFu && bk->write_mask[1] == 0xFu && bk->write_mask[2] == 0u &&
                   bk->write_mask[3] == 0xFu && bk->write_mask[4] == 0u && bk->write_mask[5] == 0u);
        }
        if (bk->ncolor == 6u && bk->color[0] == VK_FORMAT_R8G8B8A8_UNORM) saw_gbuf6 = true;
        if (bk->ncolor == 6u && bk->color[0] == VK_FORMAT_R8G8_UNORM) saw_rg8 = true;
        if (bk->rp_roaa_mode == VK_RP_ROAA_SINGLE) saw_roaa = true;
        if (bk->rp_roaa_mode == VK_RP_ROAA_SPLIT2) saw_roaa2 = true;
    }
    assert(saw_gbuf6 && saw_rg8 && saw_roaa && saw_roaa2 && saw_wm0 && saw_d16);

    /* 3. Depth-only shadow caster: D16_UNORM primary, D32_SFLOAT secondary, plus 6-RT G-buf depth-prepass (wm=0). */
    PsoShaderMeta shd = {0};
    shd.vs_spv_hash = 0x3333444455556666ull;
    shd.fs_spv_hash = 0x777788889999AAAAull;
    shd.fs_out_mask = 0u;
    shd.archive_role = PSO_ROLE_UKING_MAT;
    n = pso_synth_emit_for_pair(&shd, &prof, &hints, recs, 16);
    assert(n == 3u);
    assert(((const PsoBakedPipeKey *)recs[0].baked)->depth == VK_FORMAT_D16_UNORM);
    assert(((const PsoBakedPipeKey *)recs[1].baked)->depth == VK_FORMAT_D32_SFLOAT);
    assert(((const PsoBakedPipeKey *)recs[2].baked)->ncolor == 6u);
    assert(((const PsoBakedPipeKey *)recs[2].baked)->depth == VK_FORMAT_D32_SFLOAT);
    assert(((const PsoBakedPipeKey *)recs[2].baked)->write_mask[0] == 0u);

    /* 4. Integer output shader: must NEVER emit blend-enabled record (VUID-06041 safety) */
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

    /* 5. Turnip EDS3 blend collapse: fewer permutations when eds3_blend=true */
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
        assert(bk->blend_on == 0u && bk->rp_roaa_mode == 0u && bk->poly_fill == 0u && bk->a2c == 0u &&
               bk->write_mask[0] == 0u);
    }

    /* 6. dyn_vi == false must safely return 0, and fs_no_ds_write must skip depth-only & D16 shadow-casters. */
    PsoSynthProfile no_dvi = prof;
    no_dvi.dyn_vi = false;
    assert(pso_synth_emit_for_pair(&vfx, &no_dvi, &hints, recs, 16) == 0u);
    PsoShaderMeta nds = shd;
    nds.fs_no_ds_write = true;
    assert(pso_synth_emit_for_pair(&nds, &prof, &hints, recs, 16) == 0u);

    /* 7. Validation rejects mismatched depth!=stencil, write_mask>0xF, and non-zero trailing color[ncolor..7].
     * Also verify AGL_SYS emits >24 templates cleanly into PSO_SYNTH_MAX_PER_PAIR and TERRAIN emits clipmap passes. */
    PsoShaderMeta agl = {0};
    agl.vs_spv_hash = 0x5555666677778888ull;
    agl.fs_spv_hash = 0x9999AAAABBBBCCCCull;
    agl.fs_out_mask = 0xFFu;
    agl.vs_screen_uv = 1u;
    agl.archive_role = PSO_ROLE_AGL_SYS;
    PipeManifestRec arecs[PSO_SYNTH_MAX_PER_PAIR];
    uint32_t n_agl = pso_synth_emit_for_pair(&agl, &prof, &hints, arecs, PSO_SYNTH_MAX_PER_PAIR);
    assert(n_agl >= 25u && n_agl <= PSO_SYNTH_MAX_PER_PAIR);
    for (uint32_t i = 0; i < n_agl; i++) assert(pso_synth_validate_rec(&arecs[i], &prof));

    PsoShaderMeta ter = {0};
    ter.vs_spv_hash = 0x7777888899990000ull;
    ter.fs_spv_hash = 0x1111000022223333ull;
    ter.fs_out_mask = 0xFu;
    ter.archive_role = PSO_ROLE_TERRAIN;
    uint32_t n_ter = pso_synth_emit_for_pair(&ter, &prof, &hints, arecs, PSO_SYNTH_MAX_PER_PAIR);
    bool saw_ter_rg16f = false, saw_ter_min_wm2 = false;
    for (uint32_t i = 0; i < n_ter; i++) {
        assert(pso_synth_validate_rec(&arecs[i], &prof));
        const PsoBakedPipeKey *bk = (const PsoBakedPipeKey *)arecs[i].baked;
        if (bk->color[0] == VK_FORMAT_R16G16_SFLOAT) saw_ter_rg16f = true;
        if (bk->color[0] == VK_FORMAT_R8G8_UNORM && bk->write_mask[0] == 0x2u && bk->blend[0][5] == 4u)
            saw_ter_min_wm2 = true;
    }
    assert(saw_ter_rg16f && saw_ter_min_wm2);

    PipeManifestRec bad = arecs[0];
    ((PsoBakedPipeKey *)bad.baked)->depth = VK_FORMAT_D32_SFLOAT;
    ((PsoBakedPipeKey *)bad.baked)->stencil = VK_FORMAT_D16_UNORM;
    assert(!pso_synth_validate_rec(&bad, &prof));
    bad = recs[0];
    ((PsoBakedPipeKey *)bad.baked)->write_mask[0] = 0x1Fu;
    assert(!pso_synth_validate_rec(&bad, &prof));
    bad = recs[0];
    ((PsoBakedPipeKey *)bad.baked)->color[1] = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    assert(!pso_synth_validate_rec(&bad, &prof));
    printf("  [OK] zero-failure & ROAA/EDS3/G-buf/D16/VUID synthesis (vfx mali=%u turnip=%u agl=%u)\n",
           n_mali, n_turnip, n_agl);
}

static void test_hdr_sdr_rehydration(void) {
    PsoSynthProfile prof_sdr = make_mali_g1_profile(false);
    PsoShaderMeta ui = {0};
    ui.vs_spv_hash = 0xCAFEBABE11112222ull;
    ui.fs_spv_hash = 0xDEADBEEF33334444ull;
    ui.fs_out_mask = 0xFu;
    ui.archive_role = PSO_ROLE_LAYOUT_UI;

    PipeManifestRec recs[16];
    uint32_t n = pso_synth_emit_for_pair(&ui, &prof_sdr, NULL, recs, 16);
    assert(n >= 1u);
    PsoBakedPipeKey *bk = (PsoBakedPipeKey *)recs[0].baked;
    assert(bk->color[0] == VK_FORMAT_R8G8B8A8_UNORM);
    bk->depth_clamp = 1u;

    /* Re-hydrate RS_OUT 3-way: SDR RGBA8 <-> 10-bit SDR P3 RGB10A2 <-> HDR10 RGBA16F */
    bool changed = pso_synth_rehydrate_record_ex(&recs[0], PSO_TARGET_WCG_RGB10A2, true, true, (uint32_t)sizeof(PsoBakedPipeKey));
    assert(changed);
    assert(bk->color[0] == VK_FORMAT_A2B10G10R10_UNORM_PACK32);
    assert(bk->depth_clamp == 0u);

    changed = pso_synth_rehydrate_record_ex(&recs[0], PSO_TARGET_HDR_FP16, true, true, (uint32_t)sizeof(PsoBakedPipeKey));
    assert(changed);
    assert(bk->color[0] == VK_FORMAT_R16G16B16A16_SFLOAT);

    changed = pso_synth_rehydrate_record_ex(&recs[0], PSO_TARGET_WCG_RGB10A2, true, true, (uint32_t)sizeof(PsoBakedPipeKey));
    assert(changed);
    assert(bk->color[0] == VK_FORMAT_A2B10G10R10_UNORM_PACK32);

    /* Re-hydrate back -> SDR RGBA8 via legacy wrapper */
    changed = pso_synth_rehydrate_record(&recs[0], false, true, true, (uint32_t)sizeof(PsoBakedPipeKey));
    assert(changed);
    assert(bk->color[0] == VK_FORMAT_R8G8B8A8_UNORM);

    /* Verify direct synthesis under PSO_TARGET_WCG_RGB10A2 emits BOTH RGB10A2 display UI & RGBA8 offscreen UI */
    PsoSynthProfile prof_wcg10 = make_mali_g1_profile(false);
    prof_wcg10.target_profile = PSO_TARGET_WCG_RGB10A2;
    uint32_t n_wcg = pso_synth_emit_for_pair(&ui, &prof_wcg10, NULL, recs, 16);
    bool ui_rgb10 = false, ui_rgba8 = false;
    for (uint32_t i = 0; i < n_wcg; i++) {
        VkFormat cf = ((PsoBakedPipeKey *)recs[i].baked)->color[0];
        if (cf == VK_FORMAT_A2B10G10R10_UNORM_PACK32) ui_rgb10 = true;
        if (cf == VK_FORMAT_R8G8B8A8_UNORM) ui_rgba8 = true;
    }
    assert(ui_rgb10 && ui_rgba8);
    /* Restore recs[0] as SDR UI for remaining assertions */
    n = pso_synth_emit_for_pair(&ui, &prof_sdr, NULL, recs, 16);
    assert(n >= 1u);

    /* Re-hydrate PM_FLAG_HDR_RGB10_BIT SDR <-> HDR10, and verify RS_SCENE (B10G11R11) is NEVER mutated. */
    PsoShaderMeta agl = {0};
    agl.vs_spv_hash = 0xAAAABBBB11112222ull;
    agl.fs_spv_hash = 0xCCCCDDDD33334444ull;
    agl.fs_out_mask = 0xFu;
    agl.archive_role = PSO_ROLE_AGL_SYS;
    n = pso_synth_emit_for_pair(&agl, &prof_sdr, NULL, recs, 16);
    bool saw_rgb10 = false, saw_scene = false;
    for (uint32_t i = 0; i < n; i++) {
        PsoBakedPipeKey *rbk = (PsoBakedPipeKey *)recs[i].baked;
        if (recs[i].flags & PM_FLAG_HDR_RGB10_BIT) {
            saw_rgb10 = true;
            assert(rbk->color[0] == VK_FORMAT_A2B10G10R10_UNORM_PACK32);
            assert(pso_synth_rehydrate_record_ex(&recs[i], PSO_TARGET_HDR_FP16, true, true, (uint32_t)sizeof(PsoBakedPipeKey)));
            assert(rbk->color[0] == VK_FORMAT_R16G16B16A16_SFLOAT);
            assert(pso_synth_rehydrate_record_ex(&recs[i], PSO_TARGET_WCG_RGB10A2, true, true, (uint32_t)sizeof(PsoBakedPipeKey)));
            assert(rbk->color[0] == VK_FORMAT_A2B10G10R10_UNORM_PACK32);
            assert(!pso_synth_rehydrate_record_ex(&recs[i], PSO_TARGET_SDR_RGBA8, true, true, (uint32_t)sizeof(PsoBakedPipeKey)));
            assert(rbk->color[0] == VK_FORMAT_A2B10G10R10_UNORM_PACK32);
        } else if (rbk->color[0] == VK_FORMAT_B10G11R11_UFLOAT_PACK32) {
            saw_scene = true;
            assert(!pso_synth_rehydrate_record(&recs[i], true, true, true, (uint32_t)sizeof(PsoBakedPipeKey)));
            assert(rbk->color[0] == VK_FORMAT_B10G11R11_UFLOAT_PACK32);
        }
    }
    assert(saw_rgb10 && saw_scene);

    /* Verify AGL_SYS under WCG_RGB10A2 places RGB10A2 in Wave B (index 3) and emits blended RGB10A2 variants. */
    uint32_t n_agl_wcg = pso_synth_emit_for_pair(&agl, &prof_wcg10, NULL, recs, 24);
    assert(n_agl_wcg >= 12u);
    assert(((PsoBakedPipeKey *)recs[3].baked)->color[0] == VK_FORMAT_A2B10G10R10_UNORM_PACK32);
    assert((recs[3].flags & PM_FLAG_HDR_OUT_BIT) != 0u);
    bool agl_rgb10_blend = false;
    for (uint32_t i = 0; i < n_agl_wcg; i++) {
        PsoBakedPipeKey *rbk = (PsoBakedPipeKey *)recs[i].baked;
        if (rbk->color[0] == VK_FORMAT_A2B10G10R10_UNORM_PACK32 && rbk->blend_on != 0u) agl_rgb10_blend = true;
    }
    assert(agl_rgb10_blend);
    /* Restore recs[0] as SDR UI for ROAA test below */
    n = pso_synth_emit_for_pair(&ui, &prof_sdr, NULL, recs, 16);
    assert(n >= 1u);

    /* !classic_roaa clears rp_roaa_mode AND PM_FLAG_ROAA bit. */
    recs[0].flags |= PM_FLAG_ROAA;
    ((PsoBakedPipeKey *)recs[0].baked)->rp_roaa_mode = VK_RP_ROAA_SINGLE;
    assert(pso_synth_rehydrate_record(&recs[0], false, false, true, (uint32_t)sizeof(PsoBakedPipeKey)));
    assert(((PsoBakedPipeKey *)recs[0].baked)->rp_roaa_mode == VK_RP_ROAA_NONE);
    assert((recs[0].flags & PM_FLAG_ROAA) == 0u);
    printf("  [OK] HDR10 <-> SDR RS_OUT/RGB10A2/RS_SCENE/ROAA record re-hydration\n");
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
