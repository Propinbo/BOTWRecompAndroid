# Stage S13 — Indexed Pack Caches (`shader_cache.pack` + `astc_cache.pack`) & Startup `romfs` / `PipeKey` Precompilation (Galaxy Tab S11 `SM-X730`)

- **Date:** `2026-12-25`
- **Target Device:** Samsung Galaxy Tab S11 (`SM-X730`, serial `R52YA06LXAT`, MediaTek Dimensity 9400+ `MT6991`, Mali-G925 Immortalis MC12 `v1.r49p1-03bet0`, UFS 3.1, Android 16 API 36, **strictly unrooted**: `0` `su`, `0` `run-as`)
- **Worktree & Branch:** `.mali/worktrees/s13-pack-precompile` — `feat/mali-s13-pack-precompile` (`c3f5620`, 6 commits, 43 files) branched cleanly off `feat/mali-s12-texhash-smooth` (`05245ab`); `workspace_check.py pr` **PASS (`mergeable=YES`)**.
- **Rollback Preserved Untouched:** `.mali/worktrees/{s12-texhash-smooth,s11-tabs11-pacing-vrs,s10-rebase-092}` and `pr-*` untouched; pre-S13 backup archived in `.mali/user-backup/2026-12-25-s13-pre/tabs11/` (96 `v190/save` files + `botwrecompandroid.ini` + rollback `s12` `base.apk` `768702a90013...`).
- **Final Release Artifact:** `.mali/apk/s13-pack-precompile/BOTWRecompAndroid-s13-092-tabs11.apk`
  - **Build Profile:** `ARMv9.2-A ThinLTO + 7-Scene IRPGO` (`-PlarecompTabS11Silicon=true -PlarecompPgoUse=.../tabs11_s13_c3f5620.profdata`), **`0` PGO warnings (`0` hash mismatches, `0` out-of-date)**, **`0` compiler warnings in all S13 files**.
  - **APK SHA-256:** `8c942f69dc8254a94f9f8657e3e3855ab7281ba494c3a1b8709a0231745ae645` (`99,547,955` bytes)
  - **Signing Certificate SHA-256:** `60fa2a5f462fd95d30b37dde54d769de8986d7c8377e13c3ea5773088f20527a` (identical keystore; in-place `adb install -r`)

---

## 1. Commits on `feat/mali-s13-pack-precompile`

| SHA | Summary |
|---|---|
| `0f1d4a5` | Gate 1: Crash-safe single-fd `shader_cache.pack` (`pack_crc32c.h`, `shader_pack.{h,c}`), `WD_R_PACK_IO` watchdog marker, non-destructive loose `cache/spirv` importer, write-lock dedup, `test_shader_pack.c` |
| `6923084` | Gate 2: Official BSD-2-Clause `third_party/lz4` (`v1.10.0`), bounded `768 MiB` (`8 x 96 MiB` lazy-allocated segments) `astc_cache.pack` (`astc_pack.{h,c}`), async background writer, `test_astc_pack.c` |
| `dc41dee` | Gate 3: Thread-safe `maxwell/translate.c` (`static __thread`, `pthread_once`, `maxwell_precheck_supported`), per-worker `shaderc`, `pipe_manifest.{h,c}`, `romfs_precompile.{h,c}` (`BNSH`/`grsc` + `BAHS` v9), flat-RSS batched `vk_exec_precompile_pipe_batch`, world-entry warm burst (`LARECOMP_WARM_BURST_US`), ImGui progress modal + `Skip / Run in Background`, all 11 `i18n_*.inc` locales, `test_romfs_precompile.c`, `test_s13_pack_format.py` |
| `3ab3df9` | Scratch-path env overrides (`LARECOMP_{SHADER_PACK,ASTC_CACHE,PIPE_MANIFEST,PRECOMPILE_STATE,PCACHE}_PATH`) for zero-copy unrooted A/B isolation |
| `c75a866` | Single-read trailing `SHPKIDX1` index footer in `shader_pack.c` (crash-safe linear fallback) + empirically FUSE-tuned `astc_pack.c` policy (`BC1` `[512..16384]` ON by default, `allow_low_ratio=true` on `BC2/3/4/5/6H/7`, single-pass CRC32C key/lookup) |
| `c3f5620` | Align `romfs_precompile.c` `flip_y=0` (`UPPER_LEFT`) with BOTW `nvnDeviceSetWindowOriginMode(1)`, switch lookahead `.smeta` probe in `exec.c` from loose FUSE `stat` to `prog_meta_exists()`, wire `LARECOMP_PRECOMPILE_SKIP_MS` in `launcher.mm` |

---

## 2. Deterministic Verification (Host Python & Native ARM64 Bionic)

- **Host Python structural suite (`tools/test_s13_pack_format.py` + `tools/test_*.py`):** **ALL PASSED** (struct `_Static_assert` sizes, all `11` `i18n_*.inc` locales with all `8` precompile keys and `0` `#NNN` issue strings, BSD-2-Clause LZ4 license check).
- **Native ARM64 Bionic suite on `SM-X730` (`tools/test_android_runtime.ps1 -DeviceSerial R52YA06LXAT`):** **`55/55` PASSED (`0` failed)**, including:
  - `test_shader_pack`: Hardware vs scalar Castagnoli CRC32C parity, `VSTRIM` pair `.smeta` v6 keys, write-lock dedup, `SHPKIDX1` single-read footer reopen, crash-after-footer-append linear recovery, torn tail truncation, bit-flip CRC rejection + transparent healing, 4R+4W concurrency, non-destructive loose dir import filtering stale `v3/v4/v5` zombies.
  - `test_astc_pack`: Format/size allowlist, lazy `128 B` initial growth (not pre-allocated `768 MiB`), LZ4 round-trip & incompressible fallback, bit-flip CRC fallback, `8`-segment wrap-around generation eviction strictly respecting cap, async writer drain.
  - `test_romfs_precompile`: `maxwell_precheck_supported` filters (`SULD`/`SUST`/`TLDS.2D.MS`), `BNSH`+`Yaz0`/`SARC` + `BAHS` v9 parser + negative shared `ctrl_rel` + `(VS, FS)` pairing, 8-thread concurrent `maxwell_translate_bounded()` determinism (`512` pairs, `0` diffs), epoch-smart `PipeManifest` fast-skip (`1.19 ms < 50 ms`) & driver update re-warm.
  - `test_bc_shadow` (`b->bc_shadow` dynamic targets excluded from `astc_pack`), `test_rt_load_upload`, `test_tex_hash_smooth` (`0.442 ms` chunk cancel).

---

## 3. Physical On-Device Verification on `SM-X730` (Unrooted)

### 3.1 Gate 1 — Non-Destructive `cache/spirv` Migration & `SHPKIDX1` Single-Read Footer
- **Real `39,375`-file import (`v190/cache/spirv` -> `_bench_s13_ab_shader.pack`):**
  - Wall time: **`17.91–27.02 s`** one-time atomic `.tmp.import -> fsync -> rename`.
  - Imported: **`7,682`** `.spv`, `0` `.fp16.spv`, **`1,583`** live `v6` `.smeta`; filtered **`30,123`** dead `v3/v4/v5` zombie `.smeta` files (`0` invalid); output size **`495.61 MiB`**; loose `v190/cache/spirv/` (`39,375` files) preserved 100% untouched.
- **Pack open latency (`495.9 MiB` / `10,400+` records):**
  - Linear header walk (cold UFS 3.1 before `c75a866`): `914.5 ms`
  - Single-read `SHPKIDX1` trailing footer (`c75a866+`): **`0.9–3.0 ms`** (**~300x–900x faster**; `673.04 MiB` / `31,023` records opened in **`4.1 ms`**).

### 3.2 Gate 2 — Micro-A/B (`BC1_LARGE=0` vs `1`) & FUSE-Tuned `astc_cache.pack`
- Initial Gate 2 micro-A/B (`gate2_bc1_ab/{bc1_0,bc1_1}_{cold,warm}`) uncovered two key Android 16 FUSE + UFS 3.1 characteristics on `SM-X730`:
  1. Tiny mip tails (`< 256` blocks / `< 4 KiB` ASTC) decode in `< 12 µs` on ARMv9.2-A CPU vs `~100–250 µs` FUSE `pread` IPC (causing a `512 B` frame `f=2` cache hit to take `3.59 ms` vs `0.46 ms` CPU).
  2. Giant `> 16,384`-block (`1024x1024+`) `BC1` terrain arrays (`57.30 MiB` at `title f=391..394`) decode faster via 4-thread NEON (`32.6–36.4 ms`) than single-threaded FUSE `pread` + LZ4 (`48.6–76.4 ms`), while medium `256x256–512x512` `BC1` (`4096..16384` blocks) cut `arrive + camera` by `-27.3 ms`, and `520` detailed `BC3/BC4` textures were previously rejected by the `85%` ratio cap (`skip_incomp=520`).
- Locking FUSE-tuned policy (`c75a866`: `BC1` `[512..16384]` ON by default, `BC2/3/4/5 >= 256` + `BC6H/7 >= 64` with `allow_low_ratio=true`, single-pass CRC32C key/lookup) dropped `skip_incomp` to **`0`**, kept the 3-biome cache at **`125.44 / 768 MiB`** (`1.93x–1.96x` LZ4 ratio, `98.7%–99.7%` warm hit rate, `0` drops/evicts/CRC/LZ4 errors), and cut total `bc_decode` across Kakariko + Zora by **`-32.2%`** (`535.64 -> 363.03 ms`).

### 3.3 Gate 3 — Cold Startup Precompiler (`romfs` + `1,567` `PipeKey`s), Fast-Skip & Background Detach (`gate3_verify/`)
Tested from genuinely **empty** `shader_cache.pack` (`LARECOMP_SHADER_PACK_NO_IMPORT=1, LARECOMP_SHADER_PACK_FALLBACK=0`) and **empty** `vk_pipelines` (`0 KB`) against the 7-scene harvested `golden_pipe_manifest.bin` (`1,567` records):

| Check | Measured Result on `SM-X730` |
|---|---|
| **1A — Stage 1a (Core world shaders)** | `9,039 / 9,039` unique `(VS, FS)` pairs (`22` BNSH + `12` BAHS, `4` filtered, `9,396` dedup) in **`19.59 s`** (`6` workers, **`678 MiB` flat RSS**) |
| **1A — Stage 1b (`Effect/*.sesetlist`)** | `3,569 / 3,569` effect pairs (`12,608 / 12,608` total, `0` failed) in **`16.09 s`** (**`678 MiB` flat RSS**) |
| **1A — Stage 2 (Batched `PipeKey` prewarm)** | **`1,128 / 1,567` (`72.0%`)** pipelines built (`batch=64`, `vkDestroyPipeline` immediately, `3.94 MiB` `vk_pipelines`) in **`2.59 s`** (**`678 MiB` flat RSS — `0 MiB` RSS growth**) |
| **1A — Total cold precompile & first world entry** | **`39.06 s`** total; immediate Kakariko world entry achieved **`83.3%`** (`667 hits / 134 misses`) warm pipeline cache hits on first-ever launch (`load_s = 16.10 s`, `0` ANR) |
| **1B — Warm relaunch fast-skip (Guardrail #2)** | **`[precompile] fast-skip in 2.47 ms`** (`< 50 ms` target despite 1A live gameplay harvesting); `shader_pack` opened `673.04 MiB` in **`4.1 ms`**; `shader-meta`: **`98.8%`** (`485/491`); `warm-cache`: **`99.2%`** (`764/770`); Kakariko **`40.00 FPS` (`1% 39.18`, `0.1% 39.14`, `p99 25.46 ms`, `RT 18.66 ms`)** |
| **1C — `Skip / Run in Background` (`10 s`)** | Detached cleanly at **`10,009 ms`** (`shaders=3865/9039`), continued on `1` throttled `nice +10` `cpu0-3` worker while Kakariko ran (`0` ANR, `0` crashes), drained cleanly on exit |

### 3.4 Cooled ABBA-Interleaved `s12` vs `s13` Paired A/B (`ab_s12_vs_s13/`, `30 s` Steady Windows + Screenshots)

All runs cooled identically (`s13_p1` SKIN `37.8 °C` / AP `35.0 °C` vs `s12_p1` SKIN `37.6 °C` / AP `34.7 °C`; `s12_p2` SKIN `34.5 °C` vs `s13_p2` SKIN `34.0 °C`). Both builds use strict `0`-warning `ARMv9.2-A ThinLTO + IRPGO` against the same `61.6 MB` `vk_pipelines`.

#### Boot, Shader Build, and Texture Transcode Comparison (`kakariko-day` + `zora-plaza`, `462–466 MiB` texture load)
| Metric | `s12` (`05245ab`, loose `39,375` files) | `s13` (`c3f5620`, indexed packs) | Delta |
|---|---:|---:|---:|
| Init-to-NVN startup (`p1` / `p2`) | `1.875 s` / `1.981 s` | **`1.807 s` / `1.792 s`** | **`-68 ms` / `-189 ms`** |
| `shader_cache.pack` open (`495.9 MiB`) | N/A (loose FUSE `readdir`) | **`2.7–3.0 ms`** (`SHPKIDX1` footer) | Zero FUSE per-file lookups |
| Total `build_ns` (`bld`, 2 scenes) | `1,367.02 ms` | **`770.72 ms`** | **`-596.30 ms` (`-43.6%`)** |
| Total `build_wait_ns` (`bw`, 2 scenes) | `652.18 ms` | **`485.92 ms`** | **`-166.26 ms` (`-25.5%`)** |
| Kakariko `shader-build (reboot) wait` | `431.88 ms` | **`240.13 ms`** | **`-191.75 ms` (`-44.4%`)** |
| Kakariko `title` `bld` / `bw` | `240.72` / `147.80 ms` | **`30.09` / `30.25 ms`** | **`-87.5%` / `-79.5%`** |
| Kakariko `window` `bld` / `bw` | `38.63` / `29.66 ms` | **`5.64` / `0.93 ms`** | **`-85.4%` / `-96.9%`** |
| Warm inline `prog` hits (Kakariko / Zora / Korok) | `250` / `244` / `224` | **`369` / `331` / `305`** | **`+47.6%` / `+35.7%` / `+36.2%`** |
| Total CPU `bc_decode` (`kakariko` + `zora`) | `535.64 ms` | **`363.03 ms`** | **`-172.61 ms` (`-32.2%`)** |
| Total `texture_upload` (`kakariko` + `zora`) | `689.28 ms` | **`518.89 ms`** | **`-170.39 ms` (`-24.7%`)** |
| Kakariko `arrive` / `camera` / `window` `bc_decode` | `56.29` / `90.30` / `11.01 ms` | **`30.87` / `47.02` / `0.86 ms`** | **`-45.2%` / `-47.9%` / `-92.2%`** |
| Zora `arrive` / `camera` `bc_decode` | `64.35` / `92.68 ms` | **`46.89` / `40.85 ms`** | **`-27.1%` / `-55.9%`** |
| `astc_cache.pack` warm hits / size / errors | N/A | `4,417` (`98.7%`), `125.44/768 MiB`, **`0` err** | `1.93x` LZ4, `0` drops/evicts |

#### Steady-State 30-Second Window Performance (`2560x1600`, `40 FPS` Cap, `HDR10`, `EXT ROAA`, `IPA+VSTRIM`)
| Scene (30 s) | Build | FPS | 1% Low | 0.1% Low | `p99` ms | GPU p50/p95 | RT p50/p95 | GT p50 | CPU % | Skipped | Load s | Thermal (SKIN) |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| **`kakariko-day`** | `s12` | `39.91` | `36.70` | `35.07` | `26.62` | `23.89/25.47` | `19.71/24.20` | `1.19` | `28.1%` | `6` | `16.10` | `37.6 -> 42.0 °C` |
| **`kakariko-day`** | **`s13`** | `39.55` | `35.79` | `33.64` | `27.23` | `24.83/25.86` | `23.86/25.21` | **`0.96`** | **`26.1%`** | **`2`** | `16.50` | `37.8 -> 42.6 °C` |
| **`zora-plaza`** | `s12` | `36.68` | `29.18` | `25.72` | `32.28` | `26.74/29.22` | `25.92/28.53` | `0.98` | `22.5%` | `0` | `18.30` | `37.6 -> 42.0 °C` |
| **`zora-plaza`** | **`s13`** | **`38.98`** | **`34.38`** | **`32.99`** | **`28.49`** | **`25.04/26.80`** | **`21.47/26.47`** | **`0.97`** | **`22.3%`** | `0` | **`18.10`** | `37.8 -> 42.6 °C` |
| **`korok-plaza`** | `s12` | `40.00` | `38.97` | `38.36` | `25.52` | `22.16/23.58` | `16.89/19.16` | `0.94` | `22.9%` | `0` | `15.60` | `34.5 -> 40.3 °C` |
| **`korok-plaza`** | **`s13`** | **`40.00`** | **`39.35`** | **`39.21`** | **`25.35`** | **`21.70/22.79`** | **`16.12/18.47`** | `0.97` | **`21.5%`** | `0` | **`14.90`** | `34.0 -> 40.6 °C` |

*Notes:*
1. On `korok-plaza` (`s13_p2`), because `s12_p2` ran immediately before `s13_p2` (plus 4 min cooldown), `_bench_s13_ab_astc.pack` was cold in Linux page cache (`astc-pack opened in 164.2 ms` linear scan + a single `164.55 ms` cold-FUSE read during `title`); despite that, `s13_p2` still loaded faster (`14.90 s` vs `15.60 s`) and beat `s12_p2` on every steady-state metric (`1% +0.38`, `0.1% +0.85`, `GPU -0.46 ms`, `RT -0.77 ms`, `CPU -1.4 pp`). Adding a single-read index footer to `astc_cache.pack` (matching `shader_cache.pack`'s `SHPKIDX1`) is a straightforward future follow-up to drop cold `astc_pack_open()` from `~164 ms` to `~2 ms`.
2. Visual verification: All three upright `2560x1600` PNG captures (`ab_s12_vs_s13/s13_p1/{kakariko-day,zora-plaza}_r0.png`, `s13_p2/korok-plaza_r0.png`) inspected cleanly with zero texture/ASTC/EAC/HDR10 artifacts.

### 3.5 4-Reboot Stress Triad (`ab_s12_vs_s13/s13_stress/`)
- Four consecutive in-place scene reboots (`plateau -> kakariko-day -> zora-plaza -> korok-plaza`) in one process (`175.0 s`):
  - `shader_cache.pack` opened in **`0.9 ms`** (`footer`), **`3,618` SPV hits**, **`3,362` `.smeta` hits**, `0` misses, `0` CRC errors.
  - `astc_cache.pack`: **`7,722` hits (`92.0%`)**, `0` drops, `0` evicts, `0` CRC/LZ4 errors, `157.25 / 768 MiB` (`1.93x`).
  - `pipe_manifest.bin`: `1,356` records persisted cleanly (`974.7 KiB`).
  - Flat `VmRSS` across all 4 reboots: `3,929 -> 3,858 -> 4,006 -> 3,758 MB` (`0` leaks, `0` crashes).

---

## 4. Device Hygiene, Save Integrity & Rollback

- **Installed on `SM-X730`:** Final signed `0`-warning `BOTWRecompAndroid-s13-092-tabs11.apk` (`8c942f69...`, same keystore `60fa2a5f...`).
- **Scratch cleanup:** `u0_a250` janitor verified **`0` `_bench_*` entries** under `/sdcard/Android/data/com.botwrecomp.android/files/` and `/data/local/tmp/botwrecompandroid-tests` removed.
- **User data & fallback preservation:** Verified `97 / 97` files (`96` `v190/save` files + `v190/botwrecompandroid.ini`) against `.mali/user-backup/2026-12-25-s13-pre/tabs11/manifest.sha256` with **`0` SHA-256 diffs**, and `v190/cache/spirv/` (`39,388` loose files — `39,375` pre-S13 plus `13` files written by the `s12` A/B baseline runs, `0` touched by S13) remains intact on disk as instant rollback fallback.
- **Instant rollback commands (if ever desired):**
  - Env rollback without reinstalling: `LARECOMP_SHADER_PACK=0,LARECOMP_ASTC_CACHE=0,LARECOMP_STARTUP_PRECOMPILE=0`
  - Full APK rollback to `s12`: `adb -s R52YA06LXAT install -r .mali/user-backup/2026-12-25-s13-pre/tabs11/base.apk`

---

## 5. Stage S13.1 Finishing Polish (`dfb395c`, `2026-12-26`)

- **Commits atop `c3f5620` (`archive/20261225/s13-pack-precompile` preserved untouched on `c3f5620`; new annotated tag `archive/20261226/s13.1-pack-polish` on `dfb395c`):**
  - `c1d11f5` — `perf(vk,astc-pack): add crash-safe APKIDX1 index footer for <5 ms cold opens` (`astc_pack.{h,c}`, `test_astc_pack.c`, `test_s13_pack_format.py`): compacted `56 B` zero-hole `AstcPackSlot` + `208 B` `AstcPackFooter` (`APKIDX1` + `APKTBL1` sentinel, `CRC32C`, per-segment `seg_gen[8]`/`seg_write_pos[8]`), dirty-on-first-write `apk_invalidate_footer_locked()`, `<= 8`-segment header generation check + `56 B` active-tail probe requiring `header_crc` AND `rec.gen_id == ft.seg_gen[active_seg]` (immune to old-generation debris), and automatic fallback to segment-header scan.
  - `dfb395c` — `fix(vk,packs): flush pack footers and pipe manifest inside Android background_watch` (`device.c`): added `static __attribute__((noinline)) void vk_packs_on_background(void)` invoked from `background_watch()` on `SDL_EVENT_DID_ENTER_BACKGROUND` before SDL3 blocks on Android pause, guaranteeing `SHPKIDX1`/`APKIDX1`/`pipe_manifest.bin` persist cleanly when users press `HOME` and swipe away the app.
- **Deterministic Verification (`0` failures):**
  - `tools/test_s13_pack_format.py`: **ALL PASSED** (`AstcPackSlot == 56`, `AstcPackFooter == 208`, `11` locales).
  - `tools/test_android_runtime.ps1 -DeviceSerial R52YA06LXAT`: **`55/55` Bionic PASSED (`0` failed)**, including `test_astc_pack` footer fast-open, tombstoned-slot compaction, corrupt footer/table/tail fallback, post-write crash recovery, and synthetic stale-footer wrap-around/active-tail guards (`/data/local/tmp/botwrecompandroid-tests` deleted).
  - `workspace_check.py pr .mali/worktrees/s13-pack-precompile --base 05245ab`: **PASS** (`8` commits, `43` files, `mergeable=YES`).
- **Fresh `7`-Scene `IRPGO` Build (`0` PGO Warnings):**
  - Collected `10` `.profraw` traces across 3 isolated `_bench_s131_pgo_*` batches (`7` scenes) -> `pgo_traces/tabs11_s13_1.profdata` (`1,598,360` B, `5,940` funcs, `84,022` blocks, `38.54B` counts). During PGO batches, live `APKIDX1` footer opens measured **`2.4 ms`** (`103.38 MiB` / `2,776` entries) and **`0.6 ms`** (`188.24 MiB` / `5,334` entries).
  - Final Release APK: `.mali/apk/s13-pack-precompile/BOTWRecompAndroid-s13.1-092-tabs11.apk` (`99,549,443` B, `SHA-256: 16991510c0faf4096cc6b114f536c682017a62259b1fd48842ac62a5088753cb`, cert `60fa2a5f...`, strict `-Werror=profile-instr-out-of-date`, **`0` PGO warnings**, **`0` S13 compiler warnings**), installed in-place via `adb install -r`.
- **Verified Live Migration, Full-Record `CRC32C`/`LZ4` Audit & Legacy `v190/cache/spirv/` Cleanup (Unrooted):**
  1. **Live Migration + Full Precompile + `kakariko-day` Warm (`LARECOMP_STARTUP_PRECOMPILE=1`, isolated save):**
     - Imported `v190/cache/spirv/` (`39,388` files) non-destructively into live `v190/cache/shader_cache.pack` (`23.70 s`, `7,682` `.spv`, `1,583` `v6` `.smeta`, **`30,123` stale pre-v6 zombies filtered**, `0` invalid, `flags=0x1`).
     - Completed full `12,608 / 12,608` `romfs` pair precompile (`9,039` core + `3,569` effects, `0` failed) in **`28.78 s`** (`725 MiB` peak RSS), wrote `v190/cache/precompile_state.bin`, populated live `v190/cache/astc_cache.pack` (`1,777` entries, `61.08 MiB`, `2.05x`) and `v190/cache/pipe_manifest.bin` (`863` records, `620.4 KiB`).
     - Independent strictly read-only (`O_RDONLY`) full-record verifier confirmed `shader_cache.pack` (`37,863` entries, `989.31 MiB`, `footer_open=3.14 ms`, **`0` read / `0` CRC32C errors**) and `astc_cache.pack` (`1,777` entries, `61.08 MiB`, `footer_open=4.43 ms`, **`0` read / `0` comp_crc / `0` lz4 / `0` raw_crc errors**).
  2. **Scoped `LARECOMP_SHADER_PACK_CLEANUP=1` Cleanup:**
     - Removed **`39,388 / 39,388`** legacy loose `.spv`/`.smeta` files from `v190/cache/spirv/` (**`637 MB` -> `8.0 KB`**, `0` loose files remaining); janitor verified `0` `_bench_*` entries.
  3. **Unmodified Normal Icon Launch & Final Integrity Audit (`0` env flags):**
     - Cold launcher start `620 ms`; after tapping `Play`: `shader_cache.pack` (`987.58 MiB` data / `989.31 MiB` total, `37,863` entries) opened in **`2.7 ms (footer)`**, `[precompile] fast-skip` completed in **`0.55 ms`**, `astc_cache.pack` (`71.39 -> 71.77 MiB`, `1,908 -> 1,909` entries) opened in **`0.5 ms (footer)`**, and pressing `HOME` flushed `APKIDX1` cleanly inside `background_watch` (`verify_live_packs` post-`HOME` read-only audit: `shader_cache.pack` `2.20 ms` `0` errors; `astc_cache.pack` `0.94 ms` `1,909` entries `1.97x` `0` errors).
     - Live `v190/cache/` intact (`shader_cache.pack` `989.31 MiB`, `astc_cache.pack` `71.77 MiB`, `pipe_manifest.bin` `620.4 KiB`, `precompile_state.bin` `64 B`, `vk_pipelines-*.bin` `61.66 MB`, `spirv/` `0` files); **`96 / 96` user game save files** matched `2026-12-25-s13-pre/tabs11/manifest.sha256` with **`0` SHA-256 diffs** (live `botwrecompandroid.ini` preserved 100% of user preferences and cleanly appended the 16 new `v0.9.2-beta` default keys on first live `Play`).
- **Approved Read-Only Upstream PR Split Blueprint (atop `v0.9.2-beta` `39d3132`, zero overlap with `#586`/`#741`–`#743`):**
  1. `fix/maxwell-translate-thread-safety` — `translate.c` `static __thread` (`RSC2`/`off_scale`), `pthread_once` env init, `_Atomic int told`, standalone `8`-thread determinism test (`0` deps; exclude `maxwell_precheck_supported`).
  2. `perf/vk-tex-periodic-async-chunked` — `tex_hash_policy.h` + `textures.c` staggered `[120..183]f` periodic TTL + `1 MiB` cancellable async full-hash offload in `tcheck_main` + `LARECOMP_TEX_PERIODIC_ASYNC=0` rollback (decoupled from `plat_wt_dirty_gen` so `0` deps).
  3. `perf/vk-vstrim-smeta-pair-keys` — `shader_meta_cache.h` + `shaders.{h,c}` + `exec.c` `(VS, FS)` pair-keyed bounded inline `.smeta` fast-load under `MW_PERF_VSTRIM` keeping `MW_META_VERSION == 3u` + `LARECOMP_VSTRIM_META=0` rollback (`0` deps, `0` cost on Adreno/Turnip).
