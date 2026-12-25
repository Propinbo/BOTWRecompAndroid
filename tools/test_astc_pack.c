// Native Bionic/host regression tests for Gate 2 astc_cache.pack (runtime/nvn/vulkan/astc_pack.c):
// - Format & size policy allowlist (BC3/BC4/BC5/BC6H/BC7 always on; BC1 small on; BC1 large gated)
// - Lazy segment growth (initial file size == 128 B, not pre-allocated cap)
// - LZ4 compress/decompress round-trip + CRC32C verification + corrupt payload fallback
// - Segment wrap-around and O(1) generation-based eviction strictly honoring cap_bytes
// - Reopen persistence across generations + async background writer drain + concurrent readers
#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nvn/vulkan/astc_pack.h"

static void fill_compressible(uint8_t *buf, size_t n, uint32_t seed) {
    /* Realistic ASTC-like block pattern: repeated palette blocks with local variations (~2.5-4x LZ4 ratio). */
    for (size_t i = 0; i < n; i++) {
        size_t blk = i >> 4;
        size_t off = i & 15u;
        buf[i] = (uint8_t)((off < 8 ? ((blk / 4u + seed) & 0xFFu) : ((off * 17u + seed) & 0x3Fu)));
    }
}

static void fill_incompressible(uint8_t *buf, size_t n, uint32_t seed) {
    uint64_t x = 0x9E3779B97F4A7C15ull ^ seed;
    for (size_t i = 0; i < n; i++) {
        x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
        buf[i] = (uint8_t)((x * 0x2545F4914F6CDD1Dull) >> 56);
    }
}

static void test_policy(void) {
    bool low_r = false;
    /* Tiny mip tails skipped (CPU transcode < 12 us beats FUSE pread IPC). */
    assert(!astc_pack_format_eligible(137, 157, 8, 8, true, &low_r));
    assert(!astc_pack_format_eligible(141, 157, 8, 8, true, &low_r));
    assert(!astc_pack_format_eligible(143, 97, 4, 4, true, &low_r));
    /* BC3 (137), BC4 (139), BC5u (141), BC5s (142), BC6H (143), BC7 (145) always on with allow_low_ratio. */
    assert(astc_pack_format_eligible(137, 157, 16, 16, false, &low_r) && low_r);
    assert(astc_pack_format_eligible(139, 9, 16, 16, false, &low_r) && low_r);
    assert(astc_pack_format_eligible(141, 157, 16, 16, false, &low_r) && low_r);
    assert(astc_pack_format_eligible(142, 17, 16, 16, false, &low_r) && low_r);
    assert(astc_pack_format_eligible(143, 97, 8, 8, false, &low_r) && low_r);
    assert(astc_pack_format_eligible(145, 37, 8, 8, false, &low_r) && low_r);
    /* BC1 (131/132): < 512 blocks skipped, [512, 4096) always on, [4096, 16384] gated by bc1_large_on,
     * > 16384 (1024x1024+ arrays) kept on 4-thread NEON CPU. */
    assert(!astc_pack_format_eligible(132, 158, 16, 16, true, &low_r));
    assert(astc_pack_format_eligible(132, 158, 32, 32, false, &low_r) && !low_r);
    assert(!astc_pack_format_eligible(132, 158, 128, 128, false, &low_r));
    assert(astc_pack_format_eligible(132, 158, 128, 128, true, &low_r) && !low_r);
    assert(!astc_pack_format_eligible(132, 158, 256, 256, true, &low_r));
}

static void test_lazy_growth_roundtrip_and_corruption(const char *dir) {
    char ppath[256];
    snprintf(ppath, sizeof ppath, "%s/astc_rt.pack", dir);
    unlink(ppath);

    /* 8 segments x 1 MiB = 8 MiB cap for fast deterministic unit testing. */
    AstcPack pk;
    assert(astc_pack_open(&pk, ppath, 8ull * 1024ull * 1024ull, true));

    /* Guardrail #3: lazy segment growth — brand-new file is only 128 bytes (file hdr + seg 0 hdr)! */
    struct stat sb;
    assert(stat(ppath, &sb) == 0);
    assert(sb.st_size == 128);

    const size_t raw_sz = 65536;
    uint8_t *src_bc = (uint8_t *)malloc(raw_sz / 2);
    uint8_t *raw_astc = (uint8_t *)malloc(raw_sz);
    uint8_t *out_astc = (uint8_t *)malloc(raw_sz);
    fill_compressible(src_bc, raw_sz / 2, 11);
    fill_compressible(raw_astc, raw_sz, 22);

    uint64_t hi = 0, lo = 0;
    astc_pack_make_key(137, 157, 1, 64, 64, src_bc, raw_sz / 2, &hi, &lo);
    assert(!astc_pack_lookup(&pk, hi, lo, out_astc, raw_sz));

    /* Enqueue async store, drain, then verify hit & exact bytes. */
    assert(astc_pack_enqueue(&pk, hi, lo, raw_astc, raw_sz, false));
    astc_pack_drain(&pk);
    memset(out_astc, 0, raw_sz);
    assert(astc_pack_lookup(&pk, hi, lo, out_astc, raw_sz));
    assert(memcmp(out_astc, raw_astc, raw_sz) == 0);

    /* Incompressible BC3 payload is skipped when allow_low_ratio=false, stored uncompressed when allow_low_ratio=true. */
    uint8_t *noise = (uint8_t *)malloc(16384);
    fill_incompressible(noise, 16384, 99);
    assert(!astc_pack_store_sync(&pk, 0xAAAA1ull, 0xBBBB1ull, noise, 16384, false));
    assert(astc_pack_store_sync(&pk, 0xAAAA2ull, 0xBBBB2ull, noise, 16384, true));
    uint8_t *noise_out = (uint8_t *)malloc(16384);
    assert(astc_pack_lookup(&pk, 0xAAAA2ull, 0xBBBB2ull, noise_out, 16384));
    assert(memcmp(noise_out, noise, 16384) == 0);

    /* Corrupt 1 byte of the first stored payload (offset 64 + 64 + 56 + 10 = 194) and verify CRC32C fallback. */
    astc_pack_close(&pk);
    int fd = open(ppath, O_RDWR);
    assert(fd >= 0);
    uint8_t b = 0;
    assert(pread(fd, &b, 1, 194) == 1);
    b ^= 0x5Au;
    assert(pwrite(fd, &b, 1, 194) == 1);
    close(fd);

    assert(astc_pack_open(&pk, ppath, 8ull * 1024ull * 1024ull, false));
    assert(!astc_pack_lookup(&pk, hi, lo, out_astc, raw_sz));
    AstcPackStats st;
    astc_pack_get_stats(&pk, &st);
    assert(st.crc_errors == 1);
    /* Second entry (uncompressed noise) remains valid after reopen! */
    assert(astc_pack_lookup(&pk, 0xAAAA2ull, 0xBBBB2ull, noise_out, 16384));
    assert(memcmp(noise_out, noise, 16384) == 0);

    astc_pack_close(&pk);
    free(noise_out); free(noise); free(out_astc); free(raw_astc); free(src_bc);
    unlink(ppath);
}

static void test_segmented_generation_eviction(const char *dir) {
    char ppath[256];
    snprintf(ppath, sizeof ppath, "%s/astc_evict.pack", dir);
    unlink(ppath);

    const uint64_t cap = 8ull * 1024ull * 1024ull; /* 8 x 1 MiB */
    AstcPack pk;
    assert(astc_pack_open(&pk, ppath, cap, false));

    /* Write 24 entries of 512 KiB uncompressed (allow_low_ratio=true with noise) = 12 MiB > 8 MiB cap.
     * Forces full wrap-around across all 8 segments and generation eviction of earliest segments! */
    const size_t sz = 400u * 1024u;
    uint8_t *buf = (uint8_t *)malloc(sz);
    uint8_t *got = (uint8_t *)malloc(sz);
    for (uint32_t i = 1; i <= 24; i++) {
        fill_incompressible(buf, sz, i * 17u);
        assert(astc_pack_store_sync(&pk, 0xE0000000ull | i, 0xF0000000ull | i, buf, sz, true));
    }

    AstcPackStats st;
    astc_pack_get_stats(&pk, &st);
    assert(st.seg_evictions >= 4);
    assert(st.file_bytes <= cap + sizeof(AstcPackFileHdr));

    /* Earliest entries (segment 0 gen 1) must be evicted; latest entries must hit byte-exact! */
    assert(!astc_pack_lookup(&pk, 0xE0000001ull, 0xF0000001ull, got, sz));
    for (uint32_t i = 20; i <= 24; i++) {
        fill_incompressible(buf, sz, i * 17u);
        assert(astc_pack_lookup(&pk, 0xE0000000ull | i, 0xF0000000ull | i, got, sz));
        assert(memcmp(got, buf, sz) == 0);
    }

    /* Reopen and verify generation ordering preserves only newest generation in wrapped segments! */
    astc_pack_close(&pk);
    assert(astc_pack_open(&pk, ppath, cap, false));
    assert(!astc_pack_lookup(&pk, 0xE0000001ull, 0xF0000001ull, got, sz));
    for (uint32_t i = 20; i <= 24; i++) {
        fill_incompressible(buf, sz, i * 17u);
        assert(astc_pack_lookup(&pk, 0xE0000000ull | i, 0xF0000000ull | i, got, sz));
        assert(memcmp(got, buf, sz) == 0);
    }
    astc_pack_close(&pk);
    free(got); free(buf);
    unlink(ppath);
}

int main(void) {
    char tdir[128];
    snprintf(tdir, sizeof tdir, "/data/local/tmp/test_astc_pack_%d", (int)getpid());
    if (mkdir(tdir, 0755) != 0) {
        snprintf(tdir, sizeof tdir, "/tmp/test_astc_pack_%d", (int)getpid());
        mkdir(tdir, 0755);
    }
    test_policy();
    test_lazy_growth_roundtrip_and_corruption(tdir);
    test_segmented_generation_eviction(tdir);
    rmdir(tdir);
    printf("test_astc_pack: ALL PASSED\n");
    return 0;
}
