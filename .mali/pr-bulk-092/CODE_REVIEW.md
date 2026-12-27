# Pre-PR Multi-Agent Adversarial Code Review (`pr-bulk-092`)

**Upstream Base:** `mamcjr/BOTWRecompAndroid` `main` (`285c09c86c2578a9ec83213c55c3f0e42599a67b`, 4 commits ahead of `v0.9.2-beta` `39d3132`, containing `#847` and `#848`)

**Reviewed Branches (Post-Fix SHAs):**
1. `feat/bulk-1-shaders-packs-mali-rp` (`1ea8015`, 53 files) — Supersedes `#586`, `#741` (core)
2. `feat/bulk-2-astc-pack-wt-texhash-hotpaths` (`d1477c1`, 33 files) — Supersedes `#741` (`vk_bc_decode_copy`)
3. `feat/bulk-3-pacing-physics-adpf-affinity` (`e1e6dbb`, 35 files) — Supersedes `#743`
4. `feat/bulk-4-hdr10-visuals-edgeaa-audio51` (`6f29881`, 39 files) — Supersedes `#742`
5. `feat/bulk-5-benchmark-b1-hardening` (`47084a9`, 15 files)

**Canonical 5-Way Union Tree SHA (10/10 pairwise + 4/4 full sequential permutations = 0 conflicts):**
`dccf6d4be11cefdea255cc5d303aff69dfa0ce67`

---

## Independent Verifier Lenses Executed

Three parallel read-only `independent-verifier` subagents audited `<base>...HEAD` across all 5 branches:
- **Lens 1 (`c615731a-9e8c-453e-a41d-d9e12f39392e`):** Concurrency, Atomics, Lifetimes, Deadlocks & Signal/Crash Safety
- **Lens 2 (`b4a9fd1b-d3c0-4ede-88bf-424d627d1abf`):** Vulkan Spec Compliance, Cache ABIs & Cross-GPU Safety Matrix
- **Lens 3 (`a858ac0c-8322-4d5b-bb58-1d21266a3e9c`):** Upstream Hygiene, Excluded-Item Audit, Cross-PR Interface Parity & 11-Locale i18n

---

## Findings & Resolutions

### CRITICAL (All 10 Resolved)

| # | Lens | Branch | File & Issue | Resolution |
|---|---|---|---|---|
| C1 | L1 | PR 1 | `romfs_precompile.c`: addition-based bounds checks (`vo_rel + 0x40 > size - b`, `v_code_rel + v_code_sz > size - b`) could wrap on malformed `BNSH` offsets | Rewrote all `romfs_scan_bnsh()` range checks using overflow-safe subtraction (`rel > rem || len > rem - rel`) |
| C2 | L2 | PR 1 | `exec.c:8577, 8682`: `gmem_buf` omitted `VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT` despite `vkCmdDispatchIndirect(cb, gmem_buf, ...)` (`VUID-vkCmdDispatchIndirect-buffer-02709`) | Added `VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT` to both `gmem_buf` creation paths |
| C3 | L1 | PR 2 | `textures.c:745`: `vk_collect_dead()` did not destroy deferred `VkBuffer` entries (`dead[i].buf`), leaking grown `bc4_buf` allocations | Added `else if (dead[i].buf) vmaDestroyBuffer(g_vk.vma, dead[i].buf, dead[i].mem);` |
| C4 | L1 | PR 2 | `textures.c:1592`: `tex_check_forget()` waited on `tcheck_idle` without setting `tcheck_cancel_target`, preventing early abort of in-flight chunked hashes | Published `tcheck_cancel_target` with `__ATOMIC_RELEASE` before `pthread_cond_wait` and cleared on exit |
| C5 | L1 | PR 2 | `platform/android.c`: `wt_bump_dirty_gen()` ran *after* `mprotect(PROT_READ \| PROT_WRITE)` with `memory_order_relaxed`, creating a window where concurrent readers saw stale generation | Switched `wt_bump_dirty_gen()` to `memory_order_release` and invoked it *before* `mprotect()` in `wt_fault()` and `plat_write_prepare()` |
| C6 | L2 | PR 2 | `textures.c:2388, 2607`: `bc_shadow_create()` lacked `VK_IMAGE_USAGE_SAMPLED_BIT` for `usampler2D`, and `bc4_gpu_eligible()` allowed 3D shadows without `VK_EXT_image_2d_view_of_3d` | Added `VK_IMAGE_USAGE_SAMPLED_BIT` (gated on `VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT`) and rejected `VK_IMAGE_VIEW_TYPE_3D` in `bc4_gpu_eligible()` |
| C7 | L1 | PR 4 | `audio.c:1368, 1393`: `aa51_wait_space()` called `audio_51_ring_init()` while AAudio stream was live, racing on SPSC `rpos`/buffer | Removed `audio_51_ring_init()` from `aa51_wait_space()`; stalled frames simply skip writes until consumer drains or stream closes and reopens |
| C8 | L3 | PR 4 | `BOTWRecompAndroidActivity.java`: unqualified `Display` class reference without import (failed standalone compile) | Qualified as `android.view.Display` (avoids import clash with PR 3) |
| C9 | L3 | PR 4 | `BOTWRecompAndroidActivity.java`: referenced PR 5's `a.benchmarkMode` field (failed standalone compile) | Replaced with intent extra check (`a.getIntent().getBooleanExtra("benchmark", false)`) |
| C10 | L2 | PR 5 | `benchmark.c:881`: strong call to PR 1's `vk_pcache_flush_if_grown()` broke standalone link of PR 5 | Guarded with `#ifdef __ELF__` weak probe (matching existing `vk_shader_pack_counts` / `vk_spirv_hits` weak probes) |

### MAJOR (All Actionable Resolved; 1 Explicitly Approved Exception Documented)

| # | Lens | Branch | File & Issue | Resolution |
|---|---|---|---|---|
| M1 | L1 | PR 1 | `pipe_manifest.c`: `dirty` cleared solely on `m->count == n` (missed `mark_compiled` updates) and concurrent `pipe_manifest_save()` could race; `pm->count` read unlocked in `exec.c:2335` | Added `dirty_gen` counter, `save_lock` mutex, `_Atomic bool open_ok`, and locked `pipe_manifest_count()` |
| M2 | L1 | PR 1 | `shader_pack.c`: non-atomic `open_ok`; `vk_shader_pack_flush()` outside `#ifdef __ANDROID__` in `exec.c:10440` | Made `open_ok` `_Atomic bool` with acquire/release and moved `vk_shader_pack_flush()` inside `#ifdef __ANDROID__` |
| M3 | L1 | PR 1 | `romfs_precompile.c`: non-atomic `g_pc.start_ns` read across threads | Made `g_pc.start_ns` `_Atomic uint64_t` |
| M4 | L3 | PR 1 | `pack_crc32c.h`: C11 data race on scalar table `ready` read | Switched `ready` to `_Atomic int` with acquire/release |
| M5 | L2 | PR 1 | `exec.c:13056`: ROAA fallback omitted `st.rt_dirty = true` before `begin_pass_ex(false)` | Added `st.rt_dirty = true;` before `begin_pass_ex(false)` |
| M6 | L1 | PR 2 | `astc_pack.c`: watchdog entered after lock acquisition; segment rollover evicted slots before header write succeeded; non-atomic `open_ok` | Entered `APK_WD_ENTER` before `idx_lock`/`seg_lock`; moved `apk_write_seg_hdr()` before slot eviction; made `open_ok` `_Atomic bool` |
| M7 | L1 | PR 2 | `platform/android.c`: `addr + size` overflow in `plat_write_prepare()` / `plat_wt_range_has_hot()`; unnecessary `wt_hot_ttl` scan when `wt_hot_active == 0` | Added `size > UINT64_MAX - addr` clamp and skipped `wt_hot_ttl` checks when `wt_hot_active == 0` (preserving `wt_state[p] != 1` checks) |
| M8 | L1 | PR 2 | `exec.c:6001`: `k1_cbuf_lookup()` allocated slab bytes even when hash probe found no `empty` slot | Returned `false` early when `!empty` |
| M9 | L2 | PR 2 | `textures.c:2656`: `bc4_gpu_resolve()` pre/post barriers omitted shader-read WAR stages and `ALL_TRANSFER_BIT` | Expanded `pre.srcStageMask` (`VS|FS|CS|ALL_TRANSFER`) and `post.dstStageMask` (`ALL_TRANSFER`) |
| M10 | L2 | PR 3 | `device.c:1270, 2035`: `vk_mali_120hz_pacer_live()` and refresh guard lacked `vk_mali_40fps_pacer_env_on()` gate, leaking onto non-Mali GPUs | Gated both strictly on `vk_mali_40fps_pacer_env_on()` |
| M11 | L1 | PR 4 | `BOTWRecompAndroidActivity.java`: `HdrSdrRatioChangedListener` never unregistered in `onDestroy()` | Stored `hdrRatioListener` field, unregistered in `onDestroy()`, and guarded delayed UI runnables with `isDestroyed() || isFinishing()` |
| M12 | L1 | PR 4 | `audio.c:1507`: `SDL_DestroyAudioStream` called without `g_audio_sdl_lock`; missing `audio_recovery_state_init` on 5.1->stereo fallback | Locked `g_audio_sdl_lock` around destroy and re-initialized `AudioRecovery` after stereo fallback |
| M13 | L2/L3 | PR 4 | `settings.c` / `menu.mm`: default `HDR_PQ10` across all Android GPUs silently disabled LSFG; static `.audio_channels = AUDIO_CH_51` contradicted `d_audio_channels_default()` | Defaulted `hdr_mode` to `HDR_OFF` (opt-in `Auto`/`HDR10 (PQ)`/`scRGB`) and aligned static `.audio_channels` / `AUD_CH_DEF` with `AUDIO_CH_STEREO` (letting `d_audio_channels_default()` enable `5.1` on tablets) |
| M14 | L1 | PR 5 | `benchmark.c:928`: `win_buf.sort_buf` accessed outside `win_buf.lock` for `low1`/`low01` | Added `bench_win_percentiles_ex()` computing `p50/p95/p99` + `low1` + `low01` atomically under `win_buf.lock` |
| M15 | L3 | PR 5 | `docs/BENCHMARK.md:45`: truncated cache field list (`, , and`) | Restored clean prose listing `pipeline_file`, `pipeline_bytes`, and `pipeline_loaded_bytes` |
| M16 | L2/L3 | PR 3 | `tools/patches.py` modified for 9 `1.9.0` physics hooks without bumping `GAMELIB_ID` | **Explicitly Accepted per Owner Decision 3** (matches upstream `#847` precedent; noted transparently in PR 3 description and `workspace_check.py pr --allow-protected` passed) |
| M17 | L2 | PR 1/2 | PanVK exclusion from `textures.c` `rt_list` lives in PR 2 (`!vk_driver_is_panvk()`) rather than PR 1 | **Accepted by Design** (preserves `#789` Xclipse `0x144D` on all 5 branches and keeps `textures.c` `rt_list` single-owner in PR 2 for 0-conflict merging; documented in cross-GPU matrix) |

### MINOR (Resolved Summary)
- **PR 1:** Destroyed `idx_lock`/`write_lock` on early `shader_pack_open()` error paths; set `SHADER_PACK_FLAG_IMPORTED_LOOSE` only when `imp_n > 0`; called `vk_mali_bar_on_full(&g_mali_bar)` in `vk_full_barrier()`; included `vb_compact` & `mali_rp_store_opt` in `PipeManifestEnv.reserved_flags` + checked `hdr.driver_epoch == m->cur_epoch`; serialized desktop `vk_pipeline_cache_save_checked()` under `#ifndef _WIN32`; fixed `_WIN32` spin-wait in `maxwell_init_env()`; removed unused `fp16_*` stubs from `tools/test_rt_load_upload.c`.
- **PR 2:** Cached `LARECOMP_VK_BC4_GPU_DECODE` in `_Atomic int`; guarded `<sys/resource.h>` + added `<stdatomic.h>` in `astc_pack.c`; added `#ifndef __ANDROID__` inline stubs for `plat_wt_*` in `platform.h`.
- **PR 3:** Guarded weak declarations in `bc_parallel.h` with `#if defined(__ANDROID__) && defined(__ELF__)`; refreshed `wrest_mask` on `plat_cpu_affinity_epoch()` changes.
- **PR 4:** Removed dead `wants_120 = false` block in `device.c`; removed empty `#ifdef __ANDROID__/#endif` in `settings.c`; generalized `"bright lecture halls."` -> `"bright rooms."` across `menu.mm` and all 11 `i18n_*.inc` locales.
- **PR 5:** Added `bench_shot_gen` generation guard to `benchmark.c`; destroyed `b->lock` on OOM in `bench_win_init()`; checked `Files.isSymbolicLink()` before `entry.exists()` in `deleteBenchEntrySafe()` to handle dangling `_bench_*` symlinks.

---

## Addendum: Stage S14 Live-Hardware Backport Review (`2026-12-27`)

Backported the 5 upstream-affecting Stage S14 (`09b7e33`) bugfixes discovered live on OPPO Find X9 Pro (`PLG110`, `MT6993`, `Mali-G1-Ultra MC12` `r54p1-707b555`, ColorOS 17) into `#854`, `#855`, and `#856` while preserving strict standalone domain isolation (`0` `#853` `astc_pack` symbols in `#854`, `0` `Mali-G1-Ultra` `WT_FAULT_RUN_KB=256` heuristic leaks):

**Updated Branch SHAs (Post-Review Final):**
- `#854` (`feat/bulk-3-pacing-physics-adpf-affinity`): `8dac006` (atop `e1e6dbb`, 36 files)
- `#855` (`feat/bulk-4-hdr10-visuals-edgeaa-audio51`): `a0f68e9` (atop `6f29881`, 39 files)
- `#856` (`feat/bulk-5-benchmark-b1-hardening`): `68a138a` (atop `47084a9`, 15 files)
- **Canonical 5-Way Union Tree SHA (10/10 pairwise + 4/4 sequential permutations = 0 conflicts):** `9ed241f60f0691f10e1521b158b8ef9c63e96674`

### Independent Verifier Lenses Executed (Addendum Pass)
Three parallel read-only `independent-verifier` subagents audited `285c09c..HEAD` and the S14 backport commits across `#854`, `#855`, and `#856`:
- **Lens 1 (`2a51cf3f-f265-4c14-9c49-07bd1f1074fe`):** Concurrency, Lifetimes, Atomics & JNI/Signal Safety
- **Lens 2 (`abbb1088-ca3d-41dc-9174-92892472a107`):** Vulkan Spec, Pacer/ADPF Math & Cross-GPU Divergence
- **Lens 3 (`2b26bc7d-2df0-4746-b226-63bbbc19a326`):** Domain Isolation, Standalone Build Parity, Test Coverage & Upstream Style

### Findings & Resolutions (Addendum — All CRITICAL, MAJOR & Valid MINOR Resolved)

#### CRITICAL (All 5 Resolved)

| # | Lens | Branch | File & Issue | Resolution |
|---|---|---|---|---|
| A-C1 | L1, L2 | `#854` | `BOTWRecompAndroidActivity.java:602-635`: `setPreferredDisplayHz()` returned non-volatile `res[0]` (`false`) immediately after `a.runOnUiThread(task)`, causing a JMM race and leaving `asked_pref_hz == -1` forever (firing JNI + `WindowManager.setAttributes()` Binder IPC every frame at 40–60 Hz); lacked `isDestroyed()/isFinishing()` and `getWindow()`/`getMode()` null guards | Returned `true` after enqueuing on UI thread (synchronous `res[0]` only on main looper) and added `isDestroyed() \|\| isFinishing()`, `android.view.Window`, and `Display.Mode` null checks |
| A-C2 | L1 | `#854` | `runtime/hle/framepace.c:82-88`: `in_menu()` double-dereferenced `*(uint64_t *)(uintptr_t)UI_SCREENS` without checking holder != 0, risking early-boot `SIGSEGV` once `android_frame_rate()` calls `framepace_target()` | Guarded `uint64_t holder = *(uint64_t *)(uintptr_t)UI_SCREENS; uint64_t mgr = holder ? *(uint64_t *)(uintptr_t)holder : 0;` (matching `framepace_on_title()`) |
| A-C3 | L1, L3 | `#854` | `runtime/platform/android.c:1372`: `plat_cpu_set_auto_affinity()` read non-atomic `g_cpu_aff_env_set` without calling `pthread_once(&g_topo_once, plat_cpu_topo_init)` (C11 data race on Mali `create_device()` path and per-frame `atomic_exchange` RMW) | Added `pthread_once(&g_topo_once, plat_cpu_topo_init);` and relaxed equality short-circuit before `atomic_exchange_explicit` |
| A-C4 | L2, L3 | `#854` | `runtime/nvn/vulkan/device.c:1699` & `runtime/platform.h`: `lock_120_display` was un-gated to Mali and used live `framepace_target() == 60` (regressing Adreno 830 + Turnip `backend_vsync_offset` and thrashing refresh rates on every menu/dialogue), called uncached `plat_max_refresh_hz()` JNI every frame, and triggered `-Wout-of-scope-function` | Declared `float plat_max_refresh_hz(void);` in `runtime/platform.h`, cached `cached_max_hz` across frames (reset on resume), and gated 60-FPS 120 Hz lock strictly to `vk_driver_is_mali() && (fps_mode_now() == 2 \|\| framepace_env_target_fps() == 60)` |
| A-C5 | L2, L3 | `#855` | `runtime/nvn/vulkan/device.c:1153, 1452, 1464`: direct unguarded reference to `vkSetHdrMetadataEXT` outside `#ifdef __ANDROID__` broke non-Android (desktop) linking | Resolved `static PFN_vkSetHdrMetadataEXT pfn_set_hdr_metadata;` via `vkGetDeviceProcAddr(g_vk.dev, "vkSetHdrMetadataEXT")` when `hdr_meta_enabled` and routed all calls through it |

#### MAJOR (All 8 Resolved)

| # | Lens | Branch | File & Issue | Resolution |
|---|---|---|---|---|
| A-M1 | L1, L3 | `#854` | `runtime/nvn/vulkan/bc_parallel.h:409-433`: `mode 1 -> 0` left `vk-bc` workers pinned on little cores (`plat_cpu_role_mask(4) == 0` fell back to reading stale mask) and skipped OS re-pin when `boosted && wrest_mask == fast_mask` | Added weak `plat_cpu_all_cores_mask()` fallback when `role_rest == 0` and changed boosted apply check to `(epoch_changed \|\| p->wrest_mask[i] != p->fast_mask)` |
| A-M2 | L1 | `#854` | `runtime/hle/framepace.c:202-218, 269-275`: non-atomic cross-thread lazy init in `framepace_120_ok()` and `framepace_target()` | Converted cached statics to C11 `_Atomic` with `memory_order_relaxed` |
| A-M3 | L1 | `#854` | `runtime/platform/android.c:1841-1864`: `adpf_work_locked()` re-pinned only on initial `create()`, missing `set_threads()` and session recreation | Added `plat_thread_pin_role(0, PLAT_CPU_ROLE_PRESENT)` + `bump_cpu_affinity_epoch(false, "adpf-session")` after successful `set_threads()` and session recreation |
| A-M4 | L2 | `#854` | `runtime/nvn/vulkan/exec.c:891-897`: steady-state `vk_pace_frame()` ignored `framepace_env_target_fps()`, clobbering `pace_slow` on frame 2 when `LARECOMP_TARGET_FPS` overrode INI `fps_mode` | Checked `int env_fps = framepace_env_target_fps();` in the steady-state fixed-rate branch |
| A-M5 | L2 | `#854` | `runtime/nvn/vulkan/async.c:129-132`: unconditional `frame_block_wait` subtraction altered default Adreno/Turnip ADPF signal | Gated wait-stripping via `LARECOMP_ADPF_STRIP_WAITS` defaulting to `vk_driver_is_mali()` (`0` on Adreno/Turnip, `1` on Mali) and updated comment |
| A-M6 | L3 | `#854` | `runtime/platform/cpu_topo.h:305-322` & `tools/test_mali_cpu_affinity.c`: `plat_cpu_topo_probe_effective_mask()` mutated affinity if `read_self` failed/`saved_self == 0`, wrote redundantly on `write_self` failure, and lacked edge-case tests | Returned early on `!read_self \|\| !saved_self`, restored only when `wrote && saved_self != probed`, tightened `plat_cpu_topo_parse_cpulist()`, and added edge-case unit tests (`>=64` CPUs, malformed cpulists, callback failures) |
| A-M7 | L3 | `#854` | `runtime/hle/framepace.c:198` & `runtime/nvn/vulkan/async.c:175,213,234`: unguarded `g_settings.fps_mode` broke `-U__ANDROID__` syntax; 3 unguarded `bench_clock()` calls caused `-Wunused-variable` in standalone `#854` | Guarded `framepace.c:198` with `#ifdef __ANDROID__` and moved all 3 `uint64_t bt = bench_clock();` inside `#ifdef BP_ASYNC_*_NS` |
| A-M8 | L1 | `#855` | `BOTWRecompAndroidActivity.java:1364-1376`: cross-thread unsynchronized access to `hdrRatioListenerRegistered`/`hdrRatioListener` from `refreshHdrCapabilities()` on render thread | Kept `pushHdrDisplayInfo(d)` synchronous and routed `ensureHdrRatioListener()` onto the UI thread (`Looper.getMainLooper()` / `runOnUiThread`) with `isDestroyed() \|\| isFinishing()` guard |
| A-M9 | L1, L2 | `#856` | `runtime/platform/android.c:1155`: `plat_device_stats()` unconditionally called `plat_proc_anon_huge_mb()` (`/proc/self/smaps_rollup` `mmap_lock` walk), defeating `read_power()` vs `read_power_full()` on battery runs | Set `out->anon_huge_mb = 0;` in `plat_device_stats()` so `/proc/self/smaps_rollup` is only read in `read_power_full()` at window boundaries; added `!win_power.usb_confounded` guard in `benchmark.c` |

#### MINOR (Resolved Summary)
- **`#854`:** Added `vk_async_is_render_thread()` guard to `vk_async_note_present_sleep_ns()`; switched `gpu_busy_total += ns` to `atomic_fetch_add_explicit(..., memory_order_relaxed)`; called `android_update_auto_affinity()` on the `LARECOMP_VK_NO_PIPELINE_CACHE` early return; used configured mode (`fm == 4 \|\| fm == 2 \|\| env_fps == 40 \|\| env_fps == 60`) in `android_update_auto_affinity()` so Auto mode does not thrash affinity on menus; removed dead `sc_for_120hz_fifo` (`g_sc_fifo120 = want_fifo120()`); removed duplicate `plat_adpf_on_resume()` in `vk_android_on_resume()`; checked `if (!env)` before `SDL_GetAndroidActivity()` in `plat_set_preferred_display_hz()`; deduplicated `android_read_self_cpu_mask`/`android_write_self_cpu_mask`; moved `plat_thermal_status()` inside `#ifdef __ANDROID__`; replaced non-ASCII `±` with `+/-` in `mali_frame_pacer.h`.
- **`#855`:** Removed leftover `#ifdef __ANDROID__` + dangling `if (replace_fxaa && rt_b)` before `vk_end_pass()` in `exec.c` (eliminated trailing whitespace and prevented skipping `vk_end_pass()` on Android upscaling without FXAA bypass); removed unused `s_resume_fr_gen` in `device.c`; set `g_vk.ext_swapchain_colorspace` only when appended/present; null-checked `GetObjectClass` in `plat_hdr_probe_now()`/`plat_set_window_hdr()`.
- **`#856`:** Locked `bench_trace_set_target_fps()` with `lock`; removed dead `#ifndef LARECOMP_BUILD_TYPE` block in `benchmark.c`.
