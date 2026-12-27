---
description: Empirical Turnip GMEM, LRZ, classic VkRenderPass, and ir3 shader diagnostics workflow on rooted AYN Odin 3 (Adreno 830)
---

# Odin 3 Turnip GMEM & ir3 Diagnostic Workflow

Use strictly sequential isolated scratch runs on Odin 3 (`Adreno 830` + Mesa Turnip) to diagnose `TU_DEBUG` tiling behavior, LRZ invalidations, render-pass fragmentation, and `IR3_SHADER_DEBUG` compilation costs.

## 1. Pre-Flight Integrity Guard

// turbo
1. Confirm stock APK and today's user save/INI SHA-256 manifest match before running any driver-env probe:
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py safety-check --label PRE_GMEM_DIAG
   ```

## 2. Turnip `TU_DEBUG` Forensics Matrix (Sequential)

// turbo
2. Run `TU_DEBUG=perf` to collect Android `TU` tag warnings in `logcat.txt` (LRZ invalidations and pass diagnostics):
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py run-bench --run-id G0_perf --scenes plateau,zora-plaza --driver-env "TU_DEBUG=perf" --reuse-cache --cooldown-min 12
   ```

// turbo
3. Run `TU_DEBUG=gmem` vs `TU_DEBUG=sysmem` (check `gpufaults_delta == 0`, `dmesg_kgsl.txt`, `gpu_ms`, `usb_mw`+`batt_mw`, and inspect `shot_*.png` visually):
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py run-bench --run-id G1_gmem --scenes plateau,zora-plaza --driver-env "TU_DEBUG=gmem" --reuse-cache --cooldown-min 12
   python -B .mali/odin3-pivot/odin3_telemetry.py run-bench --run-id G2_sysmem --scenes plateau --driver-env "TU_DEBUG=sysmem" --reuse-cache --cooldown-min 12
   ```
   - Only run `TU_DEBUG=gmem,flushall`, `gmem,nolrz`, or `gmem,noubwc` if `G1_gmem` shows visual corruption, KGSL faults, or unexplained regressions.
   - Test classic `VkRenderPass` parity with `--dyn-render 0 --driver-env "TU_DEBUG=perf"`.

## 3. Shader Compiler (`ir3` / `nouboopt`) Diagnostics

// turbo
4. Compare `IR3_SHADER_DEBUG=nouboopt` against default via `run-bench` (`plateau,kakariko-day`) and capture `VK_KHR_pipeline_executable_properties` stats via `LARECOMP_SHADER_STATS=1`:
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py run-bench --run-id U0_stats --scenes plateau --warmup-s 8 --calm-s 4 --window-s 8 --extra-env LARECOMP_SHADER_STATS=1 --reuse-cache --cooldown-min 10
   python -B .mali/odin3-pivot/odin3_telemetry.py run-bench --run-id U1_stats --scenes plateau --warmup-s 8 --calm-s 4 --window-s 8 --driver-env "IR3_SHADER_DEBUG=nouboopt" --extra-env LARECOMP_SHADER_STATS=1 --reuse-cache --cooldown-min 10
   ```

## 4. Mandatory Cleanup

// turbo
5. Restore clean state and re-verify saves/INI/APK/caches:
   ```powershell
   python -B .mali/odin3-pivot/odin3_telemetry.py cleanup
   ```
