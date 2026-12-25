// Native Android unit tests for S1 thread naming truncation and LARECOMP_MALI_DIAG_FRAME logic.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__) || defined(__ANDROID__)
#include <sys/prctl.h>
#endif

static char g_diag_logs[128][512];
static int g_diag_log_n = 0;

static void capture_diag_log(const char *s) {
    if (g_diag_log_n < 128) snprintf(g_diag_logs[g_diag_log_n++], 512, "%s", s);
}

#define MALI_DIAG_LOG(s) capture_diag_log(s)
#define MALI_DIAG_IMPLEMENTATION
#include "vulkan/mali_diag.h"
#include "platform/thread_name.h"

static bool has_log_substr(const char *needle) {
    for (int i = 0; i < g_diag_log_n; i++) {
        if (strstr(g_diag_logs[i], needle)) return true;
    }
    return false;
}

static void test_blend_noop_truth_table(void) {
    const uint8_t b_one_zero_add[8] = {0, 2, 1, 2, 1, 1, 1, 0};
    const uint8_t b_one_zero_sub[8] = {0, 2, 1, 2, 1, 2, 2, 0};
    const uint8_t b_one_zero_min[8] = {0, 2, 1, 2, 1, 4, 1, 0};
    const uint8_t b_one_zero_revsub[8] = {0, 2, 1, 2, 1, 3, 1, 0};
    const uint8_t b_rgb_noop_a_real[8] = {0, 2, 1, 5, 6, 1, 1, 0};
    const uint8_t b_rgb_real_a_noop[8] = {0, 5, 6, 2, 1, 1, 1, 0};
    const uint8_t b_alpha_blend[8] = {0, 5, 6, 5, 6, 1, 1, 0};

    assert(!vk_blend_is_noop_diag(0xF, false, b_one_zero_add));
    assert(vk_blend_is_noop_diag(0x0, true, b_alpha_blend));
    assert(vk_blend_is_noop_diag(0xF, true, b_one_zero_add));
    assert(vk_blend_is_noop_diag(0xF, true, b_one_zero_sub));
    assert(!vk_blend_is_noop_diag(0xF, true, b_one_zero_min));
    assert(!vk_blend_is_noop_diag(0xF, true, b_one_zero_revsub));
    // Alpha blend masked out when only RGB (0x7) is written -> mathematical no-op!
    assert(vk_blend_is_noop_diag(0x7, true, b_rgb_noop_a_real));
    assert(!vk_blend_is_noop_diag(0xF, true, b_rgb_noop_a_real));
    // RGB blend masked out when only A (0x8) is written -> mathematical no-op!
    assert(vk_blend_is_noop_diag(0x8, true, b_rgb_real_a_noop));
    assert(!vk_blend_is_noop_diag(0x7, true, b_rgb_real_a_noop));
    assert(!vk_blend_is_noop_diag(0xF, true, b_alpha_blend));
}

static void test_prepass_roaa_and_barriers(void) {
    setenv("LARECOMP_MALI_DIAG_FRAME", "window:10", 1);
    mali_diag_cfg_init = 0;
    g_diag_log_n = 0;

    // Early benchmark frames do not trigger diagnostic
    vk_mali_diag_on_bench_window("kakariko-day", 5);
    vk_mali_diag_frame_tick(99);
    assert(!g_mali_diag_frame);

    // Frame 10 arms trigger via release/acquire sequence
    vk_mali_diag_on_bench_window("kakariko-day", 10);
    vk_mali_diag_frame_tick(100);
    assert(g_mali_diag_frame);

    bool rts[8] = {true, true, true, false};
    uint8_t blends[8][8] = {{0}};
    const uint8_t noop_b[8] = {0, 2, 1, 2, 1, 1, 1, 0};
    const uint8_t real_b[8] = {0, 5, 6, 5, 6, 1, 1, 0};

    // Pass 0: MRT + Depth, pass-entry barrier on clean state -> 2 opaque draws, 1 no-op blend+ZS, 3 opaque, 1 real blend+ZS
    mali_diag_begin_scoped_barrier(MALI_DIAG_BAR_PASS_ENTRY);
    mali_diag_on_pass_entry_barrier();
    mali_diag_on_full_barrier();
    mali_diag_end_scoped_barrier();
    mali_diag_on_pass_begin(3, true, false, 1280, 720, 46, 0x4);

    // 2 opaque draws (no VS tex read)
    mali_diag_on_draw(3, rts, 0xFFF, 0, blends, true, false, false, false, false, false, 0x1111);
    mali_diag_on_draw(3, rts, 0xFFF, 0, blends, true, false, false, false, false, false, 0x1111);
    // 1 mathematical no-op blend + ZS draw -> kills hardware Prepass, recoverable in S2.1
    memcpy(blends[0], noop_b, 8);
    mali_diag_on_draw(3, rts, 0xFFF, 0x1, blends, true, false, false, false, false, false, 0xdeadbeefULL);
    // 3 opaque draws before real blend -> recovered_if_noop_stripped = 1 (the noop draw) + 3 opaque = 4 draws!
    mali_diag_on_draw(3, rts, 0xFFF, 0, blends, true, false, false, false, false, false, 0x2222);
    mali_diag_on_draw(3, rts, 0xFFF, 0, blends, true, false, false, false, false, false, 0x2222);
    mali_diag_on_draw(3, rts, 0xFFF, 0, blends, true, false, false, false, false, false, 0x2222);
    // Real alpha blend + ZS draw stops recovery
    memcpy(blends[0], real_b, 8);
    mali_diag_on_draw(3, rts, 0xFFF, 0x1, blends, true, false, false, false, false, false, 0x3333);
    // 2-subpass ROAA inplace break while pass 0 still has 7 prior non-selfread draws
    mali_diag_on_feedback_break(true, false, 1280, 720, 0x1, 0x2, 0xface0001ULL);
    mali_diag_on_pass_end(0);

    // Pass 1: 1-RT pass after RT-only break, 1 self-read draw -> pure 1-subpass ROAA break + VS tex read test
    mali_diag_begin_scoped_barrier(MALI_DIAG_BAR_PASS_ENTRY);
    mali_diag_on_pass_entry_barrier();
    mali_diag_on_full_barrier();
    mali_diag_end_scoped_barrier();
    mali_diag_on_pass_begin(1, false, false, 1280, 720, 46, 0);
    rts[1] = rts[2] = false;
    mali_diag_on_draw(1, rts, 0xF, 0, blends, false, false, false, false, false, false, 0xface0001ULL);
    // Immediate 2nd self-read break in Pass 1 has 0 prior non-selfread draws -> class_1subpass == 1!
    mali_diag_on_feedback_break(true, false, 1280, 720, 0x1, 0x1, 0xface0002ULL);
    mali_diag_on_pass_end(2);  // multi-batch wb_npass=2

    // Compute + VS-tex pass
    mali_diag_begin_scoped_barrier(MALI_DIAG_BAR_CS_PRE);
    mali_diag_on_full_barrier();
    mali_diag_end_scoped_barrier();
    mali_diag_on_compute(false, true);

    mali_diag_begin_scoped_barrier(MALI_DIAG_BAR_PASS_ENTRY);
    mali_diag_on_pass_entry_barrier();
    mali_diag_on_full_barrier();
    mali_diag_end_scoped_barrier();
    mali_diag_on_pass_begin(1, false, false, 640, 360, 46, 0);
    mali_diag_on_draw(1, rts, 0xF, 0, blends, false, false, false, false, true, false, 0x4444);
    mali_diag_on_pass_end(0);

    // Next frame ends the captured frame and emits logs
    vk_mali_diag_frame_tick(101);
    assert(!g_mali_diag_frame);

    assert(g_mali_diag.pass_count == 3);
    assert(g_mali_diag.total_draws == 9);
    assert(g_mali_diag.depth_passes == 1);
    assert(g_mali_diag.depth_passes_killed == 1);
    assert(g_mali_diag.depth_passes_first_noop == 1);
    assert(g_mali_diag.draws_before_kill_tot == 2);
    assert(g_mali_diag.draws_after_kill_tot == 5);
    assert(g_mali_diag.draws_recovered_noop_tot == 4);
    assert(g_mali_diag.noop_blend_zs_draws_tot == 1);
    assert(g_mali_diag.real_blend_zs_draws_tot == 1);
    assert(g_mali_diag.inplace_breaks == 2);
    assert(g_mali_diag.bar_pass_entry == 3);
    assert(g_mali_diag.bar_cs_pre == 1);
    assert(g_mali_diag.entry_rt_only_no_vs_read == 2);
    assert(g_mali_diag.entry_post_compute == 1);
    assert(g_mali_diag.bar_wb_multi_batches == 1);
    assert(g_mali_diag.bar_wb_max_batch == 2);
    assert(has_log_substr("S21_PREPASS scene=kakariko-day"));
    assert(has_log_substr("S22_ROAA scene=kakariko-day inplace_breaks=2"));
    assert(has_log_substr("class_1subpass=1 class_2subpass=1"));
    assert(has_log_substr("S23_BARRIERS scene=kakariko-day full_total=4 pass_entry=3"));
}

static void test_thread_naming(void) {
    plat_set_thread_name("vk-render");
#if defined(__linux__) || defined(__ANDROID__)
    char name[16] = {0};
    assert(prctl(PR_GET_NAME, (unsigned long)name, 0, 0, 0) == 0);
    assert(strcmp(name, "vk-render") == 0);

    plat_set_thread_name("way-too-long-thread-name-12345");
    memset(name, 0, sizeof name);
    assert(prctl(PR_GET_NAME, (unsigned long)name, 0, 0, 0) == 0);
    assert(strlen(name) == 15);
    assert(strcmp(name, "way-too-long-th") == 0);
#endif
}

int main(void) {
    test_blend_noop_truth_table();
    test_prepass_roaa_and_barriers();
    test_thread_naming();
    printf("PASS: test_mali_diag (S1 diagnostic & thread naming)\n");
    return 0;
}
