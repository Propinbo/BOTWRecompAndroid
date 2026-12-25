# Stage S11-B (`s12-texhash-smooth`) Report: Async Chunked Texture Re-Hash, `O(1)` WT Skip & `MW_PERF_VSTRIM` Inline `.smeta` Fastpath

- **Date:** `2026-12-25`
- **Worktree / Branch:** `.mali/worktrees/s12-texhash-smooth` (`feat/mali-s12-texhash-smooth`, atop `archive/20261225/s11-tabs11-pacing-vrs` `8c28cbb`)
- **Rollbacks Preserved Untouched:** `.mali/worktrees/s11-tabs11-pacing-vrs` (`8c28cbb`), `s10-rebase-092` (`e0af83e`), `s9-oppo-x9pro`, `s8-benchmark-v3`, `s7-ultra-eco`, and all `.mali/worktrees/pr-*`.
- **Commits (`3` clean modular commits, `12` files, `workspace_check.py pr --base archive/20261225/s11-tabs11-pacing-vrs --allow-protected PASS`):**
  1. `fab8e92` — `perf(vk,textures): stagger and offload periodic full texture hash with O(1) WT skip and chunked cancellation`
  2. `c5afdf4` — `perf(vk,shaders): re-enable bounded inline .smeta warm-program loads under MW_PERF_VSTRIM with pair keys`
  3. `05245ab` — `test(vk,mali): add regressions for staggered async texture re-hash and VSTRIM pair .smeta fastpath`
- **Target Hardware:** Samsung Galaxy Tab S11 (`SM-X730`), Dimensity 9400+ (`MT6991`, `4x A720 + 3x X4 + 1x X925`, shared 12 MB L3), ARM Mali-G925-Immortalis MC12 (`v1.r49p1-03bet0`), Android 16 (API 36), `2560x1600 @ 120.00 Hz` AMOLED — **100% unrooted (`0` `su`, `0` `run-as`)**.
- **Deployed Daily-Driver Binary:** `.mali/apk/s12-texhash-smooth/BOTWRecompAndroid-s12-092-tabs11.apk` (`99,469,867` bytes, `SHA-256: 768702a900139862f17334a1516709a8a11f70c7eb17124f328608e46839252b`, `apksigner` cert `60fa2a5f462fd95d30b37dde54d769de8986d7c8377e13c3ea5773088f20527a`, installed in-place via `adb install -r`).
- **Pre-Flight Unrooted Backup:** `.mali/user-backup/2026-12-25/tabs11/` (`preflight.sha256`, `base.apk`, `botwrecompandroid.ini`, `game_version.txt`).

---

## 1. Root Causes Resolved

### 1.1 Periodic 3-Second (`120`-Frame) `+5.5..+7.5 ms` Synchronous Texture Re-Hash Burst (`Commit 1`, `fab8e92`)
- **Root Cause:** BOTW uploads a static `60,083,712 B` (`57.30 MiB`) texture atlas during loading (`f=391..393`), then remains on the loading screen `> 120` frames. On first draw after arrival, `textures.c` hit `full_hash_budget == (4u << 20)` oversize bypass and ran `hash_full(mem, 57.3 MiB)` synchronously on `vk-render` even with `vk_pages_changed() == 0`. Because `120 % 8 == 0`, the burst phase-locked permanently onto a single `mod 120` frame across all 3 scenes (`+5.56 ms` Kakariko, `+6.49 ms` Zora, `+5.44 ms` Korok; peaks up to `+10.49 ms` / `26.29 ms` pure CPU).
- **Fix (`fast_hash.h`, `tex_hash_policy.h`, `vk.h`, `textures.c`, `exec.c`):**
  - Pinned background `tex check` worker (`tcheck_main`) to `cpu0–3` via `plat_worker_thread_pin()` with dynamic `plat_cpu_affinity_epoch()` re-pin.
  - Replaced fixed `120`-frame periodic TTL with deterministic per-slot `vk_tex_periodic_interval()` in `[120..183]` frames (`~3.0..4.6 s`), breaking the `120 % 8 == 0` phase-lock.
  - Removed the `> 4 MiB` synchronous `vk-render` bypass when async periodic verification is active (`LARECOMP_TEX_PERIODIC_ASYNC=0` rollback); offloaded periodic full-hash checks of unwritten static textures to `tcheck_main` in cancellable `1 MiB` chunks (`vk_fast_hash_words_cancellable()`, `< 0.7 ms` unmap/eviction abort latency, `hash_gen` stale-job guard, `!suspect` + `full |= suspect` safety for non-`SIGSEGV` silent mutations).
  - Added `O(1)` dirty-generation skip (`vk_pages_changed_fast()` checking `plat_wt_dirty_gen()` + `vc_epoch`) to skip redundant cold page-table rescans while preserving `*now = since` for `for_rt_load`.
  - Kept linear tiles (`flags & 0x50`), real CPU writes (`ch > 0`), RT loads, restyles, discards, suspects, and dynamic untracked textures strictly synchronous.

### 1.2 `67` / `45` Warm-Run `skipped_draws` Under `MW_PERF_VSTRIM` (`Commit 2`, `c5afdf4`)
- **Root Cause:** `MW_PERF_VSTRIM` (default on Mali) disabled `.smeta` caching (`exec.c:5801, 5955`), leaving `warm-cache fastpath: prog 0 hits` and pushing newly encountered steady-state shader pairs onto async compilation (`67` `skipped_building` draws in Kakariko, `45` in Zora).
- **Fix (`shader_meta_cache.h`, `shaders.h`, `shaders.c`, `exec.c`):**
  - Kept `.smeta` v6 schema (`MW_META_VERSION == 6u`, `sizeof(MwMetaHdr) == 168`, `sizeof(ShaderKey) == 112`) completely unchanged; added deterministic `(VS, FS)` pair key (`mw_vstrim_pair_key()`) combining `vs_key` + normalized `fs_pre` (`vs_out_mask = 0`) so one VS shared across multiple FS shaders resolves to each FS's exact trimmed VS `.spv`.
  - Added `vk_spirv_has_cached()` + `mw_meta_peek_stage()` (`prog_inline_warm_ready()`) gating the bounded `3.0 ms/frame` inline fast-load strictly to true warm hits where **both** `.smeta` headers AND **both** `.spv` binaries already exist on disk (genuine cold `.spv` misses punt asynchronously to `translate_program`).
  - Added `LARECOMP_VSTRIM_META=0` rollback env and wired lookahead (`exec.c:12621`) to the same pair-key helper.

---

## 2. Gate 1 — Unit Verification & Cleanliness (`PASS`)

- **PR Cleanliness (`workspace_check.py pr`):** `worktree=s12-texhash-smooth base=archive/20261225/s11-tabs11-pacing-vrs commits=3 files=12 mergeable=YES — PASS`.
- **Host Python Regressions:** **`11/11` PASS** (`tools/test_*.py` with NDK r30).
- **Unrooted Bionic C Regressions on `SM-X730`:** **`53/53` PASS** (`52/52` `tools/test_android_runtime.ps1` + standalone `test_pipeline_prewarm.c`, `/data/local/tmp/botwrecompandroid-tests` deleted):
  - New `tools/test_tex_hash_smooth.c`: ARM64 CRC32 & scalar chunked bit-identity, `57.3 MiB` (`60,083,712 B`) async offload + strict sync cap + stagger spread, real pthread `1 MiB`-chunk cancel latency (**`0.615 ms`** on `SM-X730`), silent byte-flip detection, stale `hash_gen` suppression, and `O(1)` WT clean-gen invariants.
  - Extended `tools/test_shader_meta_cache.c`: `MW_PERF_VSTRIM` multi-FS sharing (`VS + FS_full` vs `VS + FS_depth`), distinct pair keys, warm `.spv` hit vs cold `.spv` miss rejection.
  - Extended `tools/test_rt_load_upload.c` (Case `8e`): end-to-end `get_program()` VSTRIM multi-FS inline hits (`state=1`, `stat_warm_prog_hits += 2`) + cold `.spv` miss async fallback (`stat_meta_misses += 1`).

---

## 3. Gate 2 — Fresh `7`-Scene `IRPGO` (`0` Warnings) & Cooled Paired 3-Scene A/B

- **Fresh `7`-Scene `IRPGO`:**
  - Built instrumented `ARMv9.2-A` APK (`BOTWRecompAndroid-s12-pgogen-tabs11.apk`, `SHA-256: 49f8f65d090a...`, cert `60fa2a5f...`), ran `3` short `< 165s` unrooted batches (`pgo_batch1..3`, immune to Samsung's `180s` Touch Protection), collecting `10` non-empty `.profraw` traces (`~1.123 MB` each) while populating VSTRIM pair-keyed `.smeta` files on disk (`+1,570` entries, `7,682` `.spv` untouched).
  - Merged via NDK r30 `llvm-profdata merge` -> `.mali/silicon-9400p/s12_texhash_smooth/tabs12_s12.profdata` (`1,542,952` bytes, `5,760` functions, `80,272` blocks, `43,231,730,920` total block counts).
  - Final strict Release APK (`BOTWRecompAndroid-s12-092-tabs11.apk`, `99,469,867` B, `SHA-256: 768702a90013...`, cert `60fa2a5f...`): strict `-Werror=profile-instr-out-of-date` PASS, **`0` `-Wbackend-plugin` / `profile-instr` warnings** (`PGO_WARN_COUNT=0`).

### 3.1 Cooled Paired 3-Scene A/B (`s11` vs `s12` Final — `0` Override Env Vars, `TS=0`, `HAL SKIN <= 33.5 °C`)

| Scene (`120.00 Hz`, `cap40`, `75%` `SGSR1+EdgeAA+HDR10+2x Shadows`) | Build | Effective FPS | 1% / 0.1% Low FPS | `<=3V` (`<=2V`) | `GPU p50 / p95` (ms) | `RT p50 / p95` (ms) | `CPU` % | `HAL SKIN -> AP` (`°C`, `TS`) | `skip / comp` |
|---|---|---:|---:|---:|---:|---:|---:|---|---:|
| **`kakariko-day`** | `s11` (`eda31314`) | `39.51` | `36.20 / 35.22` | `94.84%` (`1.27%`) | `24.85 / 26.04` | `23.89 / 25.28` | `23.7%` | `32.9->40.6 / AP 44.4` (`TS 1->1`) | `67 / 1` |
| **`kakariko-day`** | **`s12` (`768702a9`)** | **`40.00 (+0.49)`** | **`39.41 (+3.21) / 39.28 (+4.06)`** | **`82.99%` (`17.01%`, `100.00% <=3V`)** | **`23.51 / 24.74`** | **`17.92 / 20.08`** | `25.6%` | `33.4->41.9 / AP 47.8` (`TS 1->2`) | **`0 / 0`** |
| **`zora-plaza`** | `s11` (`eda31314`) | `40.00` | `39.14 / 39.05` | `83.57%` (`16.51%`) | `23.81 / 25.33` | `17.13 / 19.43` | `24.8%` | `33.4->40.5 / AP 45.5` (`TS 0->1`) | `45 / 2` |
| **`zora-plaza`** | **`s12` (`768702a9`)** | **`40.00`** | `38.96 / 38.58` | `81.07%` (`18.93%`, `100.00% <=3V`) | **`22.15 / 23.29`** | **`16.68 / 18.45`** | **`24.0% (-0.8 pp)`** | `33.5->40.8 / AP 45.8` (`TS 0->1`) | **`0 / 0`** |
| **`korok-plaza`** | `s11` (`eda31314`) | `40.00` | `38.72 / 36.73` | `90.56%` (`9.52%`) | `22.37 / 23.36` | `16.52 / 18.82` | `22.2%` | `33.5->39.5 / AP 44.5` (`TS 0->0`) | `0 / 0` |
| **`korok-plaza`** | **`s12` (`768702a9`)** | **`40.00`** | **`39.03 (+0.31) / 38.72 (+1.99)`** | `88.99%` (`11.01%`, `100.00% <=3V`) | `22.90 / 23.86` | **`15.88 / 18.55`** | **`22.0% (-0.2 pp)`** | **`33.1->39.6 / AP 42.5 (-2.0 °C)`** (`TS 0->1`) | **`0 / 0`** |

### 3.2 `mod 120` 3-Second Pure-CPU Spike & Runtime Counter Proof (`frames.csv` + `bench.log`)

| Scene (`1,200` steady frames) | `s11` Worst `mod 120` Bucket (`med / delta / max`) | **`s12` Worst `mod 120` Bucket (`med / delta / max`)** | `s11 -> s12` `period > 27 ms` | `s12` `warm-cache fastpath` (`prog` / `pipe`) | `s12` `[tex-smooth]` (`o1_skips` / `async` / `deferred` / `hits`) |
|---|---|---|---|---|---|
| **`kakariko-day`** | `mod=69`: `21.36 ms` (`+5.56 ms`, max `26.29 ms`) | **`mod=78`: `18.99 ms` (`+1.47 ms`, max `20.01 ms`, `-6.28 ms`)** | `25 -> 1*` (max steady `25.52 ms`) | **`prog 287 hits`**, `pipe 703/0` (`meta 499/6`) | `o1=689`, `async=11,728`, `def=986`, `hits=0` |
| **`zora-plaza`** | `mod=61`: `23.22 ms` (`+6.49 ms`, max `24.47 ms`) | **`mod=32`: `17.74 ms` (`+1.45 ms`, max `19.17 ms`, `-5.30 ms`)** | `1* -> 1*` (max steady `25.97 ms`) | **`prog 213 hits`**, `pipe 673/0` (`meta 444/0`) | `o1=745`, `async=10,714`, `def=863`, `hits=0` |
| **`korok-plaza`** | `mod=51`: `21.59 ms` (`+5.44 ms`, max `22.50 ms`) | **`mod=73`: `17.17 ms` (`+1.62 ms`, max `18.06 ms`, `-4.44 ms`)** | `2 -> 1*` (max steady `25.83 ms`) | **`prog 232 hits`**, `pipe 661/0` (`meta 410/0`) | `o1=730`, `async=7,723`, `def=109`, `hits=0` |

*\*The lone `> 27 ms` frame in every `s12` run is frame 1 of the window (the harness's `screenshot=1` PNG readback); `1,200/1,200` steady gameplay frames across all 3 scenes finished in `<= 25.97 ms`.*

- **Visual Verification:** High-res inspection of upright `2560x1600` PNGs (`kakariko-day_r0.png`, `zora-plaza_r0.png`, `korok-plaza_r0.png`) confirmed zero texture corruption, zero missing geometry, zero terrain curtains, clean shadows/godrays/rain/water/HUD.

---

## 4. Clean Daily-Driver Launch & Storage Integrity (`0` `su`, `0` `run-as`)

- Clean cold icon-tap launch (`daily_driver_launch.log`, zero `--es env`, `TotalTime: 629 ms`): verified `0.9.2-beta (versionCode 71)`, `classic RP ROAA: on`, `Mali RP merge/store/narrow barriers: on`, `Mali static VRS: off`, `RT format list: on (Mali AFBC)`, `vk_pipelines: 60,121 KB`, `auto paper white -> 147 nits (snap=1)`, `cpu topology ... shared_l3=1 rpair=0xc0(2) gpair=0x30(2) worker=0xf(4) guest_hot=0xf0(4)`, `0` errors; `am force-stop` left `pidof` empty.
- Janitor left **`0` `_bench_*` dirs**; `/data/local/tmp/botwrecompandroid-tests` deleted (`TMP_GONE`).
- Installed APK SHA-256 verified (`768702a900139862f17334a1516709a8a11f70c7eb17124f328608e46839252b`).
- Root `botwrecompandroid.ini` (`0896f4a95213...`) and `game_version.txt` (`7ef97be1c7cb...`) matched `.mali/user-backup/2026-12-25/tabs11/preflight.sha256` with **`0` diffs**; `7,682` `.spv` + `31,693` `.smeta` (`39,375` total), `59M` (`60,121 KB`) `vk_pipelines`, and all `10` save slots under `v190/save/save_0` remain intact.
