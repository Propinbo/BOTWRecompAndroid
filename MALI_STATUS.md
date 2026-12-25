# BOTWRecompAndroid Platform Status

Last updated: `2026-12-25` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main`:** `39d3132` (`v0.9.2-beta`; PR wave off `d97e093` `v0.7.0-beta+1`, `0` conflicts).
- **Root `main`:** `6096566e` (`v0.6.4-beta+38`); tags `archive/20261213/s6-v071-lecture-visuals` (`0affee2`), `archive/20261214/s7-ultra-{eco,stock}` (`4ae58b6`), `archive/20261225/s10-rebase-092-tabs11` (`e0af83e`), `archive/20261225/s11-tabs11-pacing-vrs` (`8c28cbb`).

## Active Worktrees & Branches

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `6096566` | `v0.6.4-beta+38` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s11-tabs11-pacing-vrs` | `feat/mali-s11-tabs11-pacing-vrs` | `8c28cbb` | **Stage S11-A Daily Driver** (`v0.9.2-beta`, Thermal ADPF + Recentered Pacer + Opt-in Static VRS) |
| `.mali/worktrees/s10-rebase-092` | `feat/mali-s10-rebase-092` | `e0af83e` | **Stage S10 Rollback** (`archive/20261225/s10-rebase-092-tabs11`, `v0.9.2-beta`) |
| `.mali/worktrees/{s7,s8,s9}-*` | `feat/mali-s{7,8,9}-*` | `4ae58b6`..`ebbd7d7` | **`v0.7.1-beta` Rollbacks** (`s7-ultra-stock`, `s8-benchmark-v3`, `s9-oppo-x9pro`) |
| `.mali/worktrees/{s0..s6,mali-*}` | `release/*`,`feat/*` | `22d9d87`..`0affee2` | Closed Stages S0–S6 (`MALI_PROGRESS.md`) |
| `pr-{1..4}` / `odin3-local-ultra` | `pr/*` / `odin3-*` | `24d3f75`..`3f420b7` | Stage G (`v0.5.3`), Stage H (`3f420b7`, Odin 3 Ultra), archived PRs |
| `.mali/worktrees/pr-{586-*,w1-*}` | `feat/*`,`fix/*`,`perf/*` | `5d03c0a`..`dba3c2c` | Upstream Wave (`v0.7.0-beta+1`): Phase 1 live (`#586`,`#739`–`#743`); Phase 2 local |

## Physical Devices & Backup Guards

| Device | Role | GPU / Driver | Installed App & Verified Backup |
|---|---|---|---|
| **Odin 3 (`SM8750`)** *(rooted)* | **Primary** | Adreno 830 (`Turnip-Odin3-BOTW` `ba14a35fbc`) | **`odin3-stage-h-final`** (`3f420b7`, `1b7c18216747`, `40 FPS Ultra`); `27/27` saves, `10898` `.spv` |
| **Tab S11 (`SM-X730`)** *(unrooted)* | Secondary | Mali-G925 (`r49p1`) | **`s11-tabs11-pacing-vrs`** (`8c28cbb`, APK `eda31314b556`, `0`-warn `IRPGO`); `2026-12-25/tabs11` (`0` diffs), `37,805` `.spv`/`.smeta`, `60.1 MB` pcache |
| **OP13 (`CPH2653`)** | Reference | Adreno 830 (`Turnip V38`) | **`v0.4.10-op13`** (`63a4195f`); `2026-11-21`: `83/84` saves |

Backups (`.mali/user-backup/`): `2026-12-25/tabs11/`, `2026-12-14-stock-check/mali/`, `2026-12-14-pre-s7-deploy/mali/`, `2026-11-29-pre-final-deploy/odin3/`.

## Active Milestones & Upstream PR Progress

- **Stage S11-A (`8c28cbb`, [REPORT.md](.mali/silicon-9400p/s11_tabs11_pacing_vrs/REPORT.md)):** `3` commits (`15` files, `workspace_check PASS`) atop `archive/20261225/s10-rebase-092-tabs11` (`e0af83e`). Thermal-aware `ADPF` (`[18.5..24.8 ms]` deadband, `TS>=1` backoff, wait stripping, API 35+ GPU `WorkDuration`, `>=500 ms` Binder limit), signed `net_phase_steps` + `[synclag]` recentering `[2.0*P,3.0*P)`, opt-in `4+3+1` split `modes 5/6` (`mode 1` won A/B as default), opt-in static `VRS` (`>=640x360`, 11 shaders, `EXT ROAA`/`AFBC` intact). **`11/11` Python + `52/52` Bionic PASS**; `7`-scene `IRPGO` (`5,754` funcs, `0` PGO warns); cooled A/B: `kakariko` `39.51 FPS` (`1% 36.20` `+0.80`, `<=3V 94.84%` `+1.22 pp`, `CPU -2.3 pp`), `korok` `40.00 FPS` (`<=3V 90.56%` `+4.09 pp`, `0` skip/comp), `zora` `40.00 FPS` (`0.1% 39.05` `+0.17`), janitor clean, `0` SHA diffs.
- **Stage S10 (`e0af83e`, [REPORT.md](.mali/silicon-9400p/s10_rebase_092/REPORT.md)) & `v0.7.1` Rollbacks:** `s10` (`v0.9.2-beta`), `s8-b1` (`d123299`), and `s7-ultra-stock` (`4ae58b6`) preserved untouched.
- **Upstream PRs & Odin 3:** `#529`/`#543`/`#545`/`#579` merged; Phase 1 open on `mamcjr/BOTWRecompAndroid:main` (`#586`, `#739`–`#743`; [SUMMARY.md](.mali/pr-wave1/SUMMARY.md)); Phase 2 staged locally (`perf/vk-afbc-ubwc-formats`, `perf/vk-caches-crc32c-persistence`). Odin 3 unchanged (`3f420b7`).
- **Latest (`MALI_PROGRESS.md`):** `sm-x730-stage-s11-tabs11-pacing-vrs`, `sm-x730-stage-s10-rebase-092`, `sm-x730-stage-s7-ultra-eco`, `sm-x730-stage-s6-v071-lecture-visuals`, `sm-x730-s5-main-hdrfix`.
