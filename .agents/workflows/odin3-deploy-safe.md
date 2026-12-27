---
description: Safe test APK build, debug re-signing, in-place deployment, isolated verification, and stock APK rollback on rooted AYN Odin 3
---

# Odin 3 Safe Build, Deploy & Rollback Workflow

Never run `adb uninstall com.botwrecomp.android` or `pm clear com.botwrecomp.android`. Keep candidate builds in isolated `.mali/worktrees/<slug>`.

## 1. Pre-Deploy Save & Stock APK Guard

// turbo
1. Verify Odin 3 user save/INI SHA-256 integrity and confirm local signed stock rollback APK exists (`.mali/apk/v0.5.0-beta/` or backed-up `base.apk`):
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py safety-check --label PRE_DEPLOY
   ```

## 2. Build & Re-Sign Test APK in Isolated Worktree

2. Run fast unit checks first (`python -B tools/test_*.py` and `tools/test_android_runtime.ps1`), then build inside `<worktree>\android\botwrecompandroid` with JDK 17 (`gradlew.bat assembleDebug` / `assembleRelease`) and re-sign with the debug keystore (`~/.android/debug.keystore`) if installing over a signed test build or mismatched keystore.
3. Install in-place ONLY (`adb install -r <signed_apk>` — NEVER uninstall):
   - Launch only against isolated scratch paths (`LARECOMP_SAVE_DIR`, `LARECOMP_SETTINGS`, `LARECOMP_DATA_ROOT`, `LARECOMP_LOG_FILE`).
   - Verify `[vk]` startup logs confirm `driver-id 18` / `Mesa Turnip`, exact runtime commit hash, and expected capability gates.

## 3. Dual-Target Verification & Stock Rollback

4. Run Odin 3 sequential verification (`--reuse-cache`), then verify Mali-G925 (`SM-X730`) non-regression when testing shared runtime/render paths.
5. During intermediate benchmarks when returning Odin 3 to stock baseline, restore exact signed stock APK (`adb install -r <stock_signed_apk>`) without launching, and clean up scratch paths:
   ```powershell
   adb install -r <stock_signed_apk>
   python -B .mali/odin3-pivot/odin3_telemetry.py cleanup
   ```

// turbo
6. Confirm zero user save/INI/cache mutations after stock rollback (`safety-check --label POST_ROLLBACK`).

## 4. Final Sign-Off: Play-Ready Deployment & Live Auto-Configuration

7. At final sign-off, build the winning Release APK cleanly (`gradlew.bat assembleRelease`), sign with `apksigner.bat`, run `.mali/odin3-pivot/odin3_telemetry.py cleanup`, and install directly onto Odin 3 via `adb install -r <winning_signed_apk>` (do NOT revert to stock `v0.5.0-beta`).
8. Back up live `/sdcard/Android/data/com.botwrecomp.android/files/v190/botwrecompandroid.ini`, root INI, and `shared_prefs/*.xml` to `.mali/user-backup/<YYYY-MM-DD>-pre-final-deploy/odin3/` and `botwrecompandroid.ini.bak`, then automatically write all winning settings into `v190/botwrecompandroid.ini` (preserving personal UI/language/mod settings) alongside smart `SM8750` C/Java defaults.
9. Launch `com.botwrecomp.android` via normal Android launcher intent (no `--es env`), verify active logs + config readback + screenshot + `gpufaults_delta == 0`, then stop the app and confirm `27/27` real user save SHA-256 hashes (`0` diffs) and intact shader/pipeline caches + Turnip V39.
