# BOTWRecompAndroid Platform Status

Last updated: `2026-12-30` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main` & fork `main`:** Synced to `45c203c` (`v0.9.2-beta` `39d3132` + `#847`, `#848`, `#858`–`#860`, **merged `#852` `ce7a545`**, `#861` v2 compressed `shader_cache.pack` `0c56b20`, `#843` `i18n_id.inc`, `#862`; `upstream/rel/0.9.3` staged `c744b6a`).
- **Upstream PR Wave (Phase 2 — Wave 2A Open, `#853`–`#856` Closed):**
  - **Open Wave 2A (`MERGEABLE` vs `45c203c`, `0` conflicts/UI/`GAMELIB_ID`):** `#866` (`bee20ad`, BC buf->tex copy), `#867` (`2621759`, SDL3 audio recovery), `#868` (`18abd1b`, battery voltage HAL).
  - **Closed Pre-Split:** `#853`–`#856` tagged `archive/20261228/pr-853..856-pre-split` (sources kept read-only for Wave 2B/2C).
- **Key Archive Tags:** `archive/20261228/{pr-852-merged,pr-853..856-pre-split}`, `archive/20261226/s13.1-pack-polish` (`dfb395c`), `archive/20261227/{s8-benchmark-v3,s9-oppo-x9pro,pr-586-final,pr-w1-*}`.

## Active Worktrees (`11` linked + root)

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `45c203c` | `upstream/main` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s16-findx9pro-aot-pso` | `feat/s16-findx9pro-aot-pso` | `482730f` | **Stage S17 Dual-Mali Daily Driver** (`45c203c`, v2 pack, AOT v4 `24k/256 MiB`, Zero-Skip, S16.3 Mali-RP + S17 WCG/HDR10 No-Game-FXAA, linear 32-bit `RGB10A2` WCG SDR, anti-oscillation 40 FPS ADPF) |
| `.mali/worktrees/pr-2a-1-bc-copy` | `fix/bc-buffer-to-texture-copy` | `bee20ad` | **Open PR `#866`** (`#741` BC buf->tex copy) |
| `.mali/worktrees/pr-2a-2-audio-recovery` | `fix/sdl3-audio-stream-recovery` | `2621759` | **Open PR `#867`** (`#742` SDL3 audio recovery) |
| `.mali/worktrees/pr-2a-3-battery-voltage` | `fix/android-battery-voltage-units` | `18abd1b` | **Open PR `#868`** (battery voltage HAL) |
| `.mali/worktrees/s15-findx9pro-wcg-opt` | `feat/s15-findx9pro-wcg-opt` | `ec13255` | Stage S15 `PLG110` rollback (untouched) |
| `.mali/worktrees/s14-findx9pro-g1` | `feat/s14-findx9pro-g1` | `ed9bb31` | Stage S14.4 `PLG110` rollback (untouched) |
| `.mali/worktrees/s13-pack-precompile` | `feat/mali-s13-pack-precompile` | `dfb395c` | **Stage S13.1 `SM-X730` Daily Driver** (`SHPKIDX1`/`APKIDX1`) |
| `.mali/worktrees/pr-bulk-{2..5}-*` | `feat/bulk-{2..5}-*` | `d1477c1`..`68a138a` | Closed `#853`–`#856` read-only sources (Wave 2B/2C) |

## Physical Devices & Backup Guards (Unrooted Dual-Mali)

| Device | Role | GPU / Driver | Installed App & Verified State |
|---|---|---|---|
| **OPPO Find X9 Pro (`PLG110`)** *(unrooted)* | **Primary (R&D & Daily)** | `Mali-G1-Ultra MC12` (`0xe8800010`, `r54p1-707b555`, `MT6993`) | **`s16-093-findx9pro`** (`a5cd6b3`, APK `f91ae836f8d8`, `0`-warn `IRPGO`); `0` `_bench_*`; `shader_cache.pack` v2 `140.3 MiB` (`-851 MiB`, `3.7 ms`), `pipe_manifest` `6,500` (`uncompiled=0`), `vk_pipelines` `122.0 MiB`, `astc` `216 MiB`; `71/71` saves `0` SHA diffs |
| **Tab S11 (`SM-X730`)** *(unrooted)* | **Secondary (Upgraded)** | `Mali-G925` (`r49p1`, `MT6991`) | **`s17-093-tabs11`** (`482730f`, `6df6b915f259`, `0`-warn `ARMv9.2-A IRPGO`); `0` `_bench_*`; `Ready · 24,000` (`195.2 MiB`, `epoch=0x04ec61c1`, `uncompiled=0`); dynamic Korok Center `40.00 FPS` (`1% 38.00 / 0.1% 37.04`, `0` 30-FPS drops, `OPP 24 988 MHz` flat = `-17.9%` GPU cycles, `vk-render p99 24.94 ms`); `110/110` saves+INI+ASTC `0` diffs |

*Retired (`2026-12-27`):* Odin 3 (`3f420b7`) & OP13 (`CPH2653`) -> `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.

## Active Priorities & Latest Progress

- **Next Priority:** When `PLG110` reconnects, run 1-step `ARMv9.3-A` `ThinLTO+IRPGO` rebuild from `482730f` (`LARECOMP_DIMENSITY9500_SILICON=ON`) to deploy unified Stage `S16.3 + S17` (AOT v4 + Zero-Skip + Bow-hang/Pause-flicker + `No Game FXAA` HDR10/WCG fix + linear `RGB10A2` WCG SDR + anti-oscillation 40 FPS ADPF) onto `Find X9 Pro`; track `mamcjr` review on Wave 2A (`#866`–`#868`) and open priority Wave-2 bugfix PR for `45c203c` missing Mali-RP hooks once Wave 2A clears.
- **Latest (`MALI_PROGRESS.md`):** `sm-x730-stage-s17-korok-40fps-lock`, `sm-x730-stage-s16-3-mali-rp-hotfix`, `sm-x730-stage-s16-2-zero-blink-aot`, `sm-x730-stage-s16-1-zero-vanish-aot`, `oppo-plg110-stage-s16-aot-pso`.
