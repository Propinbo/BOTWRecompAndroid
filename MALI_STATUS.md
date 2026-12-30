# BOTWRecompAndroid Platform Status

Last updated: `2026-12-30` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main` & fork `main`:** Synced to `45c203c` (`v0.9.2-beta` `39d3132` + `#847`, `#848`, `#858`–`#860`, **merged `#852` `ce7a545`**, `#861` v2 compressed `shader_cache.pack` `0c56b20`, `#843` `i18n_id.inc`, `#862`; `upstream/rel/0.9.3` staged `c744b6a`).
- **Upstream PR Wave (Phase 2 — Wave 2A Open, `#853`–`#856` Closed Cleanly):**
  - **Open Wave 2A (`MERGEABLE / CLEAN` vs `45c203c`, `0` pairwise/3-way conflicts, `0` UI/`GAMELIB_ID`):**
    - **`#866`** (`fix/bc-buffer-to-texture-copy`, `bee20ad`): `#741` CPU-emulated BC buffer-to-texture copy decode (`+318/-24`).
    - **`#867`** (`fix/sdl3-audio-stream-recovery`, `2621759`): `#742` Android SDL3 audio stream disconnect & pause/resume recovery (`+822/-33`).
    - **`#868`** (`fix/android-battery-voltage-units`, `18abd1b`): Android battery voltage HAL normalization (Volts vs mV) & current-unit latching (`+342/-3`).
  - **Closed & Archived Pre-Split:** `#853`–`#856` closed with transition links to `#866`–`#868`; tagged `archive/20261228/pr-853..856-pre-split` (source worktrees kept read-only for Wave 2B/2C extraction).
- **Key Archive Tags:** `archive/20261228/{pr-852-merged,pr-853..856-pre-split}`, `archive/20261226/s13.1-pack-polish` (`dfb395c`), `archive/20261227/{s8-benchmark-v3,s9-oppo-x9pro,pr-586-final,pr-w1-*}`.

## Active Worktrees (`11` linked + root)

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `45c203c` | `upstream/main` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s16-findx9pro-aot-pso` | `feat/s16-findx9pro-aot-pso` | `1754e16` | **Stage S16.2 Dual-Mali Daily Driver** (`45c203c`, v2 pack, AOT v3 `24k/256 MiB`, `50 ms` warm-shader, `300 ms` Zero-Skip, S15 WCG) |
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
| **Tab S11 (`SM-X730`)** *(unrooted)* | **Secondary (Upgraded)** | `Mali-G925` (`r49p1`, `MT6991`) | **`s16_2-093-tabs11`** (`1754e16`, `2cb256219114`, `0`-warn `ARMv9.2-A IRPGO`); `0` `_bench_*`; `shader` v2 `157.7 MiB`, `manifest` `23,992` (`Ready`), `vk_pipelines` `195.4 MiB`, `astc` `171.0 MiB`, `0.72 ms` skip, `0` skips on `Demo005_0`; `109/109` `0` diffs vs `2026-12-30` |

*Retired (`2026-12-27`):* Odin 3 (`3f420b7`) & OP13 (`CPH2653`) -> `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.

## Active Priorities & Latest Progress

- **Next Priority:** When `PLG110` reconnects, run 1-step `ARMv9.3-A` `ThinLTO+IRPGO` rebuild from `1754e16` (`LARECOMP_DIMENSITY9500_SILICON=ON`) to sync Stage `S16.2` (`256 MiB / 24k` AOT v3, `50 ms` warm-shader burst, `300 ms` Zero-Skip) onto `Find X9 Pro`; track `mamcjr` review on Wave 2A (`#866`–`#868`) and prepare Wave 2B micro-batch (`<=3` open PRs).
- **Latest (`MALI_PROGRESS.md`):** `sm-x730-stage-s16-2-zero-blink-aot`, `sm-x730-stage-s16-1-zero-vanish-aot`, `oppo-plg110-stage-s16-aot-pso`, `pr-wave-2a-plain-bugfixes`, `pr-852-merged-and-upstream-sync`.
