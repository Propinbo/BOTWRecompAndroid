# BOTWRecompAndroid Platform Status

Last updated: `2026-12-31` (`Europe/Moscow`)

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
| `.mali/worktrees/s16-findx9pro-aot-pso` | `feat/s16-findx9pro-aot-pso` | `202f4fa` | **Stage S19 Dual-Mali Daily Driver** (`45c203c`, AOT v4 `24k`, S17 `RGB10A2` WCG, S18 `80%` + `Aniso 8x` + `PRIME_PAIR`, S19 Save-Aware RAM Prewarm + `0x3F` burst + `3k/1.8k` high-RAM caps) |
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
| **OPPO Find X9 Pro (`PLG110`)** *(unrooted)* | **Primary (R&D & Daily)** | `Mali-G1-Ultra MC12` (`0xe8800010`, `r54p1-707b555`, `MT6993`) | **`s17-093-findx9pro`** (`482730f`, `ec5fa4c7504f`, `0`-warn `ARMv9.3-A IRPGO`); `0` `_bench_*`; `Ready · 24,000` (`192.1 MiB`, `epoch=0x880d2b6b`), live `85% HDR10 P3 Aniso 8x`; `1,659/1,659` meta & `1,780/1,780` pipe hits (`0` miss); `71/71` saves `0` diffs |
| **Tab S11 (`SM-X730`)** *(unrooted)* | **Secondary (Stage S19)** | `Mali-G925` (`r49p1`, `MT6991`) | **`s19-093-tabs11`** (`202f4fa`, `f7654c4075ad`, `0`-warn `ARMv9.2-A IRPGO`); `0` `_bench_*`; `Ready · 24,054` (`0` re-bake, `epoch=0x04ec61c1`); live `80% Aniso 8x 10-bit P3` + `pipe_prewarm=1`: `2,600–2,629` pipes prewarmed in `98–184 ms` (`0x3F`), Korok post-load `-87%` compiles/`-92%` wait/`-98.7%` skips & Sweep 1+2 `0` drops `>=29.2ms` (`0.1% 34.32/36.95`, `max 29.16 ms`), Kakariko persisted `-92%` compiles & `-99.6%` A720 CPU (`31.25s -> 120ms`), `3.85–4.13 GiB` / `12.6k–13.3k` VMAs, `0-3` workers; `107/107` saves `0` diffs |

*Retired (`2026-12-27`):* Odin 3 (`3f420b7`) & OP13 (`CPH2653`) -> `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.

## Active Priorities & Latest Progress

- **Next Priority:** **Tab S11 (`SM-X730`)** is live on **Stage S19** (`202f4fa`, Save-Aware RAM Prewarm + `80% Aniso 8x`, zero AOT re-bake); **Find X9 Pro (`PLG110`)** is on S17 (`482730f`, optional 1-step `202f4fa` `ARMv9.3-A` rebuild ready). Track `mamcjr` review on Wave 2A (`#866`–`#868`, `OPEN / MERGEABLE`) and open the Mali-RP bugfix PR atop `45c203c` once Wave 2A clears.
- **Latest (`MALI_PROGRESS.md`):** `sm-x730-stage-s19-save-aware-prewarm`, `sm-x730-stage-s18-clarity-and-cpu-trim`, `oppo-plg110-stage-s17-unified-deploy`, `sm-x730-stage-s17-korok-40fps-lock`, `sm-x730-stage-s16-3-mali-rp-hotfix`.
