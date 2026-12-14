# BOTWRecompAndroid Platform Status

Last updated: `2026-12-14` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main`:** `ddd35eceea43c92672aec123cc3d50f9e5464c6c` (`v0.7.1-beta`; PR wave off `d97e093` `v0.7.0-beta+1`, `0` conflicts).
- **Root `main`:** `6096566e` (`v0.6.4-beta+38`); tags `backup/pre-odin3-pivot` (`208746b`), `backup/pre-odin3-pivot-mali-40fps` (`109f6d7`), `archive/20261213/pr-586-pre-v070` (`40ccf68`), `archive/20261213/s6-v071-lecture-visuals` (`0affee2`), `archive/20261214/s7-ultra-{eco,stock}` (`4ae58b6`).

## Active Worktrees & Branches

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `6096566` | `v0.6.4-beta+38` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s7-ultra-eco` | `feat/mali-s7-ultra-eco` | `4ae58b6` | **`s7-ultra-stock` Daily Driver** (Pure Icon-Tap Stock DVFS/`ADPF`, `2x` Shadows + Edge AA + Auto PW) |
| `.mali/worktrees/s6-v071-lecture-visuals` | `feat/mali-s6-v071-lecture-visuals` | `0affee2` | Prior Stage S6 daily rollback (`v0.7.1-beta` + Lecture Auto-Suspend) |
| `.mali/worktrees/{s0..s5,mali-release-061,mali-bc-astc}` | `release/*`,`feat/*` | `22d9d87`..`6f99cf8` | Closed Stages S0–S5 & `v0.6.1-beta-mali` (`MALI_PROGRESS.md`) |
| `pr-{1..4}` / `odin3-stage-{g,local}` | `pr/*` / `odin3-*` | `24d3f75`..`3f420b7` | Stage G (`v0.5.3`), Stage H (`3f420b7`, Odin 3 Ultra), archived PRs |
| `.mali/worktrees/pr-{586-mali-rp-opt,w1-*}` | `feat/*`,`fix/*`,`perf/*` | `5d03c0a`..`dba3c2c` | Upstream Wave (`v0.7.0-beta+1`): Phase 1 live (`#586`,`#739`–`#743`); Phase 2 local |

## Physical Devices & Backup Guards

| Device | Role | GPU / Driver | Installed App & Verified Backup |
|---|---|---|---|
| **Odin 3 (`SM8750`)** *(USB, rooted)* | **Primary** | Adreno 830 (`Turnip-Odin3-BOTW` `ba14a35fbc`) | **`odin3-stage-h-final`** (`3f420b7`, `1b7c18216747`, `40 FPS Ultra`); `27/27` saves (`0` diffs), `10898` `.spv` |
| **Tab S11 (`SM-X730`)** *(USB, rooted)* | Secondary | Mali-G925 (`r49p1`) | **`s7-ultra-stock`** (`4ae58b6`, `8c3918f03dea`, pure stock `ADPF` `mode=1`, `0` root daemons); `91/91` saves, `32157` `.spv` |
| **OP13 (`CPH2653`)** | Reference | Adreno 830 (`Turnip V38`) | **`v0.4.10-op13`** (`63a4195f`); `2026-11-21`: `83/84` saves |

Backups (`.mali/user-backup/`): `2026-12-14-stock-check/mali/`, `2026-12-14-pre-s7-deploy/mali/`, `2026-12-14/mali/`, `2026-12-13/mali/`, `2026-11-29-pre-final-deploy/odin3/`.

## Stage H, Tab S11 & Upstream PR Progress

- **Tab S11 `s7-ultra-stock` (`4ae58b6`, [REPORT.md](.mali/silicon-9400p/s7_ultra_eco/REPORT.md)):** Pure unrooted icon-tap daily driver (`0` `/data/local/tmp` scripts/widgets, `X925_SOLO` opt-in OFF, auto `mode=1` `cpu4-7` + `ADPF`, `2x` shadows pacer `[4*P, 5*P)` + `edge_aa.frag` `0.484 ms` + Auto PW `140–225` nits + `IRPGO` `0` warns). Stock `60s` `kakariko-day` (`0` sysfs diffs): `39.73 FPS` (`1% 32.21`, `per<=3V 95.93%`, `GPU 24.69/25.85 ms`, `1196 MHz`, `36.9 °C`, `+3853` `vk-render` migs); Eco `180s` `40.00/40.03 FPS`; `42/42` Bionic & `10/10` Python; `92/92` saves+INI, `32,157` `.spv`. Rollback: `s6-v071` (`0affee2`, [REPORT.md](.mali/silicon-9400p/s6_v071_lecture_visuals/REPORT.md)).
- **Upstream PRs & Odin 3:** `#529`/`#543`/`#545`/`#579` merged; **Phase 1 open on `mamcjr/BOTWRecompAndroid:main`** ([SUMMARY.md](.mali/pr-wave1/SUMMARY.md), [CODE_REVIEW.md](.mali/pr-wave1/CODE_REVIEW.md)):
  - [#586](https://github.com/mamcjr/BOTWRecompAndroid/pull/586) (`feat/mali-rp-merge-store-opt`, rebased), [#739](https://github.com/mamcjr/BOTWRecompAndroid/pull/739) (`fix/loading-screen-aspect`), [#740](https://github.com/mamcjr/BOTWRecompAndroid/pull/740) (`fix/adreno-multiwindow-gheap-272`), [#741](https://github.com/mamcjr/BOTWRecompAndroid/pull/741) (`fix/vulkan-audit-correctness`), [#742](https://github.com/mamcjr/BOTWRecompAndroid/pull/742) (`fix/audio-sdl3-stream-recovery`), [#743](https://github.com/mamcjr/BOTWRecompAndroid/pull/743) (`perf/runtime-kernel-cmdbuf-threads`).
  - **Phase 2 staged locally** (`perf/vk-afbc-ubwc-formats`, `perf/vk-caches-crc32c-persistence`) pending `#741` merge. Odin 3 unchanged (`3f420b7`, `1080p@40`).
- **Latest (`MALI_PROGRESS.md`):** `sm-x730-stage-s7-ultra-eco`, `sm-x730-stage-s6-v071-lecture-visuals`, `sm-x730-s5-main-hdrfix`, `sm-x730-stage-s5-tabs11-master`, `sm-x730-stage-s4-full-soc`.
