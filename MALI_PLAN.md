# BOTWRecompAndroid Engineering & Upstream Contribution Plan

Authoritative engineering roadmap for owner's hardware: **Rooted AYN Odin 3** (`SM8750`, Snapdragon 8 Elite Oryon `6+2` + Adreno 830 + Mesa Turnip `Gen8 V39 Patched`, **Primary Target**) and **Galaxy Tab S11** (`SM-X730`, Dimensity 9400+ / Mali-G925 `r49p1`, **Protected Non-Regression Tier**), plus OnePlus 13 (`CPH2653`) reference, targeting upstream contributions to `https://github.com/mamcjr/BOTWRecompAndroid`.

## 1. Governance & Workflow Contract

Governance, language policy, authority boundaries, safety invariants, and verification rules are defined in root [`AGENTS.md`](AGENTS.md) and `.agents/skills/*/SKILL.md`:
- **Owner:** Defines goals, priorities, requirements, and success criteria; decides major scope changes and consequential product/architecture trade-offs.
- **Agent:** Operates with full command autonomy across Git (`origin` pushes, rebases, `main` fast-forwards, `mali-workspace` checkpoints), GitHub CLI (`gh pr`/`gh issue`), builds, and isolated ADB testing while enforcing IP, save-safety, Turnip-only Adreno, NTFS junction, and mandatory pre-PR `2–3` `independent-verifier` multi-agent review invariants.
- **Documentation checkpoint branch:** `mali-workspace` on `Propinbo/BOTWRecompAndroid` tracks only `AGENTS.md`, `MALI_PLAN.md`, `MALI_PROGRESS.md`, `MALI_STATUS.md`, and `.agents/` with `[skip ci]`. Never merge `mali-workspace` into `main` or PR branches.

## 2. Rolling Upstream Baseline

The active development target tracks the latest *verified, published* `mamcjr/BOTWRecompAndroid` GitHub Release (betas included). Campaigns pin one exact SHA and rebase/migrate cleanly onto newer verified releases when appropriate.

| Checked (UTC) | Newest Published Release | Tag SHA | Fork `main` Baseline | Relevance / Notes |
|---|---|---|---|---|
| `2026-12-03..04` | `v0.6.2-beta` (`v0.6.1-beta` pinned) | `f148bf57` (`v0.6.1`) | `f148bf57` (`v0.6.1-beta`) | Consolidated `v0.6.1-beta-mali` (`5816f3c`, 6 Mali layers); `#529`/`#543` merged; Stage H (`3f420b7`) finished on Odin 3; started Tab S11 `40 FPS` campaign (`Stage 0 COMPLETE` @ `22d9d87`; pinned to `5816f3c` while noting `v0.6.2-beta`). |
| `2026-11-28` | `v0.5.3-beta` | `916371417b645f7dfba6bb6d9e836e4bc9d0e54c` | `9163714` (`upstream/main`) | Synced `main` (`versionCode 56`, `#480` 12 scenes, `#516` `D16`, `#549`). Executed Stage F-Hotfix (`10-bit FP16->sRGB`), 12-scene Stage G, 4 `origin/pr/*` branches (`a08e0ac`/`afd2302`/`b2e238e`/`c10988d`), and Play-Ready Odin 3 deploy (`24d3f75`). |
| `2026-11-25..27` | `v0.5.0-beta`..`v0.5.1-beta` | `208746bb`, `da30d45d` | `208746b`, `da30d45` | `v0.5.0-beta` (`53`), `v0.5.1-beta` (`54`, `#545` merged); PRs `#529`/`#543`/`#579`/`#586` updated; `#582` closed; Odin 3 Stages A-F completed. |
| `2026-11-20..24` | `v0.4.7`..`v0.4.13-beta` | `2c72f20`..`c5b19bd` | `v0.4.7`..`v0.4.13` | `#481–#485`, `#504`, `#506`, `#508`, `#531`, `#534`, `#537` merged; `v0.4.12-beta-mali` deployed on `SM-X730`. |
| `2026-11-15..17` | `v0.4.3`..`v0.4.6-beta` | `5946454`..`0897fb8` | `0897fb8` (`v0.4.6`) | `#436`/`#461`/`#475` merged; MediaTek 13 MHz & `#450` eviction verified on `SM-X730`. |
| `2026-11-01..14` | `v0.2.10`..`v0.4.0-beta` | `4bad6dc`..`d0bda06` | `7bb5bc9` (`v0.3.2`) | `#183`, `#210`, `#245`, `#255`, `#278`, `#315` merged; initial `SM-X730` & `CPH2653` setup. |

Full 83-row historical release-check polling log (2026-10-31 to 2026-11-16): `.mali/archive/release-checks-2026-10-to-11.md`.

## 3. Active & Parked Engineering Initiatives

### A. Upstream PR Follow-Through & Mali Perf Pack
- **Merged Upstream (`v0.4.5-beta`–`v0.6.1-beta` / `upstream/main`):** `#315`, `#461`, `#436`, `#475`, `#480` (`c48d1b1`), `#481` (`d303dfd`), `#482` (`6840da4`), `#483` (`5c55081`), `#485` (`43c199a`), `#504` (`5df9dd9`), `#506` (`c02beea`), `#507` (`2e36682`), `#508` (`3d28f80`), `#529` (`63c9e1a`), `#531` (`5b78b37`), `#534` (`98dd516`), `#537` (`c27c1b7`), `#543` (`6bccdbf`), & `#545` (`08963d5`).
- **Closed:** `#518` (`6bb6c66`, `feat/vk-local-read` retained in fork) settled in favor of `#534` classic render passes on Mali `r49+`; `#582` (`53dd248`, `feat/mali-spirv-cleanup-discard`) closed after A/B showed `>= 0` regressions / zero runtime win.
- **OPEN PRs (`2/2`):** **`#579`** (`feat/mali-bc-astc` @ `0f4b8ee`, `MERGEABLE`, `4.97x`/`4.34x`/`3.58x` + cutout-128 + `13/13` Bionic PASS) and **`#586`** (`feat/mali-rp-merge-store-opt` @ `40ccf68`, included in `5816f3c`).
- **Held / Local Worktrees:** `feat/vk-render-cpu-hotpath` (`e54d6a8`) passed `9/9` Bionic and folded into `CPH2653` Turnip opt (`feat/op13-turnip-opt` @ `7f4cc9a`).
- **Consolidated Mali Release (`release/mali-0.6.1-beta` @ `5816f3c` on `f148bf57`):** Deployed `BOTWRecompAndroid-0.6.1-beta-mali-release.apk` (`fc7c978fa620...`, `versionCode 59`, cert `60fa2a5f...`, 6 Mali layers + ARMv8.2-A ThinLTO) onto `SM-X730` (`7/7` host + `21/21` Bionic PASS; live `40.00 FPS` `68% SGSR1` PASS).

### B. `v0.4.5-beta` Physical Mali Validation (Archived Reference)
1. **MediaTek 13 MHz Native-Mode Clock Fix (`SM-X730` PASS):** `LARECOMP_NATIVE=1` on Dimensity 9400+ scales 13 MHz timer reads to 19.2 MHz cleanly (`30.0 fps`, `0` errors).
2. **Mali Program Eviction (`#450`) & Reboot Free (`SM-X730` PASS):** `46` reboots freed up to `386` programs / `1,055` pipelines (`0` kept); `evict5m` freed `311` programs / `779` pipelines at flat `VmRSS ~3.50 GiB`.

### C. Dual-Target Engineering Roadmap (Odin 3 Primary + SM-X730 Non-Regression)

- **Primary Daily-Play Profile (Rooted AYN Odin 3, `1080p @ 120.00 Hz` AMOLED):** **"Native `1080p` (`1920x1080`, `100%`, `1:1`) `40.00 FPS` Ultra + Low-Power (`< 6–7.5 W`) + `tu_autotune` GMEM R&D"** (`16px` sub-native `65/68/70/85%` `SGSR1` + `100%` native bypass, no `>100%` SSAA/bicubic, `nouboopt` stays OFF on `a8xx`, no custom Turnip driver builds).
- **Protected Secondary Tier (`SM-X730` Mali-G925 `r49p1` + `CPH2653` Turnip):** Every shared change must preserve `100%` validated Mali-G925 behavior via vendor/capability gates; `PR-A` & `PR-B` split cleanly out of `feat/mali-40fps-opt` (`109f6d7`) atop `v0.5.0-beta` (`208746b`).

#### Active Staged Queue (Owner Approved `2026-11-27`)
1. **[COMPLETE] Stage A — `PR-A`, `PR-B` & Track `S1` (`Oryon 6+2`, Dynamic `ADPF`, `WC` Ring & `Native`):** `PR-A` (`0f75d15`) + `PR-B` (`3b45216`) + `S1` (`_Alignas(64)`, `-O3`, `WC` > `Cached`, `Native` wins `-1.9..-2.9 W`, `nouboopt` off guard on `a830`).
2. **[COMPLETE] Stage B — Track `S3` (Pass Consolidation, Feedback-Loop & `LRZ`):** `PR #582` + `PR #586` generalization cut passes `183.4->161.96` (`perf 142.62`) -> `8.31/6.19/8.82 W`, `61.7 °C`; `S3.3` feedback barrier kept `=0` default.
3. **[COMPLETE] Stage C — Track `S2` (`1080p Native Ultra` Visuals):** Locked `game_dynres=0`, `no_game_fxaa=1`+pre-HUD `SMAA`, `16x AF`, `IGN` dither, `OLED Black`, `2x` shadows & `1.5x` LOD Hard-Gate PASS (`40.00 FPS`, `0 >26ms`, Kakariko `p95 20.08–20.35<=20.5ms`, `9.16–9.40 W`, `<=62.1 °C`).
4. **[COMPLETE] Stage D — Tracks `S4` + `S5` + Play-Ready Deploy (`6d3df97`):** Turnip GPL (`669–779` fast-links, `0` fallbacks, boot wait `1324–1374->20.5–30.5ms`, `945` prewarm pipes), `S5` Suspend/Resume triad (`0` faults), `14/14` Bionic + Python tests, signed APK installed (`adb install -r`) + live INI configured + `26/26` saves intact.
5. **[COMPLETE] Stage E — Custom `Turnip-Odin3-BOTW` Driver (`ba14a35fbc`):** Built native `oryon-1` `ThinLTO` + continuous `LLVM PGO` (`76.4B` counts) Mesa `27.0` driver, discovered missing `VkImageFormatListCreateInfo` mutable-RT UBWC loss (`-2.5 ms`), disabled `fs_tex_prefetch`, deployed cleanly.
6. **[COMPLETE] Stage F (Track `S7`) — C-Side UBWC Fix, Late Input Latching, `1.5x`/`1:1` SSAO & 10-bit AMOLED (`c5bb977`):** Fixed stock Turnip/Mali `VkImageFormatListCreateInfo`, `40 FPS` Adaptive Late Input Latching (`0 > 26ms`), `1.5x` `1440x810` SSAO (`cb3[1].xy` blur), and `A2B10G10R10` output.
7. **[COMPLETE] Stage F-Hotfix + `v0.5.3-beta` (`9163714`) + Stage G (`24d3f75`) + 4 PR Branches:** Fixed 10-bit gamma via `R16G16B16A16_SFLOAT` promotion + piecewise `IEC 61966-2-1` `linear_to_srgb()` + `oled_black=0`; validated `12/12` `v0.5.3-beta` scenes at `40.00 FPS Ultra` (`0 > 26ms`); split & pushed `origin/pr/*` branches (`a08e0ac`, `afd2302`, `b2e238e`, `c10988d`); deployed Play-Ready APK (`26/26` saves `0` diffs).
8. **[COMPLETE] Stage H — Odin 3 Flagship R&D (`3f420b7`):** `H.1` inline warm-cache & GPL fast-link (`737/799` @ `0.01ms`) + async LTO (`629` swaps), `H.2` `gfast_win` VFX compute fix (`105/1304` live vbufs) + `EffectMgr dt`, `H.3` `physics_190` variable-`dt` bow/shield physics (`0.007%–0.019%`), `H.4` THP `MADV_HUGEPAGE` + NEON `Yaz0` (`123` RomFS `100%`, `885.1 MB/s`); deployed `1b7c18216747` (`12/12` scenes `39.98–40.00 FPS`, `27/27` saves `0` diffs).
9. **[IN PROGRESS] Stage I — Tab S11 (`SM-X730`, Dimensity 9400+ / `Mali-G925 r49p1`) Rock-Solid `40 FPS` & Silicon Optimization (`v0.6.1-beta-mali` @ `5816f3c` -> `6b396fa`):** Goal: lock `40.00 FPS` (`3V >= 99%`, `0 > 33.3 ms`, `RT p99 <= 20.0 ms`, `GPU p95 <= 23.5 ms`) at `68% SGSR1` on stock clocks and bring `75%` (`1920x1200`) into sustainable `<= 45.0 C` (`<= 29.0 MCyc/f` @ `1430–1508 MHz`) `180–300s` equilibrium. **Completed:** **Stage 0 (`22d9d87`)**, **Track A1 (`e1997ed`)**, **Track B v1 (`.mali/track-b-root/REPORT.md`)**, **Track A2a (`6b396fa`, `.mali/a2a-freeze-rt/REPORT.md`)** (`25/25` Bionic PASS, `gres-verify` `0` stale, `kakariko-pan` freeze `419.4->54.1 ms` / `0.1% 2.51->25.59`, `Thread-6` `39.72->35.29%`), and **Phase 1 Silicon Audit** (`.mali/silicon-9400p/SILICON_ROADMAP.md`). **Active 4-Stage Silicon Queue:** **S1** Observability (`kinstr_prfcnt` + `0%`-mux PMU + `LARECOMP_MALI_DIAG_FRAME` + thread names) -> **S2** G925 GPU wins (no-op blend Fragment Prepass, Classic `VkRenderPass` + `VK_EXT_ROAA` local-read, conditional CSF barriers & surgical VRS) -> **S3** Local `ARMv9.2-A` + Continuous IRPGO + ThinLTO `cdsort` + `CRC32X` -> **S4** Track B v2 root profile (fix 1000x µs CSF bug, `7488/8528 Mbps` LPDDR5X `755 mV` floor, `cpu7` 2 MB L2 isolation, `10 MB SLC` sweep, `180–300s` `75%` soak).

## 4. Completed Campaigns & Historical Index

Detailed historical milestone specifications are archived in `.mali/archive/MALI_PLAN_COMPLETED_2026_10_11.md`; raw evidence lives in `MALI_PROGRESS.md` and `.mali/`.

| Period | Milestone / Campaign | Pinned SHA | Outcome & Upstream Artifacts |
|---|---|---|---|
| `2026-10-30` | M1–M2: Fork setup & issue `#89`/`#105` triage | `4acbf40` (`0.2.5-beta`) | **COMPLETE.** Symptom matrix & `.mali/milestone-2/` |
| `2026-10-30..31` | M3, M3a, M3b: Toolchain, native deps & baseline APK | `3d66ac0` (`0.2.5-beta`) | **COMPLETE.** NDK r30, CMake 3.30.4, WSL `gen` deps, M3-v1 protocol |
| `2026-10-31..11-01` | M4: Physical device baseline (`SM-X730`, BOTW `1.9.0`) | `3d66ac0` (`0.2.5-beta`) | **COMPLETE.** Native teardown hang confirmed; 24-window GP/Hateno baseline |
| `2026-11-01` | Migrations `0.2.5 -> 0.2.8 -> 0.2.10` & M5, M5b | `b02302c`, `4bad6dc` | **COMPLETE.** Pipeline-cache state explained wait; 50 ms bursts proven vsync-phase effect |
| `2026-11-01..02` | M6–M9: Vsync-phase frame pacer (`VK_GOOGLE_display_timing`) | `9c6ab0e` (`4bad6dc`) | **COMPLETE / MERGED** as **PR #183** (60 Hz bursts eliminated; P2 120 Hz analyzed) |
| `2026-11-02` | M10: Residual 120 Hz `41.7/25 ms` background audit | `9c6ab0e` | **COMPLETE.** H-A supported (Display HAL / compositor side); factual comment on `#183` |
| `2026-11-02..03` | Teleport Dissolve noise fix + G925 audit (`P1–P3`) | `050fbc2`, `0c6908d` | **COMPLETE / MERGED** as **PR #210** (BC RT GPU-to-CPU shadow & lifetime fixes) |
| `2026-11-04` | `test_nvn_lifetime`, `format-probe`, Maintenance5/empty copy | `e2da27a`, `e9ef72c` | **COMPLETE / MERGED** as **PR #245** & **PR #255**; `#244` probe posted |
| `2026-11-04..05` | Steps `11a–11b`: Benchmark probe & MVP harness | `08fb8f5` (`c48606c`) | **COMPLETE / MERGED** as **PR #278** (3 scenes, scratch teleport, `ok`/`harness_error`) |
| `2026-11-05..08` | OnePlus setup (`Turnip V38`), Ultrawide UI & Loading aspect | `c48606c`, `761dcc0` | **COMPLETE.** Local fixes in `archive/ultrawide-fixes` & `loading-screen-aspect` |
| `2026-11-08` | Benchmark v2 (`f50e05a`, `346eaea`, `60813bb`) & `scenes` | `7bb5bc9`, `113ca2e` | **COMPLETE.** Published as **PR #315** (open); 13-scene set local |
| `2026-11-08` | Memory `12a` (`LARECOMP_MEMORY_TRACE=1`) + OnePlus audit | `7bb5bc9` | **COMPLETE locally.** `.mali/memory/12a/REPORT.md` |
| `2026-11-09..13` | Devices `0.3.4`, historical Mali-G720 test (retired), `benchmark-scenes-v2` | `3d9beeb`, `7b69caa` | **COMPLETE locally.** 11-scene set `7b69caa` |
| `2026-11-14` | Pipeline prewarming `#294` (`13a`, `13b`, `13b.1`) & Git cleanup | `d0bda06` (`0.4.0-beta`) | **NO-GO / PARKED** (`13c` skipped: ready before draw, only 1/3 stutter gain); `history.bundle` |
| `2026-11-15` | Dueling Peaks water cube root cause & `soft_linear` fix | `ab828a1` (`0.4.3-beta`) | **COMPLETE / OPEN PR #436** (`VK_FORMAT_R16G16B16A16_UNORM` fallback); devices updated to `v0.4.3-beta` |
| `2026-11-15` | Mali vs. Adreno+Turnip Entry RAM & 30-min Mali VMA audit | `5946454` (`0.4.3-beta`) | **COMPLETE.** No local patch needed; Turnip-only Adreno rule enacted |
| `2026-11-16` | Underwater walk `#296`/`#438` root cause & RT sync fix | `0230d2f` (`0.4.4-beta`) | **COMPLETE / OPEN PR #461** (Cases 1 & 2, `19/19` tests, live Mali & Turnip verified) |
| `2026-11-16` | Workspace cleanup, `main` FF & Antigravity migration | `6113c61a` (`0.4.5-beta`) | **COMPLETE.** `57.59 GiB` freed, legacy remnants purged, `main` FF'd, `.agents/` + English docs published to `mali-workspace` |
