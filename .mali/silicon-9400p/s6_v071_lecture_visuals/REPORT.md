# Stage S6 Report: `v0.7.1-beta` Rebase, Zero-Res Visual Pack, Lecture Auto-Suspend & `ThinLTO+PGO` Deploy (`SM-X730`)

- **Branch / Worktree:** `feat/mali-s6-v071-lecture-visuals` (`.mali/worktrees/s6-v071-lecture-visuals`)
- **Commits:**
  - Gate A: `8cffe04` — Rebase onto `upstream/main` `ddd35ec` (`v0.7.1-beta`) + Wave 1A correctness fixes (`5d03c0a`, `6e6de65`, `add33e9`, `3bf5151`, `dba3c2c`) + Stage H `tools/patches.py` `1.9.0` parity
  - Gate B: `a998f33` — Zero-resolution-change Visual Pack + opt-in clean `RelaxedPrecision` `FP16` fragment `.fp16.spv` sidecars + `shadow_scale`/`ssao_res` toggles
  - Gate C: `0affee2` — Repeatable `X925_SOLO` background/foreground affinity recovery (`runtime/platform/cpu_topo.h`, `runtime/platform/android.c`, `tools/test_mali_cpu_affinity.c`)
- **Target Hardware:** Samsung Galaxy Tab S11 (`SM-X730`), Dimensity 9400+, ARM Mali-G925-Immortalis MC12 (`v1.r49p1-03bet0`), Android 16 (API 36), `2560x1600 @ 120.00 Hz` AMOLED
- **Deployed Binary:** `.mali/apk/s6-v071-lecture-visuals/BOTWRecompAndroid-s6-tabs11-master.apk` (`99,190,499` bytes, `SHA-256: 290AB34E3D1DC8EE6500CBDEDCF29412D7F32BE08220B5EE682BEE7960559BCF`)

---

## 1. Architecture & Changes

### 1.1 Gate A (`8cffe04`): `v0.7.1-beta` + Wave 1A + Stage H `1.9.0` Parity
- Rebased Stage S5 (`HDR10 PQ`, `PQ-SGSR1`, `SFU pow()` elimination, `5.1` AAudio, `16:10` fullscreen) cleanly onto `upstream/main` `ddd35ec` (`v0.7.1-beta`) with all Wave 1A correctness hardening and Stage H `tools/patches.py` (`rt_effect_dt_190`).
- Verified `40.00 Hz` physics and effect `dt` parity (`runtime/nvn/vulkan/device.c` `between_for(120.0f) == 40`, `framepace_period_ns() == 25,000,000 ns`, `rt_vfr_update` `ratio = 0.750`, `interval = 1`).

### 1.2 Gate B (`a998f33`): Visual Pack & Opt-In `.fp16.spv` Sidecars
- **SSAO Blur Half-Pixel Fix (`exec.c`):** Added `ssao_blur_fix` + `ssao_blur_patch` (`800x450 -> 960x600`, vertex step `0.00125 0.00222222 -> 0.00104167 0.00166667`, rollback env `LARECOMP_NO_SSAO_BLUR_FIX`).
- **World-3D Negative `Mip LOD Bias` + Shared `SAMPLER` Safety (`sampler_cache.h`, `textures.c`, `exec.c`):** Reclaimed `pad` -> `lod_bias_mode` (keeping `sizeof(SamplerCacheKey) == 68`), gated `AF` override on `d->lod_max > 1.0f`, restricted `-0.585` `mipLodBias` and `AF` to verified world-3D textures (`levelCount > 1`, 2D/2D-array, non-RT, non-depth, non-int, non-`NEAREST`) via `vk_sampler_for_tex` (`vk_sampler_shared_world3d_ok`), leaving 2D UI, shadow maps, and LUTs untouched.
- **PQ `ST.2084` Debanding (`hdr_tonemap.h` shaders):** Added subtle IGN/TPDF dithering prior to 10-bit `PQ` quantization without lifting the `Gamma 2.2` OLED black floor.
- **Opt-In Shadow/SSAO Scaling & Clean `FP16` Fragment Optimizer (`mali_shader_opt.h`, `spirv_mali_fp16.h`, `device.c`, `menu.mm`, 11 `i18n_*.inc`):** Stripped Phase 1 `IPA.MUL`/`discard` rewrites cleanly, keeping conservative `RelaxedPrecision` rewriting into `.fp16.spv` sidecars (`pcache_file` `-fp16` tag) so warm `.spv` caches convert without cold Maxwell translation (`23/23` real BOTW fragment shaders verified with `spirv-val`, `593` `.fp16.spv` generated on warmup pass).

### 1.3 Gate C (`0affee2`): Lecture Lifecycle & Repeatable `X925_SOLO`
- **`X925_SOLO` Recovery (`cpu_topo.h`, `android.c`, `test_mali_cpu_affinity.c`):** Extracted `bump_cpu_affinity_epoch(clear_solo_fallback, why)` so `x925_solo_fallback_to_big()` (`clear_solo_fallback=false`) never clears its own latch while foreground `plat_cpu_reapply_affinity()` (`clear_solo_fallback=true`) re-enables `X925_SOLO {7}` on every resume; added single retry in `plat_render_verify_solo_affinity()` (`plat_x925_solo_verify_mask`) before falling back to big cluster `0xf0`.
- **Lecture-Aware `botw_tabs11.sh` (`.mali/silicon-9400p/s6_v071_lecture_visuals/botw_tabs11.sh`):** Probed live `SM-X730` Android 16 states (revealing Samsung AOD keeps `bl_power=0` while `/sys/class/backlight/panel/brightness` drops to `0` and `cpuset` shifts to `/background`). Active check requires `oom_score_adj == 0 && cpuset == /top-app && bl_power == 0 && brightness > 0`; after `1500 ms` continuous inactivity, transitions `PAUSE_FILE` through `'restoring' -> write_restore_once -> 'paused'`, relaxes `vk-render` (`nvn-render`/`Thread-5`), and restores all `20` sysfs nodes (`0` static diffs); polls `0.2s` and re-unparks `cpu7` + restores guard + re-pins `0x80` on foreground return.

---

## 2. Verification & Measured Results (`SM-X730`, `75% 1920x1200 -> 2560x1600 @ 40 FPS`, `1274 MHz` Eco)

### 2.1 Deterministic Suites
- **Host Python Suites (`12/12` PASS):** `test_vulkan_compat.py` (`15`), `test_vulkan_startup.py` (`33`), `test_descriptor_plan.py` (`31,040`), `test_command_snapshot.py`, `test_shader_cache.py` (`17`), `test_shader_constants.py` (`12`), `test_gpu_timing_trace.py` (`8`), `test_pipeline_cache_save.py`, `test_workspace160_guard.py`, `test_soft_linear.py` (`30 + 3 + 203`), `test_shader_int32.py` (`186` shaders, `253,952` vectors), `test_fullscreen_narrow.py --wsl` (+ `--negative-control loading_yflip`).
- **Device Bionic Suites (`42/42` PASS):** Full `41/41` `tools/test_android_runtime.ps1` (including new `test_mali_cpu_affinity` 3-cycle fallback/resume tests and `test_mali_fp16_frag`) + `test_pipeline_prewarm.c` + NDK `clang -fsyntax-only -Wall -Wextra` on `android.c`.

### 2.2 Gate B A/B Sweep (`gate_b_summary.json`, cooled `TS=0`) & Auto-Promotion Decision
| Profile (`75% 16:10`, `40 FPS`, `1274 MHz` Eco) | `kakariko-day` FPS / 1% / `dp<=3V` | `kakariko-day` `GPU p50/p95` (`MCyc/f`) | `zora-plaza` FPS / 1% / `dp<=3V` | `zora-plaza` `GPU p50/p95` (`MCyc/f`) |
| :--- | :---: | :---: | :---: | :---: |
| **`B0` Baseline** (`aniso=4`, `lod_bias=0`, `no_ssao_fix`) | `40.00 / 39.10` / `99.67%` (`1` `dp>33.3`) | `21.97 / 22.74 ms` (`27.99`) | `40.02 / 38.97` / `97.83%` (`12` `dp>33.3`) | `20.85 / 21.80 ms` (`26.54`) |
| **`B1` Visual Pack** (`ssao_fix`, `lod_bias=-0.585`, `deband`) | `40.00 / 39.18` / `99.50%` (`1` `dp>33.3`) | `21.73 / 22.51 ms` (`27.70`) | `40.00 / 38.65` / `99.67%` (`1` `dp>33.3`) | `20.70 / 21.49 ms` (`26.37`) |
| **`B2` Visuals + Clean `FP16`** | `40.00 / 39.28` / `99.50%` (`2` `dp>33.3`) | `21.46 / 22.47 ms` (`27.35`) | `40.00 / 38.84` / `98.00%` (`4` `dp>33.3`) | `20.52 / 21.44 ms` (`26.14`) |
| **`B3` Visuals + `FP16` + `2x` Shadows** | `40.02 / 39.15` / **`92.33%` (`38` `dp>33.3`)** | `21.86 / 22.81 ms` (`27.85`) | `40.00 / 39.07` / `98.67%` (`5` `dp>33.3`) | `20.73 / 21.43 ms` (`26.41`) |

- **`shadow_scale = 2` Decision:** Kept opt-in OFF by default (`shadow_scale = 1` in daily `.ini`) because `B3` dropped `dp_le_3v_pct` to `92.33%` (`38` frames `> 33.3 ms`) in `kakariko-day` at `1274 MHz` Eco.
- **Controlled SDR `PSNR` Audit & `fp16_frag` Decision (`sdr_psnr_summary.json`, `hateno-dye-interior`, `hdr_mode=off`):**
  - Cross-boot HDR shots initially showed `17–29 dB` due to Android `Display.getHdrSdrRatio()` ramping differently across boots (`peak=3.48x` in `b1` vs `4.26x` in `b2`/`b3`).
  - Controlled SDR A/B (`hdr_mode=off`): `b1_rep2 vs b1` baseline repeatability showed opaque red HUD delta `[+0.02, +0.05, +0.01]` and static `poster_yellow_paper` delta `[-0.23, -0.97, +0.07]` (`full PSNR = 24.64 dB`, `p50 dRGB = [0, -1, -1]`). By contrast, `b2 (fp16=1)` vs `b1 (fp16=0)` kept opaque HUD red hearts unchanged (`[-0.05, -0.20, -0.20]`) while shifting the entire 3D interior darker/warmer (`p50 dRGB = [-4, -6, -7]`; `b2-b1r p50 = [-4, -5, -6]`; `poster_yellow_paper = [-4.98, -6.61, -6.73]`; static ROIs `26.66–29.75 dB < 45.0 dB`). Per the `PSNR >= 45.0 dB` + zero-tint rule and because `FP16` only saved `0.04–0.05 ms` `GPU p95` (`~0.23–0.35 MCyc/f`) while `B1` already holds locked `40.00 FPS`, **`B1` Visual Pack (`fp16_frag = 0`) was promoted** as the daily/PGO configuration (leaving `fp16_frag` opt-in in Graphics settings).

### 2.3 Fresh 7-Scene `IRPGO`, Lecture Lifecycle & `180s` `ThinLTO+PGO` Endurance (`gate_c/`)
- **`IRPGO` Profile (`tabs11_s6.profdata`):** Merged `8` non-empty continuous `.profraw` traces (`win_*` across `plateau`, `kakariko-day`, `zora-plaza`, `hateno-dye-interior`, `riverside-stable-night`, `akkala-foliage`, `korok-plaza` + `reload_kakariko-day`) -> `1,481,272` bytes (`5,489` functions, `75,576` blocks, `25,439,460,349` total counts). Strict `-PlarecompPgoUse` `ThinLTO+PGO` build succeeded in `34s` with **`0` stale PGO warnings**.
- **Lecture Auto-Suspend 3-Cycle Test (`lecture_lifecycle_test.json`, active `vk-render rtid=20501`):**
  - `cycle1_home`: detected inactive at `1675 ms` -> `0` static diffs -> resumed & re-pinned `0x80` in `65 ms` (`0.347s` ADB active lat).
  - `cycle2_lock`: detected inactive at `1662 ms` -> `0` static diffs -> resumed & re-pinned `0x80` in `69 ms` (`0.168s` ADB active lat).
  - `cycle3_home_and_lock`: detected inactive at `1683 ms` -> `0` static diffs -> resumed & re-pinned `0x80` in `76 ms` (`0.168s` ADB active lat).
  - Clean exit on `force-stop`: self-restored cleanly with `0` static diffs.
- **`180s` Sustained `1274 MHz` Eco Endurance (`endurance_summary.json`, start `SKIN 33.4 °C`, `TS=0`):**
  - **`kakariko-day` (`90s`):** `40.0001 FPS`, `1% low 39.14`, `dp<=3V 99.72%`, `period<=3V 100.0%`, `0` period `> 33.3 ms`, `GPU p50/p95 = 21.93 / 22.69 ms`, **`RT p50/p95 = 15.80 / 16.96 ms`** (`-0.84 / -0.90 ms` vs Gate B `B1`), `27.94 MCyc/f`, `1274.0 MHz`, `SKIN max 44.3 °C`.
  - **`zora-plaza` (`90s`):** `40.1090 FPS`, `1% low 38.67`, `dp<=3V 99.84%`, `period<=3V 99.97%`, `0` `> 33.3 ms`, `GPU p50/p95 = 20.70 / 21.57 ms`, **`RT p50/p95 = 13.75 / 14.99 ms`** (`-1.54 / -1.56 ms` vs Gate B `B1`), `26.37 MCyc/f`, `1274.0 MHz`, `SKIN max 46.1 °C` (`TS max 3` thermal-cap-off stress).
  - **Markers & `40 Hz` `dt`:** `[framepace] target 40 fps, 24.88–25.88 ms (avg 24.96–25.08), ratio 0.750–0.751, interval 1` (`75` samples), `[ssao-blur] 800x450 -> 960x600`, `[vk] world-3d sampler enhance: aniso=4x lod_bias_mode=1 (mipLodBias=-0.585)`, **`x925_solo_warnings = 0`**.

---

## 3. Daily-Driver Deploy & Integrity Sign-Off

- **Pre-deploy Backup:** `.mali/user-backup/2026-12-13-pre-s6-deploy/mali/` (`botwrecompandroid.ini`, `shared_prefs.tar`) + `v190/botwrecompandroid.ini.bak`.
- **Deployed Script:** `/data/local/tmp/botw_tabs11.sh` (`chmod 0755`, LF verified, `sh -n` clean).
- **Live `botwrecompandroid.ini` Verified Keys:** `hdr_mode = hdr10`, **`hdr_paper_white = 220`**, `frame_rate = 45`, `resolution = 75%`, `upscaler = sgsr1`, `sgsr_sharpness = 115`, `aniso_override = 4`, `lod_bias_ultra = 1`, `shadow_scale = 1`, `ssao_res = 0`, `fp16_frag = 0`, `language = ru`, `audio_channels = 5.1`.
- **Post-Deploy Audit (`deploy_integrity.json`):** `pidof com.botwrecomp.android` = empty; `0` static sysfs diffs after live `botw_tabs11.sh --eco` smoke launch/stop; **`91/91`** game saves match `2026-12-13` SHA-256 (`0` diffs); live `cache/spirv` = **`30,971`** files intact.
