# Stage S10 Report: Unified Mali + Stage B1 + Portable S9 Rebase onto `v0.9.2-beta` (`SM-X730`)

- **Date:** `2026-12-25`
- **Worktree / Branch:** `.mali/worktrees/s10-rebase-092` (`feat/mali-s10-rebase-092`, atop `upstream/main` `v0.9.2-beta` `39d3132`)
- **Rollbacks Preserved Untouched:** `.mali/worktrees/s7-ultra-eco` (`4ae58b6`), `.mali/worktrees/s8-benchmark-v3` (`d123299`), `.mali/worktrees/s9-oppo-x9pro` (`ebbd7d7`), and all `.mali/worktrees/pr-*`.
- **Commits (`4` modular commits, `130` files, `workspace_check.py pr --base v0.9.2-beta --allow-protected PASS`):**
  1. `c1f6a37` — `feat(build,platform,runtime): rebase ARMv9.2/9.3 ThinLTO+PGO, Dimensity/ColorOS affinity, kernel/cmdbuf/audio, 40fps physics, and unrooted scratch janitor onto v0.9.2-beta`
  2. `032ba7f` — `feat(vk,mali): rebase unified Mali/HDR10/ROAA/AFBC/40FPS Vulkan stack onto v0.9.2-beta`
  3. `975a1b4` — `feat(bench,ui): rebase Stage B1 benchmark harness, HDR/EdgeAA/5.1 settings, and 11 locales onto v0.9.2-beta`
  4. `e0af83e` — `test: rebase unit tests, add Safeguard 1/2 tests, and verify 52 Bionic regressions on SM-X730`
- **Target Hardware:** Samsung Galaxy Tab S11 (`SM-X730`), Dimensity 9400+, ARM Mali-G925-Immortalis MC12 (`v1.r49p1-03bet0.f8a98b506b89b21c80a508d70abfcb3f`), Android 16 (API 36), `2560x1600 @ 120.00 Hz` AMOLED — **100% unrooted (`0` `su`, `0` `run-as`)**.
- **Deployed Daily-Driver Binary:** `.mali/apk/s10-rebase-092/BOTWRecompAndroid-s10-092-tabs11.apk` (`99,465,627` bytes, `SHA-256: 38e5ec76f9264f1a4af40bf59a002e03cd1adf5eaffe90b29c07ed15f22b324b`, `apksigner` cert `60fa2a5f462fd95d30b37dde54d769de8986d7c8377e13c3ea5773088f20527a`, matching `s8-b1` in-place).
- **Pre-Flight Unrooted Backup:** `.mali/user-backup/2026-12-25/tabs11/` (`base.apk` `40c5a2e85a3a...`, `botwrecompandroid.ini` `0896f4a95213...`, `game_version.txt` `7ef97be1c7cb...`, `dumpsys_package.txt`, `preflight.sha256`).

---

## 1. Gate A — Rebase Summary, `IPA + VSTRIM` Decision & 5 Safeguards

- **Upstream `v0.7.1-beta..v0.9.2-beta` Integration:** Adopted Savage Wind high-FPS game-logic sites (deduplicated against our 9 non-overlapping `phys190_*` continuous-dt sites in `runtime/native.c` and `tools/patches.py`), TOTK backports, Mali stall-free texture slots, `0.8.2` Mali milky-water fix, `1% low` overlay, toggleable effects/scaling filters, `S2NFG`/`S2NSR`, `ubo_marks.h`, `#607`/`#731`/`#831` pre-pass global-memory slot merge & write-back snapshot fixes, and `bc_eac` transcoding.
- **`MW_PERF_IPA + MW_PERF_VSTRIM` Kept Enabled by Default on Mali:** Verified `[vk] shaders: translator switches 6 (NMINMAX 0, IPA 1, VSTRIM 1)` live on Tab S11. Bumped `.smeta` schema cleanly to `MW_META_VERSION = 6u` (`ShaderKey` 112 B, `MwMetaHdr` 168 B, legacy v5 rejected cleanly) and verified clean composition with `EXT ROAA` (`r49p1`) and `#706` `emulate_linear_inputs` (`r54p1` path; `VSTRIM` trims only unused `out` decls and skips standalone `.smeta` while preserving `cache/spirv` + `VkPipelineCache`).
- **Safeguard 1 (`O(1)` WT Dirty-Gen vs `#731`/`#831` Slot-Merge Invalidation):** Added `runtime/nvn/vulkan/gres_wt_policy.h` (`gres_wt_invalidate_slot`), force-invalidating WT generation state on resident slot creation/merges/widening so widened windows never skip upload on inventory/arrow transitions. Verified in `tools/test_gres_wt_policy.c` and live (`[gres-wt] (reboot): skips=0 page_skips=6184185 scans=79389 races=0 stale=0`, zero `#831` crashes across repeated learned-window merges).
- **Safeguard 2 (`vk_present_rotate` 64 B Push-Constants & Upright Screenshots):** Unified VS|FS 64-byte push-constant contract (`VK_PRESENT_PC_BYTES = 64u`) via `vk_present_fill_pc` / `vk_present_rotate_fill_pc` (`hdr_tonemap.h`) with `f0.x = 0, f0.y = 0` passthrough on `vk_present_rotate` (zero double HDR tonemap). Verified in `tools/test_hdr_tonemap.c` Section 11 and confirmed upright `2560x1600` `sRGB` PNG readbacks pre-rotation.
- **Safeguard 3 (Cold-Only Unrooted `_bench_*` Janitor):** Added `cleanBenchScratchDirs()` in `BOTWRecompAndroidActivity.java` (`--ez bench_clean true` / `LARECOMP_BENCHMARK_CLEAN=1`), strictly canonical-scoped to direct `_bench_*` children under external `files/`. Verified live in Gate C: `[bench-clean] removed 4 _bench_* root(s), 107 total entries (43054156 bytes)` with zero `_bench_*` left behind (`0` `su`, `0` `run-as`).
- **Safeguard 4 (Game-Code Boot Check Before Headless IRPGO):** Verified normal startup + `native_code = 1` live boot (`[native] main: 94 svc, 55 fixes`) with all Savage Wind + `phys190_*` + `yaz0` hooks active and zero `botwgame.so` mismatch.
- **Safeguard 5 (Unified `s9-oppo-x9pro` Portability Preserved in Source):** Preserved `-DLARECOMP_DIMENSITY9500_SILICON` (`armv9.3-a+nomops+nomemtag`), `4+3+1` big-cluster auto-affinity for both 40 and 60 FPS, `ProXDR` + `One UI` Auto Paper White, `mV` battery voltage guard, and phone Stereo / tablet 5.1 default in source while building Tab S11 with `-DLARECOMP_TABS11_SILICON=ON` (`ARMv9.2-A`).
- **Gate A Unit Verification:**
  - **Host Python (`tools/test_*.py` via NDK 30):** **`11/11` PASS** (`test_command_snapshot.py`, `test_descriptor_plan.py`, `test_gpu_timing_trace.py`, `test_pipeline_cache_save.py`, `test_shader_cache.py`, `test_shader_constants.py`, `test_soft_linear.py` `30+3+203`, `test_vulkan_compat.py`, `test_vulkan_startup.py`, `test_workspace160_guard.py`, `test_benchmark_present_stages.py`).
  - **Device Bionic Native Tests (`SM-X730`, unrooted):** **`52/52` PASS** (`51/51` via `tools/test_android_runtime.ps1` + `test_pipeline_prewarm.c`), including `test_gres_wt_policy`, `test_hdr_tonemap`, `test_shader_meta_cache`, `test_shader_linear_varying`, `test_rt_load_upload` (`0` Vulkan hazards), `test_bc_eac` (`43/43`), `test_mali_cpu_affinity`, `test_mali_40fps_pacer`, `test_edge_aa`, `test_physics_190`, `test_benchmark_core`, and `test_benchmark_trace`.

---

## 2. Gate B — Fresh 7-Scene `IRPGO` & Strict `ThinLTO + PGO` Build

- **Instrumented APK:** Built with `-PlarecompTabS11Silicon=true -PlarecompPgoGenerate=true` (`1m 18s`, `.mali/apk/s10-rebase-092/BOTWRecompAndroid-s10-092-pgogen-tabs11.apk`, `SHA-256: ef175e168097...`), installed in-place (`adb install -r`, same cert `60fa2a5f...`).
- **7-Scene Continuous Unrooted IRPGO Run (`pgo_run/`):** Ran `plateau`, `kakariko-day`, `zora-plaza`, `hateno-dye-interior`, `riverside-stable-night`, `akkala-foliage`, `korok-plaza` (`7m 26s`, `status = "done"`), capturing `8` non-empty `.profraw` traces (`7` steady-state windows + `reload_kakariko-day`, `~1.12 MB` each) inside `_bench_s10_pgo_scenes.txt.out/` while naturally prewarming `IPA + VSTRIM` shader pairs into live cache (`spirv_files -> 7,359`, `spirv_smeta_files -> 30,123`, `vk_pipelines -> 55.4 MB`).
- **Merged Profile (`.mali/silicon-9400p/s10_rebase_092/tabs11_s10.profdata`):** **`1,528,216` bytes**, **`5,747` functions**, **`80,044` blocks**, **`24,666,854,737` total block counts**. Top hot functions: `mix_into`, `draw_`, `is_attachment_entry`, `texture_retire`, `gres_lookup`, `yaz0_stream_decomp_fast`, `update_draw_snapshots_ex`, `shader_texture_handle`, `rt_jobq_pass`, `kernel_hle_leave`.
- **Strict Release APK (`.mali/apk/s10-rebase-092/BOTWRecompAndroid-s10-092-tabs11.apk`):** Built with `-PlarecompTabS11Silicon=true -PlarecompPgoUse=...` (`35s`), **`0` `profile-instr` warnings**, `99,465,627` bytes, `SHA-256: 38e5ec76f926...`, `apksigner` cert `60fa2a5f...` verified.

---

## 3. Gate C — Unrooted A/B Verification (`s8-b1` `v0.7.1` vs `s10` `v0.9.2`), Water Parity & Clean Deploy

Launched with identical Stage B1 parameters (`warmup_s=25, calm_s=15, warmup_max_s=90, window_s=30, dvfs_stable_s=10, dvfs_stable_pct=3.0, screenshot=1, LARECOMP_TARGET_FPS=40`), `75%` (`1920x1200 -> 2560x1600`, `SGSR1` sharpness `115`, `no_game_fxaa=1`, `sgsr_edge_aa=1`, `shadow_scale=2`, `aniso_override=4`, `lod_bias_ultra=1`, `HDR10`, `5.1`, `native_code=1`), warm caches (`spirv_files=7660`, `spirv_smeta_files=30123`, `vk_pipelines=60.39 MB`, `spirv_hits_before_window=1026`, `misses=1`), `env_diag.contaminated=false`.

| Metric (`SM-X730` Unrooted Stock DVFS, `cap40`, `120 Hz`) | `s8-b1` (`v0.7.1`) `kakariko-day` | `s10` (`v0.9.2`) `kakariko-day` | `s10` (`v0.9.2`) `zora-plaza` |
|---|---:|---:|---:|
| Thermal start -> end (`HAL` / `report`) | `TS=0`, `batt 26.9 °C` | `TS=1`, `batt 27.7 °C` (`pre HAL SKIN 33.1 °C`) | `TS=1 -> 2` (`post HAL SKIN 41.3 °C`, `AP 45.1 °C`) |
| **Effective FPS** | `39.75` | `39.19` | **`40.00`** |
| **1% Low / 0.1% Low FPS** | `33.27 / 30.19` | **`35.73 (+2.46) / 35.03 (+4.84)`** | **`38.49 / 38.14`** |
| `game_period_ms` (`p50 / p95 / p99`) | `25.012 / 26.221 / 27.533` | `25.237 / 26.848 / 27.551` | **`25.000 / 25.435 / 25.840`** (`0` over budget) |
| `gpu_ms` (`p50 / p95 / p99`) | `24.689 / 25.755 / 26.291` | `25.100 / 26.234 / 26.779` | `23.953 / 25.412 / 27.752` |
| `render_thread_ms` (`p50 / p95 / p99`) | `23.309 / 24.821 / 25.825` | `23.766 / 25.390 / 26.286` | **`17.164 / 19.566 / 20.992`** |
| `window_cpu_pct` | `28.6%` | **`26.2% (-2.4 pp)`** | **`24.5%`** |
| Display feedback coverage / `<=3V` | `100.00%` / `96.31%` | `100.00%` / `88.77%` | `100.00%` / `82.65%` (`208` `2V` + `208` `4V` = `3.00V`) |
| `skipped_draws` / `shader_compiles` / `over_50ms` | `0 / 0 / 0` | **`0 / 0 / 0`** | **`0 / 0 / 0`** |

- **Runtime Path Verification (`ab_out/bench.log`):** Confirmed `[synclag] on at frame 810 (settle 300)`, `[vk] shaders: translator switches 6 (NMINMAX 0, IPA 1, VSTRIM 1)`, `[post] scene 1920x1200 -> 2560x1600 (sgsr1, skip game FXAA, edge_aa=on, pre-HUD AA=off)`, `EXT ROAA` active (`roaa ~16,480`, `m1 160`, `rps 6/2/0`, `bar narrow ~8,420 elided ~1,850`), `[gres-wt] (reboot): skips=0 page_skips=6184185 scans=79389 races=0 stale=0`, `0` crashes/`FATAL`.
- **Visual & `0.8.2` Water Parity Inspection (`ab_out/{kakariko-day,zora-plaza}_r0.png`):**
  - `kakariko-day_r0.png` (`2560x1600`, `RGBA`, `meanRGB=(127.9, 139.8, 105.2)`, `100.0%` nonblack, `[hdr-shot] fmt=64 cs=1000104008 peak=998.9 p99=168 mean=60.7`): upright landscape `sRGB`, crisp shadows/foliage/Edge AA, clean HDR10 -> sRGB tone mapping (zero double tonemap, zero pre-rotation bug).
  - `zora-plaza_r0.png` (`2560x1600`, `RGBA`, `meanRGB=(88.2, 134.4, 128.4)`, `100.0%` nonblack): upright landscape `sRGB`, transparent reflective Zora pools/fountain/rain with **zero milky-water artifacts** (`0.8.2` Mali water fix verified).
- **Daily-Driver Launch & Storage Integrity (`daily_driver_launch.log`):**
  - Clean icon-tap launch (`0` env vars) confirmed `0.9.2-beta (versionCode 71)`, `EXT ROAA`, `Mali RP merge/store/narrow barriers`, `AFBC`, `HDR10` + `Auto Paper White -> 157 nits (brightness=23%, snap=1)`, `vk_pipelines 59,095 KB`, `Frame rate 40 / 45 (120 Hz)`, `display vsync 8.333 ms`, `4+3+1` topology, `0` errors; `am force-stop` left `pidof` empty.
  - Safeguard 3 janitor removed all `4` `_bench_*` roots (`107` entries, `43.05 MB`); `/data/local/tmp/botwrecompandroid-tests` deleted; root `botwrecompandroid.ini` and `game_version.txt` SHA-256 matched `2026-12-25` pre-flight backup (`0` diffs); pulled `settings.ini` confirmed all user settings (`75%`, `sgsr1`, `hdr10`, `shadow_scale=2`, `sgsr_edge_aa=1`, `aniso_override=4`, `lod_bias_ultra=1`, `audio_channels=5.1`, `language=ru`, `native_code=1`, `coop_name=Propinbo`, `mods_off=HDTextures`) intact alongside `7,660` `.spv` + `30,123` `.smeta` + `59.1 MB` `vk_pipelines`.
