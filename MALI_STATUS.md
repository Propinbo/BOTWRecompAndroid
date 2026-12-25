# BOTWRecompAndroid Platform Status

Last updated: `2026-12-26` (`Europe/Moscow`)

## Upstream & Baseline

- **Latest `upstream/main`:** `39d3132` (`v0.9.2-beta`; PR wave off `d97e093` `v0.7.0-beta+1`, `0` conflicts).
- **Root `main`:** `6096566e` (`v0.6.4-beta+38`); tags `archive/20261213/s6-v071-lecture-visuals` (`0affee2`), `archive/20261214/s7-ultra-{eco,stock}` (`4ae58b6`), `archive/20261225/s10-rebase-092-tabs11` (`e0af83e`), `archive/20261225/s11-tabs11-pacing-vrs` (`8c28cbb`), `archive/20261225/s12-texhash-smooth` (`05245ab`), `archive/20261225/s13-pack-precompile` (`c3f5620`), `archive/20261226/s13.1-pack-polish` (`dfb395c`).

## Active Worktrees & Branches

| Worktree | Branch | HEAD | Purpose |
|---|---|---|---|
| Root `.` | `main` | `6096566` | `v0.6.4-beta+38` base & `.agents/`/`.mali/` docs |
| `.mali/worktrees/s13-pack-precompile` | `feat/mali-s13-pack-precompile` | `dfb395c` | **Stage S13.1 Daily Driver** (`v0.9.2-beta`, `SHPKIDX1` + `APKIDX1` footers, `background_watch` flush, `romfs`/`PipeKey` precompiler) |
| `.mali/worktrees/s12-texhash-smooth` | `feat/mali-s12-texhash-smooth` | `05245ab` | **Stage S11-B Rollback** (Async Chunked Tex-Hash + `O(1)` WT + `VSTRIM` `.smeta`) |
| `.mali/worktrees/s11-tabs11-pacing-vrs` | `feat/mali-s11-tabs11-pacing-vrs` | `8c28cbb` | **Stage S11-A Rollback** (Thermal ADPF + Pacer + Opt-in VRS) |
| `.mali/worktrees/s10-rebase-092` | `feat/mali-s10-rebase-092` | `e0af83e` | **Stage S10 Rollback** (`v0.9.2-beta` baseline) |
| `.mali/worktrees/{s0..s9,mali-*}` | `feat/*`,`release/*` | `22d9d87`..`ebbd7d7` | Closed Stages S0–S9 (`v0.7.1-beta` & earlier rollbacks) |
| `pr-{1..4}`, `pr-{586-*,w1-*}`, `odin3-*` | `pr/*`,`feat/*`,`fix/*`,`perf/*` | `24d3f75`..`3f420b7` | Stage H Odin 3 Ultra (`3f420b7`), Phase 1 open PRs (`#586`,`#741`–`#743`), Phase 2 local |

## Physical Devices & Backup Guards

| Device | Role | GPU / Driver | Installed App & Verified Backup |
|---|---|---|---|
| **Odin 3 (`SM8750`)** *(rooted)* | **Primary** | Adreno 830 (`Turnip-Odin3-BOTW` `ba14a35fbc`) | **`odin3-stage-h-final`** (`3f420b7`, `1b7c18216747`, `40 FPS Ultra`); `27/27` saves, `10898` `.spv` |
| **Tab S11 (`SM-X730`)** *(unrooted)* | Secondary | Mali-G925 (`r49p1`) | **`s13.1-pack-polish`** (`dfb395c`, APK `16991510c0fa`, `0`-warn `IRPGO`); live `shader_cache.pack` (`989.3 MiB`, `37,863` rec, `2.7 ms` open) + `astc_cache.pack` (`71.8 MiB`, `1,909` rec, `0.5 ms` open) + `0.55 ms` fast-skip; `39,388` loose `spirv` cleaned (`~637 MB` freed); `96/96` saves `0` SHA diffs vs `2026-12-25-s13-pre/tabs11`, `61.66 MB` pcache |
| **OP13 (`CPH2653`)** | Reference | Adreno 830 (`Turnip V38`) | **`v0.4.10-op13`** (`63a4195f`); `2026-11-21`: `83/84` saves |

Backups (`.mali/user-backup/`): `2026-12-25-s13-pre/tabs11/`, `2026-12-25/tabs11/`, `2026-12-14-stock-check/mali/`, `2026-12-14-pre-s7-deploy/mali/`, `2026-11-29-pre-final-deploy/odin3/`.

## Active Milestones & Upstream PR Progress

- **Stage S13 & S13.1 (`dfb395c`, [REPORT.md](.mali/silicon-9400p/s13_pack_precompile/REPORT.md)):** `8` commits (`43` files, `workspace_check PASS`) atop `s12` (`05245ab`). Indexed `shader_cache.pack` (`SHPKIDX1`), `768 MiB` `LZ4` `astc_cache.pack` (`APKIDX1` footer `0.5–2.4 ms`, `0` CRC/LZ4 err), `background_watch` pause flush, and `12,608`-pair `romfs`/`PipeKey` precompiler (`0.55 ms` fast-skip). `55/55` Bionic PASS, `0`-warn `IRPGO`, ABBA vs `s12` (`build_ns -43.6%`, `bc_decode -32.2%`, `zora +2.30 FPS` / `1% +5.20`), `39,388` loose `spirv` cleaned (`~637 MB` reclaimed), `96/96` saves `0` diffs.
- **Next Upstream PR Wave (Approved Blueprint atop `v0.9.2-beta` `39d3132`):** (1) `fix/maxwell-translate-thread-safety`, (2) `perf/vk-tex-periodic-async-chunked`, (3) `perf/vk-vstrim-smeta-pair-keys` (0 deps, 0 overlap with `#586`/`#741`–`#743`).
- **Open Upstream PRs & Odin 3:** `#529`/`#543`/`#545`/`#579` merged; `#586`, `#741`–`#743` open ([SUMMARY.md](.mali/pr-wave1/SUMMARY.md)); Odin 3 unchanged (`3f420b7`).
- **Latest (`MALI_PROGRESS.md`):** `sm-x730-stage-s13-pack-precompile`, `sm-x730-stage-s12-texhash-smooth`, `sm-x730-stage-s11-tabs11-pacing-vrs`, `sm-x730-stage-s10-rebase-092`, `sm-x730-stage-s7-ultra-eco`.
