// Standalone ARM64 Bionic unit test for save_prewarm_idx.{h,c} + pipe_manifest resolve/fallback (Safeguard 3).
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvn/vulkan/pipe_manifest.h"
#include "nvn/vulkan/pso_synth.h"
#include "nvn/vulkan/save_prewarm_idx.h"

static SavePrewarmCtx make_overworld_ctx(int16_t gx, int16_t gz, uint32_t gear0) {
    SavePrewarmCtx c;
    memset(&c, 0, sizeof c);
    c.valid = 1;
    c.map_type = SAVE_MAP_MAINFIELD;
    c.grid_x = gx;
    c.grid_z = gz;
    c.region_key = save_ctx_region_key_mainfield(gx, gz);
    if (gear0) {
        c.n_gear = 1;
        c.gear_hashes[0] = gear0;
    }
    return c;
}

int main(void) {
    const char *idx_path = "./tmp_test_spw_idx.bin";
    const char *pm_path = "./tmp_test_spw_pm.bin";
    unlink(idx_path);
    unlink(pm_path);

    /* 1. Build a PipeManifest with 10 records (5 live + 5 synth) for epoch A */
    PipeManifestEnv env;
    memset(&env, 0, sizeof env);
    env.game_version = 190;
    env.vendor_id = 0x13B5;
    env.device_id = 0xd8300010;
    env.driver_version = 49;
    env.vk_flags = 0xFE;
    env.baked_size = sizeof(PsoBakedPipeKey);
    uint32_t epA = pipe_manifest_compute_epoch(&env);

    PipeManifest pm;
    assert(pipe_manifest_open(&pm, pm_path, &env));

    uint64_t hashes[10];
    for (int i = 0; i < 10; i++) {
        uint8_t baked[sizeof(PsoBakedPipeKey)];
        memset(baked, 0, sizeof baked);
        baked[0] = (uint8_t)(i + 1);
        uint32_t fl = (i < 5) ? PM_FLAG_TIER_LIVE : PM_FLAG_TIER_SYNTH;
        assert(pipe_manifest_record_ex(&pm, 0x1000ull + (uint64_t)i, 0x2000ull + (uint64_t)i,
                                       100, 120, baked, sizeof baked, epA, fl));
        hashes[i] = pipe_manifest_rec_hash(0x1000ull + (uint64_t)i, 0x2000ull + (uint64_t)i, baked, sizeof baked);
    }

    /* 2. Populate SavePrewarmIdx across Korok (10,3), neighbor (11,3), and Kakariko (13,10) */
    SavePrewarmIdx idx = {0};
    assert(save_prewarm_idx_open(&idx, idx_path, 190, sizeof(PsoBakedPipeKey), epA));
    SavePrewarmCtx korok = make_overworld_ctx(10, 3, 0xAAA1u);
    SavePrewarmCtx korok_nbr = make_overworld_ctx(11, 3, 0xBBB2u);
    SavePrewarmCtx kakariko = make_overworld_ctx(13, 10, 0xCCC3u);

    /* hashes[0] seen in both Korok and Kakariko -> must auto-promote to RESIDENT! */
    assert(save_prewarm_idx_record(&idx, &korok, hashes[0], false));
    assert(save_prewarm_idx_record(&idx, &kakariko, hashes[0], false));
    /* hashes[1] in Korok + gear 0xAAA1 */
    assert(save_prewarm_idx_record(&idx, &korok, hashes[1], false));
    /* hashes[2] in Korok neighbor (11,3) */
    assert(save_prewarm_idx_record(&idx, &korok_nbr, hashes[2], false));
    /* hashes[3] only in Kakariko (far away) */
    assert(save_prewarm_idx_record(&idx, &kakariko, hashes[3], false));

    /* Persist & reload from disk (CRC32C + atomic rename check) */
    assert(save_prewarm_idx_save(&idx));
    save_prewarm_idx_close(&idx);

    SavePrewarmIdx idx2 = {0};
    assert(save_prewarm_idx_open(&idx2, idx_path, 190, sizeof(PsoBakedPipeKey), epA));
    assert(save_prewarm_idx_total_entries(&idx2) >= 4);

    /* Query for Korok: MUST return hashes[0] (Resident), hashes[1] (Gear/Region), hashes[2] (Neighbor), NOT hashes[3]! */
    uint64_t qout[16];
    uint32_t qn = save_prewarm_idx_query(&idx2, &korok, qout, 16);
    assert(qn == 3);
    assert(qout[0] == hashes[0]); /* Tier 0 Resident first */
    assert(qout[1] == hashes[1]); /* Tier 1 Gear / Tier 2 exact cell */
    assert(qout[2] == hashes[2]); /* Tier 2 1-ring neighbor */

    /* Resolve against PipeManifest: epoch match succeeds, mismatched epoch returns 0 (Safeguard 3!) */
    PipeManifestRec resolved[16];
    assert(pipe_manifest_resolve_hashes(&pm, qout, qn, epA, resolved, 16) == 3);
    assert(pipe_manifest_resolve_hashes(&pm, qout, qn, epA ^ 0x1234u, resolved, 16) == 0);

    /* Tier-3 fallback excludes qout[0..2] and returns Tier-1 live (hashes[3..4]) before Tier-2 synth (hashes[5..9]) */
    PipeManifestRec fb[16];
    uint32_t fbn = pipe_manifest_fallback_snapshot(&pm, epA, SAVE_MAP_MAINFIELD, qout, qn, fb, 16);
    assert(fbn == 7);
    assert((fb[0].flags & PM_FLAG_TIER_MASK) == PM_FLAG_TIER_LIVE);
    assert((fb[1].flags & PM_FLAG_TIER_MASK) == PM_FLAG_TIER_LIVE);
    assert((fb[2].flags & PM_FLAG_TIER_MASK) == PM_FLAG_TIER_SYNTH);

    save_prewarm_idx_close(&idx2);

    /* 3. Adversarial checks (Lens 2):
     *   (a) Corrupt header/payload CRC falls back cleanly to empty index without crash. */
    FILE *cf = fopen(idx_path, "r+b");
    assert(cf != NULL);
    fseek(cf, 4, SEEK_SET);
    uint8_t flip = 0x55;
    fwrite(&flip, 1, 1, cf);
    fclose(cf);
    SavePrewarmIdx idx_corrupt = {0};
    assert(save_prewarm_idx_open(&idx_corrupt, idx_path, 190, sizeof(PsoBakedPipeKey), epA));
    assert(save_prewarm_idx_total_entries(&idx_corrupt) == 0);
    save_prewarm_idx_close(&idx_corrupt);

    /*   (b) total_entries hitting SPW_IDX_MAX_ENTRIES before 128 buckets MUST evict oldest non-resident
     *       bucket instead of permanently locking out new regions (Lens 2 MAJOR #6). */
    unlink(idx_path);
    SavePrewarmIdx idx_cap = {0};
    assert(save_prewarm_idx_open(&idx_cap, idx_path, 190, sizeof(PsoBakedPipeKey), epA));
    /* Seed resident bucket (must NEVER be evicted). */
    assert(save_prewarm_idx_record(&idx_cap, NULL, 0x99990001ull, true));
    /* Fill 16 region buckets x 1,600 entries = 25,600 (> SPW_IDX_MAX_ENTRIES = 24,000). */
    for (int r = 0; r < 16; r++) {
        SavePrewarmCtx rc = make_overworld_ctx((int16_t)r, 0, 0);
        for (int j = 0; j < 1600; j++) {
            uint64_t h = 0xA000000000000000ull | ((uint64_t)r << 20) | (uint64_t)(j + 1);
            assert(save_prewarm_idx_record(&idx_cap, &rc, h, false));
        }
    }
    assert(save_prewarm_idx_total_entries(&idx_cap) <= SPW_IDX_MAX_ENTRIES);
    /* Latest region (r=15) AND resident key MUST both survive! */
    SavePrewarmCtx latest = make_overworld_ctx(15, 0, 0);
    uint64_t cap_q[2048];
    uint32_t cap_qn = save_prewarm_idx_query(&idx_cap, &latest, cap_q, 2048);
    assert(cap_qn >= 1601 && cap_q[0] == 0x99990001ull);
    /* Verify zero Nintendo IP strings appear in saved binary file! */
    assert(save_prewarm_idx_save(&idx_cap));
    save_prewarm_idx_close(&idx_cap);
    FILE *bf = fopen(idx_path, "rb");
    assert(bf != NULL);
    fseek(bf, 0, SEEK_END);
    long bsz = ftell(bf);
    fseek(bf, 0, SEEK_SET);
    char *bbuf = (char *)malloc((size_t)bsz + 1);
    assert(bbuf && fread(bbuf, 1, (size_t)bsz, bf) == (size_t)bsz);
    fclose(bf);
    bbuf[bsz] = '\0';
    for (long k = 0; k < bsz; k++) if (bbuf[k] == '\0') bbuf[k] = ' ';
    assert(strstr(bbuf, "Weapon_") == NULL && strstr(bbuf, "Armor_") == NULL &&
           strstr(bbuf, "MainField") == NULL && strstr(bbuf, "Dungeon") == NULL);
    free(bbuf);

    pipe_manifest_close(&pm);
    unlink(idx_path);
    unlink(pm_path);
    printf("PASS test_save_prewarm_idx (all assertions)\n");
    return 0;
}
