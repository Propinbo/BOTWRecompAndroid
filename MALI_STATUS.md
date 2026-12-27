# BOTWRecompAndroid Platform Status

Last updated: `2026-12-27` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main` & fork `main`:** Synced to `285c09c` (`v0.9.2-beta` `39d3132` + 4 commits incl. `#847`, `#848`; `origin/main` fast-forwarded `2026-12-27`). Watch `upstream/fix/pipeline-cache-limit` (`05b491f`) for `#852` overlap.
- **Open Upstream PRs (`5/5 MERGEABLE`):** `#852`–`#856` atop `285c09c` (`0` conflicts across `10/10` pairwise & 5-way union `0b49869d`, `52/52` S14 Bionic PASS on `PLG110`). Stage S14 live-hardware fixes + Stage S14.4 HDR10/colorimetry/readback/PQ-shader/3-lens review hardening pushed into `#854` (`8dac006`), `#855` (`5f9e807`), and `#856` (`68a138a`).
- **Key Archive Tags:** `archive/20261226/s13.1-pack-polish` (`dfb395c`), `archive/20261227/{s8-benchmark-v3,s9-oppo-x9pro,pr-586-final,pr-w1-*}`, `archive/20261210/odin3-local-ultra` (`3f420b7`).

## Active Worktrees (`8` linked + root)

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `285c09c` | Synced `upstream/main` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s15-findx9pro-wcg-opt` | `feat/s15-findx9pro-wcg-opt` | `ec13255` | **Stage S15 `PLG110` Daily Driver** (WCG `HDR10`+`10-bit SDR P3`, Direct Pre-Rotate `90/270`, `FP16` post-shaders, 64-bit `CRC32C` WT, GPU-bound pacer, fresh 7-scene `ThinLTO+IRPGO`) |
| `.mali/worktrees/s14-findx9pro-g1` | `feat/s14-findx9pro-g1` | `ed9bb31` | Stage S14.4 `PLG110` rollback baseline (untouched) |
| `.mali/worktrees/s13-pack-precompile` | `feat/mali-s13-pack-precompile` | `dfb395c` | **Stage S13.1 `SM-X730` Daily Driver** (warm build; `SHPKIDX1`/`APKIDX1` packs, `romfs` precompiler) |
| `.mali/worktrees/pr-bulk-1-shaders-packs-mali-rp` | `feat/bulk-1-shaders-packs-mali-rp` | `1ea8015` | Open PR `#852` (Shaders, packs, precompiler, ROAA, Mali RP/CSF) |
| `.mali/worktrees/pr-bulk-2-astc-pack-wt-texhash-hotpaths` | `feat/bulk-2-astc-pack-wt-texhash-hotpaths` | `d1477c1` | Open PR `#853` (`LZ4 astc_cache.pack`, BC4 compute, `O(1)` WT, async tex-hash) |
| `.mali/worktrees/pr-bulk-3-pacing-physics-adpf-affinity` | `feat/bulk-3-pacing-physics-adpf-affinity` | `8dac006` | Open PR `#854` (`40 FPS` pacer, `1.9.0` physics, `Yaz0`, thermal ADPF, ColorOS affinity) |
| `.mali/worktrees/pr-bulk-4-hdr10-visuals-edgeaa-audio51` | `feat/bulk-4-hdr10-visuals-edgeaa-audio51` | `5f9e807` | Open PR `#855` (`HDR10`/ProXDR `[203,275]` `md=1`, `linear_srgb`, 0-pow SGSR1, aniso/SSAO, `5.1` AAudio) |
| `.mali/worktrees/pr-bulk-5-benchmark-b1-hardening` | `feat/bulk-5-benchmark-b1-hardening` | `68a138a` | Open PR `#856` (Stage B1 benchmark hardening, USB power/THP guard & unrooted janitor) |

## Physical Devices & Backup Guards (Unrooted Dual-Mali)

| Device | Role | GPU / Driver | Installed App & Verified State |
|---|---|---|---|
| **OPPO Find X9 Pro (`PLG110`)** *(unrooted)* | **Primary (R&D & Daily)** | `Mali-G1-Ultra MC12` (`0xe8800010`, `r54p1-707b555`, `MT6993`) | **`s15-092-findx9pro`** (`ec13255`, APK `b48d2557e8dc`, `0`-warn `IRPGO`); `color_gamut=p3_natural`, `no_game_fxaa=1`; `shader_cache.pack` (`980.2 MiB`), `pipe_manifest.bin` (`1,824` rec, `0` uncomp); `85% HDR10 P3` Kakariko `40.24` (`1% 34.66`, `<=3V 97.8%`), Zora `40.11` (`33.68`, `96.3%`), Korok `39.98` (`96.2%`), Eldin `40.33` (`RT 15.77/20.73 ms`, `90.9%`); `10-bit SDR P3` `100% <=3V` (`1% 39.11–39.47`, `DEVICE DISPLAY_P3`); `100% HDR10 P3` Kakariko `40.33` (`37.51`); `71/71` saves + root INI `0` diffs vs `2026-12-27/findx9pro` |
| **Tab S11 (`SM-X730`)** *(unrooted)* | **Protected Secondary** | `Mali-G925` (`r49p1`, `MT6991`) | **`s13.1-pack-polish`** (`dfb395c`, APK `16991510c0fa`); `shader_cache.pack` (`989.3 MiB`, `2.7 ms`) + `astc_cache.pack` (`71.8 MiB`, `0.5 ms`) + `0.55 ms` fast-skip; `96/96` saves `0` diffs vs `2026-12-25-s13-pre/tabs11` |

*Retired (`2026-12-27`):* AYN Odin 3 (`SM8750`, `3f420b7`) & OnePlus 13 (`CPH2653`); Adreno 830 notes in `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.

## Active Priorities & Latest Progress

- **Next Priority (Upstream PR Sync):** Monitor upstream maintainer review on `#852`–`#856` and watch `upstream/fix/pipeline-cache-limit` (`05b491f`) for `#852` overlap.
- **Latest (`MALI_PROGRESS.md`):** `oppo-plg110-stage-s15-wcg-and-opt`, `oppo-plg110-stage-s14-4-hdr10-fix-and-pr855`, `pr-bulk-092-s14-backports`, `oppo-plg110-stage-s14-findx9pro-g1`, `workspace-cleanup-and-dual-mali-pivot`, `pr-bulk-092-upstream-wave`.
