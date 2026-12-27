// Self-contained LLVM IRPGO profile capture hooks for benchmark runs.
// Compiles to zero-cost empty inline helpers unless LARECOMP_PGO_INSTRUMENT is defined.
#pragma once

#ifdef LARECOMP_PGO_INSTRUMENT
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void pgo_hook_flush_on_exit(void);

#ifdef PGO_HOOK_IMPLEMENTATION
#include "../rt.h"

void __llvm_profile_reset_counters(void);
int __llvm_profile_write_file(void);
void __llvm_profile_set_filename(const char *name);
int __llvm_profile_is_continuous_mode_enabled(void);
char *__llvm_profile_begin_counters(void);
char *__llvm_profile_end_counters(void);
extern int64_t __llvm_profile_counter_bias;

static bool pgo_cont_reset_done;
static bool pgo_reload_dumped;
static int pgo_win_dumped;
static atomic_bool pgo_exit_flushed;

__attribute__((no_profile_instrument_function, noinline))
static void pgo_reset_all_counters(void) {
    __llvm_profile_reset_counters();
    if (__llvm_profile_is_continuous_mode_enabled() && __llvm_profile_counter_bias) {
        char *beg = __llvm_profile_begin_counters() + __llvm_profile_counter_bias;
        char *end = __llvm_profile_end_counters() + __llvm_profile_counter_bias;
        if (end > beg) memset(beg, 0, (size_t)(end - beg));
    }
}

__attribute__((no_profile_instrument_function, noinline))
static void pgo_hook_window_start(const char *scene, int repeat, int scene_idx) {
    if (__llvm_profile_is_continuous_mode_enabled()) {
        if (!pgo_cont_reset_done) {
            pgo_cont_reset_done = true;
            pgo_reset_all_counters();
            LOG("[pgo] continuous mode: reset counters on first window (%s)\n", scene);
        }
        return;
    }
    const char *dir = getenv("LARECOMP_PGO_DIR");
    const char *cap_reload = getenv("LARECOMP_PGO_CAPTURE_RELOAD");
    if (dir && *dir && cap_reload && cap_reload[0] == '1' && scene_idx == 1 && !pgo_reload_dumped) {
        char path[1024];
        snprintf(path, sizeof path, "%s/reload_%s_%d.profraw", dir, scene, (int)getpid());
        __llvm_profile_set_filename(path);
        int rc = __llvm_profile_write_file();
        pgo_reload_dumped = true;
        LOG("[pgo] reload dump %s rc=%d\n", path, rc);
    }
    pgo_reset_all_counters();
    LOG("[pgo] reset counters at window start scene=%s repeat=%d\n", scene, repeat);
}

__attribute__((no_profile_instrument_function, noinline))
static void pgo_hook_window_end(const char *scene, int repeat) {
    if (__llvm_profile_is_continuous_mode_enabled()) return;
    const char *dir = getenv("LARECOMP_PGO_DIR");
    if (!dir || !*dir) return;
    char path[1024];
    snprintf(path, sizeof path, "%s/win_%s_r%d_%d.profraw", dir, scene, repeat, (int)getpid());
    __llvm_profile_set_filename(path);
    int rc = __llvm_profile_write_file();
    if (rc == 0) {
        pgo_win_dumped++;
        pgo_reset_all_counters();
    }
    LOG("[pgo] wrote %s rc=%d (total=%d)\n", path, rc, pgo_win_dumped);
}

__attribute__((no_profile_instrument_function, noinline))
void pgo_hook_flush_on_exit(void) {
    if (atomic_exchange(&pgo_exit_flushed, true)) return;
    if (__llvm_profile_is_continuous_mode_enabled()) return;
    if (pgo_win_dumped == 0) {
        int rc = __llvm_profile_write_file();
        LOG("[pgo] exit flush rc=%d\n", rc);
    }
}
#endif
#else
static inline void pgo_hook_window_start(const char *scene, int repeat, int scene_idx) {
    (void)scene; (void)repeat; (void)scene_idx;
}
static inline void pgo_hook_window_end(const char *scene, int repeat) {
    (void)scene; (void)repeat;
}
static inline void pgo_hook_flush_on_exit(void) {}
#endif
