# BOTWRecompAndroid Engineering & Upstream Contribution Plan

Authoritative engineering roadmap for owner's active unrooted dual-Mali hardware: **OPPO Find X9 Pro** (`PLG110`, Dimensity 9500 `MT6993` / `Mali-G1-Ultra MC12` `0xe8800010` `r54p1`, ColorOS 17, **Primary R&D Target**) and **Galaxy Tab S11** (`SM-X730`, Dimensity 9400+ `MT6991` / `Mali-G925` `r49p1`, One UI, **Protected Non-Regression Tier**), targeting upstream contributions to `https://github.com/mamcjr/BOTWRecompAndroid`. *(AYN Odin 3 `SM8750` and OnePlus 13 `CPH2653` retired `2026-12-27`.)*

## 1. Governance & Workflow Contract

Governance, language policy, authority boundaries, unrooted safety invariants, and verification rules are defined in root [`AGENTS.md`](AGENTS.md) and `.agents/skills/*/SKILL.md`:
- **Owner:** Defines goals, priorities, requirements, and success criteria; decides major scope changes and consequential product/architecture trade-offs.
- **Agent:** Operates with full command autonomy across Git (`origin` pushes, rebases, `main` fast-forwards, `mali-workspace` checkpoints), GitHub CLI (`gh pr`/`gh issue`), builds, and isolated unrooted ADB testing (`0` `su`, `0` `run-as`) while enforcing IP, save-safety, NTFS junction, Adreno/Turnip code non-regression, and mandatory pre-PR `2–3` `independent-verifier` multi-agent review invariants.
- **Documentation checkpoint branch:** `mali-workspace` on `Propinbo/BOTWRecompAndroid` tracks only `AGENTS.md`, `MALI_PLAN.md`, `MALI_PROGRESS.md`, `MALI_STATUS.md`, and `.agents/` with `[skip ci]`. Never merge `mali-workspace` into `main` or PR branches.

## 2. Rolling Upstream Baseline

The active development target tracks the latest *verified, published* `mamcjr/BOTWRecompAndroid` GitHub Release (betas included) and `upstream/main` for PR-wave coordination.

| Checked (UTC) | Newest Published Release | Tag / Head SHA | Fork `main` Baseline | Relevance / Notes |
|---|---|---|---|---|
| `2026-12-27` | `v0.9.2-beta` (`upstream/main` +4) | `39d3132` (`285c09c`) | `285c09c` (`upstream/main`) | Fast-forwarded `main` & `origin/main` to `285c09c` (`#847`, `#848`); 5-PR bulk wave `#852`–`#856` open & `MERGEABLE`; **watch `upstream/fix/pipeline-cache-limit` (`05b491f`)** for overlap with `#852`; retired Odin 3 & OP13, pruned 22 worktrees (`~57+ GiB`). |
| `2026-12-25..26` | `v0.9.2-beta` | `39d3132` (`285c09c`) | `6096566` (worktrees on `39d3132`/`285c09c`) | Completed `SM-X730` Stages S10–S13.1 (`dfb395c`, indexed `shader_cache.pack`/`astc_cache.pack` + `romfs` precompiler) and opened 5-PR bulk wave `#852`–`#856`; closed `#586`, `#741`–`#743`. |
| `2026-12-10..22` | `v0.6.4-beta`..`v0.9.0-beta` | `6096566`..`24a6a5c` | `6096566` (`v0.6.4-beta+38`) | Merged `#739` (`loading-screen-aspect`) and `#740` (`adreno-multiwindow-gheap-272`); completed `SM-X730` S5–S8 (`4ae58b6`, `d123299`, root retired `2026-12-14`) and `PLG110` S9 Gate A–C (`ebbd7d7`). |
| `2026-12-03..04` | `v0.6.2-beta` (`v0.6.1-beta` pinned) | `f148bf57` (`v0.6.1`) | `f148bf57` (`v0.6.1-beta`) | Merged `#529`/`#543`/`#579`; finished Odin 3 Stage H (`3f420b7`); completed `SM-X730` S0, A1, A2a, S1–S4 (`846d1ed`). |
| `2026-11-01..28` | `v0.2.10`..`v0.5.3-beta` | `4bad6dc`..`9163714` | `9163714` (`v0.5.3-beta`) | Merged `#183`, `#210`, `#245`, `#255`, `#278`, `#315`, `#436`, `#461`, `#475`, `#480`–`#485`, `#504`, `#506`–`#508`, `#531`, `#534`, `#537`, `#545`; Odin 3 Stages A–G. |

Full 83-row historical release-check polling log (2026-10-31 to 2026-11-16): `.mali/archive/release-checks-2026-10-to-11.md`.

## 3. Active & Parked Engineering Initiatives

### A. Upstream PR Wave (`#852`–`#856`) & Maintainer Follow-Through
- **Merged Upstream (`v0.4.5-beta`–`v0.9.2-beta`):** `#183`, `#210`, `#245`, `#255`, `#278`, `#315`, `#436`, `#461`, `#475`, `#480`–`#485`, `#504`, `#506`–`#508`, `#529`, `#531`, `#534`, `#537`, `#543`, `#545`, `#579`, `#739`, `#740`.
- **Closed / Superseded:** `#518` (classic RP ROAA chosen), `#582` (zero runtime win), `#586`, `#741`, `#742`, `#743` (folded into `#852`–`#855` with cross-links).
- **OPEN 5-PR Bulk Wave (`5/5 MERGEABLE / CLEAN` atop `285c09c`, `0` pairwise/5-way conflicts):**
  - **`#852` (`feat/bulk-1-shaders-packs-mali-rp`, `1ea8015`):** `shader_cache.pack` (`SHPKIDX1`), `romfs`/`PipeKey` precompiler, `VSTRIM` `.smeta` v6, `192 MiB` atomic `pcache` save *(watch `upstream/fix/pipeline-cache-limit` `05b491f` for rebase/dedup)*, classic `VkRenderPass` ROAA, Mali RP merge/`STORE_OP_NONE`, CSF narrow barriers, `#741` spec fixes.
  - **`#853` (`feat/bulk-2-astc-pack-wt-texhash-hotpaths`, `d1477c1`):** `LZ4 astc_cache.pack` (`APKIDX1`), BC4 GPU compute decode, `O(1)` `#731/#831`-safe WT, staggered async tex-hash, `CRC32C` `fast_hash.h`, Vulkan CPU hotpaths.
  - **`#854` (`feat/bulk-3-pacing-physics-adpf-affinity`, `e1e6dbb`):** `40 FPS`/`120 Hz` signed pacer, late input latching, `1.9.0` physics hooks, NEON `Yaz0`, thermal GPU `ADPF`, `4+3+1`/`6+2` affinity, THP, `#743` runtime fastpaths.
  - **`#855` (`feat/bulk-4-hdr10-visuals-edgeaa-audio51`, `6f29881`):** Opt-in `HDR10`/`scRGB` + Auto PW (`One UI` + `ProXDR`), `vk_present_rotate` 64 B fix, AFBC Edge AA, Visual Pack, `SamplerCache`, `5.1` AAudio + `#742` recovery, 11-locale UI.
  - **`#856` (`feat/bulk-5-benchmark-b1-hardening`, `47084a9`):** Stage B1 benchmark lockdown, power/thermal passport, input isolation, cold-only unrooted `_bench_*` scratch janitor.

### B. Active Dual-Mali Engineering Roadmap

1. **`[COMPLETE]` Stage I — Galaxy Tab S11 (`SM-X730`, Dimensity 9400+ / `Mali-G925 r49p1`) Unrooted `S13.1` Daily Driver (`dfb395c`):**
   - Delivered Stages `S0`–`S13.1` atop `v0.9.2-beta` (`archive/20261226/s13.1-pack-polish`): indexed `shader_cache.pack` (`2.7 ms` open) + `LZ4 astc_cache.pack` (`0.5 ms` open) + `romfs` precompiler (`0.55 ms` fast-skip) + `background_watch` flush + staggered async tex-hash + thermal GPU `ADPF` + signed `120 Hz 1:3` pacer + `HDR10`/`Edge AA`/`5.1 AAudio`.
   - Verified `55/55` Bionic + Python PASS, `0`-warn `IRPGO`, `39,388` loose `spirv` cleaned (`~637 MB` freed), `96/96` saves `0` SHA diffs. Now locked as **Protected Non-Regression Tier**.

2. **`[COMPLETE]` Stage J (Stage S14) — OPPO Find X9 Pro (`PLG110`, Dimensity 9500 `MT6993` / `Mali-G1-Ultra MC12` `0xe8800010` `r54p1-707b555`) Daily Driver (`09b7e33`):**
   - Built atop canonical 5-PR union `dccf6d4b` (`285c09c` + `#852`–`#856`) + surgical D9500 silicon/PGO flags & `05b491f` `VK_INCOMPLETE` headroom in `.mali/worktrees/s14-findx9pro-g1`. Fixed ColorOS 17 `allowed=0xf0 -> 0xff` cgroup probe, `plat_set_preferred_display_hz` JNI `FindClass` crash, `want_fifo120` swapchain recreate loop, dropped pacer/GPU-ADPF/wait-strip/affinity call sites, USB-confounded 1 Hz `read_power` Binder stall, and `VK_EXT_hdr_metadata` UAF (`metadata=1`).
   - Verified `52/52` Bionic PASS + `0` SIGILL across all 3 `MT6993` clusters (`ARMv9.3-A +nomops +nomemtag`), `#626` translucent menus & user 197-file mod visually spotless, `WT_FAULT_RUN_KB=256` gated on `0xe8800010`, fresh `7`-scene `IRPGO` (`0` warnings, `BOTWRecompAndroid-s14-092-findx9pro.apk` `95e0f5506bb4`), `40 FPS` `85% SDR` `100.0% <=3V` / `100%` native `HDR10` `40.3 FPS` (`0` skip/comp/`>50ms`), `7,459` loose `spirv` cleaned (`~382 MB`), `0` `_bench_*`, `72/72` saves `0` SHA diffs.
   - **Next (S14.3 Upstream Backport):** Backport the 5 live-hardware bug fixes discovered during S14 into open upstream PRs `#854`, `#855`, `#856` (with mandatory `independent-verifier` review) and reconcile `#852` with `05b491f`.

3. **`[COMPLETE]` Stage K (Stage S15) — OPPO Find X9 Pro (`PLG110`, `MT6993` / `Mali-G1-Ultra MC12`) Wide Color Gamut (`Display P3`) & Micro-Optimizations (`ec13255`):**
   - Built atop `ed9bb31` in `.mali/worktrees/s15-findx9pro-wcg-opt` on NDK r30 LTS (`Clang 21.0.0`) with `#854`/`#856` backports, perceptual Wide Color Gamut (`wide_gamut.h` Oklab `p3_natural` + `p3_vivid` across both `HDR10` and native `10-bit SDR Display P3`, authentic `Rec.709` 2D HUD `0.18/255` delta, 11-locale UI), bidirectional `90/270` Direct Pre-Rotation (`0` offscreen blit) + explicit `FP16` post-shaders + `color.frag` fusion, 64-bit dual-lane hardware `CRC32C` sub-page WT filter, and G1-Ultra GPU-bound pacer hysteresis (`Early-ZS`, `ADPF_PROXY`, and `-align-all-nofallthru-blocks=6` empirically gated OFF/reverted).
   - Passed `9/9` ARM64 Bionic tests + 3-lens `independent-verifier` review (`CODE_REVIEW.md`), collected fresh 7-scene `findx9pro_s15.profdata` (`0` PGO warnings, `BOTWRecompAndroid-s15-092-findx9pro.apk` `b48d2557e8dc`), verified `85% HDR10 P3` (`kakariko 40.24 / 1% 34.66 / 97.8% <=3V`), `85% 10-bit SDR P3` (`100.0% <=3V`, `DEVICE DISPLAY_P3`), `100% Native HDR10 P3` (`kakariko 40.33 / 1% 37.51`), `75% @ 60 FPS` (`eldin 60.00 / 1% 54.27`), plain icon boot, `0` `_bench_*`, and `71/71` saves `0` SHA-256 diffs.

## 4. Completed & Retired Campaigns Index

Detailed historical milestone specifications are archived in `.mali/archive/MALI_PLAN_COMPLETED_2026_10_11.md`; retired Adreno 830 notes live in `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.

| Period | Milestone / Campaign | Pinned SHA / Tag | Outcome & Artifacts |
|---|---|---|---|
| `2026-12-27` | `PLG110` Stage S15 (`Display P3` WCG + Direct Pre-Rotate/FP16/CRC32C) | `feat/s15-findx9pro-wcg-opt` (`ec13255`) | **COMPLETE.** `9/9` Bionic, 3-lens review, `0`-warn `IRPGO`, `85% HDR10 P3` `+3.6..+5.2` `1% low`, `10-bit SDR P3 100% <=3V`, `71/71` saves `0` diffs. |
| `2026-12-27` | `PLG110` Stage S14 (`MT6993` / `Mali-G1-Ultra` Daily Driver) | `feat/s14-findx9pro-g1` (`09b7e33`) | **COMPLETE.** `52/52` Bionic, `0`-warn `IRPGO`, `85% SDR 100% <=3V` / `100% HDR10 (md=1) 40.3 FPS`, `72/72` saves `0` diffs. |
| `2026-12-26` | Upstream 5-PR Bulk Wave (`#852`–`#856`) | `285c09c` (`1ea8015`..`47084a9`) | **OPEN / MERGEABLE** *(5 S14 fixes queued for `#854`–`#856`)*. 5 conflict-free PRs, 3-lens review PASS, `37/37` Bionic PASS. |
| `2026-12-25..26` | `SM-X730` Stages S10–S13.1 (`v0.9.2-beta` unrooted) | `archive/20261226/s13.1-pack-polish` (`dfb395c`) | **COMPLETE.** Indexed packs, `romfs` precompiler, async tex-hash, thermal ADPF/pacer, `55/55` Bionic. |
| `2026-12-14..20` | `SM-X730` Stage S8 (B1 bench) & `PLG110` Stage S9 | `archive/20261227/{s8-benchmark-v3,s9-oppo-x9pro}` | **COMPLETE.** B1 lockdown (`d123299`); `PLG110` `MT6993`/`r54p1` bring-up & 24-scene matrix (`ebbd7d7`). |
| `2026-12-04..14` | `SM-X730` Stages S0–S7 (Silicon R&D -> unrooted retire) | `archive/20261214/s7-ultra-stock` (`4ae58b6`) | **COMPLETE.** ROAA, CSF barriers, ARMv9.2-A PGO, HDR10 PQ, Edge AA, Auto PW, 5.1 AAudio. |
| `2026-11-25..12-03` | **RETIRED:** AYN Odin 3 (`SM8750`) Stages A–H | `archive/20261210/odin3-local-ultra` (`3f420b7`) | **COMPLETE / RETIRED (`2026-12-27`).** `12/12` `1080p 40 FPS Ultra`, GPL, `1.9.0` physics, NEON `Yaz0`. |
| `2026-11-05..22` | **RETIRED:** OnePlus 13 (`CPH2653`) Turnip Reference | `archive/20261210/op13-turnip-opt` (`7f4cc9a`) | **COMPLETE / RETIRED (`2026-12-27`).** Turnip V38 baseline & render-thread hotpath validation. |
| `2026-10-30..11-24` | M1–M10, `v0.2.5`–`v0.4.13-beta` & PRs `#183`–`#545` | `4acbf40`..`c5b19bd` | **COMPLETE.** 18+ merged PRs (pacer, BC shadow/ASTC, benchmark, soft_linear, gyro, ROAA/RP). |
