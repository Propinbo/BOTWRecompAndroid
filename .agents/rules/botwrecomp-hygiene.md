---
trigger: always_on
description: Core BOTWRecompAndroid subsystem map, incremental build command, and token-saving file and log discipline.
---

# BOTWRecompAndroid Repo Map & Token Hygiene

## Subsystem Path Map
- **NVN -> Vulkan renderer:** `runtime/nvn/{objects.c,cmdbuf.c}`, `runtime/nvn/vulkan/{device.c,exec.c,async.c,textures.c,rpcompat.c,mali_rp_opt.h,mali_barriers.h,watchdog.c,lsfg/}`
- **Shader translator & caches:** `runtime/nvn/maxwell/{translate.c,shader.h}`, `runtime/nvn/vulkan/{shaders.c,shader_pack.c,shader_meta_cache.h,romfs_precompile.c,pipe_manifest.c,pipeline_prewarm.inc}`
- **GPU allocator & submission:** `runtime/nvn/vulkan/{vma.cpp,device.c,exec.c,async.c,memfd_probe.c}`
- **Recompiled runtime & HLE:** `runtime/{main.c,kernel.c,native.c,gamelib.c,gamebuild.c}`, `runtime/hle/{benchmark.c,benchmark_trace.c,framepace.c}`, `runtime/platform/android.c`, `runtime/ui/*.mm`
- **Android JNI / Gradle:** `android/botwrecompandroid/app/{build.gradle.kts,src/main/AndroidManifest.xml,src/main/cpp/CMakeLists.txt,src/main/java/com/botwrecompandroid/BOTWRecompAndroidActivity.java}`

## Incremental `arm64-v8a` Build & Packages
- **Incremental debug build** (`libmain.so` compiles with `-O2 -g` in all build types; use single-line `-p` so RTK intercepts it cleanly):
  `.\android\botwrecompandroid\gradlew.bat -p android\botwrecompandroid :app:assembleStandardDebug`
- **Release / AnTuTu variants:** `:app:assembleStandardRelease` or `:app:assembleAntutuRelease`
- **APK outputs:** `android/botwrecompandroid/app/build/outputs/apk/{standard,antutu}/{debug,release}/app-{standard,antutu}-{debug,release}.apk`
- **Package IDs:** `standard` = `com.botwrecomp.android`, `antutu` = `com.antutu.ABenchMark` (activity: `<pkg>/com.botwrecompandroid.BOTWRecompAndroidActivity`)

## File & Edit Discipline
- Never read large files whole (`exec.c` ~847 KB, `translate.c` ~242 KB, `device.c` ~200 KB, `textures.c` ~151 KB, `BOTWRecompAndroidActivity.java` ~123 KB, `objects.c` ~105 KB). Inspect structure first with `agy-fast` `quick_outline` or targeted `batch_search`, then read only the exact line ranges needed.
- Batch paired header/source edits (`.h` + `.c`/`.cpp`/`.mm`) in a single `apply_edits` call instead of serial edits.

## Log & Output Discipline
- Never run raw unbounded `adb logcat` or read full `botwrecomp-log*.txt` files into context.
- For device runs, use the `vulkan-ab` skill's `scripts/bench_run.mjs` wrapper (raw log saved to `.bench_logs/last.log`, compact 15-25 line metrics printed to stdout). Grep `.bench_logs/last.log` only when crashes or Vulkan errors occur.
- Keep responses concise and avoid repeating unchanged code blocks.
