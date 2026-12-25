// Zero-overhead single-frame Mali G925 observability diagnostic (LARECOMP_MALI_DIAG_FRAME).
// Included once with MALI_DIAG_IMPLEMENTATION in exec.c and standalone in tools/test_mali_diag.c.
#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

extern bool g_mali_diag_frame;

void vk_mali_diag_on_bench_window(const char *scene, int win_frame);
void vk_mali_diag_frame_tick(uint64_t total_frames);

typedef enum MaliDiagKillReason {
    MALI_DIAG_KILL_NONE = 0,
    MALI_DIAG_KILL_NOOP_BLEND_ZS,
    MALI_DIAG_KILL_REAL_BLEND_ZS,
    MALI_DIAG_KILL_DISCARD_ZS,
    MALI_DIAG_KILL_A2C_ZS,
    MALI_DIAG_KILL_DEPTH_OUT_ZS,
    MALI_DIAG_KILL_MRT_MASK_ZS,
} MaliDiagKillReason;

typedef enum MaliDiagBarKind {
    MALI_DIAG_BAR_OTHER = 0,
    MALI_DIAG_BAR_PASS_ENTRY,
    MALI_DIAG_BAR_WB_QUEUE,
    MALI_DIAG_BAR_FBCOPY,
    MALI_DIAG_BAR_CS_PRE,
    MALI_DIAG_BAR_CS_SNAP,
    MALI_DIAG_BAR_CS_POST,
} MaliDiagBarKind;

enum {
    MALI_DIAG_DIRTY_NONE = 0,
    MALI_DIAG_DIRTY_RT_COLOR = 1u << 0,
    MALI_DIAG_DIRTY_RT_DEPTH = 1u << 1,
    MALI_DIAG_DIRTY_COMPUTE = 1u << 2,
    MALI_DIAG_DIRTY_WB = 1u << 3,
    MALI_DIAG_DIRTY_OTHER = 1u << 4,
};

// NVN blend factors: 1=ZERO, 2=ONE. Blend ops: 2=SUBTRACT, 3=REV_SUB, 4=MIN, 5=MAX, default(0/1)=ADD.
static inline bool vk_blend_is_noop_diag(uint8_t write_mask, bool blend_en, const uint8_t blend_raw[8]) {
    if (!blend_en) return false;
    uint8_t wm = write_mask & 0xFu;
    if (!wm) return true;
    uint8_t sc = blend_raw[1], dc = blend_raw[2], sa = blend_raw[3], da = blend_raw[4];
    uint8_t eqc = blend_raw[5], eqa = blend_raw[6];
    bool c_op_ok = (eqc != 3u && eqc != 4u && eqc != 5u);
    bool a_op_ok = (eqa != 3u && eqa != 4u && eqa != 5u);
    bool c_noop = ((wm & 0x7u) == 0u) || (sc == 2u && dc == 1u && c_op_ok);
    bool a_noop = ((wm & 0x8u) == 0u) || (sa == 2u && da == 1u && a_op_ok);
    return c_noop && a_noop;
}

static inline const char *mali_diag_kill_name(MaliDiagKillReason r) {
    switch (r) {
    case MALI_DIAG_KILL_NOOP_BLEND_ZS: return "NOOP_BLEND_ZS";
    case MALI_DIAG_KILL_REAL_BLEND_ZS: return "REAL_BLEND_ZS";
    case MALI_DIAG_KILL_DISCARD_ZS: return "DISCARD_ZS";
    case MALI_DIAG_KILL_A2C_ZS: return "A2C_ZS";
    case MALI_DIAG_KILL_DEPTH_OUT_ZS: return "DEPTH_OUT_ZS";
    case MALI_DIAG_KILL_MRT_MASK_ZS: return "MRT_MASK_ZS";
    default: return "NONE";
    }
}

#define MALI_DIAG_MAX_PASSES 512
#define MALI_DIAG_MAX_BREAKS 64
#define MALI_DIAG_MAX_NOOP_FS 32

typedef struct MaliDiagPass {
    uint32_t pass_idx;
    uint32_t ncolor;
    bool has_depth;
    bool has_stencil;
    uint32_t minw;
    uint32_t minh;
    uint32_t fmt0;
    uint32_t store_none_mask;
    uint32_t draws;
    uint32_t draws_with_fb;
    uint32_t draws_no_fb;
    uint32_t vs_tex_draws;
    uint32_t vs_gmem_draws;
    bool had_entry_barrier;
    uint32_t entry_dirty_src;
    bool killed;
    bool sim_killed;
    MaliDiagKillReason first_kill;
    MaliDiagKillReason sim_first_kill;
    bool have_first_wm;
    uint32_t first_wm_sig;
    uint32_t draws_before_kill;
    uint32_t draws_after_kill;
    uint32_t draws_recovered_noop;
    uint32_t noop_blend_zs_draws;
    uint32_t real_blend_zs_draws;
    uint32_t discard_zs_draws;
    uint32_t a2c_zs_draws;
    uint32_t depth_out_zs_draws;
    uint32_t mrt_mask_zs_draws;
} MaliDiagPass;

typedef struct MaliDiagBreak {
    uint32_t pass_idx;
    bool inplace;
    bool is_vs;
    uint32_t w;
    uint32_t h;
    uint32_t fmt;
    uint32_t att_bit;
    uint32_t prior_draws;
    uint32_t prior_non_selfread_draws;
    uint64_t fs_hash;
} MaliDiagBreak;

typedef struct MaliDiagNoopFs {
    uint64_t fs_hash;
    uint32_t draws;
    uint32_t first_kills;
} MaliDiagNoopFs;

typedef struct MaliDiagState {
    uint64_t frame_num;
    char scene[64];
    int win_frame;
    bool in_pass;
    uint32_t dirty_src;
    uint32_t pass_count;
    MaliDiagPass passes[MALI_DIAG_MAX_PASSES];
    MaliDiagPass cur;
    uint32_t pending_fb_break_flags;  // bit0: draw used inplace/fbcopy

    // Frame totals
    uint32_t total_draws;
    uint32_t mrt_passes;
    uint32_t single_rt_passes;
    uint32_t depth_only_passes;
    uint32_t empty_passes;

    // S2.1 Fragment Prepass totals
    uint32_t depth_passes;
    uint32_t depth_passes_killed;
    uint32_t depth_passes_first_noop;
    uint32_t draws_before_kill_tot;
    uint32_t draws_after_kill_tot;
    uint32_t draws_recovered_noop_tot;
    uint32_t noop_blend_zs_draws_tot;
    uint32_t real_blend_zs_draws_tot;
    uint32_t discard_zs_draws_tot;
    uint32_t a2c_zs_draws_tot;
    uint32_t depth_out_zs_draws_tot;
    uint32_t mrt_mask_zs_draws_tot;
    MaliDiagNoopFs noop_fs[MALI_DIAG_MAX_NOOP_FS];
    uint32_t noop_fs_n;

    // S2.2 ROAA / Feedback breaks
    uint32_t inplace_breaks;
    uint32_t fbcopy_color;
    uint32_t fbcopy_depth;
    uint32_t roaa_mode1_passes;
    uint32_t roaa_mode2_passes;
    uint32_t roaa_subpass_switches;
    uint32_t roaa_draws;
    uint32_t fb_breaks_n;
    MaliDiagBreak fb_breaks[MALI_DIAG_MAX_BREAKS];

    // S2.3 CSF Barrier Audit
    uint32_t barriers_total;
    uint32_t bar_pass_entry;
    uint32_t bar_pass_entry_narrow;
    uint32_t bar_pass_entry_elided;
    uint32_t bar_wb_queue;
    uint32_t bar_wb_host;
    uint32_t bar_wb_max_batch;
    uint32_t bar_wb_multi_batches;
    uint32_t bar_fbcopy;
    uint32_t bar_cs_pre;
    uint32_t bar_cs_chained;
    uint32_t bar_cs_snap;
    uint32_t bar_cs_post;
    uint32_t entry_rt_only_no_vs_read;
    uint32_t entry_rt_with_vs_read;
    uint32_t entry_post_compute;
    uint32_t entry_post_wb_or_other;
    uint32_t entry_empty_pass;
} MaliDiagState;

#ifdef __cplusplus
}
#endif

#ifdef MALI_DIAG_IMPLEMENTATION

#ifndef MALI_DIAG_LOG
#ifdef LOG
#define MALI_DIAG_LOG(s) LOG("[mali-diag] %s\n", (s))
#else
#define MALI_DIAG_LOG(s) fprintf(stderr, "[mali-diag] %s\n", (s))
#endif
#endif

bool g_mali_diag_frame = false;
static MaliDiagState g_mali_diag;

// Cross-thread benchmark window trigger (game thread writes, render thread reads).
static atomic_uint g_mali_diag_req_seq = 0;
static atomic_int g_mali_diag_req_win_frame = 0;
static char g_mali_diag_req_scene[64];
static uint32_t g_mali_diag_seen_seq = 0;

static int mali_diag_cfg_init = 0;  // 0=uninit, 1=off, 2=active
static int mali_diag_want_win_frame = 0;
static uint64_t mali_diag_want_frames[16];
static int mali_diag_want_frames_n = 0;
static char mali_diag_last_bench_scene[64];
static uint32_t mali_diag_scoped_barrier_depth = 0;

static void mali_diag_parse_env_once(void) {
    if (mali_diag_cfg_init) return;
    const char *e = getenv("LARECOMP_MALI_DIAG_FRAME");
    if (!e || !*e) {
        mali_diag_cfg_init = 1;
        return;
    }
    if (!strncmp(e, "window:", 7)) {
        int wf = atoi(e + 7);
        if (wf > 0) {
            mali_diag_want_win_frame = wf;
            mali_diag_cfg_init = 2;
            return;
        }
    }
    for (const char *p = e; p && *p && mali_diag_want_frames_n < 16;) {
        char *end = NULL;
        long v = strtol(p, &end, 10);
        if (end == p) break;
        if (v > 0) mali_diag_want_frames[mali_diag_want_frames_n++] = (uint64_t)v;
        p = (*end == ',' || *end == '+') ? end + 1 : end;
    }
    mali_diag_cfg_init = mali_diag_want_frames_n > 0 ? 2 : 1;
}

static void mali_diag_reset_state(uint64_t frame_num, const char *scene, int win_frame) {
    memset(&g_mali_diag, 0, sizeof g_mali_diag);
    g_mali_diag.frame_num = frame_num;
    if (scene && *scene) snprintf(g_mali_diag.scene, sizeof g_mali_diag.scene, "%s", scene);
    else snprintf(g_mali_diag.scene, sizeof g_mali_diag.scene, "live");
    g_mali_diag.win_frame = win_frame;
}

static void mali_diag_record_noop_fs(uint64_t fs_hash, bool first_kill) {
    for (uint32_t i = 0; i < g_mali_diag.noop_fs_n; i++) {
        if (g_mali_diag.noop_fs[i].fs_hash == fs_hash) {
            g_mali_diag.noop_fs[i].draws++;
            if (first_kill) g_mali_diag.noop_fs[i].first_kills++;
            return;
        }
    }
    if (g_mali_diag.noop_fs_n < MALI_DIAG_MAX_NOOP_FS) {
        MaliDiagNoopFs *f = &g_mali_diag.noop_fs[g_mali_diag.noop_fs_n++];
        f->fs_hash = fs_hash;
        f->draws = 1;
        f->first_kills = first_kill ? 1u : 0u;
    }
}

static void mali_diag_emit_report(void) {
    MaliDiagState *d = &g_mali_diag;
    char line[512];
    uint32_t bar_other = 0;
    uint32_t tagged = d->bar_pass_entry + d->bar_wb_queue + d->bar_fbcopy +
                      d->bar_cs_pre + d->bar_cs_snap + d->bar_cs_post;
    if (d->barriers_total >= tagged) bar_other = d->barriers_total - tagged;

    snprintf(line, sizeof line,
             "FRAME_SUMMARY frame=%llu scene=%s win_frame=%d passes=%u empty=%u mrt=%u single_rt=%u depth_only=%u draws=%u",
             (unsigned long long)d->frame_num, d->scene, d->win_frame, d->pass_count, d->empty_passes,
             d->mrt_passes, d->single_rt_passes, d->depth_only_passes, d->total_draws);
    MALI_DIAG_LOG(line);

    snprintf(line, sizeof line,
             "S21_PREPASS scene=%s depth_passes=%u killed_passes=%u first_noop_passes=%u "
             "before_kill_draws=%u after_kill_draws=%u recovered_if_noop_stripped=%u "
             "noop_blend_zs=%u real_blend_zs=%u discard_zs=%u a2c_zs=%u depth_out_zs=%u mrt_mask_zs=%u",
             d->scene, d->depth_passes, d->depth_passes_killed, d->depth_passes_first_noop,
             d->draws_before_kill_tot, d->draws_after_kill_tot, d->draws_recovered_noop_tot,
             d->noop_blend_zs_draws_tot, d->real_blend_zs_draws_tot, d->discard_zs_draws_tot,
             d->a2c_zs_draws_tot, d->depth_out_zs_draws_tot, d->mrt_mask_zs_draws_tot);
    MALI_DIAG_LOG(line);

    // Log top 10 no-op blend + ZS fragment shader hashes sorted by draw count
    if (d->noop_fs_n > 0) {
        uint32_t order[MALI_DIAG_MAX_NOOP_FS];
        for (uint32_t i = 0; i < d->noop_fs_n; i++) order[i] = i;
        for (uint32_t i = 0; i < d->noop_fs_n; i++) {
            for (uint32_t j = i + 1; j < d->noop_fs_n; j++) {
                if (d->noop_fs[order[j]].draws > d->noop_fs[order[i]].draws) {
                    uint32_t tmp = order[i];
                    order[i] = order[j];
                    order[j] = tmp;
                }
            }
        }
        uint32_t lim = d->noop_fs_n < 10 ? d->noop_fs_n : 10;
        for (uint32_t k = 0; k < lim; k++) {
            MaliDiagNoopFs *f = &d->noop_fs[order[k]];
            snprintf(line, sizeof line, "S21_NOOP_FS scene=%s rank=%u fs=%016llx draws=%u first_kills=%u",
                     d->scene, k + 1, (unsigned long long)f->fs_hash, f->draws, f->first_kills);
            MALI_DIAG_LOG(line);
        }
    }

    uint32_t pure1 = 0, sub2 = 0, vs_nonlocal = 0, depth_fb = 0;
    for (uint32_t i = 0; i < d->fb_breaks_n; i++) {
        const MaliDiagBreak *b = &d->fb_breaks[i];
        if (b->inplace) {
            if (b->prior_non_selfread_draws == 0) pure1++;
            else sub2++;
        }
        if (b->is_vs) vs_nonlocal++;
        if (b->att_bit >= (1u << 8)) depth_fb++;
    }
    snprintf(line, sizeof line,
             "S22_ROAA scene=%s inplace_breaks=%u fbcopy_color=%u fbcopy_depth=%u "
             "class_1subpass=%u class_2subpass=%u vs_nonlocal=%u depth_fb=%u "
             "roaa_m1=%u roaa_m2=%u roaa_sp=%u roaa_draws=%u",
             d->scene, d->inplace_breaks, d->fbcopy_color, d->fbcopy_depth,
             pure1, sub2, vs_nonlocal, depth_fb,
             d->roaa_mode1_passes, d->roaa_mode2_passes, d->roaa_subpass_switches, d->roaa_draws);
    MALI_DIAG_LOG(line);

    uint32_t brk_lim = d->fb_breaks_n < 32 ? d->fb_breaks_n : 32;
    for (uint32_t i = 0; i < brk_lim; i++) {
        const MaliDiagBreak *b = &d->fb_breaks[i];
        snprintf(line, sizeof line,
                 "S22_BREAK scene=%s idx=%u pass=%u kind=%s stage=%s size=%ux%u fmt=%#x bit=%#x "
                 "prior=%u non_self=%u fs=%016llx",
                 d->scene, i, b->pass_idx, b->inplace ? "inplace" : "fbcopy",
                 b->is_vs ? "VS" : "FS", b->w, b->h, b->fmt, b->att_bit,
                 b->prior_draws, b->prior_non_selfread_draws, (unsigned long long)b->fs_hash);
        MALI_DIAG_LOG(line);
    }

    snprintf(line, sizeof line,
             "S23_BARRIERS scene=%s full_total=%u pass_entry=%u wb_queue=%u wb_host=%u wb_multi=%u wb_max_batch=%u "
             "fbcopy=%u cs_pre=%u cs_chained=%u cs_snap=%u cs_post=%u other=%u | "
             "entry_rt_no_vs=%u entry_rt_vs=%u entry_post_cs=%u entry_post_wb_other=%u entry_empty=%u narrow=%u elided=%u",
             d->scene, d->barriers_total, d->bar_pass_entry, d->bar_wb_queue, d->bar_wb_host,
             d->bar_wb_multi_batches, d->bar_wb_max_batch, d->bar_fbcopy,
             d->bar_cs_pre, d->bar_cs_chained, d->bar_cs_snap, d->bar_cs_post, bar_other,
             d->entry_rt_only_no_vs_read, d->entry_rt_with_vs_read,
             d->entry_post_compute, d->entry_post_wb_or_other, d->entry_empty_pass,
             d->bar_pass_entry_narrow, d->bar_pass_entry_elided);
    MALI_DIAG_LOG(line);

    // Log heavyweight passes (>= 10 draws, OR killed depth pass, OR multi-RT >= 2) up to 48 rows
    uint32_t pass_logged = 0;
    uint32_t p_lim = d->pass_count < MALI_DIAG_MAX_PASSES ? d->pass_count : MALI_DIAG_MAX_PASSES;
    for (uint32_t i = 0; i < p_lim && pass_logged < 48; i++) {
        const MaliDiagPass *p = &d->passes[i];
        if (p->draws < 10 && !p->killed && p->ncolor < 2 && !p->vs_tex_draws) continue;
        pass_logged++;
        snprintf(line, sizeof line,
                 "PASS scene=%s p=%u rt=%u%s %ux%u fmt0=%#x snone=%#x draws=%u vs_tex=%u "
                 "kill=%s before=%u after=%u recov=%u noop_zs=%u real_zs=%u",
                 d->scene, p->pass_idx, p->ncolor, p->has_depth ? "+Z" : "",
                 p->minw, p->minh, p->fmt0, p->store_none_mask, p->draws,
                 p->vs_tex_draws + p->vs_gmem_draws, mali_diag_kill_name(p->first_kill),
                 p->draws_before_kill, p->draws_after_kill, p->draws_recovered_noop,
                 p->noop_blend_zs_draws, p->real_blend_zs_draws);
        MALI_DIAG_LOG(line);
    }
}

void vk_mali_diag_on_bench_window(const char *scene, int win_frame) {
    mali_diag_parse_env_once();
    if (mali_diag_cfg_init != 2 || mali_diag_want_win_frame <= 0) return;
    if (win_frame != mali_diag_want_win_frame || !scene || !*scene) return;
    if (!strcmp(mali_diag_last_bench_scene, scene)) return;
    snprintf(mali_diag_last_bench_scene, sizeof mali_diag_last_bench_scene, "%s", scene);
    snprintf(g_mali_diag_req_scene, sizeof g_mali_diag_req_scene, "%s", scene);
    atomic_store_explicit(&g_mali_diag_req_win_frame, win_frame, memory_order_relaxed);
    atomic_fetch_add_explicit(&g_mali_diag_req_seq, 1u, memory_order_release);
}

void vk_mali_diag_frame_tick(uint64_t total_frames) {
    mali_diag_parse_env_once();
    if (mali_diag_cfg_init != 2) return;
    if (g_mali_diag_frame) {
        g_mali_diag_frame = false;
        mali_diag_emit_report();
    }
    bool start = false;
    char scene_buf[64] = {0};
    int win_frame = 0;

    uint32_t seq = atomic_load_explicit(&g_mali_diag_req_seq, memory_order_acquire);
    if (seq != g_mali_diag_seen_seq) {
        g_mali_diag_seen_seq = seq;
        snprintf(scene_buf, sizeof scene_buf, "%s", g_mali_diag_req_scene);
        win_frame = atomic_load_explicit(&g_mali_diag_req_win_frame, memory_order_relaxed);
        start = true;
    } else {
        for (int i = 0; i < mali_diag_want_frames_n; i++) {
            if (mali_diag_want_frames[i] == total_frames) {
                start = true;
                break;
            }
        }
    }
    if (start) {
        mali_diag_reset_state(total_frames, scene_buf, win_frame);
        g_mali_diag_frame = true;
    }
}

static inline void mali_diag_on_full_barrier(void) {
    g_mali_diag.barriers_total++;
    if (!mali_diag_scoped_barrier_depth) g_mali_diag.dirty_src |= MALI_DIAG_DIRTY_OTHER;
}

static inline void mali_diag_begin_scoped_barrier(MaliDiagBarKind kind) {
    mali_diag_scoped_barrier_depth++;
    switch (kind) {
    case MALI_DIAG_BAR_PASS_ENTRY: g_mali_diag.bar_pass_entry++; break;
    case MALI_DIAG_BAR_WB_QUEUE: g_mali_diag.bar_wb_queue++; break;
    case MALI_DIAG_BAR_FBCOPY: g_mali_diag.bar_fbcopy++; break;
    case MALI_DIAG_BAR_CS_PRE: g_mali_diag.bar_cs_pre++; break;
    case MALI_DIAG_BAR_CS_SNAP: g_mali_diag.bar_cs_snap++; break;
    case MALI_DIAG_BAR_CS_POST: g_mali_diag.bar_cs_post++; break;
    default: break;
    }
}

static inline void mali_diag_end_scoped_barrier(void) {
    if (mali_diag_scoped_barrier_depth) mali_diag_scoped_barrier_depth--;
}

static inline void mali_diag_on_pass_entry_barrier(void) {
    g_mali_diag.cur.had_entry_barrier = true;
    g_mali_diag.cur.entry_dirty_src = g_mali_diag.dirty_src;
    g_mali_diag.dirty_src = MALI_DIAG_DIRTY_NONE;
}

static inline void mali_diag_on_pass_entry_narrow(void) {
    g_mali_diag.bar_pass_entry_narrow++;
    g_mali_diag.cur.had_entry_barrier = true;
    g_mali_diag.cur.entry_dirty_src = g_mali_diag.dirty_src;
    g_mali_diag.dirty_src &= ~(MALI_DIAG_DIRTY_RT_COLOR | MALI_DIAG_DIRTY_RT_DEPTH | MALI_DIAG_DIRTY_WB);
}

static inline void mali_diag_on_pass_entry_elided(void) {
    g_mali_diag.bar_pass_entry_elided++;
    g_mali_diag.cur.had_entry_barrier = false;
    g_mali_diag.cur.entry_dirty_src = MALI_DIAG_DIRTY_NONE;
}

static inline void mali_diag_on_pass_begin(uint32_t ncolor, bool has_depth, bool has_stencil,
                                           uint32_t minw, uint32_t minh, uint32_t fmt0,
                                           uint32_t store_none_mask) {
    uint32_t idx = g_mali_diag.pass_count;
    bool had_bar = g_mali_diag.cur.had_entry_barrier;
    uint32_t bar_dirty = g_mali_diag.cur.entry_dirty_src;
    memset(&g_mali_diag.cur, 0, sizeof g_mali_diag.cur);
    g_mali_diag.cur.pass_idx = idx;
    g_mali_diag.cur.ncolor = ncolor;
    g_mali_diag.cur.has_depth = has_depth;
    g_mali_diag.cur.has_stencil = has_stencil;
    g_mali_diag.cur.minw = minw;
    g_mali_diag.cur.minh = minh;
    g_mali_diag.cur.fmt0 = fmt0;
    g_mali_diag.cur.store_none_mask = store_none_mask;
    g_mali_diag.cur.had_entry_barrier = had_bar;
    g_mali_diag.cur.entry_dirty_src = bar_dirty;
    g_mali_diag.in_pass = true;
}

static inline void mali_diag_on_pass_abort(void) {
    memset(&g_mali_diag.cur, 0, sizeof g_mali_diag.cur);
    g_mali_diag.in_pass = false;
}

static inline void mali_diag_on_pass_end(uint32_t wb_batch_n) {
    if (!g_mali_diag.in_pass) {
        memset(&g_mali_diag.cur, 0, sizeof g_mali_diag.cur);
        return;
    }
    MaliDiagPass *p = &g_mali_diag.cur;
    if (g_mali_diag.pass_count < MALI_DIAG_MAX_PASSES)
        g_mali_diag.passes[g_mali_diag.pass_count] = *p;
    g_mali_diag.pass_count++;

    if (p->draws == 0) g_mali_diag.empty_passes++;
    else if (p->ncolor >= 2) g_mali_diag.mrt_passes++;
    else if (p->ncolor == 1) g_mali_diag.single_rt_passes++;
    else if (p->has_depth || p->has_stencil) g_mali_diag.depth_only_passes++;

    if (p->has_depth || p->has_stencil) {
        g_mali_diag.depth_passes++;
        if (p->killed) g_mali_diag.depth_passes_killed++;
        if (p->first_kill == MALI_DIAG_KILL_NOOP_BLEND_ZS) g_mali_diag.depth_passes_first_noop++;
        g_mali_diag.draws_before_kill_tot += p->draws_before_kill;
        g_mali_diag.draws_after_kill_tot += p->draws_after_kill;
        g_mali_diag.draws_recovered_noop_tot += p->draws_recovered_noop;
    }

    if (p->had_entry_barrier) {
        if (p->draws == 0) {
            g_mali_diag.entry_empty_pass++;
        } else if (p->entry_dirty_src & MALI_DIAG_DIRTY_COMPUTE) {
            g_mali_diag.entry_post_compute++;
        } else if (p->entry_dirty_src & (MALI_DIAG_DIRTY_WB | MALI_DIAG_DIRTY_OTHER)) {
            g_mali_diag.entry_post_wb_or_other++;
        } else if (p->vs_tex_draws > 0 || p->vs_gmem_draws > 0) {
            g_mali_diag.entry_rt_with_vs_read++;
        } else {
            g_mali_diag.entry_rt_only_no_vs_read++;
        }
    }

    if (p->ncolor > 0) g_mali_diag.dirty_src |= MALI_DIAG_DIRTY_RT_COLOR;
    if (p->has_depth || p->has_stencil) g_mali_diag.dirty_src |= MALI_DIAG_DIRTY_RT_DEPTH;
    if (wb_batch_n > 1) g_mali_diag.bar_wb_multi_batches++;
    if (wb_batch_n > g_mali_diag.bar_wb_max_batch) g_mali_diag.bar_wb_max_batch = wb_batch_n;
    g_mali_diag.in_pass = false;
    memset(&g_mali_diag.cur, 0, sizeof g_mali_diag.cur);
}

static inline void mali_diag_on_wb_queue_finish(void) {
    g_mali_diag.bar_wb_host++;
    g_mali_diag.dirty_src |= MALI_DIAG_DIRTY_WB;
}

static inline void mali_diag_on_wb_read_only(void) {
    g_mali_diag.dirty_src |= MALI_DIAG_DIRTY_WB;
}

static inline void mali_diag_on_wb_host_coalesced(void) {
    g_mali_diag.bar_wb_host++;
}

static inline void mali_diag_on_roaa_pass(uint8_t roaa_mode) {
    if (roaa_mode == 1u) g_mali_diag.roaa_mode1_passes++;
    else if (roaa_mode == 2u) g_mali_diag.roaa_mode2_passes++;
}

static inline void mali_diag_on_roaa_subpass(void) {
    g_mali_diag.roaa_subpass_switches++;
}

static inline void mali_diag_on_roaa_draw(void) {
    g_mali_diag.roaa_draws++;
}

static inline void mali_diag_on_compute(bool chained, bool stores_mem) {
    if (chained) g_mali_diag.bar_cs_chained++;
    if (stores_mem) g_mali_diag.dirty_src |= MALI_DIAG_DIRTY_COMPUTE;
}

static inline void mali_diag_on_feedback_break(bool inplace, bool is_vs, uint32_t w, uint32_t h,
                                               uint32_t fmt, uint32_t att_bit, uint64_t fs_hash) {
    if (inplace) g_mali_diag.inplace_breaks++;
    else if (att_bit >= (1u << 8)) g_mali_diag.fbcopy_depth++;
    else g_mali_diag.fbcopy_color++;

    g_mali_diag.pending_fb_break_flags |= 1u;
    if (!inplace) g_mali_diag.dirty_src |= MALI_DIAG_DIRTY_OTHER;
    if (g_mali_diag.fb_breaks_n < MALI_DIAG_MAX_BREAKS) {
        MaliDiagBreak *b = &g_mali_diag.fb_breaks[g_mali_diag.fb_breaks_n++];
        b->pass_idx = g_mali_diag.in_pass ? g_mali_diag.cur.pass_idx : g_mali_diag.pass_count;
        b->inplace = inplace;
        b->is_vs = is_vs;
        b->w = w;
        b->h = h;
        b->fmt = fmt;
        b->att_bit = att_bit;
        b->prior_draws = g_mali_diag.in_pass ? g_mali_diag.cur.draws : 0;
        b->prior_non_selfread_draws = g_mali_diag.in_pass ? g_mali_diag.cur.draws_no_fb : 0;
        b->fs_hash = fs_hash;
    }
}

static inline void mali_diag_on_draw(uint32_t ncolor, const bool rt_present[8], uint32_t channel_mask,
                                     uint8_t blend_en_mask, const uint8_t blend_raw[8][8],
                                     bool zs_write, bool uses_discard, bool a2c, bool writes_depth,
                                     bool vs_reads_tex, bool vs_uses_gmem, uint64_t fs_hash) {
    MaliDiagPass *p = &g_mali_diag.cur;
    p->draws++;
    g_mali_diag.total_draws++;
    if (g_mali_diag.pending_fb_break_flags & 1u) p->draws_with_fb++;
    else p->draws_no_fb++;
    g_mali_diag.pending_fb_break_flags = 0;

    if (vs_reads_tex) p->vs_tex_draws++;
    if (vs_uses_gmem) p->vs_gmem_draws++;

    if (!(p->has_depth || p->has_stencil)) return;

    uint32_t wm_sig = 0;
    bool has_blend_any = false, has_real_blend = false;
    for (uint32_t i = 0; i < ncolor && i < 8; i++) {
        if (!rt_present[i]) continue;
        uint8_t wm = (uint8_t)((channel_mask >> (i * 4)) & 0xFu);
        wm_sig |= (uint32_t)wm << (i * 4);
        if ((blend_en_mask >> i) & 1u) {
            has_blend_any = true;
            if (!vk_blend_is_noop_diag(wm, true, blend_raw[i])) has_real_blend = true;
        }
    }
    bool has_noop_only = has_blend_any && !has_real_blend;

    bool mrt_mask_kill = false;
    if (ncolor >= 2 && zs_write) {
        if (!p->have_first_wm) {
            p->have_first_wm = true;
            p->first_wm_sig = wm_sig;
        } else if (wm_sig != p->first_wm_sig) {
            mrt_mask_kill = true;
        }
    }

    MaliDiagKillReason kill = MALI_DIAG_KILL_NONE;
    MaliDiagKillReason sim_kill = MALI_DIAG_KILL_NONE;
    if (zs_write) {
        if (has_real_blend) {
            p->real_blend_zs_draws++;
            g_mali_diag.real_blend_zs_draws_tot++;
            kill = MALI_DIAG_KILL_REAL_BLEND_ZS;
            sim_kill = MALI_DIAG_KILL_REAL_BLEND_ZS;
        } else if (uses_discard) {
            p->discard_zs_draws++;
            g_mali_diag.discard_zs_draws_tot++;
            kill = MALI_DIAG_KILL_DISCARD_ZS;
            sim_kill = MALI_DIAG_KILL_DISCARD_ZS;
        } else if (a2c) {
            p->a2c_zs_draws++;
            g_mali_diag.a2c_zs_draws_tot++;
            kill = MALI_DIAG_KILL_A2C_ZS;
            sim_kill = MALI_DIAG_KILL_A2C_ZS;
        } else if (writes_depth) {
            p->depth_out_zs_draws++;
            g_mali_diag.depth_out_zs_draws_tot++;
            kill = MALI_DIAG_KILL_DEPTH_OUT_ZS;
            sim_kill = MALI_DIAG_KILL_DEPTH_OUT_ZS;
        } else if (has_noop_only) {
            p->noop_blend_zs_draws++;
            g_mali_diag.noop_blend_zs_draws_tot++;
            kill = MALI_DIAG_KILL_NOOP_BLEND_ZS;
            mali_diag_record_noop_fs(fs_hash, !p->killed);
        } else if (mrt_mask_kill) {
            p->mrt_mask_zs_draws++;
            g_mali_diag.mrt_mask_zs_draws_tot++;
            kill = MALI_DIAG_KILL_MRT_MASK_ZS;
            sim_kill = MALI_DIAG_KILL_MRT_MASK_ZS;
        }
    }

    if (!p->killed && kill != MALI_DIAG_KILL_NONE) {
        p->killed = true;
        p->first_kill = kill;
    }
    if (p->killed) p->draws_after_kill++;
    else p->draws_before_kill++;

    if (!p->sim_killed && sim_kill != MALI_DIAG_KILL_NONE) {
        p->sim_killed = true;
        p->sim_first_kill = sim_kill;
    }
    if (p->first_kill == MALI_DIAG_KILL_NOOP_BLEND_ZS && !p->sim_killed)
        p->draws_recovered_noop++;
}

static inline void mali_diag_on_exec_reset(void) {
    memset(&g_mali_diag.cur, 0, sizeof g_mali_diag.cur);
    g_mali_diag.in_pass = false;
    g_mali_diag.dirty_src = MALI_DIAG_DIRTY_NONE;
    g_mali_diag.pending_fb_break_flags = 0;
}

#endif  // MALI_DIAG_IMPLEMENTATION
