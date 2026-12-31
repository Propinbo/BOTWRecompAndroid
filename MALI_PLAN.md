# BOTWRecompAndroid Engineering & Upstream Contribution Plan

Authoritative engineering roadmap for owner's active unrooted dual-Mali hardware: **OPPO Find X9 Pro** (`PLG110`, Dimensity 9500 `MT6993` / `Mali-G1-Ultra MC12` `0xe8800010` `r54p1`, ColorOS 17, **Primary R&D Target**) and **Galaxy Tab S11** (`SM-X730`, Dimensity 9400+ `MT6991` / `Mali-G925` `r49p1`, One UI, **Protected Non-Regression Tier**), targeting upstream contributions to `https://github.com/mamcjr/BOTWRecompAndroid`. *(AYN Odin 3 `SM8750` and OnePlus 13 `CPH2653` retired `2026-12-27`.)*

## 1. Governance & Workflow Contract

Governance, language policy, authority boundaries, unrooted safety invariants, and verification rules are defined in root [`AGENTS.md`](AGENTS.md) and `.agents/skills/*/SKILL.md`:
- **Owner:** Defines goals, priorities, requirements, and success criteria; decides major scope changes and consequential product/architecture trade-offs.
- **Agent:** Operates with full command autonomy across Git (`origin` pushes, rebases, `main` fast-forwards, `mali-workspace` checkpoints), GitHub CLI (`gh pr`/`gh issue`), builds, and isolated unrooted ADB testing (`0` `su`, `0` `run-as`) while enforcing IP, save-safety, NTFS junction, Adreno/Turnip code non-regression, and mandatory pre-PR `2–3` `independent-verifier` multi-agent review invariants.
- **Documentation checkpoint branch:** `mali-workspace` on `Propinbo/BOTWRecompAndroid` tracks only `AGENTS.md`, `MALI_PLAN.md`, `MALI_PROGRESS.md`, `MALI_STATUS.md`, and `.agents/` with `[skip ci]`. Never merge `mali-workspace` into `main` or PR branches.

## 2. Rolling Upstream Baseline

The active development target tracks the latest *verified, published* `mamcjr/BOTWRecompAndroid` GitHub Release (betas included) and `upstream/main` for PR-wave coordination.

| Checked (UTC) | Newest Published Release | Tag / Head SHA | Fork `main` Baseline | Relevance / Notes |
|---|---|---|---|---|
| `2026-12-28` | `v0.9.2-beta` (`upstream/main` +11, `rel/0.9.3` staged `c744b6a`) | `39d3132` (`45c203c`) | `45c203c` (`upstream/main`) | **PR `#852` merged** (`ce7a545` + `#858` `LARECOMP_PCACHE_MAX_MB` merge `2994b32`), followed by `#861` (`0c56b20`, v2 compressed `shader_cache.pack` ~1/5th size + `MW_TRANSLATOR_ID` fingerprint + key parity), `#859`, `#860`, `#843` (12th locale `i18n_id.inc`), `#862`. Archived (`archive/20261228/pr-852-merged`) & pruned `pr-bulk-1`; fast-forwarded `main`/`origin/main` to `45c203c`. `mamcjr` asked to split `#853`–`#856` into single-concern PRs (bug fixes first). |
| `2026-12-27` | `v0.9.2-beta` (`upstream/main` +4) | `39d3132` (`285c09c`) | `285c09c` (`upstream/main`) | Fast-forwarded `main` & `origin/main` to `285c09c` (`#847`, `#848`); 5-PR bulk wave `#852`–`#856` open & `MERGEABLE`; **watch `upstream/fix/pipeline-cache-limit` (`05b491f`)** for overlap with `#852`; retired Odin 3 & OP13, pruned 22 worktrees (`~57+ GiB`). |
| `2026-12-25..26` | `v0.9.2-beta` | `39d3132` (`285c09c`) | `6096566` (worktrees on `39d3132`/`285c09c`) | Completed `SM-X730` Stages S10–S13.1 (`dfb395c`, indexed `shader_cache.pack`/`astc_cache.pack` + `romfs` precompiler) and opened 5-PR bulk wave `#852`–`#856`; closed `#586`, `#741`–`#743`. |
| `2026-12-10..22` | `v0.6.4-beta`..`v0.9.0-beta` | `6096566`..`24a6a5c` | `6096566` (`v0.6.4-beta+38`) | Merged `#739` (`loading-screen-aspect`) and `#740` (`adreno-multiwindow-gheap-272`); completed `SM-X730` S5–S8 (`4ae58b6`, `d123299`, root retired `2026-12-14`) and `PLG110` S9 Gate A–C (`ebbd7d7`). |
| `2026-12-03..04` | `v0.6.2-beta` (`v0.6.1-beta` pinned) | `f148bf57` (`v0.6.1`) | `f148bf57` (`v0.6.1-beta`) | Merged `#529`/`#543`/`#579`; finished Odin 3 Stage H (`3f420b7`); completed `SM-X730` S0, A1, A2a, S1–S4 (`846d1ed`). |
| `2026-11-01..28` | `v0.2.10`..`v0.5.3-beta` | `4bad6dc`..`9163714` | `9163714` (`v0.5.3-beta`) | Merged `#183`, `#210`, `#245`, `#255`, `#278`, `#315`, `#436`, `#461`, `#475`, `#480`–`#485`, `#504`, `#506`–`#508`, `#531`, `#534`, `#537`, `#545`; Odin 3 Stages A–G. |

Full 83-row historical release-check polling log (2026-10-31 to 2026-11-16): `.mali/archive/release-checks-2026-10-to-11.md`.

## 3. Active & Parked Engineering Initiatives

### A. Upstream PR Wave (`#852` Merged -> Phase 2 Single-Concern Split: Wave 2A `#866`–`#868` Open)
- **Merged Upstream (`v0.4.5-beta`–`v0.9.3` prep `45c203c`):** `#183`, `#210`, `#245`, `#255`, `#278`, `#315`, `#436`, `#461`, `#475`, `#480`–`#485`, `#504`, `#506`–`#508`, `#529`, `#531`, `#534`, `#537`, `#543`, `#545`, `#579`, `#739`, `#740`, **`#852`** (`ce7a545`, followed by `mamcjr`'s `#861` v2 compressed `shader_cache.pack` overhaul `0c56b20`).
- **Closed / Superseded:** `#518`, `#582`, `#586`, `#741`–`#743`, and bulk PRs **`#853`–`#856`** (closed `2026-12-28` after archiving `archive/20261228/pr-853..856-pre-split` to keep `mamcjr`'s PR queue clean per his split request).
- **Phase 2 Single-Concern Queue (Batches of `2–3` Open PRs at a Time, Zero Unintended `tools/patches.py` / `GAMELIB_ID` Churn):**
  - **Wave 2A — Plain Bug Fixes (`OPEN / MERGEABLE` atop `45c203c`, `0` UI/`GAMELIB_ID`):**
    - **`#866`** (`fix/bc-buffer-to-texture-copy`, `bee20ad`): `#741` CPU-emulated BC buffer-to-texture copy decode + `test_bc_copy.c` (`21/21` Bionic PASS).
    - **`#867`** (`fix/sdl3-audio-stream-recovery`, `2621759`): `#742` Android SDL3 audio disconnect & pause/resume recovery with zombie-device `SDL_INIT_AUDIO` cycling + `test_audio_recovery.c`.
    - **`#868`** (`fix/android-battery-voltage-units`, `18abd1b`): Android battery voltage HAL Volts-vs-mV normalization, SELinux `FileNotFoundException` denial latch, and `uA`/`mA` current latching + `TestBatteryPowerEstimator.java`.
  - **Wave 2B — Focused Zero-UI Perf & Cache PRs (Queued After Wave 2A Review):**
    - **Priority Wave-2 Bugfix PR (`45c203c` Read-Only Audit Finding):** Upstream `45c203c` (post-`#852`) inherited missing Mali-RP hooks vs `dfb395c`: missing `mali_active_pass_note_read()` in `exec.c:texture_info` (`MALI_RP_MERGE_OPT=1` Pause Inventory 3D Link / Quest-List flicker), `6` missing `vk_mali_bar_on_nonfrag_prod()` markers (`9` vs `15`), and missing `vk_mali_rp_flush_clears_for()` in `device.c:backend_present`, `exec.c:scene_upscale`, `textures.c:upload_texture_impl` (`25` vs `32`; `45c203c` is clean on dangling `if`s). Queue as a focused bugfix PR right after `#866`–`#868`.
    - Micro-bugfix follow-up (`PanVK` format-list exclusion + thread-safe `vk_format_filters_linear()` LUT); `SamplerCache`; `O(1)` WT + staggered async tex-hash; `CRC32C fast_hash` & render-thread hotpaths; `BC4` GPU compute decode; **`PR-2B.5` `astc_cache.pack`** (*approved gate: benchmark system `zlib -1` vs vendored `third_party/lz4` before opening, aligning with `#861` compact/cleanup conventions*); signed `40 FPS / 120 Hz` Mali pacer (rebased cleanly over `#860`); dynamic CPU topology (ColorOS `0xf0 -> 0xff` probe) & affinity; thermal ADPF wait-stripping + async align + THP; Native-mode `NEON Yaz0` (`runtime/native.c` only, `0` `GAMELIB_ID` impact); `kernel.c`/`cmdbuf.c` fastpaths; Stage B1 benchmark hardening & janitor.
  - **Wave 2C — Opt-In UI Features (All 12 `i18n_*.inc` incl. `i18n_id.inc`) & Native-First Physics:**
    - `No Game FXAA` + AFBC `Edge AA` + `SGSR1` sharpness; Visual Pack (`Aniso`/`2x Shadow`/`SSAO`/`LOD`) + `16px` scales (`65/68/70/85%`); `HDR10 PQ/scRGB` + Auto PW + unified 64B `vk_present_rotate` (with S14.4 fixes); discrete `5.1 AAudio`; **`PR-2C.5` `physics_190`** (*approved scope: Native-mode only via `runtime/native.c` with zero `tools/patches.py` / `GAMELIB_ID` impact; park `tools/patches.py` Recompiled parity for a future intentional `GAMELIB_ID` release window*).
  - **Wave 3 — Deferred Stage `S15` (`PLG110` / `Mali-G1-Ultra`):** Wide Color Gamut (`Display P3` / `10-bit SDR P3`), Direct `90°/270°` Pre-Rotation + `FP16` post-shaders, and 64-bit `CRC32C` WT filter + G1 pacer hysteresis.

### B. Active Dual-Mali Engineering Roadmap

1. **`[COMPLETE]` Stages I–L.1 (`S13.1` `dfb395c`, `S14` `09b7e33`, `S15` `ec13255`, `S16` `a5cd6b3`, `S16.1` `dff3d52`):**
   - Dual-Mali rollback tiers (`S13.1`–`S15`), `45c203c` rebase (`#861` v2 pack, 12 locales), and Start-Screen AOT PSO v1/v2 (`18,000` PSOs, `24 ms` warm-pipe burst, `Mali r49+ EDS3`) are complete (full evidence in `MALI_PROGRESS.md`).

2. **`[COMPLETE]` Stage L.2–L.3 (`S16.2` `1754e16`, `S16.3` `f3385ff`/`25d636e`) — Zero-Blink AOT v3, Mali-RP Hotfix & `output_scale` Fix:**
   - `S16.2`: `maxwell_infer_attr_kind()` multi-reg + 4-bone `a6` (`0x40`) skinned VS (`mat: 7,400 -> 9,998`), `>= 12 GB` `256 MiB / 24k` tier, `50 ms` warm-shader burst & `300 ms` `Zero-Skip` (`0` skips on `Demo005_0`).
   - `S16.3`: Restored `dfb395c` Mali-RP hooks (fixed Bow+Arrow `f=884` GPU hang & Pause 3D-Link/Quest flicker; `45c203c` audit queued post-Wave-2A), added `rpcompat.c` nested-RP guard, fixed `output_scale.c` `16px` enum checks (`RES_HAS_EXTENDED_SCALES`), and locked `75%` `Aniso 4x` `10-bit P3` preset.

3. **`[COMPLETE]` Stage M (`S17` `482730f`) — Dynamic Korok `40.00 FPS` Lock (`No Game FXAA` WCG/HDR10, Linear 32-bit `RGB10A2` WCG SDR, AOT v4 & Anti-Oscillation ADPF):**
   - Fixed silent `no_game_fxaa=1` bypass failure under `RGBA16F` (`S17.1`), shipped linear 32-bit `RGB10A2` WCG SDR + `AOT v4` 3-way profile parity (`S17.2`), and anti-oscillation `MaliAdpfCtrl` (`S17.3`). 3-lens review, `57/57`+`8/8` Bionic, `0`-warn `IRPGO` deployed on both `SM-X730` (`6df6b915f259`, `40.00 FPS`, `-17.9%` GPU cycles, `OPP 24 988 MHz`, `24k Ready`) and `PLG110` (`ec5fa4c7504f`, `24k Ready`, HDR10 Game FXAA `0.000 ms`, `71/71` saves `0` diffs).

4. **`[COMPLETE]` Stage N (`S18` `a9f281d`) — `SM-X730` `80%` `16:10` Clarity, Foliage Anti-Shimmer, `PRIME_PAIR` Isolation & `exec.c` CPU Hotpath Trim:**
   - Read-only 6-sweep profiling (`.mali/tab-s11/s18_tablet_plan/REPORT.md`) rejected `85%`, selected exact `4/5` `80%` (`RES_Q80`, `2048x1280`) + `Aniso 8x`, and mapped `vk-render` (`52.7%` `sets+pre`, `50%` evicted off `cpu7`).
   - Shipped `S18.1` (`RES_Q80`, `12/12` locales, `menu.mm` `1024B` UTF-8 fix, `uses_discard` `lod_bias_mode=2` `0.0f` floor, `sgsr1` `sqrt` luma + `0.38..0.78` damper + bounded multiplicative luma) and `S18.2` (`PLAT_CPU_AFFINITY_PRIME_PAIR=5` sticky `6-7`/`4-6`/`0-3`, `ds_set_cache.h` `4096x2` `__uint128_t` `MUL+UMULH`, atomic texture fast-skip flags, cached `st.rt_is_rs_out`). 3-lens review (`7` MAJ/`7` MIN fixed), `59/59` Bionic, `0`-warn `ARMv9.2-A IRPGO` (`79d3ff279066`): `40.00 FPS` (`1%/0.1% 38.36/38.15`, `0` `>26.5ms`, `GPU p99 24.05 ms` @ `1196 MHz`), `vk-render 65.6%` (`85.7–93.8%` `X925`, `0%` `A720`, `p99 22.44–22.70 ms` / `19.29` calm at PowerHAL `1.60 GHz`), Visual QA PASS, live `80% + Aniso 8x` INI, `0` AOT re-bake, `107/107` saves & `5/5` cache `0` diffs.

## 4. Completed & Retired Campaigns Index

Detailed historical milestone specifications are archived in `.mali/archive/MALI_PLAN_COMPLETED_2026_10_11.md`; retired Adreno 830 notes live in `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.

| Period | Milestone / Campaign | Pinned SHA / Tag | Outcome & Artifacts |
|---|---|---|---|
| `2026-12-31` | `SM-X730` Stage S18 (`80%` `2048x1280` + `Aniso 8x` + Anti-Shimmer + `PRIME_PAIR` + `exec.c` Trim) | `feat/s16-findx9pro-aot-pso` (`a9f281d`) | **COMPLETE.** 3-lens review, `59/59` Bionic, `0`-warn `ARMv9.2-A IRPGO` (`79d3ff279066`), Korok `40.00 FPS` (`1% 38.36`, `0` `>26.5ms`, `GPU p99 24.05 ms`, `vk-render 65.6%` `6-7` `85.7–93.8%` `X925`), Visual PASS, live `80% + Aniso 8x`, `0` re-bake, `107/107` saves `0` diffs. |
| `2026-12-30` | `PLG110` & `SM-X730` Stage S17 (`No Game FXAA` WCG/HDR10, `RGB10A2` WCG SDR, `AOT v4` `24k`) | `feat/s16-findx9pro-aot-pso` (`482730f`) | **COMPLETE.** `57/57`+`8/8` Bionic, `0`-warn `ARMv9.2-A` (`6df6b915f259`) & `ARMv9.3-A` (`ec5fa4c7504f`) IRPGO, `24k` `Ready`, Game FXAA `0.000 ms`, `SM-X730` `40.00 FPS` `-17.9%` cycles, `PLG110` `85% HDR10 P3` `40 FPS`, `0` save diffs. |
| `2026-12-30` | `SM-X730` Stage S16.3 (Mali-RP Hotfix, `output_scale` Fix & `45c203c` Audit) | `feat/s16-findx9pro-aot-pso` (`25d636e`) | **COMPLETE.** `2`-lens review, `57/57` Bionic, `0`-warn `IRPGO`, Bow+Arrow `0` hang, Pause 12f `0/12` dark, `Demo005_0` PASS, `0` re-bake, `0` save diffs. |
| `2026-12-30` | `SM-X730` Stage S16.2 (`AOT v3` `24k/256 MiB`, 4-Bone VS, `300 ms` Zero-Skip) | `feat/s16-findx9pro-aot-pso` (`1754e16`) | **COMPLETE.** `3`-lens review, `57/57` Bionic, `24,000/24,000` bake (`0` fail), **`0` skips** on `Demo005_0`, `0`-warn `IRPGO`, `109/109` `0` diffs. |
| `2026-12-29` | `SM-X730` Stage S16.1 (`AOT v2` `18k`, `24ms` Burst, `Mali r49+ EDS3`) | `feat/s16-findx9pro-aot-pso` (`dff3d52`) | **COMPLETE.** `18,000/18,000` bake (`0.55 ms` skip), `92.3%` 4-scene hit rate, live `-855 MiB`, `0`-warn `IRPGO`, `107/107` saves `0` diffs. |
| `2026-12-28` | `PLG110` Stage S16 (`45c203c` Rebase + Start-Screen AOT PSO + `EDS3` + `No-Vanish`) | `feat/s16-findx9pro-aot-pso` (`a5cd6b3`) | **COMPLETE.** `3`-lens review, `0`-warn `IRPGO`, `shader_cache.pack` `992 -> 140 MiB` (`-851 MiB`), `6,500/6,500` AOT PSOs (`0` fail, `99.6%` warm), `85% 40 FPS` `+0.8..+2.4` `1% low` vs S15, `71/71` saves `0` diffs. |
| `2026-12-27` | `PLG110` Stage S15 (`Display P3` WCG + Direct Pre-Rotate/FP16/CRC32C) | `feat/s15-findx9pro-wcg-opt` (`ec13255`) | **COMPLETE.** `9/9` Bionic, 3-lens review, `0`-warn `IRPGO`, `85% HDR10 P3` `+3.6..+5.2` `1% low`, `10-bit SDR P3 100% <=3V`, `71/71` saves `0` diffs. |
| `2026-12-27` | `PLG110` Stage S14 (`MT6993` / `Mali-G1-Ultra` Daily Driver) | `feat/s14-findx9pro-g1` (`09b7e33`) | **COMPLETE.** `52/52` Bionic, `0`-warn `IRPGO`, `85% SDR 100% <=3V` / `100% HDR10 (md=1) 40.3 FPS`, `72/72` saves `0` diffs. |
| `2026-12-26..28` | Upstream Bulk Wave (`#852` MERGED; `#853`–`#856` Split Queued) | `ce7a545` / `archive/20261228/pr-852-merged` (`1ea8015`) | **`#852` MERGED** (`+ #861` v2 pack `0c56b20`); `pr-bulk-1` pruned (`38.0 MiB`); `main` synced to `45c203c`; `#853`–`#856` queued for single-concern split per `mamcjr`. |
| `2026-12-25..26` | `SM-X730` Stages S10–S13.1 (`v0.9.2-beta` unrooted) | `archive/20261226/s13.1-pack-polish` (`dfb395c`) | **COMPLETE.** Indexed packs, `romfs` precompiler, async tex-hash, thermal ADPF/pacer, `55/55` Bionic. |
| `2026-12-14..20` | `SM-X730` Stage S8 (B1 bench) & `PLG110` Stage S9 | `archive/20261227/{s8-benchmark-v3,s9-oppo-x9pro}` | **COMPLETE.** B1 lockdown (`d123299`); `PLG110` `MT6993`/`r54p1` bring-up & 24-scene matrix (`ebbd7d7`). |
| `2026-12-04..14` | `SM-X730` Stages S0–S7 (Silicon R&D -> unrooted retire) | `archive/20261214/s7-ultra-stock` (`4ae58b6`) | **COMPLETE.** ROAA, CSF barriers, ARMv9.2-A PGO, HDR10 PQ, Edge AA, Auto PW, 5.1 AAudio. |
| `2026-11-25..12-03` | **RETIRED:** AYN Odin 3 (`SM8750`) Stages A–H | `archive/20261210/odin3-local-ultra` (`3f420b7`) | **COMPLETE / RETIRED (`2026-12-27`).** `12/12` `1080p 40 FPS Ultra`, GPL, `1.9.0` physics, NEON `Yaz0`. |
| `2026-11-05..22` | **RETIRED:** OnePlus 13 (`CPH2653`) Turnip Reference | `archive/20261210/op13-turnip-opt` (`7f4cc9a`) | **COMPLETE / RETIRED (`2026-12-27`).** Turnip V38 baseline & render-thread hotpath validation. |
| `2026-10-30..11-24` | M1–M10, `v0.2.5`–`v0.4.13-beta` & PRs `#183`–`#545` | `4acbf40`..`c5b19bd` | **COMPLETE.** 18+ merged PRs (pacer, BC shadow/ASTC, benchmark, soft_linear, gyro, ROAA/RP). |
