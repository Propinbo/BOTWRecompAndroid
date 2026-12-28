---
name: vulkan-ab
description: Runs an isolated build, device install, and Vulkan A/B benchmark cycle for BOTWRecompAndroid. Use when testing rendering optimizations, profiling FPS or frametime, or diagnosing device crashes via /vulkan-ab.
---

# Vulkan A/B Build & Benchmark Loop

Follow `.agents/skills/device-testing-and-safety/SKILL.md` for save backups, unrooted ADB safety, thermal cooldown, and post-run cleanup. Do not duplicate those steps here.

## Workflow

1. **State one hypothesis:** Name the single change, expected mechanism (FPS, 1% low, frametime, GPU wait, compile hitch, or crash fix), and baseline reference.
2. **Apply minimal diff:** Keep edits tightly scoped; batch paired `.h`/`.c` edits. Run relevant fast host/Bionic unit tests first before building an APK.
3. **Incremental `arm64-v8a` build (single-line `-p` invocation):**
   ```powershell
   .\android\botwrecompandroid\gradlew.bat -p android\botwrecompandroid :app:assembleStandardDebug
   ```
   Use `:app:assembleStandardRelease` or `:app:assembleAntutuRelease` when targeting release or `com.antutu.ABenchMark`.
4. **Run isolated install + logcat summary wrapper:**
   ```powershell
   node .agents/skills/vulkan-ab/scripts/bench_run.mjs --duration 30
   ```
   Common flags:
   - `--flavor standard|antutu` (default `standard` -> `com.botwrecomp.android`; `antutu` -> `com.antutu.ABenchMark`)
   - `--build-type debug|release` (default `debug`)
   - `--apk <path>` (override auto-detected APK path)
   - `--duration <sec>` (default `30`)
   - `--env "LARECOMP_VK_PROF=1,..."` (appended to `LARECOMP_NO_LAUNCHER=1`)
   - `--no-install` (re-run current installed APK without `adb install -r`)
   - `--serial <id>` (target specific ADB device)
   - `--no-scratch` (disable default `_bench_vulkan_ab` save/settings isolation only if `--env` supplies its own isolated `LARECOMP_SAVE_DIR`/`LARECOMP_SETTINGS`)
5. **Evaluate & diagnose:**
   - Compare the 15-25 line summary (FPS, 1% low / max frame gap, `[pace]` busy/GPU/render ms, `[hitch]` count, `VkResult`/crash counters) against the baseline.
   - Only grep `.bench_logs/last.log` when the summary reports crashes (`exit 2`), `VkResult`/`VK_ERROR_*` errors, or unexpected anomalies.
6. **Context hygiene after the loop:**
   - Once diagnosis or A/B comparison is complete, recommend `/compact <focus>` to keep context lean.
   - If the hypothesis regresses or hits a dead end, recommend `/rewind` (CLI) or `Revert` (App) to discard the branch cleanly.
