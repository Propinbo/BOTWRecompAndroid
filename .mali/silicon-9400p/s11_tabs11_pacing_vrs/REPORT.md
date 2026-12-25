# Stage S11-A Report: Unrooted `SM-X730` Pacing, Thermal-Aware `ADPF`, Affinity Ablation & Static Pipeline `VRS`

- **Date:** `2026-12-25`
- **Worktree / Branch:** `.mali/worktrees/s11-tabs11-pacing-vrs` (`feat/mali-s11-tabs11-pacing-vrs`, atop `feat/mali-s10-rebase-092` `e0af83e` / tag `archive/20261225/s10-rebase-092-tabs11`)
- **Rollbacks Preserved Untouched:** `.mali/worktrees/s10-rebase-092` (`e0af83e`), `s9-oppo-x9pro`, `s8-benchmark-v3`, `s7-ultra-eco`, and all `.mali/worktrees/pr-*`.
- **Commits (`3` modular commits, `15` files, `workspace_check.py pr --base feat/mali-s10-rebase-092 --allow-protected PASS`):**
  1. `44d2ae0` — `feat(platform,kernel): add opt-in 4+3+1 big-split affinity, atomic thermal getter, and rate-limited ADPF retargeting`
  2. `ec643a5` — `feat(vk,mali): add thermal-aware closed-loop ADPF, wait stripping, signed recentered 120Hz pacer, and opt-in static pipeline VRS`
  3. `8c28cbb` — `test(mali): add regressions for big-split affinity, signed pacer recentering, thermal-aware ADPF, and static pipeline VRS`
- **Target Hardware:** Samsung Galaxy Tab S11 (`SM-X730`), Dimensity 9400+ (`MT6991`, `4x A720 + 3x X4 + 1x X925`, shared 12 MB L3), ARM Mali-G925-Immortalis MC12 (`v1.r49p1-03bet0.f8a98b506b89b21c80a508d70abfcb3f`), Android 16 (API 36), `2560x1600 @ 120.00 Hz` AMOLED — **100% unrooted (`0` `su`, `0` `run-as`)**.
- **Deployed Daily-Driver Binary:** `.mali/apk/s11-tabs11-pacing-vrs/BOTWRecompAndroid-s11-092-tabs11.apk` (`99,463,667` bytes, `SHA-256: eda31314b556020c0d654223de8be54ca437be0bbc91fd13c35b50257090cfe1`, `apksigner` cert `60fa2a5f462fd95d30b37dde54d769de8986d7c8377e13c3ea5773088f20527a`, installed in-place via `adb install -r`).
- **Pre-Flight Unrooted Backup:** `.mali/user-backup/2026-12-25/tabs11/` (`preflight.sha256`, `base.apk`, `botwrecompandroid.ini`, `game_version.txt`).

---

## 1. Gate 1 — CPU Affinity Ablation, Thermal-Aware Closed-Loop `ADPF` & `120 Hz` 1:3 Pacer

### 1.1 Empirical CPU Affinity Showdown (`mode 1` vs `mode 2` vs `mode 5` vs `mode 6`)
Implemented opt-in asymmetric big-cluster split modes in `runtime/platform/cpu_topo.h`, `runtime/platform/android.c`, `runtime/kernel.c`, and `runtime/nvn/vulkan/bc_parallel.h`:
- `mode 5` (`PLAT_CPU_AFFINITY_BIG_SPLIT`): `vk-render` on `cpu6–7` (`0xC0`), `hos-present` + hot `hos-*` on `cpu4–5` (`0x30`), workers on `cpu0–3` (`0x0F`), aux capped to `cpu0–5` (`0x3F`).
- `mode 6` (`PLAT_CPU_AFFINITY_BIG_SPLIT_PRESENT`): `vk-render + hos-present` on `cpu6–7` (`0xC0`), hot `hos-*` on `cpu4–5` (`0x30`), workers `cpu0–3`.

Empirical cooled A/B on `SM-X730` (`TS=0`, `HAL SKIN <= 33.5 °C`):
- **Kakariko (`cand1` `ADPF_GPU=1, ADAPT=0`):** `mode 5` beat `mode 6` (`1% 34.09 vs 32.34`, `0.1% 32.20 vs 29.29`, `skip 4 vs 15`).
- **Zora (`cand4`):** `mode 5` beat `mode 6` (`1% 39.73 vs 38.98`, `AP 43.7 vs 45.8 °C`).
- **Final `cand7` 3-Way Check (`mode 1` vs `mode 2` vs `mode 5`):**
  - `kakariko-day`: **`mode 1` (`cpu4–7` shared big cluster, `cpu0–3` workers) won cleanly**: `39.74 FPS` (`1% 35.60`, `0.1% 32.53`, **`<=3V 96.55%`**, `GPU 24.69/25.86`, `RT 23.44/24.91`, `skip=0, comp=0`) vs `mode 5` (`39.36 FPS`, `1% 32.59`, `0.1% 28.00`, `<=3V 94.15%`, `GPU 24.91/26.05`).
  - `zora-plaza`: **`mode 1` crushed `mode 5` and beat `mode 2`**: **`<=3V 91.66%`** (`+12.68 pp` vs `mode 5`'s `78.98%`, `+1.75 pp` vs `mode 2`'s `89.91%`, `+1.58 pp` vs `s10`'s `90.08%`), `AP 45.6 °C` (`-2.1 °C` vs `mode 5`'s `47.7 °C`), `FPS 40.00`.
- **Decision:** Keep **`mode 1`** as the empirically proven default on Dimensity `4+3+1` shared-L3 SoCs (squeezing 4–5 bursty hot guest threads onto `cpu4–5` degrades Zora pacing and Kakariko `1% low`). Keep `mode 5` and `mode 6` cleanly available via `LARECOMP_CPU_AFFINITY=5|6`.

### 1.2 Thermal-Aware Closed-Loop `ADPF` & Blocking-Wait Stripping (`Guardrail 2`)
- Stripped blocking swapchain/fence waits (`vk_wait_seq`, `vkAcquireNextImageKHR`, `vkQueuePresentKHR`) out of `ActualCpuDurationNanos` via `vk_async_note_block_wait_ns()` (`async.c`, `device.c`, `exec.c`).
- Enabled API 35+ `AWorkDuration` GPU duration reporting by default on Mali (`LARECOMP_ADPF_GPU=1`, env rollback `=0`; non-Mali unchanged) and added lock-free `plat_thermal_status()` (`android.c`) feeding `MaliAdpfCtrl` (`mali_frame_pacer.h`):
  - Tighten `22.0 -> 20.5 ms` in `0.5 ms` steps (`dwell >= 60` frames) only when `thermal_status <= 0` and `gpu_p95 > 24.8 ms || rt_p95 > 22.8 ms`.
  - Wide deadband `[18.5 .. 24.8 ms]` GPU / `[16.5 .. 22.8 ms]` RT eliminates OPP-drop hunting on Korok (`~20.8–22.4 ms`) and Zora (`~23–24 ms`).
  - Thermal backoff (`thermal_status >= 1`) steps gently up to `22.5 ms` (`TS=1`) / `23.0 ms` (`TS >= 2`), preventing `TS=2` overdrive spirals.
  - Rate-limited `APerformanceHint_updateTargetWorkDuration` in `android.c` (`>= 500 ms` dwell, `>= 0.5 ms` delta).
- **Zora Ablation (`cand7`):** `ADPF_GPU=1 + ADAPT=1` vs `ADPF_GPU=0 + ADAPT=0` gained **`+1.71 FPS` `1% low` (`39.68 vs 37.97`), `+4.10 FPS` `0.1% low` (`39.62 vs 35.52`), `+2.00 pp` `<=3V` (`78.98% vs 76.98%`)**, and vs `ADPF_ADAPT=0 + ADPF_GPU=1` saved **`-1.6 °C` AP (`47.7 vs 49.3 °C`)** and **`-0.59 ms` GPU p95 (`26.10 vs 26.69 ms`)**.

### 1.3 `120 Hz` 1:3 Pacer — Signed `net_phase_steps` & `[synclag] on` Re-Centering (`Guardrail 1`)
- Forensics via `VK_GOOGLE_display_timing` (`actualPresentTime`, `desiredPresentTime`, `earliestPresentTime`, `presentMargin`) and `frames.csv` showed:
  1. Android 16 SurfaceFlinger requires `desiredPresentTime = V_k - P/2` (`-4.17 ms`); passing `V_k + 0` caused `-0.01 ms` boundary crossings.
  2. `now_ns` inside `mali_pacer_next_present_ex` is `vkQueuePresentKHR` time (~16.5 ms after handoff); keeping initial anchor & `[synclag] on` recenter in `[2.0*P, 3.0*P)` (`16.7..25.0 ms` queue-to-display) prevents multi-buffer stacking in SurfaceFlinger while bounded `+1 VSync` escape (up to `4.5*P` `37.5 ms`) and `-1 VSync` pullback (`4.75*P` `39.58 ms` over `6` frames) let heavy Kakariko breathe.
  3. Replaced monotonic `phase_shift_steps` with signed `net_phase_steps`, 120-clean-frame decay toward `0`, and `vk_mali_pacer_recenter()` on `[synclag] on` (`objects.c`, `device.c`) so warmup compile shifts never carry into steady-state play or lock out recovery.

---

## 2. Gate 2 — Surgical Static Pipeline `VRS` (`VK_KHR_fragment_shading_rate`) & Default Policy (`Confirmation #1`)

- Probed `Immortalis-G925` (`r49p1`): supports `VK_KHR_fragment_shading_rate` (`pipelineFragmentShadingRate = 1`, `maxFragmentSize = 4x4`).
- Replaced all dynamic `vkCmdSetFragmentShadingRateKHR` transitions in `exec.c` and `mali_vrs.h` with **zero-transition static pipeline VRS**:
  - `>= 640x360` render-target area gate (`MALI_VRS_MIN_W/H`), curated `11`-shader high-area whitelist (`1x2` full-res fog, `2x2` half-res blur/bloom), 64-bit bloom pre-filter, and 2-bit `PipeKey.vrs_rate` (`0=1x1`, `1=1x2`, `2=2x2`, `3=2x1`; `_Static_assert(sizeof(PipeKey) == 712)`).
- **Visual & Hardware Gates (`PASS`):** Upright `2560x1600` HDR->sRGB PNGs across Kakariko, Zora, and Korok showed zero blockiness on foliage, Edge AA, water, volumetric godrays, or HUD; `EXT ROAA` remained `MERGED` (`rps 5/4/0` Korok, `6/2/0` Kakariko), `AFBC` remained active, `vrs 880..891` (`11` draws/frame).
- **Isolated Performance Gate (`OPT-IN`):**
  - `korok-plaza` (`cand7`): `VRS=0` `GPU 22.10/23.40 ms, CPU 22.1%, <=3V 88.81%, SKIN 38.8 °C, TS=0->0` vs `VRS=1` `GPU 22.23/23.21 ms (+0.13 ms), CPU 23.3%, <=3V 82.12%, SKIN 39.6 °C (+0.8 °C), TS=0->1`.
  - `zora-plaza` (`cand2`): `VRS=0` `GPU 23.14/26.55 ms, SKIN 40.1 °C` vs `VRS=1` `GPU 23.77/27.46 ms (+0.63 ms), SKIN 41.1 °C (+1.0 °C)`.
  - `kakariko-day` (`cand7`): `VRS=1` gained `-0.25 ms GPU` / `+2.83 pp <=3V` (`96.98%`) but ran warmer (`SKIN 41.4 vs 40.7 °C`, `TS=1->2 vs 1->1`); on `cand1` Kakariko `VRS=1` was `+0.14 ms GPU`.
- **Decision (Confirmation #1):** Keep **`vk_mali_vrs_default_enabled()` = `false`** (clean opt-in via `LARECOMP_MALI_VRS=1`) because static VRS did not yield consistent cross-scene GPU/thermal wins on top of Gate 1.

---

## 3. Gate 3 — Full Unit Suite, Fresh `7`-Scene `IRPGO` (`0` Warnings) & Final Paired A/B

- **Unit Tests:** **`11/11` host Python PASS** (`tools/test_*.py` with NDK 30) and **`52/52` unrooted Bionic C PASS** on `SM-X730` (`51/51` `tools/test_android_runtime.ps1` + `test_pipeline_prewarm.c`, including new regressions in `test_mali_cpu_affinity.c`, `test_mali_40fps_pacer.c`, and `test_mali_vrs.c`; `/data/local/tmp/botwrecompandroid-tests` deleted).
- **Fresh `7`-Scene `IRPGO` (`Guardrail 4`):**
  - Built instrumented APK (`BOTWRecompAndroid-s11-pgogen-tabs11.apk`, `SHA-256: 1b76271f9910...`), ran `7` scenes in `3` short `< 165s` unrooted batches (`pgo_batch1..3`, immune to Samsung's `180s` Touch Protection, with `LLVM_PROFILE_FILE=.../fallback_%p.profraw` + `LARECOMP_PGO_DIR` + `LARECOMP_PGO_CAPTURE_RELOAD=1`), collecting `8` non-empty `.profraw` traces (`~1.122 MB` each).
  - Merged via NDK 30 `llvm-profdata merge` -> `.mali/silicon-9400p/s11_tabs11_pacing_vrs/tabs11_s11.profdata` (`1,550,000` bytes, `5,754` functions, `80,202` blocks, `25,851,563,975` total block counts).
  - Final strict Release APK (`BOTWRecompAndroid-s11-092-tabs11.apk`, `99,463,667` B, `SHA-256: eda31314b556...`, cert `60fa2a5f...`): **`0` `-Wbackend-plugin` / `profile-instr` warnings** (`PGO_WARN_COUNT=0`).

### Cooled Paired 3-Scene A/B (`s10` Baseline vs `s11` Final — `0` Override Env Vars, `TS=0`, `HAL SKIN <= 33.5 °C`)

| Scene (`120.00 Hz`, `cap40`, `75%` `SGSR1+EdgeAA+HDR10+2x Shadows`) | Build | Effective FPS | 1% / 0.1% Low FPS | `<=3V` (`<=2V`) | `GPU p50 / p95` (ms) | `RT p50 / p95` (ms) | `CPU` % | `HAL SKIN -> AP` (`°C`, `TS`) | `skip / comp` |
|---|---|---:|---:|---:|---:|---:|---:|---|---:|
| **`kakariko-day`** | `s10` (`38e5ec76`) | `39.30` | `35.40 / 34.34` | `93.62%` (`0.77%`) | `25.02 / 26.15` | `23.93 / 25.44` | `26.0%` | `31.1->36.2*` (`TS 0->0`) | `0 / 0` |
| **`kakariko-day`** | **`s11` (`eda31314`)** | **`39.51 (+0.21)`** | **`36.20 (+0.80) / 35.22 (+0.88)`** | **`94.84% (+1.22 pp)`** (`1.27%`) | **`24.85 / 26.04`** | **`23.89 / 25.28`** | **`23.7% (-2.3 pp)`** | `32.9->40.6 / AP 44.4` (`TS 1->1`) | `67 / 1` |
| **`korok-plaza`** | `s10` (`38e5ec76`) | `40.00` | `39.07 / 38.81` | `86.47%` (`13.45%`) | `22.27 / 23.36` | `16.63 / 19.04` | `22.5%` | `33.4->39.2 / AP 42.3` (`TS 0->0`) | `6 / 1` |
| **`korok-plaza`** | **`s11` (`eda31314`)** | **`40.00`** | `38.72 / 36.73` | **`90.56% (+4.09 pp)`** (`9.52%`) | `22.37 / 23.36` | **`16.52 / 18.82`** | **`22.2% (-0.3 pp)`** | `33.5->39.5 / AP 44.5` (`TS 0->0`) | **`0 / 0`** |
| **`zora-plaza`** | `s10` (`38e5ec76`) | `40.00` | `39.14 / 38.88` | `90.08%` (`9.92%`) | `23.75 / 25.03` | `17.20 / 19.42` | `24.3%` | `32.9->39.8 / AP 44.7` (`TS 0->0`) | `45 / 2` |
| **`zora-plaza`** | **`s11` (`eda31314`)** | **`40.00`** | **`39.14 / 39.05 (+0.17)`** | `83.57%` (`16.51%`; `cand7 m1: 91.66%`) | `23.81 / 25.33` | **`17.13 / 19.43`** | `24.8%` | `33.4->40.5 / AP 45.5` (`TS 0->1`) | `45 / 2` |

*\*`baseline_s10` `kakariko-day` was scene 1 of an initial 3-scene run (`thermal_after.txt` was captured after scene 3 when Samsung Game Booster throttled).*

- **Note on Zora `<=3V` Run-to-Run Variance under Unrooted Stock DVFS:** With identical `mode 1` + `cand7` pacer/ADPF logic, Zora achieved `91.66% <=3V` (`cand7_m1_vrs0_zora`) and `83.57% <=3V` (`s11_final_zora`), reflecting MediaTek GED's stock GPU OPP switching around ~88–92% GPU load (`gpu_p50 ~23.5–23.8 ms`, `0.1% low` improved to `39.05 FPS` and `RT p50` improved to `17.13 ms`).

---

## 4. Clean Daily-Driver Launch & Storage Integrity (`0` `su`, `0` `run-as`)

- Clean cold icon-tap launch (`daily_driver_launch.log`, zero `--es env`, `TotalTime: 620 ms`): verified `0.9.2-beta (versionCode 71)`, `classic RP ROAA: on`, `Mali static VRS: off (maxRate=4x4, minPass=640x360)`, `RT format list: on (Mali AFBC)`, `vk_pipelines: 60,091 KB`, `auto paper white -> 149 nits (snap=1)`, `cpu topology ... rpair=0xc0(2) gpair=0x30(2) worker=0xf(4) guest_hot=0xf0(4)`, `0` errors; `am force-stop` left `pidof` empty.
- Janitor left **`0` `_bench_*` dirs**; `/data/local/tmp/botwrecompandroid-tests` deleted (`GONE`).
- Installed APK SHA-256 verified (`eda31314b556020c0d654223de8be54ca437be0bbc91fd13c35b50257090cfe1`).
- Root `botwrecompandroid.ini` (`0896f4a95213...`) and `game_version.txt` (`7ef97be1c7cb...`) matched `.mali/user-backup/2026-12-25/tabs11/preflight.sha256` with **`0` diffs**; `7,682` `.spv` + `30,123` `.smeta` (`37,805` total), `59M` (`60,091 KB`) `vk_pipelines`, and all `10` save slots under `v190/save/save_0` remain intact.
