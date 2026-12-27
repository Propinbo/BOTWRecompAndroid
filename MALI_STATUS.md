# BOTWRecompAndroid Platform Status

Last updated: `2026-12-27` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main` & fork `main`:** Synced to `285c09c` (`v0.9.2-beta` `39d3132` + 4 commits incl. `#847`, `#848`; `origin/main` fast-forwarded `2026-12-27`). Watch `upstream/fix/pipeline-cache-limit` (`05b491f`) for `#852` overlap.
- **Open Upstream PRs (`5/5 MERGEABLE`):** `#852`–`#856` atop `285c09c` (`0` conflicts, `37/37` Bionic PASS).
- **Key Archive Tags:** `archive/20261226/s13.1-pack-polish` (`dfb395c`), `archive/20261227/{s8-benchmark-v3,s9-oppo-x9pro,pr-586-final,pr-w1-*}`, `archive/20261210/odin3-local-ultra` (`3f420b7`).

## Active Worktrees (`6` linked + root; `22` pruned `2026-12-27`)

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `285c09c` | Synced `upstream/main` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s13-pack-precompile` | `feat/mali-s13-pack-precompile` | `dfb395c` | **Stage S13.1 Daily Driver** (warm build; `SHPKIDX1`/`APKIDX1` packs, `romfs` precompiler, `D9500` profile) |
| `.mali/worktrees/pr-bulk-1-shaders-packs-mali-rp` | `feat/bulk-1-shaders-packs-mali-rp` | `1ea8015` | Open PR `#852` (Shaders, packs, precompiler, ROAA, Mali RP/CSF) |
| `.mali/worktrees/pr-bulk-2-astc-pack-wt-texhash-hotpaths` | `feat/bulk-2-astc-pack-wt-texhash-hotpaths` | `d1477c1` | Open PR `#853` (`LZ4 astc_cache.pack`, BC4 compute, `O(1)` WT, async tex-hash) |
| `.mali/worktrees/pr-bulk-3-pacing-physics-adpf-affinity` | `feat/bulk-3-pacing-physics-adpf-affinity` | `e1e6dbb` | Open PR `#854` (`40 FPS` pacer, `1.9.0` physics, `Yaz0`, thermal ADPF, affinity) |
| `.mali/worktrees/pr-bulk-4-hdr10-visuals-edgeaa-audio51` | `feat/bulk-4-hdr10-visuals-edgeaa-audio51` | `6f29881` | Open PR `#855` (`HDR10`/ProXDR, `vk_present_rotate`, Edge AA, `5.1` AAudio) |
| `.mali/worktrees/pr-bulk-5-benchmark-b1-hardening` | `feat/bulk-5-benchmark-b1-hardening` | `47084a9` | Open PR `#856` (Stage B1 benchmark hardening & unrooted janitor) |

## Physical Devices & Backup Guards (Unrooted Dual-Mali)

| Device | Role | GPU / Driver | Installed App & Verified State |
|---|---|---|---|
| **OPPO Find X9 Pro (`PLG110`)** *(unrooted)* | **Primary (R&D)** | `Mali-G1-Ultra MC12` (`0xe8800010`, `r54p1`, `MT6993`) | **`s9-gateb-d9500`** (`ebbd7d7`, `.mali/apk/s9-oppo-x9pro/BOTWRecompAndroid-s9-gateb-d9500.apk`); Android 17 / ColorOS 17 `2772x1272 @ 120 Hz` (`transform 0x2`); ready for Stage S14 (`S13.1+` bring-up) |
| **Tab S11 (`SM-X730`)** *(unrooted)* | **Protected Secondary** | `Mali-G925` (`r49p1`, `MT6991`) | **`s13.1-pack-polish`** (`dfb395c`, APK `16991510c0fa`); `shader_cache.pack` (`989.3 MiB`, `2.7 ms`) + `astc_cache.pack` (`71.8 MiB`, `0.5 ms`) + `0.55 ms` fast-skip; `96/96` saves `0` diffs vs `2026-12-25-s13-pre/tabs11` |

*Retired (`2026-12-27`):* AYN Odin 3 (`SM8750`, Stage H `3f420b7`, tag `archive/20261210/odin3-local-ultra`) and OnePlus 13 (`CPH2653`, tag `archive/20261210/op13-turnip-opt`); Adreno 830 notes archived in `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`. Backups preserved in `.mali/user-backup/` (`51` entries).

## Active Priorities & Latest Progress

- **Next Priority (Stage S14 — `PLG110`):** Port `S13.1` (`dfb395c`) + `-DLARECOMP_DIMENSITY9500_SILICON=ON` + fresh `MT6993` `IRPGO` onto OPPO Find X9 Pro, audit `Mali-G1-Ultra` `r54p1` paths, and lift `40 FPS` `1% low` (`29.7–30.4` in S9) at native `2772x1272`.
- **Open Upstream Wave:** Monitor `#852`–`#856` reviews and `upstream/fix/pipeline-cache-limit` (`05b491f`).
- **Latest (`MALI_PROGRESS.md`):** `workspace-cleanup-and-dual-mali-pivot`, `pr-bulk-092-upstream-wave`, `sm-x730-stage-s13-pack-precompile`, `sm-x730-stage-s12-texhash-smooth`, `sm-x730-stage-s11-tabs11-pacing-vrs`, `oppo-plg110-stage-s9-d9500-baseline`.
