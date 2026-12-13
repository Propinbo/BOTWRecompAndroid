# BOTWRecompAndroid Platform Status

Last updated: `2026-12-13` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main`:** `ddd35eceea43c92672aec123cc3d50f9e5464c6c` (`v0.7.1-beta`; PR wave off `d97e093` `v0.7.0-beta+1`, `0` conflicts).
- **Root `main`:** `6096566e` (`v0.6.4-beta+38` local base); tags `backup/pre-odin3-pivot` (`208746b`), `backup/pre-odin3-pivot-mali-40fps` (`109f6d7`), `archive/20261213/pr-586-pre-v070` (`40ccf68`), `archive/20261213/s6-v071-lecture-visuals` (`0affee2`).

## Active Worktrees & Branches

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `6096566` | `v0.6.4-beta+38` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s6-v071-lecture-visuals` | `feat/mali-s6-v071-lecture-visuals` | `0affee2` | **`s6-v071` Daily Driver** (`v0.7.1-beta` + Visual Pack + Lecture Auto-Suspend + `PGO`) |
| `.mali/worktrees/s5-main-hdrfix` | `feat/mali-s5-main-hdrfix` | `6f99cf8` | Prior Stage S5 daily rollback (`Layers 1–9` + HDR10/SGSR1/SFU) |
| `.mali/worktrees/s5-tabs11-master` | `feat/mali-s5-tabs11-master` | `6f81dfa` | Stage S5 (`v0.6.1-beta`) rollback checkpoint |
| `.mali/worktrees/mali-release-061` | `release/mali-0.6.1-beta` | `5816f3c` | **`v0.6.1-beta-mali`** (`SM-X730`) release branch |
| `.mali/worktrees/{s0..s4,mali-bc-astc}` | `feat/*` | `22d9d87`..`846d1ed` | Closed Stages S0–S4 (`MALI_PROGRESS.md`), prior PR branches |
| `pr-{1..4}` / `odin3-stage-{g,local}` | `pr/*` / `odin3-*` | `24d3f75`..`3f420b7` | Stage G (`v0.5.3`), Stage H (`3f420b7`, Odin 3 Ultra), archived PRs |
| `.mali/worktrees/pr-{586-mali-rp-opt,w1-*}` | `feat/*`,`fix/*`,`perf/*` | `5d03c0a`..`dba3c2c` | Upstream Wave (`v0.7.0-beta+1`): Phase 1 live (`#586`,`#739`–`#743`); Phase 2 local |

## Physical Devices & Backup Guards

| Device | Role | GPU / Driver | Installed App & Verified Backup |
|---|---|---|---|
| **Odin 3 (`SM8750`)** *(USB, rooted)* | **Primary** | Adreno 830 (`Turnip-Odin3-BOTW` `ba14a35fbc`) | **`odin3-stage-h-final`** (`3f420b7`, `1b7c18216747`, `40 FPS Ultra`); `27/27` saves (`0` diffs), `10898` `.spv` |
| **Tab S11 (`SM-X730`)** *(USB, rooted)* | Secondary | Mali-G925 (`r49p1`) | **`s6-v071`** (`0affee2`, `290ab34e3d1d`, Eco `40 FPS`, `botw_tabs11.sh`); `91/91` saves, `30971` `.spv` |
| **OP13 (`CPH2653`)** | Reference | Adreno 830 (`Turnip V38`) | **`v0.4.10-op13`** (`63a4195f`); `2026-11-21`: `83/84` saves |

Backups (`.mali/user-backup/`): `2026-12-13-pre-s6-deploy/mali/`, `2026-12-13/mali/`, `2026-12-10-pre-final-deploy/mali/`, `2026-11-29-pre-final-deploy/odin3/`.

## Stage H, Tab S11 & Upstream PR Progress

- **Tab S11 `s6-v071` (`0affee2`, [REPORT.md](.mali/silicon-9400p/s6_v071_lecture_visuals/REPORT.md)):** Rebased onto `v0.7.1-beta` (`ddd35ec`) + Wave 1A + Stage H `1.9.0`; SSAO blur fix + world-3D `lod_bias=-0.585`/`AF 4x` + PQ deband (`shadow_scale=2`/`fp16_frag` opt-in OFF); `X925_SOLO` resume recovery (`0` fallbacks); lecture `botw_tabs11.sh` (`~1.67s` pause/`0` diffs, `65–76 ms` `0x80` resume); 7-scene `IRPGO` `42/42` Bionic & `12/12` Python; `180s` Eco `40.00/40.11 FPS`, `RT 15.80/13.75 ms`, `pw=220`, `91/91` saves, `30,971` `.spv`. Prior: `s5-main-hdrfix` (`6f99cf8`, [REPORT.md](.mali/silicon-9400p/s5_main_hdrfix/REPORT.md)).
- **Upstream PRs & Odin 3:** `#529`/`#543`/`#545`/`#579` merged; **Phase 1 open on `mamcjr/BOTWRecompAndroid:main`** ([SUMMARY.md](.mali/pr-wave1/SUMMARY.md), [CODE_REVIEW.md](.mali/pr-wave1/CODE_REVIEW.md)):
  - [#586](https://github.com/mamcjr/BOTWRecompAndroid/pull/586) (`feat/mali-rp-merge-store-opt`, rebased), [#739](https://github.com/mamcjr/BOTWRecompAndroid/pull/739) (`fix/loading-screen-aspect`), [#740](https://github.com/mamcjr/BOTWRecompAndroid/pull/740) (`fix/adreno-multiwindow-gheap-272`), [#741](https://github.com/mamcjr/BOTWRecompAndroid/pull/741) (`fix/vulkan-audit-correctness`), [#742](https://github.com/mamcjr/BOTWRecompAndroid/pull/742) (`fix/audio-sdl3-stream-recovery`), [#743](https://github.com/mamcjr/BOTWRecompAndroid/pull/743) (`perf/runtime-kernel-cmdbuf-threads`).
  - **Phase 2 staged locally** (`perf/vk-afbc-ubwc-formats`, `perf/vk-caches-crc32c-persistence`) pending `#741` merge. Odin 3 unchanged (`3f420b7`, `1080p@40`).
- **Latest (`MALI_PROGRESS.md`):** `sm-x730-stage-s6-v071-lecture-visuals`, `sm-x730-s5-main-hdrfix`, `sm-x730-stage-s5-tabs11-master`, `sm-x730-stage-s4-full-soc`, `sm-x730-stage-s3-armv92-pgo`.
