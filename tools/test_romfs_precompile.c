// Standalone Bionic/host unit tests for Gate 3:
//   - BNSH/grsc + 0x98761234 control const_offset/const_size extraction + deduplication
//   - BAHS v9 (.sharcb) parser with shared signed ctrlrel + consecutive (VS, FS) pairing
//   - Yaz0 + SARC recursive romfs_scan_blob extraction
//   - maxwell_precheck_supported filtering (SULD/SUST, TLDS.2D.MS, TEXS>13, TLD.MS, bad SPH/magic)
//   - 8-thread concurrent maxwell_translate_bounded() determinism vs 1-thread reference
//   - PipeManifest epoch-smart fast-skip (live gameplay harvest -> 0 uncompiled; driver change -> recompile)
//   - PrecompileState CRC32C round-trip & <50 ms check latency
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../runtime/botw_formats.h"
#include "../runtime/nvn/maxwell/shader.h"
#include "../runtime/nvn/vulkan/pipe_manifest.h"
#include "../runtime/nvn/vulkan/pso_synth.h"
#include "../runtime/nvn/vulkan/romfs_precompile.h"

static void wr_le32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void wr_le32s(uint8_t *p, int32_t v) { memcpy(p, &v, 4); }
static void wr_le64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* Builds a minimal valid NVN Maxwell graphics shader blob (0x30 hdr + 0x50 SPH + code + optional trailing consts). */
static void make_nvn_shader(uint8_t *buf, size_t cap, int stage, uint64_t extra_op,
                            uint32_t *out_sz, uint32_t salt) {
    memset(buf, 0, cap);
    wr_le32(buf + 0x00, 0x12345678u);
    /* SPH word0: sph_type (1=VTG, 2=PS) | (ver=3 << 5) | (sh_type << 10) */
    uint32_t w0 = (stage == STAGE_VERTEX) ? (1u | (3u << 5) | (1u << 10))
                                          : (2u | (3u << 5) | (5u << 10));
    wr_le32(buf + 0x30, w0);
    if (stage == STAGE_VERTEX) {
        /* Mark position output in SPH output mask (bytes +0x48..0x54) and 1 attr */
        wr_le32(buf + 0x30 + 0x18, 0x0000000Fu); /* imap */
        wr_le32(buf + 0x30 + 0x30, 0x000000FFu); /* omap */
    } else {
        wr_le32(buf + 0x30 + 0x18, 0x0000000Fu); /* imap */
        wr_le32(buf + 0x30 + 0x48, 0x0000000Fu); /* omap target 0 RGBA */
    }
    /* Code at +0x80: sched(0), inst1, inst2, inst3, sched(4), EXIT, BRA -8 */
    uint64_t *cw = (uint64_t *)(buf + 0x80);
    cw[0] = 0x001fc000fe0007efull; /* sched */
    /* MOV32I R0, imm32 (0x0100000000000000 | (imm << 20) | dst) */
    uint32_t imm = 0x3F800000u ^ (salt * 0x10101u);
    cw[1] = 0x0100000000000000ull | ((uint64_t)imm << 20) | 0ull;
    cw[2] = extra_op ? extra_op : (0x0100000000000000ull | ((uint64_t)0x3F000000u << 20) | 1ull);
    /* EXIT: 0xe30000000000000f */
    cw[3] = 0xe30000000000000full;
    cw[4] = 0x001fc000fe0007efull;
    /* BRA -8: 0xe240000000000000 | (0xFFFFF8 << 20) */
    cw[5] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    cw[6] = 0;
    *out_sz = 0x100u;
}

static void make_nvn_ctrl(uint8_t *buf, uint32_t const_off, uint32_t const_sz) {
    memset(buf, 0, 0x710u);
    wr_le32(buf + 0x000, 0x98761234u);
    wr_le32(buf + 0x6FC, const_sz);
    wr_le32(buf + 0x700, const_off);
}

static void test_precheck_filters(void) {
    uint8_t blob[0x200];
    uint32_t sz = 0;

    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 1);
    assert(maxwell_precheck_supported(blob, sz, STAGE_VERTEX));
    assert(!maxwell_precheck_supported(blob, sz, STAGE_FRAGMENT)); /* wrong SPH stage */

    make_nvn_shader(blob, sizeof blob, STAGE_FRAGMENT, 0, &sz, 2);
    assert(maxwell_precheck_supported(blob, sz, STAGE_FRAGMENT));

    /* Bad NVN magic */
    blob[0] = 0x00;
    assert(!maxwell_precheck_supported(blob, sz, STAGE_FRAGMENT));

    /* SULD / SUST surface op (top12 = 0xeb0) */
    make_nvn_shader(blob, sizeof blob, STAGE_FRAGMENT, 0xeb00000000000000ull, &sz, 3);
    assert(!maxwell_precheck_supported(blob, sz, STAGE_FRAGMENT));

    /* TLDS.2D.MS (info = 6 -> (6 << 53) | 0xd200000000000000) */
    make_nvn_shader(blob, sizeof blob, STAGE_FRAGMENT, 0xd200000000000000ull | (6ull << 53), &sz, 4);
    assert(!maxwell_precheck_supported(blob, sz, STAGE_FRAGMENT));

    /* Supported TLDS.2D (info = 2) */
    make_nvn_shader(blob, sizeof blob, STAGE_FRAGMENT, 0xd200000000000000ull | (2ull << 53), &sz, 5);
    assert(maxwell_precheck_supported(blob, sz, STAGE_FRAGMENT));

    /* Unsupported TEXS (info = 15) */
    make_nvn_shader(blob, sizeof blob, STAGE_FRAGMENT, 0xd000000000000000ull | (15ull << 53), &sz, 6);
    assert(!maxwell_precheck_supported(blob, sz, STAGE_FRAGMENT));

    /* TLD.MS (bit 50 set on 0xdc00...) */
    make_nvn_shader(blob, sizeof blob, STAGE_FRAGMENT, 0xdc00000000000000ull | (1ull << 50), &sz, 7);
    assert(!maxwell_precheck_supported(blob, sz, STAGE_FRAGMENT));

    printf("[OK] maxwell_precheck_supported filters\n");
}

static void test_bnsh_and_sarc_yaz0(void) {
    /* Build synthetic BNSH with 3 variations:
     *   var 0: valid (VS1, FS1) with const_off=0x100, const_sz=0x40
     *   var 1: duplicate of var 0 (must dedup!)
     *   var 2: FS contains SULD (must be filtered out!)
     */
    size_t sz = 0x4000u;
    uint8_t *buf = (uint8_t *)calloc(1, sz);
    assert(buf);
    memcpy(buf + 0x00, "BNSH", 4);
    memcpy(buf + 0x60, "grsc", 4);
    wr_le32(buf + 0x60 + 0x1C, 3u);       /* n_var = 3 */
    wr_le64(buf + 0x60 + 0x20, 0x0100u);  /* var_off */

    /* Variations at 0x100, 0x140, 0x180 -> bin_progs at 0x200, 0x240, 0x280 */
    for (uint32_t v = 0; v < 3; v++) {
        wr_le64(buf + 0x100 + v * 0x40 + 0x10, 0x200 + v * 0x40);
        uint32_t po = 0x200 + v * 0x40;
        /* VS ShaderCode at 0x300 + v*0x40, FS ShaderCode at 0x400 + v*0x40 */
        wr_le64(buf + po + 0x08 + 0 * 8, 0x300 + v * 0x40);
        wr_le64(buf + po + 0x08 + 4 * 8, 0x400 + v * 0x40);
    }

    uint32_t vs_sz = 0, fs_sz = 0, bad_fs_sz = 0;
    make_nvn_shader(buf + 0x1000, 0x200, STAGE_VERTEX, 0, &vs_sz, 10);
    make_nvn_shader(buf + 0x1200, 0x200, STAGE_FRAGMENT, 0, &fs_sz, 11);
    make_nvn_shader(buf + 0x1400, 0x200, STAGE_FRAGMENT, 0xeb00000000000000ull, &bad_fs_sz, 12);
    make_nvn_ctrl(buf + 0x2000, 0x100u, 0x40u); /* VS ctrl */
    make_nvn_ctrl(buf + 0x2800, 0x100u, 0x20u); /* FS ctrl */

    /* var 0 & var 1 share valid VS+FS */
    for (uint32_t v = 0; v < 2; v++) {
        uint8_t *vsc = buf + 0x300 + v * 0x40;
        wr_le64(vsc + 0x08, 0x2000u); wr_le64(vsc + 0x10, 0x1000u);
        wr_le32(vsc + 0x18, 0x140u);  wr_le32(vsc + 0x1C, 0x710u);
        uint8_t *fsc = buf + 0x400 + v * 0x40;
        wr_le64(fsc + 0x08, 0x2800u); wr_le64(fsc + 0x10, 0x1200u);
        wr_le32(fsc + 0x18, 0x120u);  wr_le32(fsc + 0x1C, 0x710u);
    }
    /* var 2 has bad FS (SULD) */
    {
        uint8_t *vsc = buf + 0x380;
        wr_le64(vsc + 0x08, 0x2000u); wr_le64(vsc + 0x10, 0x1000u);
        wr_le32(vsc + 0x18, 0x140u);  wr_le32(vsc + 0x1C, 0x710u);
        uint8_t *fsc = buf + 0x480;
        wr_le64(fsc + 0x08, 0x2800u); wr_le64(fsc + 0x10, 0x1400u);
        wr_le32(fsc + 0x18, 0x120u);  wr_le32(fsc + 0x1C, 0x710u);
    }

    /* Wrap inside Yaz0 -> SARC -> romfs_scan_blob! */
    size_t yz_n = 0;
    uint8_t *yz = yaz0_store(buf, sz, &yz_n);
    assert(yz && yz_n > 16);
    SarcArchive arc;
    sarc_init(&arc);
    assert(sarc_add(&arc, "Shader/test.sbfsha", yz, yz_n, 0));
    size_t sarc_n = 0;
    uint8_t *sarc_raw = sarc_write(&arc, &sarc_n);
    assert(sarc_raw && sarc_n > 32);

    RomfsPairSet set;
    romfs_pair_set_init(&set);
    uint32_t added = romfs_scan_blob(sarc_raw, sarc_n, 3, &set);
    assert(added == 1u);
    assert(set.npairs == 1u);
    assert(set.n_bnsh == 1u);
    assert(set.n_dedup_skips == 1u);
    assert(set.n_filtered == 1u);
    assert(set.blobs[set.pairs[0].vs_idx].const_off == 0x100u);
    assert(set.blobs[set.pairs[0].vs_idx].const_sz == 0x40u);
    assert(set.blobs[set.pairs[0].fs_idx].const_off == 0x100u);
    assert(set.blobs[set.pairs[0].fs_idx].const_sz == 0x20u);

    romfs_pair_set_free(&set);
    sarc_free(&arc);
    free(sarc_raw);
    free(yz);
    free(buf);
    printf("[OK] BNSH + Yaz0/SARC extraction, const_offset/const_size & dedup/filter\n");
}

static void test_bahs_parser(void) {
    /* Build synthetic BAHS v9 with 4 table entries (2 pairs, pair 2 sharing VS control via negative ctrlrel). */
    size_t sz = 0x5000u;
    uint8_t *buf = (uint8_t *)calloc(1, sz);
    assert(buf);
    memcpy(buf, "BAHS", 4);
    wr_le32(buf + 0x04, 9u);       /* ver */
    wr_le32(buf + 0x08, (uint32_t)sz);
    wr_le32(buf + 0x14, 0x1000u);  /* ho */
    wr_le32(buf + 0x18, 0x1000u);  /* code_sz_tot */
    wr_le32(buf + 0x1C, 0x4000u);  /* code_base */

    /* Table at ho + 0x150 = 0x1150 */
    wr_le32(buf + 0x1150, 0x2000u); /* tbl_sz */
    wr_le32(buf + 0x1154, 4u);      /* ec = 4 entries */

    /* Entry 0 (VS0) @ 0x1158, esz=0x780, ctrl at +0x70 = 0x11c8 */
    uint32_t p0 = 0x1158u;
    wr_le32(buf + p0 + 0x00, 0x780u);
    wr_le32(buf + p0 + 0x04, 0u);       /* VS */
    wr_le32(buf + p0 + 0x10, 0x000u);   /* code_rel */
    wr_le32(buf + p0 + 0x18, 0x710u);
    wr_le32s(buf + p0 + 0x1C, 0x60);    /* p0 + 0x10 + 0x60 = 0x11c8 */
    make_nvn_ctrl(buf + p0 + 0x70, 0x100u, 0x10u);

    /* Entry 1 (FS0) @ 0x18d8, esz=0x780, ctrl at +0x70 */
    uint32_t p1 = p0 + 0x780u;
    wr_le32(buf + p1 + 0x00, 0x780u);
    wr_le32(buf + p1 + 0x04, 1u);       /* FS */
    wr_le32(buf + p1 + 0x10, 0x200u);   /* code_rel */
    wr_le32(buf + p1 + 0x18, 0x710u);
    wr_le32s(buf + p1 + 0x1C, 0x60);
    make_nvn_ctrl(buf + p1 + 0x70, 0x100u, 0x20u);

    /* Entry 2 (VS0 reused via negative ctrlrel!) @ 0x2058, esz=0x40 */
    uint32_t p2 = p1 + 0x780u;
    wr_le32(buf + p2 + 0x00, 0x40u);
    wr_le32(buf + p2 + 0x04, 0u);       /* VS */
    wr_le32(buf + p2 + 0x10, 0x000u);   /* same code_rel */
    wr_le32(buf + p2 + 0x18, 0x710u);
    wr_le32s(buf + p2 + 0x1C, (int32_t)((int64_t)(p0 + 0x70) - (int64_t)(p2 + 0x10)));

    /* Entry 3 (FS1 distinct) @ 0x2098, esz=0x780 */
    uint32_t p3 = p2 + 0x40u;
    wr_le32(buf + p3 + 0x00, 0x780u);
    wr_le32(buf + p3 + 0x04, 1u);       /* FS */
    wr_le32(buf + p3 + 0x10, 0x400u);   /* code_rel */
    wr_le32(buf + p3 + 0x18, 0x710u);
    wr_le32s(buf + p3 + 0x1C, 0x60);
    make_nvn_ctrl(buf + p3 + 0x70, 0x100u, 0x30u);

    uint32_t ssz = 0;
    make_nvn_shader(buf + 0x4000, 0x200, STAGE_VERTEX, 0, &ssz, 21);
    make_nvn_shader(buf + 0x4200, 0x200, STAGE_FRAGMENT, 0, &ssz, 22);
    make_nvn_shader(buf + 0x4400, 0x200, STAGE_FRAGMENT, 0, &ssz, 23);

    RomfsPairSet set;
    romfs_pair_set_init(&set);
    uint32_t added = romfs_scan_bahs(buf, sz, &set);
    assert(added == 2u);
    assert(set.npairs == 2u);
    assert(set.n_bahs == 1u);
    assert(set.nblobs == 3u); /* 1 shared VS + 2 distinct FS */
    assert(set.pairs[0].vs_idx == set.pairs[1].vs_idx);
    assert(set.blobs[set.pairs[1].fs_idx].const_sz == 0x30u);

    romfs_pair_set_free(&set);
    free(buf);
    printf("[OK] BAHS v9 parser + negative shared ctrlrel + (VS,FS) pairing\n");
}

/* ---- 8-Thread Concurrent maxwell_translate_bounded() Determinism Test ---- */
typedef struct {
    const uint8_t *vs_blobs[4];
    const uint8_t *fs_blobs[4];
    const char *ref_vs[4];
    const char *ref_fs[4];
    int iters;
    int mismatches;
} MtTransCtx;

static void *mt_trans_worker(void *arg) {
    MtTransCtx *ctx = (MtTransCtx *)arg;
    ShaderKey vk = {0}, fk = {0};
    vk.glsl = fk.glsl = 1;
    vk.flip_y = fk.flip_y = 1;
    vk.depth_minus_one = 1;
    vk.perf = fk.perf = MW_PERF_IPA | MW_PERF_VSTRIM;

    for (int it = 0; it < ctx->iters; it++) {
        int idx = it & 3;
        ShaderInfo *vi = maxwell_translate_bounded(ctx->vs_blobs[idx], 0x100u, 0, STAGE_VERTEX, &vk);
        ShaderKey fk2 = fk;
        fk2.vs_out_mask = vi ? vi->out_mask : 0;
        ShaderInfo *fi = maxwell_translate_bounded(ctx->fs_blobs[idx], 0x100u, 0, STAGE_FRAGMENT, &fk2);
        if (!vi || !vi->msl || !fi || !fi->msl) {
            ctx->mismatches++;
        } else {
            maxwell_trim_outputs(vi, fi->attr_mask);
            if (strcmp(vi->msl, ctx->ref_vs[idx]) != 0 || strcmp(fi->msl, ctx->ref_fs[idx]) != 0)
                ctx->mismatches++;
        }
        maxwell_free(vi);
        maxwell_free(fi);
    }
    return NULL;
}

static void test_mt_translate_determinism(void) {
    uint8_t vs_b[4][0x140], fs_b[4][0x140];
    uint32_t sz = 0;
    MtTransCtx ctx = {0};
    ctx.iters = 64;

    ShaderKey vk = {0}, fk = {0};
    vk.glsl = fk.glsl = 1;
    vk.flip_y = fk.flip_y = 1;
    vk.depth_minus_one = 1;
    vk.perf = fk.perf = MW_PERF_IPA | MW_PERF_VSTRIM;

    ShaderInfo *ref_vi[4], *ref_fi[4];
    for (int i = 0; i < 4; i++) {
        make_nvn_shader(vs_b[i], sizeof vs_b[i], STAGE_VERTEX, 0, &sz, (uint32_t)(100 + i));
        make_nvn_shader(fs_b[i], sizeof fs_b[i], STAGE_FRAGMENT, 0, &sz, (uint32_t)(200 + i));
        ctx.vs_blobs[i] = vs_b[i];
        ctx.fs_blobs[i] = fs_b[i];
        ref_vi[i] = maxwell_translate_bounded(vs_b[i], 0x100u, 0, STAGE_VERTEX, &vk);
        assert(ref_vi[i] && ref_vi[i]->msl);
        ShaderKey fk2 = fk;
        fk2.vs_out_mask = ref_vi[i]->out_mask;
        ref_fi[i] = maxwell_translate_bounded(fs_b[i], 0x100u, 0, STAGE_FRAGMENT, &fk2);
        assert(ref_fi[i] && ref_fi[i]->msl);
        maxwell_trim_outputs(ref_vi[i], ref_fi[i]->attr_mask);
        ctx.ref_vs[i] = ref_vi[i]->msl;
        ctx.ref_fs[i] = ref_fi[i]->msl;
    }

    pthread_t th[8];
    for (int i = 0; i < 8; i++) assert(pthread_create(&th[i], NULL, mt_trans_worker, &ctx) == 0);
    for (int i = 0; i < 8; i++) pthread_join(th[i], NULL);
    assert(ctx.mismatches == 0);

    for (int i = 0; i < 4; i++) {
        maxwell_free(ref_vi[i]);
        maxwell_free(ref_fi[i]);
    }
    printf("[OK] 8-thread concurrent maxwell_translate_bounded() determinism (512 pairs, 0 diffs)\n");
}

static void test_pipe_manifest_and_fast_skip(void) {
    char dir[128];
    snprintf(dir, sizeof dir, "/data/local/tmp/test_pc_%d", (int)getpid());
    if (mkdir(dir, 0755) != 0) {  /* (on the host) */
        snprintf(dir, sizeof dir, "/tmp/test_pc_%d", (int)getpid());
        mkdir(dir, 0755);
    }
    char mpath[256], spath[256];
    snprintf(mpath, sizeof mpath, "%s/pipe_manifest.bin", dir);
    snprintf(spath, sizeof spath, "%s/precompile_state.bin", dir);

    PipeManifestEnv env = {
        .game_version = 190, .vendor_id = 0x13B5, .device_id = 0x138A3001,
        .driver_version = 0x0C401000, .vk_flags = 0x7Eu, .hdr_mode = 1u,
        .reserved_flags = 0u, .trsw_perf = 6u, .baked_size = 704u,
    };
    memset(env.cache_uuid, 0xAB, 16);

    PipeManifest m;
    assert(pipe_manifest_open(&m, mpath, &env));
    uint32_t ep1 = m.cur_epoch;
    uint8_t baked[704];
    for (uint32_t i = 0; i < 120; i++) {
        memset(baked, (int)(i & 0xFF), sizeof baked);
        baked[0] = (uint8_t)(i + 1);
        /* Live gameplay harvest stamps compiled_epoch == cur_epoch! */
        assert(pipe_manifest_record(&m, 0x1000ull + i, 0x2000ull + i, 200, 300, baked, sizeof baked, ep1));
    }
    /* Duplicate record ignored (matches last inserted i=119) */
    assert(!pipe_manifest_record(&m, 0x1000ull + 119u, 0x2000ull + 119u, 200, 300, baked, sizeof baked, ep1));
    assert(pipe_manifest_count_uncompiled(&m, false) == 0u);
    assert(pipe_manifest_count_uncompiled(&m, true) == 120u); /* pcache_empty -> all 120 need compile */
    /* Honest soft-cap truncation + schema re-bake Tier-2 clear: preserve Tier-1 live records, prune uncompiled Tier-2. */
    uint8_t t2a[704], t2b[704];
    memset(t2a, 0x51, sizeof t2a);
    memset(t2b, 0x52, sizeof t2b);
    assert(pipe_manifest_record_ex(&m, 0x7777ull, 0x8888ull, 100, 100, t2a, sizeof t2a, 0u, PM_FLAG_TIER_SYNTH));
    assert(pipe_manifest_record_ex(&m, 0x7778ull, 0x8889ull, 100, 100, t2b, sizeof t2b, ep1, PM_FLAG_TIER_SYNTH));
    /* Live hit on Tier-2 record promotes it to Tier-1 so schema re-bake preserves it;
     * failed legacy Tier-1 records are pruned cleanly by pipe_manifest_prune_uncompiled_all(). */
    uint8_t t2c[704], t1dead[704];
    memset(t2c, 0x53, sizeof t2c);
    memset(t1dead, 0x54, sizeof t1dead);
    assert(pipe_manifest_record_ex(&m, 0x7779ull, 0x888Aull, 100, 100, t2c, sizeof t2c, ep1, PM_FLAG_TIER_SYNTH));
    assert(!pipe_manifest_record_ex(&m, 0x7779ull, 0x888Aull, 100, 100, t2c, sizeof t2c, ep1, PM_FLAG_TIER_LIVE));
    assert(pipe_manifest_record_ex(&m, 0x777Aull, 0x888Bull, 100, 100, t1dead, sizeof t1dead, 0u, PM_FLAG_TIER_LIVE));
    assert(pipe_manifest_count(&m) == 124u && pipe_manifest_count_uncompiled(&m, false) == 2u);
    assert(pipe_manifest_prune_uncompiled_tier2(&m) == 1u);
    assert(pipe_manifest_count(&m) == 123u && pipe_manifest_count_uncompiled(&m, false) == 1u);
    assert(pipe_manifest_prune_uncompiled_all(&m) == 1u);
    assert(pipe_manifest_count(&m) == 122u && pipe_manifest_count_uncompiled(&m, false) == 0u);
    assert(pipe_manifest_clear_tier2(&m) == 1u);
    assert(pipe_manifest_count(&m) == 121u && pipe_manifest_count_uncompiled(&m, false) == 0u);
    pipe_manifest_reset_compiled_epochs(&m);
    assert(pipe_manifest_count_uncompiled(&m, false) == 121u);
    /* Restore compiled epochs before saving so reopen fast-skip test checks 0 uncompiled. */
    for (uint32_t i = 0; i < m.count; i++) m.recs[i].compiled_epoch = ep1;
    assert(pipe_manifest_save(&m));
    pipe_manifest_close(&m);

    /* Reopen with SAME driver/config -> 0 uncompiled (Guardrail #2: no popup after shrine play!) */
    uint64_t t0 = now_ns();
    assert(pipe_manifest_open(&m, mpath, &env));
    assert(m.count == 121u);
    assert(pipe_manifest_count_uncompiled(&m, false) == 0u);

    PrecompileState st = {0};
    st.romfs_fp = 0xDEADBEEF12345678ull;
    st.driver_epoch = ep1;
    st.shaders_done = 5820u;
    st.pipelines_done = 120u;
    assert(precompile_state_save(spath, &st));
    PrecompileState st2;
    assert(precompile_state_load(spath, &st2));
    assert(precompile_state_matches(&st2, st.romfs_fp, ep1, false, 0u));
    assert(!precompile_state_matches(&st2, st.romfs_fp, ep1, true, 0u));   /* pcache_empty invalidates */
    assert(!precompile_state_matches(&st2, st.romfs_fp, ep1, false, 1u));  /* uncompiled pipes invalidate */
    assert(!precompile_state_matches(&st2, st.romfs_fp ^ 1u, ep1, false, 0u)); /* mod/romfs change invalidates */
    double skip_ms = (now_ns() - t0) / 1e6;

    /* Another driver, and back: both remembered, the last used first; a mod keeps the driver's pack tag. */
    PrecompileState all[PRECOMPILE_STATE_MAX];
    uint32_t tags[2] = {0, 0};
    st.pack_tag = 11;
    assert(precompile_state_save(spath, &st) && precompile_state_load_all(spath, all, PRECOMPILE_STATE_MAX) == 1);
    PrecompileState other = st, mod = st;
    other.romfs_fp = 0x22; other.pack_tag = 22;
    mod.romfs_fp = 0x33;
    assert(precompile_state_save(spath, &other) && precompile_state_save(spath, &mod) && precompile_state_save(spath, &st));
    assert(precompile_state_load_all(spath, all, PRECOMPILE_STATE_MAX) == 3);
    assert(all[0].romfs_fp == st.romfs_fp && all[1].romfs_fp == 0x33 && all[2].romfs_fp == 0x22);
    assert(precompile_state_live_tags(spath, 11, tags, 2) == 2 && tags[0] == 11 && tags[1] == 22);
    /* A third configuration: what the pack is about to drop is no longer promised. */
    other.romfs_fp = 0x44; other.pack_tag = 44;
    assert(precompile_state_save(spath, &other) && precompile_state_live_tags(spath, 44, tags, 2) == 2 && tags[0] == 44 && tags[1] == 11);
    assert(precompile_state_load_all(spath, all, PRECOMPILE_STATE_MAX) == 3);
    for (int i = 0; i < 3; i++) assert(all[i].pack_tag != 22);
    /* One that isn't prepared yet (no room for it) comes first all the same, and the last prepared one stays. */
    assert(precompile_state_live_tags(spath, 55, tags, 2) == 2 && tags[0] == 55 && tags[1] == 44);
    assert(precompile_state_load_all(spath, all, PRECOMPILE_STATE_MAX) == 1 && all[0].pack_tag == 44);
    for (uint64_t k = 0; k < 9; k++) { other.romfs_fp = 0x100 + k; assert(precompile_state_save(spath, &other)); }
    assert(precompile_state_load_all(spath, all, PRECOMPILE_STATE_MAX) == PRECOMPILE_STATE_MAX && all[0].romfs_fp == 0x108);
    assert(skip_ms < 50.0);
    pipe_manifest_close(&m);

    /* Reopen with UPDATED driver -> all 120 preserved but compiled_epoch reset to 0! */
    env.driver_version = 0x0C500000;
    assert(pipe_manifest_open(&m, mpath, &env));
    assert(m.count == 121u);
    assert(m.cur_epoch != ep1);
    assert(pipe_manifest_count_uncompiled(&m, false) == 121u);
    PipeManifestRec snap[64];
    uint32_t idxs[64];
    uint32_t got = pipe_manifest_snapshot_uncompiled(&m, false, snap, idxs, 64);
    assert(got == 64u);
    pipe_manifest_mark_compiled(&m, idxs, got);
    assert(pipe_manifest_count_uncompiled(&m, false) == 57u);

    /* 3-way target_profile epoch uniqueness (SDR_RGBA8=0u, WCG_RGB10A2=8u, HDR_FP16=4u) + live tier preservation on sync_env */
    PipeManifestEnv e_sdr = env, e_wcg = env, e_hdr = env;
    e_sdr.reserved_flags = 0u; e_wcg.reserved_flags = 8u; e_hdr.reserved_flags = 4u;
    uint32_t ep_sdr = pipe_manifest_compute_epoch(&e_sdr);
    uint32_t ep_wcg = pipe_manifest_compute_epoch(&e_wcg);
    uint32_t ep_hdr = pipe_manifest_compute_epoch(&e_hdr);
    assert(ep_sdr != ep_wcg && ep_wcg != ep_hdr && ep_sdr != ep_hdr);
    pipe_manifest_sync_env(&m, &e_wcg);
    assert(m.cur_epoch == ep_wcg);
    pipe_manifest_sync_env(&m, &e_sdr);
    assert(m.cur_epoch == ep_sdr);
    pipe_manifest_sync_env(&m, &e_hdr);
    assert(m.cur_epoch == ep_hdr);
    pipe_manifest_close(&m);

    /* Corrupt state file -> CRC32C rejects cleanly */
    FILE *cf = fopen(spath, "r+b");
    assert(cf);
    fseek(cf, 20, SEEK_SET);
    uint8_t b = 0xFF;
    fwrite(&b, 1, 1, cf);
    fclose(cf);
    assert(!precompile_state_load(spath, &st2));

    remove(mpath);
    remove(spath);
    rmdir(dir);
    printf("[OK] PipeManifest epoch-smart fast-skip (%.2f ms < 50 ms) + driver update re-warm + CRC32C\n", skip_ms);
}

static void test_maxwell_infer_attr_kind_format_exact(void) {
    /* Helper: encode ALD Rd, a[attr*0x10 + 0x80] (n=1, ra=RZ=255): 0xefd8000000000000 | (addr<<20) | (255<<8) | rd */
    uint8_t blob[0x200];
    uint32_t sz = 0;
    uint8_t ak[32];

    /* Case 1: IADD32I with float attr in R4 whose reg index (4) appears inside imm32 bits 39..46!
     * Must NOT falsely tag attr 0 (R4) as integer because IADD32I bits 20..51 are imm32, not rc! */
    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 50);
    uint64_t *cw = (uint64_t *)(blob + 0x80);
    /* ALD R4, a[0x80] (attr 0); ALD R6, a[0xe0] (attr 6 -> bone idx) */
    cw[1] = 0xefd8000000000000ull | (0x080ull << 20) | (255ull << 8) | 4ull;
    cw[2] = 0xefd8000000000000ull | (0x0e0ull << 20) | (255ull << 8) | 6ull;
    /* IADD32I R10, R6, 0x00200000 -> bits 39..46 happen to equal 4 (R4!) */
    cw[3] = 0x1c00000000000000ull | (4ull << 39) | (6ull << 8) | 10ull;
    cw[4] = 0x001fc000fe0007efull;
    /* FADD R11, R4, R4 (0x5c58 reg) */
    cw[5] = 0x5c58000000000000ull | (4ull << 20) | (4ull << 8) | 11ull;
    cw[6] = 0xe30000000000000full;
    cw[7] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    assert(maxwell_infer_attr_kind(blob, 0x140u, ak) == true);
    assert(ak[6] == 2u); /* attr 6 (ra of IADD32I) inferred as UINT */
    assert(ak[0] == 0u); /* attr 0 (R4) MUST remain float despite imm32 bits 39..46 == 4! */

    /* Case 2: XMAD RCbufR (0x4e...) where cbuf offset bits 20..27 equal 4 (R4 float), while rc=6 (R6 int bone)! */
    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 51);
    cw[1] = 0xefd8000000000000ull | (0x080ull << 20) | (255ull << 8) | 4ull;
    cw[2] = 0xefd8000000000000ull | (0x0e0ull << 20) | (255ull << 8) | 6ull;
    /* XMAD RCbufR: ra=1, cbuf_off_lo=4 (bits 20..27!), rc=6 (bits 39..46) */
    cw[3] = 0x4e00000000000000ull | (6ull << 39) | (4ull << 20) | (1ull << 8) | 10ull;
    cw[4] = 0x001fc000fe0007efull;
    cw[5] = 0xe30000000000000full;
    cw[6] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    assert(maxwell_infer_attr_kind(blob, 0x140u, ak) == true);
    assert(ak[6] == 2u); /* attr 6 (rc of XMAD RCbufR) inferred as UINT */
    assert(ak[0] == 0u); /* attr 0 (R4) MUST NOT be tainted by cbuf offset bits 20..27! */

    /* Case 3: SHF.R RImmR (0x38f8...) with shift imm=4 (bits 20..27 == R4!) and rc=6 (R6 int) + PRMT RRR */
    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 52);
    cw[1] = 0xefd8000000000000ull | (0x080ull << 20) | (255ull << 8) | 4ull;
    cw[2] = 0xefd8000000000000ull | (0x0e0ull << 20) | (255ull << 8) | 6ull;
    cw[3] = 0x38f8000000000000ull | (6ull << 39) | (4ull << 20) | (1ull << 8) | 10ull;
    cw[4] = 0x001fc000fe0007efull;
    cw[5] = 0xe30000000000000full;
    cw[6] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    assert(maxwell_infer_attr_kind(blob, 0x140u, ak) == true);
    assert(ak[6] == 2u && ak[0] == 0u);

    /* Case 4: PRMT RRR (0x5bc0...) consuming rb=6 (attr 6) */
    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 53);
    cw[1] = 0xefd8000000000000ull | (0x0e0ull << 20) | (255ull << 8) | 6ull;
    cw[2] = 0x5bc0000000000000ull | (1ull << 39) | (6ull << 20) | (2ull << 8) | 10ull;
    cw[3] = 0xe30000000000000full;
    cw[4] = 0x001fc000fe0007efull;
    cw[5] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    assert(maxwell_infer_attr_kind(blob, 0x140u, ak) == true);
    assert(ak[6] == 2u);

    /* Case 5: ISET (0x5b50 = int) vs FSETP (0x5bb0 = float) + DEPBAR (0xf0f0, d=0) must NOT clobber R0! */
    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 54);
    cw[1] = 0xefd8000000000000ull | (0x080ull << 20) | (255ull << 8) | 0ull; /* attr 0 -> R0 (int via ISET) */
    cw[2] = 0xefd8000000000000ull | (0x090ull << 20) | (255ull << 8) | 5ull; /* attr 1 -> R5 (float via FSETP) */
    cw[3] = 0xf0f0000000000000ull; /* DEPBAR (bits 0..7 == 0, must NOT clobber R0!) */
    cw[4] = 0x001fc000fe0007efull;
    cw[5] = 0x5b50000000000000ull | (0ull << 20) | (0ull << 8) | 10ull; /* ISET R10, R0, R0 (integer!) */
    cw[6] = 0x5bb0000000000000ull | (5ull << 20) | (5ull << 8) | 0ull;  /* FSETP P0, R5, R5 (float!) */
    cw[7] = 0xe30000000000000full;
    cw[8] = 0x001fc000fe0007efull;
    cw[9] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    assert(maxwell_infer_attr_kind(blob, 0x160u, ak) == true);
    assert(ak[0] == 2u); /* attr 0 survived DEPBAR and was classified as UINT by ISET! */
    assert(ak[1] == 0u); /* attr 1 remained float via FSETP! */

    /* Case 6: LDC (ra = bone matrix offset -> int) & FFMA32I (reads rd as float -> must cancel int taint!) */
    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 55);
    cw[1] = 0xefd8000000000000ull | (0x0e0ull << 20) | (255ull << 8) | 6ull; /* attr 6 -> R6 */
    cw[2] = 0xefd8000000000000ull | (0x080ull << 20) | (255ull << 8) | 7ull; /* attr 0 -> R7 */
    cw[3] = 0xef90000000000000ull | (6ull << 8) | 12ull; /* LDC R12, c[0][R6] */
    cw[4] = 0x001fc000fe0007efull;
    cw[5] = 0x0c00000000000000ull | (1ull << 8) | 7ull; /* FFMA32I R7, R1, imm (reads R7 as float!) */
    cw[6] = 0xe30000000000000full;
    cw[7] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    assert(maxwell_infer_attr_kind(blob, 0x140u, ak) == true);
    assert(ak[6] == 2u && ak[0] == 0u);

    /* Case 7 (S16.2 RC-1 regression test): ALD -> SHL -> LDC.128 clobbering Rd..Rd+3 -> FFMA!
     * Exact BOTW bone-skinning pattern where R4..R7 held ALD bone indices a6, SHL shifts R5,
     * LDC.128 overwrites R4..R7 with float matrix rows, and FFMA reads R5 -> MUST infer ak[6] == 2! */
    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 56);
    /* ALD.128 R4, a[0xe0] (n=4: bits 47..48 = 3 -> loads attr 6 into R4..R7!) */
    cw[1] = 0xefd8000000000000ull | (3ull << 47) | (0x0e0ull << 20) | (255ull << 8) | 4ull;
    /* SHL R10, R5, 4 (0x3848 imm: definite int shift consuming R5 = attr 6) */
    cw[2] = 0x3848000000000000ull | (4ull << 20) | (5ull << 8) | 10ull;
    /* LDC.128 R4, c[2][R10] (sz=6 in bits 48..50 -> overwrites R4..R7!) */
    cw[3] = 0xef90000000000000ull | (6ull << 48) | (2ull << 36) | (10ull << 8) | 4ull;
    cw[4] = 0x001fc000fe0007efull;
    /* FFMA R12, R0, R5, R12 (reads R5, now a float bone matrix element, NOT attr 6!) */
    cw[5] = 0x5980000000000000ull | (12ull << 39) | (5ull << 20) | (0ull << 8) | 12ull;
    cw[6] = 0xe30000000000000full;
    cw[7] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    assert(maxwell_infer_attr_kind(blob, 0x140u, ak) == true);
    assert(ak[6] == 2u);

    /* Case 8: LDG.128 (sz=6 and sz=7) clobbering Rd..Rd+3 + TEXS dual-dest (d0, d1) must clear multi-reg taint cleanly */
    make_nvn_shader(blob, sizeof blob, STAGE_VERTEX, 0, &sz, 57);
    cw[1] = 0xefd8000000000000ull | (3ull << 47) | (0x0e0ull << 20) | (255ull << 8) | 4ull; /* ALD.128 R4..R7 = a6 */
    cw[2] = 0xef90000000000000ull | (4ull << 8) | 12ull; /* LDC R12, c[0][R4] (consumes R4 as int) */
    cw[3] = 0xeed0000000000000ull | (7ull << 48) | (12ull << 8) | 4ull; /* LDG.128 (sz=7) R4..R7, [R12] */
    cw[4] = 0x001fc000fe0007efull;
    cw[5] = 0x5c58000000000000ull | (7ull << 20) | (6ull << 8) | 14ull; /* FADD R14, R6, R7 (both cleared!) */
    cw[6] = 0xe30000000000000full;
    cw[7] = 0xe240000000000000ull | (0xFFFFF8ull << 20);
    assert(maxwell_infer_attr_kind(blob, 0x140u, ak) == true);
    assert(ak[6] == 2u);
    printf("[OK] maxwell_infer_attr_kind format-exact + multi-reg clobber & sticky int decoding\n");
}

int main(void) {
    test_precheck_filters();
    test_bnsh_and_sarc_yaz0();
    test_bahs_parser();
    test_mt_translate_determinism();
    test_pipe_manifest_and_fast_skip();
    test_maxwell_infer_attr_kind_format_exact();
    printf("test_romfs_precompile: ALL PASSED\n");
    return 0;
}
