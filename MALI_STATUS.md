# BOTWRecompAndroid Platform Status

Last updated: `2026-12-27` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main` & fork `main`:** Synced to `285c09c` (`v0.9.2-beta` `39d3132` + 4 commits incl. `#847`, `#848`; `origin/main` fast-forwarded `2026-12-27`). Watch `upstream/fix/pipeline-cache-limit` (`05b491f`) for `#852` overlap.
- **Open Upstream PRs (`5/5 MERGEABLE`):** `#852`–`#856` atop `285c09c` (`0` conflicts, `37/37` Bionic PASS). **Action needed before merge:** backport 5 Stage S14 bugs found live on `PLG110` into `#854`/`#855`/`#856` (`FindClass` crash, `want_fifo120` recreate loop, dropped pacer/ADPF/wait-strip call sites, `VK_EXT_hdr_metadata` UAF, USB 1 Hz `read_power` stall).
- **Key Archive Tags:** `archive/20261226/s13.1-pack-polish` (`dfb395c`), `archive/20261227/{s8-benchmark-v3,s9-oppo-x9pro,pr-586-final,pr-w1-*}`, `archive/20261210/odin3-local-ultra` (`3f420b7`).

## Active Worktrees (`7` linked + root)

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `285c09c` | Synced `upstream/main` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s14-findx9pro-g1` | `feat/s14-findx9pro-g1` | `09b7e33` | **Stage S14 `PLG110` Daily Driver** (`dccf6d4b` + D9500 `ThinLTO+IRPGO`, ColorOS `0xf0->0xff`, `HDR md=1`, `WT=256`) |
| `.mali/worktrees/s13-pack-precompile` | `feat/mali-s13-pack-precompile` | `dfb395c` | **Stage S13.1 `SM-X730` Daily Driver** (warm build; `SHPKIDX1`/`APKIDX1` packs, `romfs` precompiler) |
| `.mali/worktrees/pr-bulk-1-shaders-packs-mali-rp` | `feat/bulk-1-shaders-packs-mali-rp` | `1ea8015` | Open PR `#852` (Shaders, packs, precompiler, ROAA, Mali RP/CSF) |
| `.mali/worktrees/pr-bulk-2-astc-pack-wt-texhash-hotpaths` | `feat/bulk-2-astc-pack-wt-texhash-hotpaths` | `d1477c1` | Open PR `#853` (`LZ4 astc_cache.pack`, BC4 compute, `O(1)` WT, async tex-hash) |
| `.mali/worktrees/pr-bulk-3-pacing-physics-adpf-affinity` | `feat/bulk-3-pacing-physics-adpf-affinity` | `e1e6dbb` | Open PR `#854` (`40 FPS` pacer, `1.9.0` physics, `Yaz0`, thermal ADPF, affinity) |
| `.mali/worktrees/pr-bulk-4-hdr10-visuals-edgeaa-audio51` | `feat/bulk-4-hdr10-visuals-edgeaa-audio51` | `6f29881` | Open PR `#855` (`HDR10`/ProXDR, `vk_present_rotate`, Edge AA, `5.1` AAudio) |
| `.mali/worktrees/pr-bulk-5-benchmark-b1-hardening` | `feat/bulk-5-benchmark-b1-hardening` | `47084a9` | Open PR `#856` (Stage B1 benchmark hardening & unrooted janitor) |

## Physical Devices & Backup Guards (Unrooted Dual-Mali)

| Device | Role | GPU / Driver | Installed App & Verified State |
|---|---|---|---|
| **OPPO Find X9 Pro (`PLG110`)** *(unrooted)* | **Primary (R&D & Daily)** | `Mali-G1-Ultra MC12` (`0xe8800010`, `r54p1-707b555`, `MT6993`) | **`s14-092-findx9pro`** (`09b7e33`, APK `95e0f5506bb4`, `0`-warn `IRPGO`); `shader_cache.pack` (`951.3 MiB`, `3.3 ms`) + `astc_cache.pack` (`173.5 MiB`, `0.3 ms`) + `7,459` loose `spirv` cleaned; `40 FPS` `85% SDR` `100.0% <=3V` / `100% HDR10 (md=1)` `40.3 FPS` (`0` skip); `72/72` saves `0` diffs vs `2026-12-27/findx9pro` |
| **Tab S11 (`SM-X730`)** *(unrooted)* | **Protected Secondary** | `Mali-G925` (`r49p1`, `MT6991`) | **`s13.1-pack-polish`** (`dfb395c`, APK `16991510c0fa`); `shader_cache.pack` (`989.3 MiB`, `2.7 ms`) + `astc_cache.pack` (`71.8 MiB`, `0.5 ms`) + `0.55 ms` fast-skip; `96/96` saves `0` diffs vs `2026-12-25-s13-pre/tabs11` |

*Retired (`2026-12-27`):* AYN Odin 3 (`SM8750`, `3f420b7`) & OnePlus 13 (`CPH2653`); Adreno 830 notes in `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.

## Active Priorities & Latest Progress

- **Next Priority (Upstream PR Sync):** Backport the 5 Stage S14 live-hardware bug fixes into open PRs `#854`, `#855`, `#856` (plus multi-agent pre-PR review) and monitor `upstream/fix/pipeline-cache-limit` (`05b491f`) for `#852`.
- **Latest (`MALI_PROGRESS.md`):** `oppo-plg110-stage-s14-findx9pro-g1`, `workspace-cleanup-and-dual-mali-pivot`, `pr-bulk-092-upstream-wave`, `sm-x730-stage-s13-pack-precompile`, `sm-x730-stage-s12-texhash-smooth`, `sm-x730-stage-s11-tabs11-pacing-vrs`.
