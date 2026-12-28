# BOTWRecompAndroid Platform Status

Last updated: `2026-12-28` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main` & fork `main`:** Synced to `45c203c` (`v0.9.2-beta` `39d3132` + `#847`, `#848`, `#858`–`#860`, **merged `#852` `ce7a545`**, `#861` v2 compressed `shader_cache.pack` `0c56b20`, `#843` `i18n_id.inc`, `#862`; `upstream/rel/0.9.3` staged `c744b6a`).
- **Upstream PR Wave (Phase 2 — Wave 2A Open, `#853`–`#856` Closed Cleanly):**
  - **Open Wave 2A (`MERGEABLE / CLEAN` vs `45c203c`, `0` pairwise/3-way conflicts, `0` UI/`GAMELIB_ID`):**
    - **`#866`** (`fix/bc-buffer-to-texture-copy`, `bee20ad`): `#741` CPU-emulated BC buffer-to-texture copy decode (`+318/-24`).
    - **`#867`** (`fix/sdl3-audio-stream-recovery`, `2621759`): `#742` Android SDL3 audio stream disconnect & pause/resume recovery (`+822/-33`).
    - **`#868`** (`fix/android-battery-voltage-units`, `18abd1b`): Android battery voltage HAL normalization (Volts vs mV) & current-unit latching (`+342/-3`).
  - **Closed & Archived Pre-Split:** `#853`–`#856` closed with transition links to `#866`–`#868`; tagged `archive/20261228/pr-853..856-pre-split` (source worktrees kept read-only for Wave 2B/2C extraction).
- **Key Archive Tags:** `archive/20261228/{pr-852-merged,pr-853..856-pre-split}`, `archive/20261226/s13.1-pack-polish` (`dfb395c`), `archive/20261227/{s8-benchmark-v3,s9-oppo-x9pro,pr-586-final,pr-w1-*}`.

## Active Worktrees (`10` linked + root)

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `45c203c` | Synced `upstream/main` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/pr-2a-1-bc-copy` | `fix/bc-buffer-to-texture-copy` | `bee20ad` | **Open PR `#866`** (`#741` BC buf->tex copy) |
| `.mali/worktrees/pr-2a-2-audio-recovery` | `fix/sdl3-audio-stream-recovery` | `2621759` | **Open PR `#867`** (`#742` SDL3 audio recovery) |
| `.mali/worktrees/pr-2a-3-battery-voltage` | `fix/android-battery-voltage-units` | `18abd1b` | **Open PR `#868`** (Android battery voltage HAL) |
| `.mali/worktrees/s15-findx9pro-wcg-opt` | `feat/s15-findx9pro-wcg-opt` | `ec13255` | **Stage S15 `PLG110` Daily Driver** (WCG `HDR10`+`10-bit SDR P3`, Direct Pre-Rotate, `FP16` post, `CRC32C` WT, 7-scene `IRPGO`) |
| `.mali/worktrees/s14-findx9pro-g1` | `feat/s14-findx9pro-g1` | `ed9bb31` | Stage S14.4 `PLG110` rollback baseline (untouched) |
| `.mali/worktrees/s13-pack-precompile` | `feat/mali-s13-pack-precompile` | `dfb395c` | **Stage S13.1 `SM-X730` Daily Driver** (`SHPKIDX1`/`APKIDX1` packs, `romfs` precompiler) |
| `.mali/worktrees/pr-bulk-{2..5}-*` | `feat/bulk-{2..5}-*` | `d1477c1`..`68a138a` | Closed `#853`–`#856` read-only extraction sources for Wave 2B/2C |

## Physical Devices & Backup Guards (Unrooted Dual-Mali)

| Device | Role | GPU / Driver | Installed App & Verified State |
|---|---|---|---|
| **OPPO Find X9 Pro (`PLG110`)** *(unrooted)* | **Primary (R&D & Daily)** | `Mali-G1-Ultra MC12` (`0xe8800010`, `r54p1-707b555`, `MT6993`) | **`s15-092-findx9pro`** (`ec13255`, APK `b48d2557e8dc`, restored after Wave 2A runs); `0` `_bench_*`; `v190/cache/` untouched (`shader_cache.pack` `991.6 MiB`, `astc_cache.pack` `215.8 MiB`, `pipe_manifest.bin` `1.39 MiB`); `71/71` saves + `2/2` live INIs `0` SHA-256 diffs |
| **Tab S11 (`SM-X730`)** *(unrooted)* | **Protected Secondary** | `Mali-G925` (`r49p1`, `MT6991`) | **`s13.1-pack-polish`** (`dfb395c`, APK `16991510c0fa`); `shader_cache.pack` (`989.3 MiB`, `2.7 ms`) + `astc_cache.pack` (`71.8 MiB`, `0.5 ms`) + `0.55 ms` fast-skip; `96/96` saves `0` diffs vs `2026-12-25-s13-pre/tabs11` |

*Retired (`2026-12-27`):* AYN Odin 3 (`SM8750`, `3f420b7`) & OnePlus 13 (`CPH2653`); Adreno 830 notes in `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.

## Active Priorities & Latest Progress

- **Next Priority:** Track `mamcjr` review on Wave 2A (`#866`–`#868`); once reviewed/merged, launch first Wave 2B micro-batch (PanVK/`vk_format_filters_linear` micro-PR, `SamplerCache`, `O(1)` WT + staggered async tex-hash) keeping `<=3` open PRs at a time.
- **Latest (`MALI_PROGRESS.md`):** `pr-wave-2a-plain-bugfixes`, `pr-852-merged-and-upstream-sync`, `oppo-plg110-stage-s15-wcg-and-opt`, `oppo-plg110-stage-s14-4-hdr10-fix-and-pr855`, `pr-bulk-092-s14-backports`.
