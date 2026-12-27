---
description: Safe sequential 12-scene benchmark workflow on rooted AYN Odin 3 (Snapdragon 8 Elite, Adreno 830 + Turnip)
---

# Odin 3 Sequential Benchmark Workflow

Always run physical Odin 3 benchmarks **one at a time** (strictly sequential — never overlap ADB/GPU workloads).

## 1. Pre-Flight Safety & Backup Check

// turbo
1. Verify ADB connectivity, root availability, and zero save/INI/APK/cache drift against the active SHA-256 backup in `.mali/user-backup/2026-11-28-pre-stage-g/odin3` (creating a fresh dated backup via `.mali/odin3-pivot/backup_odin3.py` if needed):
   ```powershell
   adb devices -l
   python -B .mali/odin3-pivot/odin3_telemetry.py safety-check --label PRE_BENCH
   ```

## 2. Cool Down & Run Isolated 12-Scene Benchmark Suite

// turbo
2. Execute the full 12-scene MainField benchmark suite (`--scenes all12`, matching `tools/benchmark-scenes-extended.txt`) or the legacy 4-scene subset on isolated scratch, waiting until `gpu_temp <= 42 C` and `thermal_pwrlevel == 0`, verifying Link height drift (`<= 2.0 u`), `0` GPU faults, signed battery/USB `Watts`, SurfaceFlinger latency, KGSL busy/clocks, `[latch]` offsets, screenshots, `botwrecomp.log`, `logcat.txt`, and `dmesg` KGSL diffs:
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py run-bench --run-id <RUN_ID> --scenes all12 --target-fps 40 --native --ultra --reuse-cache --allow-test-apk --cooldown-min 15
   ```
   - `--scenes all12` expands to all 12 scenes (`kakariko-day`, `hateno-night`, `riverside-stable-night`, `hateno-dye-interior`, `field-grass`, `korok-plaza`, `akkala-foliage`, `faron-jungle`, `zora-plaza`, `lake-hylia-shore`, `lurelin-shore`, `karakara-oasis`).
   - Use `--ultra` for the Odin 3 Play-Ready `1080p @ 40.00 FPS Ultra` profile (`ten_bit_output = 1`, `oled_dither = 1`, `oled_black = 0`, `ssao_res = 1`, `late_input_latch = 1`, `shadow_scale = 2`, `lod_bias_ultra = 1`, `aniso = 16`, `no_game_fxaa = 1`, `antialias = smaa`, `upscaler = sgsr1`, `resolution = match`, `depth16 = auto`).
   - Add `--simpleperf` only on dedicated CPU microarchitecture runs (keep pure FPS/frametime comparisons free of profiler overhead).
   - Keep `mods_off = 01007EF00011E000` in scratch config so user gameplay mods do not skew baselines.

## 3. Live 40 FPS (`120 Hz` `1:3`, Native `1080p`) Verification

// turbo
3. Measure non-benchmark live 40 FPS pacing (`120.00 Hz` `1:3`, Native `1080p` `match`) in `plateau` with SurfaceFlinger VSync bucket breakdown:
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py run-live40 --run-id <RUN_ID> --scene plateau --native --upscaler bilinear --resolution match --reuse-cache --allow-test-apk --cooldown-min 15
   ```

## 4. Mandatory Post-Flight Restoration & Cleanup

// turbo
4. Force-stop the app, remove all scratch artifacts on Odin 3, and verify zero save/INI/cache diffs against backup:
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py cleanup --allow-test-apk
   ```
