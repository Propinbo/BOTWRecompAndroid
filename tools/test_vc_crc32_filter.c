#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/nvn/vulkan/vc_crc32_filter.h"
#include "../runtime/nvn/vulkan/mali_frame_pacer.h"

static int fails = 0;
#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); fails++; } } while (0)

typedef struct {
    uint64_t lo_page, hi_page;
    uint32_t gen;
    uint8_t gpu_buf[4096 * 4];
} MockVcEnt;

int main(void) {
    // 1. Dynamic sizing across realistic 3328 MiB guest heap (~852k pages, > 1 GiB!) + OOB guard
    const uint64_t heap_3328mb = 3328ull << 20;
    VcPageCrcFilter f;
    CHECK(vc_crc_init(&f, heap_3328mb), "init 3328 MiB filter");
    CHECK(f.npages == (heap_3328mb >> 12), "exact 851,968 pages allocated");

    static _Alignas(8) uint8_t page_a[4096], page_b[4096];
    for (int i = 0; i < 4096; i++) { page_a[i] = (uint8_t)(i * 7 + 3); page_b[i] = page_a[i]; }
    page_b[2048] ^= 0x01; // single-bit change

    // Address well above +1 GiB (page 700,000 = +2.67 GiB)
    uint64_t hi_p = 700000ull;
    CHECK(vc_crc_should_bump_gen(&f, hi_p, page_a) == true, "first touch >1 GiB bumps gen");
    CHECK(vc_crc_should_bump_gen(&f, hi_p, page_a) == false, "collateral fault >1 GiB skips");
    CHECK(vc_crc_should_bump_gen(&f, hi_p, page_b) == true, "1-bit mutation >1 GiB bumps gen");
    // Out-of-bounds page safely returns true without overflow
    CHECK(vc_crc_should_bump_gen(&f, f.npages + 100, page_a) == true, "OOB page fails closed (bumps)");

    // 2. Overlapping vcache entries + eviction / reallocation lifetime safety (Reviewer Correction #1)
    uint32_t page_gen[8] = {0};
    uint32_t g = 1;
    MockVcEnt e1 = {.lo_page = 0, .hi_page = 2, .gen = 0};
    MockVcEnt e2 = {.lo_page = 0, .hi_page = 1, .gen = 0};
    uint8_t guest[4096 * 2];
    memcpy(guest, page_a, 4096);
    memcpy(guest + 4096, page_a, 4096);

    // Frame 1: both e1 and e2 newly allocated (gen == 0) -> must upload all pages
    g++;
    for (uint64_t p = 0; p < 2; p++)
        if (vc_crc_should_bump_gen(&f, p, guest + p * 4096)) page_gen[p] = g;
    for (uint64_t p = e1.lo_page; p < e1.hi_page; p++)
        if (!e1.gen || page_gen[p] > e1.gen) memcpy(e1.gpu_buf + p * 4096, guest + p * 4096, 4096);
    e1.gen = g;
    for (uint64_t p = e2.lo_page; p < e2.hi_page; p++)
        if (!e2.gen || page_gen[p] > e2.gen) memcpy(e2.gpu_buf + p * 4096, guest + p * 4096, 4096);
    e2.gen = g;
    CHECK(memcmp(e1.gpu_buf, guest, 8192) == 0, "initial upload e1 exact");

    // Frame 2: CPU writes page 0 -> page_b; ONLY e2 flushes!
    memcpy(guest, page_b, 4096);
    g++;
    if (vc_crc_should_bump_gen(&f, 0, guest)) page_gen[0] = g;
    if (vc_crc_should_bump_gen(&f, 1, guest + 4096)) page_gen[1] = g; // collateral skip!
    CHECK(page_gen[0] == g && page_gen[1] < g, "page 0 bumped, collateral page 1 stayed old");
    for (uint64_t p = e2.lo_page; p < e2.hi_page; p++)
        if (!e2.gen || page_gen[p] > e2.gen) memcpy(e2.gpu_buf + p * 4096, guest + p * 4096, 4096);
    e2.gen = g;

    // Frame 3: Collateral fault reopens page 0 (unchanged page_b), now stale e1 (gen=2) flushes -> MUST upload page 0!
    g++;
    if (vc_crc_should_bump_gen(&f, 0, guest)) page_gen[0] = g; // returns false, page_gen[0] stays 3 (> e1.gen==2!)
    int e1_uploaded = 0;
    for (uint64_t p = e1.lo_page; p < e1.hi_page; p++) {
        if (!e1.gen || page_gen[p] > e1.gen) {
            memcpy(e1.gpu_buf + p * 4096, guest + p * 4096, 4096);
            e1_uploaded++;
        }
    }
    e1.gen = g;
    CHECK(e1_uploaded == 1 && memcmp(e1.gpu_buf, page_b, 4096) == 0, "stale overlapping e1 still uploads page 0");

    // Frame 4: Evict e1 and reallocate fresh e_new (uninitialized zero GPU buffer, e_new.gen == 0) over SAME pages!
    // Even if global vc_page_crc32 matches (collateral skip returns false), e_new MUST upload 100% of pages!
    vc_crc_invalidate_range(&f, e1.lo_page, e1.hi_page);
    MockVcEnt e_new = {.lo_page = 0, .hi_page = 2, .gen = 0}; // zeroed fresh VkBuffer!
    memset(e_new.gpu_buf, 0xCC, sizeof e_new.gpu_buf);        // simulate uninitialized garbage VRAM
    g++;
    // Even if we didn't invalidate (test both!), e_new.gen == 0 forces full upload:
    int enew_uploaded = 0;
    for (uint64_t p = e_new.lo_page; p < e_new.hi_page; p++) {
        if (!e_new.gen || page_gen[p] > e_new.gen) {
            memcpy(e_new.gpu_buf + p * 4096, guest + p * 4096, 4096);
            enew_uploaded++;
        }
    }
    e_new.gen = g;
    CHECK(enew_uploaded == 2 && memcmp(e_new.gpu_buf, guest, 8192) == 0, "evicted/reallocated slot NEVER skips initial upload");

    // GPU writeback & reset invalidation
    CHECK(vc_crc_should_bump_gen(&f, 0, guest) == true, "post-invalidation page bumps fresh");
    CHECK(vc_crc_should_bump_gen(&f, 0, guest) == false, "steady page skips again");
    vc_crc_invalidate_all(&f);
    CHECK(vc_crc_should_bump_gen(&f, 0, guest) == true, "RT_ON_RESET invalidate_all forces fresh CRC");

    vc_crc_free(&f);

    // 3. Eldin-road GPU-bound pacer pullback suppression & re-anchor floor (S15.4c)
    {
        const uint64_t P = 8333333ull;
        MaliFramePacer p = {0};
        uint64_t t = 100000000000ull;
        // Feed 22.5 ms GPU time (eldin-road HDR10) -> must suppress premature 6-frame -1V pullback at 5.0*P
        for (int i = 0; i < 8; i++) mali_pacer_note_gpu_ms(&p, 22.5);
        CHECK(p.last_gpu_ms >= 20.5f, "pacer tracks GPU-bound ewma >= 20.5 ms");
        mali_pacer_next_present_ex(&p, t, P, 40, true, 1, true);
        p.next_vsync_ns = t + 5 * P;
        for (int f_i = 1; f_i <= 10; f_i++) {
            mali_pacer_next_present_ex(&p, t + (uint64_t)f_i * 3 * P, P, 40, true, 1u + (uint32_t)f_i, true);
        }
        CHECK(p.phase_pullback_count == 0, "GPU-bound eldin-road suppresses premature -1V pullback");
        CHECK(p.next_vsync_ns == p.last_now_ns + 5 * P, "GPU-bound lead stays safely above 3V cliff");

        // Re-anchor under GPU-bound load uses [2.5*P, 3.5*P) floor
        p.next_vsync_ns = 0;
        p.last_actual_ns = p.last_now_ns - P / 2;
        uint64_t now2 = p.last_now_ns + 3 * P;
        mali_pacer_next_present_ex(&p, now2, P, 40, true, 20, true);
        CHECK(p.next_vsync_ns >= now2 + 2 * P + P / 2, "GPU-bound re-anchor stays >= 2.5*P");

        // NaN / Inf / negative GPU ms must never poison last_gpu_ms
        float before_nan = p.last_gpu_ms;
        mali_pacer_note_gpu_ms(&p, 0.0 / 0.0);
        mali_pacer_note_gpu_ms(&p, 1.0 / 0.0);
        mali_pacer_note_gpu_ms(&p, -5.0);
        CHECK(p.last_gpu_ms == before_nan, "NaN/Inf/neg ignored by mali_pacer_note_gpu_ms");

        // mali_pacer_recenter clears stale last_gpu_ms so light scenes re-anchor into [2.0*P, 3.0*P)
        mali_pacer_recenter(&p);
        CHECK(p.last_gpu_ms == 0.0f, "mali_pacer_recenter clears last_gpu_ms");

        // 30 FPS (div=4, 33.33 ms budget) with 22.5 ms GPU is NOT GPU-bound (< 82% of 33.33 ms = 27.3 ms) -> pulls back
        MaliFramePacer p30 = {0};
        for (int i = 0; i < 8; i++) mali_pacer_note_gpu_ms(&p30, 22.5);
        mali_pacer_next_present_ex(&p30, t, P, 30, true, 1, true);
        p30.next_vsync_ns = t + 6 * P;
        for (int f_i = 1; f_i <= 6; f_i++)
            mali_pacer_next_present_ex(&p30, t + (uint64_t)f_i * 4 * P, P, 30, true, 1u + (uint32_t)f_i, true);
        CHECK(p30.phase_pullback_count == 1u, "30 FPS @ 22.5 ms GPU is not misclassified as GPU-bound");
    }

    if (fails) {
        fprintf(stderr, "test_vc_crc32_filter: %d FAIL(s)\n", fails);
        return 1;
    }
    printf("test_vc_crc32_filter: PASS\n");
    return 0;
}
