# Stage S7 Report: Zero-Compromise `75%` Visuals (`2x` Sun Shadows Pacer + AFBC Edge AA), Auto-Ambient HDR Paper White & 1-Tap Termux Widgets (`SM-X730`)

- **Branch / Worktree:** `feat/mali-s7-ultra-eco` (`.mali/worktrees/s7-ultra-eco`), branched from `archive/20261213/s6-v071-lecture-visuals` (`0affee2a78efef74c2135a8197b63b0fe08f01a7`)
- **Archive Tag:** `archive/20261214/s7-ultra-eco` (`4ae58b629eed5b2fa9e30da2d966c5a0894d9121`)
- **Commits:**
  - **Gate A:** `5b8ac85` — `mali-s7(gate-a): bound 40fps VSync lead corridor to 4P-5P for 2x sun shadows` (`runtime/nvn/vulkan/device.c`, `runtime/nvn/vulkan/mali_frame_pacer.h`, `tools/test_mali_40fps_pacer.c`)
  - **Gate B:** `4ae58b6` — `mali-s7(gate-b): add AFBC-safe silhouette edge AA, auto ambient paper white, and pacer upper-cliff bound` (`28` files: `edge_aa.h`, `shaders.c`, `exec.c`, `device.c`, `hdr_tonemap.h`, `mali_frame_pacer.h`, `android.c`, `BOTWRecompAndroidActivity.java`, `settings.{h,c}`, `menu.mm`, all `11` `i18n_*.inc`, `test_edge_aa.c`, `test_hdr_tonemap.c`, `test_mali_40fps_pacer.c`, `test_rt_load_upload.c`, `test_android_runtime.ps1`)
- **Target Hardware:** Samsung Galaxy Tab S11 (`SM-X730`), Dimensity 9400+, ARM Mali-G925-Immortalis MC12 (`v1.r49p1-03bet0.f8a98b506b89b21c80a508d70abfcb3f`), Android 16 (API 36), `2560x1600 @ 120.00 Hz` AMOLED
- **Deployed Daily-Driver Binary:** `.mali/apk/s7-ultra-eco/BOTWRecompAndroid-s7-tabs11-master.apk` (`99,201,927` bytes, `SHA-256: 8c3918f03deadff4aac3dea1a91e54786d104705014f2a408624cf57d6cb4aba`)

---

## 1. Architecture & Engineering Decisions

### 1.1 Gate A (`5b8ac85`): `10 MB SLC` Policy Audit & `40 FPS` `120 Hz` VSync Corridor
- **`gpu_slc_policy` Decision (`gate_a_summary.json`):** Ran a cooled 5-run ABBA sweep (`a1_slc15 -> b1_slc2 -> b2_slc2 -> a2_slc15 -> c1_slc7`) at `OPP 13` (`1274 MHz`, `shadow_scale = 2`).
  - `kakariko-day`: `slc15` mean `22.099 / 22.971 ms` (`p50/p95`) vs `slc2` `21.916 / 22.656 ms` (`+0.183 ms` mean, but `leg1 +0.314 ms` vs `leg2 +0.053 ms` thermal/run drift; `c1_slc7`: `21.572 / 22.402 ms`, `+0.527 ms`).
  - `zora-plaza`: `slc15` mean `21.034 / 21.874 ms` vs `slc2` `20.960 / 21.808 ms` (`+0.073 ms`, below the `0.15 ms` lock gate; `c1_slc7` regressed `-0.155 ms` to `21.189 / 22.207 ms`).
  - **Locked Decision:** Keep stock **`gpu_slc_policy = 15`** (`chosen_slc_policy = 15`).
- **Bounded `40 FPS` Pacer `[4*P, 5*P)` (`mali_frame_pacer.h`):** Fixed `2x` sun-shadow `38`-frame `> 33.3 ms` spikes from Stage S6 without raising GPU clocks beyond `OPP 13` (`1274 MHz @ 695 mV`). Added bounded `+1 VSync` (`+8.333 ms`) phase escape within the `[4*P, 5*P)` queue-lead corridor (`div >= 3` upper cliff pull-down tightened to `step_ns + 2*P - P/16` = `41.15 ms` in Gate B) and deterministic ring resets on swapchain recreation, foreground resume, and `> 100 ms` stalls.

### 1.2 Gate B (`4ae58b6`): AFBC-Safe Silhouette Edge AA & Auto-Ambient HDR Paper White
- **Pre-Upscale `1920x1200` Fragment Silhouette Edge AA (`edge_aa.h`, `shaders.c`, `exec.c`):**
  - Runs at `1920x1200` right before `PQ-SGSR1` when `no_game_fxaa = 1` and `sgsr_edge_aa = 1` (`[post] scene 1920x1200 -> 2560x1600 (sgsr1, skip game FXAA, edge_aa=on, pre-HUD AA=off)`), keeping `VK_IMAGE_USAGE_STORAGE_BIT = 0` and `VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT = 0` so Mali `AFBC` remains active (`LOAD_OP_DONT_CARE`).
  - Compiled `#version 310 es` (`precision mediump float; precision highp int;`, `14,228` bytes SPIR-V via `glslc`, `0` stderr warnings): uses `texelFetch`, fast `sqrt(y / (y + 1.0))` perceptual luma proxy, `range < max(0.125, lMax * 0.22)` / `grad < 0.125` interior texture preservation gate (preserving `Mip LOD -0.585 + AF 4x` surface detail bit-identically), `3`-step morphological end search, and Karis `1.0 / (1.0 + lin)` inverse-luma blending to block bright emissive HDR halos onto dark foreground silhouettes.
- **Auto-Ambient HDR Paper White (`android.c`, `BOTWRecompAndroidActivity.java`, `device.c`, `menu.mm`):**
  - Maps Android system brightness `clamp(b / 255.0f, 0.0f, 1.0f)` across `140–225` nits (`hdr_paper_white_auto = 1`, exposed cleanly across `settings.{h,c}`, `menu.mm`, and all `11` `i18n_*.inc` locales).
  - Applies EMA smoothing + true `>= 5` nits Schmitt-trigger hysteresis (`fabsf(ema_pw - committed_pw) >= 5.0f`) to eliminate brightness pumping, and snaps `ema_pw = committed_pw = target_pw` on startup frame 1 and foreground resume (`s_resume_fr_gen` + `!g_hdr_auto_pw.initialized`).

### 1.3 Gate C: Detached `Termux:Widget` Shortcuts
- Updated `.mali/silicon-9400p/s7_ultra_eco/shortcuts/{BOTW_Eco,BOTW_Ultra85,BOTW_60FPS,BOTW_Restore}.sh` + `/data/local/tmp/botw_tabs11.sh`.
- Replaced `mkdir ... && setsid ... &` with `; (setsid -d ... </dev/null >/data/local/tmp/botw_tabs11/widget.log 2>&1 &); sleep 0.3` inside `BOTW_Eco.sh` / `BOTW_Ultra85.sh` / `BOTW_60FPS.sh` because POSIX `&&` bound tighter than `&` and left the child attached to `su`'s PTY, receiving `SIGHUP` on shell return. The `setsid -d` double-fork returns in `0.4s`, reparents directly to `PID 1` with `TTY = ?`, preserves `u0_a513:u0_a513`, `chmod 700`, and Termux's SELinux MCS context (`u:object_r:app_data_file:s0:c1,c258,c512,c768`).

---

## 2. Verification & Measured Results (`75% 1920x1200 -> 2560x1600 @ 40 FPS`, `1274 MHz` Eco)

### 2.1 Deterministic Verification (on Final Commit `4ae58b6`)
- **Host Python Suites (`10/10` PASS):** `test_command_snapshot.py`, `test_descriptor_plan.py`, `test_gpu_timing_trace.py`, `test_pipeline_cache_save.py`, `test_shader_cache.py`, `test_shader_constants.py`, `test_soft_linear.py`, `test_vulkan_compat.py`, `test_vulkan_startup.py`, `test_workspace160_guard.py`. *(Note: `test_touch_scroll.py` failed on pre-existing upstream `ui_touch_scroll` signature mismatch; Stage S7 made zero touch-scroll changes.)*
- **Device Bionic Native Suites (`42/42` PASS):** Full `tools/test_android_runtime.ps1` suite including `test_edge_aa.c` (`PSNR = inf` on low-contrast textures + Karis HDR fringe clamp), `test_hdr_tonemap.c`, and `test_mali_40fps_pacer.c`.
- **PR Cleanliness:** `py -B -S .agents/scripts/workspace_check.py pr .mali/worktrees/s7-ultra-eco --base 0affee2a78efef74c2135a8197b63b0fe08f01a7` -> **`PASS: PR branch clean and mergeable`** (`commits=2 files=28 mergeable=YES`).

### 2.2 Gate A Pacer Verification (`gate_a_verify_summary.json`, `v3_slc15`, `OPP 13`, `2x` Sun Shadows)
| Scene (`75% 16:10`, `40 FPS`, `1274 MHz`) | Effective FPS | `1% Low` | `dp <= 3V` / `per <= 3V` | `dp > 33.3` / `per > 33.3` | `GPU p50 / p95` (`MCyc/f`) | `RT p50 / p95` | `SKIN max` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **`kakariko-day`** | `40.00` | `38.72` | `99.50%` / `99.83%` | `2` / `0` | `22.20 / 22.87 ms` (`28.29`) | `16.64 / 18.10 ms` | `40.8 °C` |
| **`zora-plaza`** | `40.00` | `38.81` | `99.67%` / `99.83%` | `1` / `0` | `20.92 / 21.77 ms` (`26.63`) | `15.49 / 16.83 ms` | `41.0 °C` |

### 2.3 Gate B Eco A/B & HW Counters (`gate_b_eval_summary.json`, `BOTWRecompAndroid-s7-gateB-release.apk` `1e693339...`)
- **Eco Ceiling Decision (`OPP 13` vs `OPP 12`):** **`chosen_opp = 13` (`opp13_pass = true`)** — stayed strictly on `1274 MHz @ 695 mV` (`GPU p95 <= 23.05 ms < 23.5 ms` threshold).
- **Render Pass & Bandwidth (`hwprof`):**
  - `[gpuprof]` `scene edge_aa 1920x1200`: `0.484 / 0.516 / 0.474 ms` (`median = 0.484 ms`); `sgsr1 direct`: `1.245 / 1.224 / 1.219 ms` (vs `1.222 / 1.255 / 1.210 ms` `edge_off`).
  - `/dev/mali0` counters: `edge_off` `470.215 MB/f` (`L2 rd/wr 76.91% / 49.53%`) -> `edge_on` `489.912 MB/f` (`+19.697 MB/f`, `L2 rd/wr 77.37% / 49.21%`) vs `36.864 MB/f` uncompressed R+W (`afbc_compression_ratio_est = 1.87`), verifying `100%` AFBC preservation.

| Cooled `15s` Eco A/B (`OPP 13`, `2x` Shadows) | `kakariko-day` FPS / `1%` | `dp<=3V` / `per<=3V` (`gt33.3`) | `kakariko` `GPU p50/p95` (`MCyc`) | `zora-plaza` FPS / `1%` / `dp<=3V` | `zora` `GPU p50/p95` (`MCyc`) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **`edge_off`** | `40.00 / 39.20` | `99.50% / 100.0%` (`3 / 0`) | `21.92 / 22.72 ms` (`27.92`) | `40.00 / 38.80 / 99.33%` | `20.70 / 21.53 ms` (`26.37`) |
| **`edge_on`** (`+Edge AA`) | `40.02 / 39.28` | `99.50% / 100.0%` (`1 / 0`) | `22.28 / 23.05 ms` (`28.41`) | `40.00 / 38.99 / 99.67%` | `21.36 / 22.23 ms` (`27.21`) |

- **Crops, HDR & Auto Paper White (`gate_b_shots_summary.json`, `gate_b_interior_psnr_summary.json`, `gate_b_autopw_summary.json`):**
  - Visual inspection of `eldin-road`, `riverside-stable-night`, `kakariko-day`, `zora-plaza`, and `hateno-dye-interior` SDR crops (`gate_b/crops/`) plus `eldin-road` / `riverside-stable-night` HDR10 screencaps confirmed cleaner diagonal/curved silhouettes, sharp Mip LOD `-0.585` interior textures, intact sparks/fireflies, and zero HDR bright halos.
  - Cross-boot `window_shot_frame=950` comparisons reflect live time-of-day/torch/sway drift (`low_contrast_interior` `27.40 / 30.78 / 17.58 / 26.73 / 26.23 dB`, `hateno` `hud_hearts = 31.71 dB`); zero-drift single-frame texture invariance (`PSNR = inf`) is verified in `test_edge_aa.c`.
  - Auto Paper White test (`gate_b_autopw_summary.json`): `brightness=4%` startup -> `140 nits (snap=1)`, climb at `84%` -> 15 monotonic Schmitt steps (`145..220 nits`, `snap=0`), background -> `4%` -> resume -> `140 nits (snap=1)`, and `screen_brightness=11 / mode=1` restored.

### 2.4 Gate C `IRPGO`, `180s` Endurance & Deploy Integrity (`gate_c/`)
- **7-Scene `IRPGO` Build (`tabs11_s7.profdata`):** Merged `8` continuous `.profraw` runs (`plateau`, `kakariko-day`, `zora-plaza`, `hateno-dye-interior`, `riverside-stable-night`, `akkala-foliage`, `korok-plaza` + `reload_kakariko-day`) -> `1,453,392` bytes (`5,495` funcs, `75,670` blocks, `25,562,907,227` total count). Strict `-PlarecompPgoUse` ThinLTO+PGO build succeeded in `35s` with **`0` PGO warnings** (`8c3918f03deadff4aac3dea1a91e54786d104705014f2a408624cf57d6cb4aba`).
- **`180s` `1274 MHz` Eco Endurance (`endurance_summary.json`):**
  - **`kakariko-day` (`90s`, `3,600` f):** `40.0000 FPS`, `1% low 39.11`, `dp<=3V 99.53%` (`10` `>33.3 ms`), **`period<=3V 100.0%` (`0` `>33.3 ms`)**, `GPU 22.61 / 23.32 ms`, `RT 16.40 / 17.67 ms`, `28.80 MCyc/f`, `1274.0 MHz`, `SKIN max 44.1 °C` (cooler than S6 `44.3 °C`, `TS=2`, `120 Hz`).
  - **`zora-plaza` (`90s`, `3,599` f):** `40.0345 FPS`, `1% low 38.73`, **`period<=3V 99.94%` (`0` `>33.3 ms`)**, `GPU 21.43 / 22.53 ms`, `RT 13.98 / 15.27 ms`, `27.30 MCyc/f`, `1274.0 MHz`, `SKIN max 45.8 °C` (`AP max 57.4 °C`, `TS=3`, cooler than S6 `46.1 / 57.5 °C`), `0` skipped draws, `0` `X925_SOLO` warnings. Around `~145s` (`TS=3`, `SKIN >= 45.3 °C`), One UI Thermal HAL transitioned SF `120 -> 60 Hz` (`valid_dp=777` vs S6 `614`, producing `16` quantized `35.3 ms` `dp` frames = `0.44%`, `dp<=3V=97.94%` of valid `dp`).

---

## 3. Daily-Driver Deploy & Integrity Sign-Off

- **Pre-deploy Snapshot Preserved:** `.mali/user-backup/2026-12-14-pre-s7-deploy/mali/` (`botwrecompandroid.ini` pre-S7 `shadow_scale = 1`, `shared_prefs.tar`) + `v190/botwrecompandroid.ini.bak`.
- **Deployed Assets:**
  - APK `8c3918f03deadff4aac3dea1a91e54786d104705014f2a408624cf57d6cb4aba` (`BOTWRecompAndroid-s7-tabs11-master.apk`)
  - `/data/local/tmp/botw_tabs11.sh` (`chmod 0755`, LF, `sh -n` clean)
  - `/data/data/com.termux/files/home/.shortcuts/{BOTW_Eco,BOTW_Ultra85,BOTW_60FPS,BOTW_Restore}.sh` (`u0_a513:u0_a513`, `chmod 700`, `u:object_r:app_data_file:s0:c1,c258,c512,c768`, LF verified)
- **Live `botwrecompandroid.ini` Key Settings:** `resolution = 75%`, `upscaler = sgsr1`, `sgsr_sharpness = 115`, `no_game_fxaa = 1`, `sgsr_edge_aa = 1`, `aniso_override = 4`, `lod_bias_ultra = 1`, `shadow_scale = 2`, `ssao_res = 0`, `fp16_frag = 0`, `hdr_mode = hdr10`, `hdr_paper_white_auto = 1`, `hdr_paper_white = 220`, `frame_rate = 45`, `language = ru`, `audio_channels = 5.1`.
- **End-to-End Audit (`deploy_integrity.json` + `logcat`):**
  - `BOTW_Eco.sh` returned in **`0.4s`** (`termux_ksu_approved = true`), launched game + detached `botw_tabs11.sh` cleanly (`[android] cpu topology: mode=4 x925_solo=1`, `[hdr] auto paper white -> 140 nits (brightness=4%, snap=1)`, `[vk] Frame rate 40 / 45`).
  - Normal Android launcher launch also verified (`[vk-cap] RT format list: on (automatic: Mali AFBC)`, `[vk-cap] Mali fragment FP16: off`, `[hdr] auto paper white -> 140 nits (brightness=4%, snap=1)`).
  - `BOTW_Restore.sh` logged `[botw_tabs11] Restored stock MT6991 baseline sysfs cleanly` (`0` static sysfs diffs); `pidof` empty; **`91/91`** game saves intact (`91/92` with updated live INI); live `cache/spirv` = **`31,545`**; `screen_brightness = 11` / `mode = 1`; rollback `archive/20261213/s6-v071-lecture-visuals` (`0affee2a78efef74c2135a8197b63b0fe08f01a7`) and `.mali/worktrees/s6-v071-lecture-visuals` intact.

---

## 4. Pure Unrooted Stock Icon-Tap Retirement & `60s` Sanity Check (`archive/20261214/s7-ultra-stock`)

- **Root Profile Retirement & Cleanup (`SM-X730`):**
  - Executed `/data/local/tmp/botw_tabs11.sh --restore` (`0` static sysfs diffs, `cpu7/core_ctl/min_cpus == 0`, `cpu7/online == 1`), then deleted `/data/local/tmp/botw_tabs11.sh`, `/data/local/tmp/botw_tabs11`, all `/data/local/tmp/botw_*` state files, and all 4 `Termux:Widget` scripts (`/data/data/com.termux/files/home/.shortcuts/BOTW_*.sh`).
- **Affinity & `ADPF` Code Audit (`4ae58b6`, No Rebuild Needed):**
  - Confirmed `-DLARECOMP_TABS11_SILICON=ON` enables only ARMv9.2-A/no-MTE/ThinLTO/PGO compiler codegen flags. `X925_SOLO` (`mode = 4`) is strictly opt-in via `LARECOMP_MALI_X925_SOLO=1` (`runtime/platform/android.c:1480-1531`).
  - Under plain One UI launcher icon startup (`frame_rate = 45` -> `40 FPS` on `120 Hz` Mali, zero env vars), `android_update_auto_affinity()` (`device.c:1819-1825`) activates `mode = 1` (`cpu4-7` big cluster `0xf0` for `vk-render`, `hos-present`, and hot guests; `cpu0-3` `0x0f` for workers) alongside the unified stock `ADPF` hint session (`20%` target margin). Deployed master APK `8c3918f03deadff4aac3dea1a91e54786d104705014f2a408624cf57d6cb4aba` was retained as-is.
- **Pre-Test User Snapshot:** Captured `.mali/user-backup/2026-12-14-stock-check/mali/` (`92/92`: `91` game saves + live INI, reflecting owner's `2026-12-14 10:03` `save/save_0/option.sav` `b6331fe374e4...` prior to stock validation; `.mali/user-backup/2026-12-14/mali/` kept intact).
- **`60s` Pure Stock `kakariko-day` Verification (`gate_c/stock_60s/stock_60s_summary.json`, `0` sysfs tweaks, standard `am start`):**
  - **Framerate & Pacing (`120 Hz`):** **`39.73 FPS`** (`1% low 32.21`), `dp <= 3V = 95.89%` (`65` `> 33.3 ms`), `period <= 3V = 95.93%` (`5` `> 33.3 ms`), `0-30s -> 30-60s` `over_budget 66 -> 31`, `skipped_draws = 18`, `shader_compiles = 5`.
  - **Clocks & Thermals (Stock DVFS):** `GPU p50/p95 = 24.69 / 25.85 ms`, `RT p50/p95 = 23.21 / 24.84 ms`, `29.52 MCyc/f`, Stack GPU `1196.0 MHz` median (`1183.0–1434.0 MHz`), `DDR 7488.0 Mbps`, `vcore 725.0 mV`, `SKIN = 29.8 -> 36.9 °C` (`AP max 46.2 °C`, `TS = 0`).
  - **Thread Affinity, Migrations & Logs (`33` window samples, `cpu7 min_cpus = [0]`, `cpu7 online = [1]`):**
    * `[android] cpu topology: mode=0 x925_solo=0` -> `[android] render thread auto-affinity mode=1` -> `[android] render thread pinned to cluster 0xf0 (4 cores): ok` + `[android] performance hint single session (2 threads): on` (`ADPF` active), `[post] scene 1920x1200 -> 2560x1600 (sgsr1, skip game FXAA, edge_aa=on, pre-HUD AA=off)`, `[hdr] auto paper white -> 157 nits (brightness=24%, snap=1)`, `0` errors, `0` `X925_SOLO` warnings.
    * `vk-render`: `Cpus_allowed_list = ["4-7"]`, `nr_migrations` `2369 -> 6222` (**`+3,853`**), `last_cpu_histogram = {4: 1, 5: 4, 6: 2, 7: 26}`; `hos-present`: `["4-7"]`, `nr_migrations_delta = +2,354`.
- **Final Stock Sign-Off:** Scratch cleaned; `0` static `sysfs` diffs; **`91/91` user saves + live INI (`92/92`, `0` SHA-256 diffs vs `2026-12-14-stock-check`)**; **`32,157`** `.spv` intact; `pidof` empty; root scripts and Termux shortcuts confirmed removed.

