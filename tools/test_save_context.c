// Standalone ARM64 Bionic unit test for runtime/nvn/vulkan/save_context.{h,c}.
// Verifies O(log N) 0x4730 parsing, chunked-buffer rejection (Safeguard 4), O_RDONLY zero-mutation
// (file byte-for-byte hash invariant), option/caption/game_data directory selection, and interior maps.
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nvn/vulkan/save_context.h"

typedef struct { uint32_t crc, val; } Pair;

static uint32_t crc32_str(const char *s) {
    uint32_t c = 0xFFFFFFFFu;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        c ^= (uint32_t)*p;
        for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return ~c;
}

static uint32_t f32_bits(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static int cmp_pair(const void *a, const void *b) {
    uint32_t ca = ((const Pair *)a)->crc, cb = ((const Pair *)b)->crc;
    return (ca > cb) - (ca < cb);
}

static void add_str(Pair *ps, size_t *n, const char *flag, const char *s, size_t nwords) {
    uint32_t c = crc32_str(flag);
    uint8_t tmp[256] = {0};
    size_t sl = strlen(s);
    if (sl >= sizeof tmp) sl = sizeof tmp - 1;
    memcpy(tmp, s, sl);
    for (size_t i = 0; i < nwords; i++) {
        uint32_t w;
        memcpy(&w, tmp + i * 4, 4);
        ps[(*n)++] = (Pair){c, w};
    }
}

static uint8_t *build_sav(Pair *ps, size_t n, size_t *out_sz) {
    /* Stable sort by crc preserving intra-array order. */
    for (size_t i = 1; i < n; i++) {
        Pair key = ps[i];
        size_t j = i;
        while (j > 0 && ps[j - 1].crc > key.crc) {
            ps[j] = ps[j - 1];
            j--;
        }
        ps[j] = key;
    }
    (void)cmp_pair;
    size_t sz = 12u + n * 8u + 4u;
    uint8_t *buf = (uint8_t *)calloc(1, sz);
    assert(buf != NULL);
    uint32_t hdr[3] = {0x4730u, 0xFFFFFFFFu, 1u};
    memcpy(buf, hdr, 12);
    for (size_t i = 0; i < n; i++) {
        memcpy(buf + 12 + i * 8, &ps[i].crc, 4);
        memcpy(buf + 12 + i * 8 + 4, &ps[i].val, 4);
    }
    uint32_t term = 0xFFFFFFFFu;
    memcpy(buf + 12 + n * 8, &term, 4);
    *out_sz = sz;
    return buf;
}

static uint64_t fnv64(const uint8_t *d, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) { h ^= d[i]; h *= 0x100000001B3ull; }
    return h;
}

static void write_file(const char *p, const uint8_t *d, size_t n) {
    FILE *f = fopen(p, "wb");
    assert(f != NULL);
    assert(fwrite(d, 1, n, f) == n);
    assert(fclose(f) == 0);
}

static uint64_t hash_file(const char *p) {
    FILE *f = fopen(p, "rb");
    assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = (uint8_t *)malloc((size_t)sz);
    assert(b && fread(b, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    uint64_t h = fnv64(b, (size_t)sz);
    free(b);
    return h;
}

int main(void) {
    /* 1. Build synthetic Korok Forest game_data.sav */
    Pair g[256];
    size_t gn = 0;
    uint32_t c_pos = crc32_str("PlayerSavePos");
    g[gn++] = (Pair){c_pos, f32_bits(431.9f)};
    g[gn++] = (Pair){c_pos, f32_bits(249.7f)};
    g[gn++] = (Pair){c_pos, f32_bits(-2109.2f)};
    add_str(g, &gn, "PlayerSavePosMapType", "MainField", 8);
    add_str(g, &gn, "PlayerSavePosMapName", "F-2", 8);
    g[gn++] = (Pair){crc32_str("WM_Time"), f32_bits(180.0f)};
    uint32_t c_cw = crc32_str("climateWeather");
    g[gn++] = (Pair){c_cw, 4353u};
    g[gn++] = (Pair){c_cw, 49u};
    /* 3 porch items: 2 equipped visuals + 1 unequipped */
    add_str(g, &gn, "PorchItem", "Weapon_Sword_015", 16);
    add_str(g, &gn, "PorchItem", "Armor_004_Upper", 16);
    add_str(g, &gn, "PorchItem", "Weapon_Bow_028", 16);
    uint32_t c_eq = crc32_str("PorchItem_EquipFlag");
    g[gn++] = (Pair){c_eq, 1u};
    g[gn++] = (Pair){c_eq, 1u};
    g[gn++] = (Pair){c_eq, 0u};

    size_t gsz = 0;
    uint8_t *gbuf = build_sav(g, gn, &gsz);
    assert(save_ctx_buffer_is_complete(gbuf, gsz));

    /* Safeguard 4: truncated / chunked buffer MUST fail completeness check cleanly */
    assert(!save_ctx_buffer_is_complete(gbuf, 16));
    assert(!save_ctx_buffer_is_complete(gbuf, gsz - 8));
    assert(!save_ctx_buffer_is_complete(gbuf, gsz - 4));

    SavePrewarmCtx ctx;
    assert(save_ctx_parse_game_buffer(gbuf, gsz, NULL, &ctx));
    assert(ctx.valid == 1);
    assert(ctx.map_type == SAVE_MAP_MAINFIELD);
    assert(ctx.grid_x == 10 && ctx.grid_z == 3);
    assert(ctx.region_key == save_ctx_region_key_mainfield(10, 3));
    assert(ctx.map_unit_hash == save_ctx_fnv1a_str("F-2"));
    assert(ctx.time_bucket == 1);
    assert(ctx.weather_hash != 0);
    assert(ctx.n_gear == 2);
    uint32_t h_sw = save_ctx_fnv1a_str("Weapon_Sword_015");
    uint32_t h_ar = save_ctx_fnv1a_str("Armor_004_Upper");
    assert((ctx.gear_hashes[0] == h_sw && ctx.gear_hashes[1] == h_ar) ||
           (ctx.gear_hashes[0] == h_ar && ctx.gear_hashes[1] == h_sw));

    /* 2. Synthetic Shrine (CDungeon) save */
    Pair d[64];
    size_t dn = 0;
    add_str(d, &dn, "PlayerSavePosMapType", "CDungeon", 8);
    add_str(d, &dn, "PlayerSavePosMapName", "Dungeon022", 8);
    d[dn++] = (Pair){crc32_str("WM_Time"), f32_bits(15.0f)};
    size_t dsz = 0;
    uint8_t *dbuf = build_sav(d, dn, &dsz);
    SavePrewarmCtx dctx;
    assert(save_ctx_parse_game_buffer(dbuf, dsz, NULL, &dctx));
    assert(dctx.valid == 1 && dctx.map_type == SAVE_MAP_CDUNGEON);
    assert(dctx.time_bucket == 0);
    assert(dctx.region_key == save_ctx_region_key_interior(SAVE_MAP_CDUNGEON, save_ctx_fnv1a_str("Dungeon022")));
    assert(!save_ctx_same_target(&ctx, &dctx));

    /* 3. Directory scan + zero-mutation invariance check */
    const char *root = "./tmp_test_save_ctx";
    mkdir(root, 0755);
    mkdir("./tmp_test_save_ctx/0", 0755);
    mkdir("./tmp_test_save_ctx/2", 0755);
    mkdir("./tmp_test_save_ctx/5", 0755);

    Pair opt[4]; size_t optn = 0;
    opt[optn++] = (Pair){crc32_str("IsLastPlayHardMode"), 0u};
    size_t osz = 0; uint8_t *obuf = build_sav(opt, optn, &osz);
    write_file("./tmp_test_save_ctx/option.sav", obuf, osz);

    /* Slot 0: older normal (ts=100) */
    Pair c0[8]; size_t c0n = 0;
    c0[c0n++] = (Pair){crc32_str("LastSaveTime_Lower"), 100u};
    c0[c0n++] = (Pair){crc32_str("LastSaveTime_Upper"), 0u};
    c0[c0n++] = (Pair){crc32_str("IsLogicalDelete"), 0u};
    c0[c0n++] = (Pair){crc32_str("AoC_HardMode_Enabled"), 0u};
    size_t c0sz = 0; uint8_t *c0buf = build_sav(c0, c0n, &c0sz);
    write_file("./tmp_test_save_ctx/0/caption.sav", c0buf, c0sz);
    write_file("./tmp_test_save_ctx/0/game_data.sav", dbuf, dsz);

    /* Slot 2: newest normal (ts=500) */
    Pair c2[16]; size_t c2n = 0;
    c2[c2n++] = (Pair){crc32_str("LastSaveTime_Lower"), 500u};
    c2[c2n++] = (Pair){crc32_str("LastSaveTime_Upper"), 0u};
    c2[c2n++] = (Pair){crc32_str("IsLogicalDelete"), 0u};
    c2[c2n++] = (Pair){crc32_str("AoC_HardMode_Enabled"), 0u};
    add_str(c2, &c2n, "SaveDistrictName", "MapArea_HyruleForest", 8);
    size_t c2sz = 0; uint8_t *c2buf = build_sav(c2, c2n, &c2sz);
    write_file("./tmp_test_save_ctx/2/caption.sav", c2buf, c2sz);
    write_file("./tmp_test_save_ctx/2/game_data.sav", gbuf, gsz);

    /* Slot 5: even newer (ts=900) BUT logically deleted -> must be skipped! */
    Pair c5[8]; size_t c5n = 0;
    c5[c5n++] = (Pair){crc32_str("LastSaveTime_Lower"), 900u};
    c5[c5n++] = (Pair){crc32_str("LastSaveTime_Upper"), 0u};
    c5[c5n++] = (Pair){crc32_str("IsLogicalDelete"), 1u};
    c5[c5n++] = (Pair){crc32_str("AoC_HardMode_Enabled"), 0u};
    size_t c5sz = 0; uint8_t *c5buf = build_sav(c5, c5n, &c5sz);
    write_file("./tmp_test_save_ctx/5/caption.sav", c5buf, c5sz);
    write_file("./tmp_test_save_ctx/5/game_data.sav", dbuf, dsz);

    uint64_t pre_h = hash_file("./tmp_test_save_ctx/2/game_data.sav");
    SavePrewarmCtx scanned;
    assert(save_ctx_scan_dir_ro(root, &scanned));
    assert(scanned.valid == 1 && scanned.slot_idx == 2);
    assert(scanned.district_hash == save_ctx_fnv1a_str("MapArea_HyruleForest"));
    assert(save_ctx_same_target(&scanned, &ctx));
    assert(hash_file("./tmp_test_save_ctx/2/game_data.sav") == pre_h);

    /* 4. Adversarial checks (Lens 2):
     *   (a) Partial (body % 8) == 0 buffer ending with val == 0xFFFFFFFF MUST fail completeness check! */
    uint8_t partial8[12 + 2 * 8];
    uint32_t phdr[3] = {0x4730u, 0xFFFFFFFFu, 1u};
    memcpy(partial8, phdr, 12);
    uint32_t p0[2] = {0x12345678u, 42u};
    uint32_t p1[2] = {0x23456789u, 0xFFFFFFFFu}; /* val == -1, NOT terminator */
    memcpy(partial8 + 12, p0, 8);
    memcpy(partial8 + 20, p1, 8);
    assert(!save_ctx_buffer_is_complete(partial8, sizeof partial8));

    /*   (b) Unsorted/modded 0x4730 table MUST still find flags via linear fallback (incl. IsLogicalDelete) */
    uint8_t unsorted[12 + 3 * 8 + 4];
    memcpy(unsorted, phdr, 12);
    Pair up[3] = {
        {0xFFFFFF00u, 1u},
        {crc32_str("IsLogicalDelete"), 1u},
        {0x00000010u, 7u},
    };
    for (int i = 0; i < 3; i++) {
        memcpy(unsorted + 12 + i * 8, &up[i].crc, 4);
        memcpy(unsorted + 12 + i * 8 + 4, &up[i].val, 4);
    }
    uint32_t uterm = 0xFFFFFFFFu;
    memcpy(unsorted + 12 + 3 * 8, &uterm, 4);
    bool udel = false;
    assert(save_ctx_parse_caption_buffer(unsorted, sizeof unsorted, NULL, &udel, NULL, NULL));
    assert(udel == true);

    /*   (c) MainField with NaN PlayerSavePos MUST be rejected even if PlayerSavePosMapName is present! */
    Pair bad_nan[32];
    size_t bnn = 0;
    bad_nan[bnn++] = (Pair){c_pos, 0x7FC00000u}; /* NaN */
    bad_nan[bnn++] = (Pair){c_pos, 0u};
    bad_nan[bnn++] = (Pair){c_pos, 0x7F800000u}; /* +Inf */
    add_str(bad_nan, &bnn, "PlayerSavePosMapType", "MainField", 8);
    add_str(bad_nan, &bnn, "PlayerSavePosMapName", "F-2", 8);
    size_t bnsz = 0;
    uint8_t *bnbuf = build_sav(bad_nan, bnn, &bnsz);
    SavePrewarmCtx bad_ctx;
    assert(!save_ctx_parse_game_buffer(bnbuf, bnsz, NULL, &bad_ctx));
    free(bnbuf);

    /*   (d) CDungeon with empty map name MUST be rejected! */
    Pair bad_dung[16];
    size_t bdn = 0;
    add_str(bad_dung, &bdn, "PlayerSavePosMapType", "CDungeon", 8);
    bad_dung[bdn++] = (Pair){c_pos, f32_bits(1.0f)};
    bad_dung[bdn++] = (Pair){c_pos, f32_bits(2.0f)};
    bad_dung[bdn++] = (Pair){c_pos, f32_bits(3.0f)};
    size_t bdsz = 0;
    uint8_t *bdbuf = build_sav(bad_dung, bdn, &bdsz);
    assert(!save_ctx_parse_game_buffer(bdbuf, bdsz, NULL, &bad_ctx));
    free(bdbuf);

    /* Cleanup temp files */
    unlink("./tmp_test_save_ctx/option.sav");
    unlink("./tmp_test_save_ctx/0/caption.sav"); unlink("./tmp_test_save_ctx/0/game_data.sav");
    unlink("./tmp_test_save_ctx/2/caption.sav"); unlink("./tmp_test_save_ctx/2/game_data.sav");
    unlink("./tmp_test_save_ctx/5/caption.sav"); unlink("./tmp_test_save_ctx/5/game_data.sav");
    rmdir("./tmp_test_save_ctx/0"); rmdir("./tmp_test_save_ctx/2"); rmdir("./tmp_test_save_ctx/5");
    rmdir(root);
    free(gbuf); free(dbuf); free(obuf); free(c0buf); free(c2buf); free(c5buf);

    printf("PASS test_save_context (all assertions)\n");
    return 0;
}
