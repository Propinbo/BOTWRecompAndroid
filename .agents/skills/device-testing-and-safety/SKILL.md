---
name: device-testing-and-safety
description: >-
  Unrooted physical Android testing runbook for OPPO Find X9 Pro (PLG110, Mali-G1-Ultra) and Galaxy Tab S11 (SM-X730, Mali-G925): SHA-256 save backups, cache preservation, scratch isolation, janitor cleanup, and ADB/Perfetto telemetry. Use for any ADB, Bionic test, or in-game device run.
---

# Unrooted Dual-Mali Device Testing & Save-Safety Runbook

Follow these mandatory steps for every physical-device operation on **OPPO Find X9 Pro** (`PLG110`, primary) and **Galaxy Tab S11** (`SM-X730`, protected non-regression tier).

## 1. Pre-Flight & Mandatory Dated Backup

1. Verify ADB connectivity (`adb devices -l`) and treat both `PLG110` and `SM-X730` as strictly unrooted (`0 su`, `0 run-as`; check `adb shell id` if uncertain). Never touch system partitions or real user saves.
2. Check whether today's backup `.mali/user-backup/<YYYY-MM-DD>/` exists (e.g., via `.mali/user-backup/backup.py`) and matches current device saves, INI, and preferences (`*.sha256` manifests, `0` diffs).
3. If no backup exists for today, or if the owner played since the last backup, capture a new dated SHA-256 backup **before** launching the game. Never overwrite earlier dated backups.
4. Record the currently installed `com.botwrecomp.android` APK SHA-256 and confirm the signed rollback or daily-driver APK exists locally under `.mali/apk/`.

## 2. Unrooted Telemetry, Thermal HAL & ColorOS 17 FUSE Rules

- Execute all GPU/CPU benchmarks **strictly sequentially** (never overlap device workloads) and wait for thermal cooldown between measured runs.
- Use standard unrooted `adb` telemetry only:
  - `dumpsys thermalservice`: parse **strictly inside `Current temperatures from HAL:`** (never stale `Cached temperatures:`).
  - `dumpsys SurfaceFlinger` (latency / layer scanout), `logcat`, and **non-root Perfetto traces**.
  - Built-in engine telemetry: `[vk-cap]`, `LARECOMP_VK_PROF=1`, and `LARECOMP_GPUPROF_AT`.
- Run native Bionic C unit binaries (`tools/test_android_runtime.ps1` and standalone `android/out/test_*`) under `/data/local/tmp/botwrecompandroid-tests` separately from in-game runs, verifying `rc=0` from stdout and cleaning up `/data/local/tmp/botwrecompandroid-tests` afterward.
- **ColorOS 17 FUSE `adb pull` rule (`PLG110`):** For unrooted `adb pull` of app-written logs or `.profraw` files, write directly into `files/` (inherits `setgid ext_data_rw`; subdirectories created by `shell` lack `g+s`).
- Keep heavy diagnostic/profiler runs (`LARECOMP_*_TRACE`, `LARECOMP_SHADER_STATS=1`, `LARECOMP_VK_PROF=1`) separate from clean FPS/frametime baseline runs.

## 3. Save, Cache Preservation & Scratch Isolation

1. **Never** run `adb uninstall com.botwrecomp.android` or `adb shell pm clear com.botwrecomp.android`.
2. Preserve live `v190/cache/` indexed packs (`shader_cache.pack` `SHPKIDX1`, `astc_cache.pack` `APKIDX1`, `vk_pipelines*.bin`).
3. Re-sign candidate debug APKs with the local debug keystore (`~/.android/debug.keystore`) and install in-place via `adb install -r` (or `-r -d` when rolling back if needed).
4. Run all intermediate diagnostic and A/B benchmark sessions strictly on isolated `_bench_*` scratch paths via `LARECOMP_BENCHMARK`, `LARECOMP_SAVE_DIR`, `LARECOMP_SETTINGS`, `LARECOMP_DATA_ROOT`, and `LARECOMP_LOG_FILE`, keeping `mods_off` clean during stock baselines without touching live `v190/mods`.

## 4. Post-Flight Cleanup, Unrooted Janitor & Verification

1. Force-stop `com.botwrecomp.android` and confirm `pidof com.botwrecomp.android` is empty.
2. Delete `/data/local/tmp/botwrecompandroid-tests` and any other `/data/local/tmp/` staging artifacts.
3. Restore the stock/previous APK or deploy the winning daily-driver APK in-place (`adb install -r`), then purge unrooted app-owned `_bench_*` scratch directories via the cold-only janitor intent (`--ez bench_clean true` in `BOTWRecompAndroidActivity.java`).
4. Re-verify all user saves and `.ini` SHA-256 hashes against today's backup (`0` diffs; Android/app harmlessly update `android.app.ActivityThread.IDS.xml` and `crash_diagnostics.xml` boot counters on launch) and confirm live `v190/cache/` packs (`SHPKIDX1`, `APKIDX1`, `vk_pipelines*.bin`) remain intact.

*Historical Adreno 830 / Turnip device notes (`Odin 3` `SM8750`, `OnePlus 13` `CPH2653`) are archived in `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.*
