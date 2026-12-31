# Native Android regressions, without game files. Builds with the project's NDK and runs through adb.
param([string]$Sdk, [string]$DeviceSerial)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot -Parent
if (-not $Sdk) {
    $sdkProperties = Join-Path $repoRoot 'android/botwrecompandroid/local.properties'
    if (Test-Path -LiteralPath $sdkProperties) {
        $sdkLine = Get-Content -LiteralPath $sdkProperties | Where-Object { $_ -match '^sdk\.dir=' } | Select-Object -First 1
        if ($sdkLine) { $Sdk = $sdkLine.Substring(8).Replace('\:', ':').Replace('\\', '\') }
    }
    if (-not $Sdk) { $Sdk = $env:ANDROID_HOME }
    if (-not $Sdk) { $Sdk = Join-Path $env:LOCALAPPDATA 'Android/Sdk' }
}
$compilerPath = Join-Path $Sdk 'ndk/30.0.16248370/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
$adbPath = Join-Path $Sdk 'platform-tools/adb.exe'
$deviceArgs = @()
if ($DeviceSerial) { $deviceArgs = @('-s', $DeviceSerial) }
$deviceDir = '/data/local/tmp/botwrecompandroid-tests'
Push-Location $repoRoot
try {
    New-Item -ItemType Directory -Force 'android/out' | Out-Null
    & $adbPath @deviceArgs shell mkdir -p $deviceDir
    if ($LASTEXITCODE -ne 0) { throw 'Could not create the device test directory.' }
    # (tests including the Vulkan or SDL headers need what the app build puts in android/deps/out)
    $vulkanTests = @('test_bc_shadow', 'test_bc_copy', 'test_view_format', 'test_buffer_copy', 'test_render_hotpath', 'test_mali_rp_default', 'test_mali_rp_opt', 'test_rt_load_upload', 'test_bc_parallel', 'test_warm_cache_fastpath', 'test_classic_roaa', 'test_narrow_barriers', 'test_hdr_tonemap', 'test_sgsr1_pq', 'test_gp_attachments', 'test_vk_divisor', 'test_pso_synth', 'test_wide_gamut', 'test_spv_prewarm_pool')
    $haveVulkanHeaders = Test-Path -LiteralPath 'android/deps/out/volk/volk.h'
    $haveSdlHeaders = Test-Path -LiteralPath 'android/deps/out/include/SDL3/SDL.h'
    foreach ($testName in @('test_kernel_affinity', 'test_kernel_fastpath', 'test_cmdbuf_copy', 'test_audio_recovery', 'test_bc_eac', 'test_bc_shadow', 'test_bc_copy', 'test_copy_layout', 'test_tex_int', 'test_view_format', 'test_buffer_copy', 'test_render_hotpath', 'test_mali_rp_default', 'test_mali_rp_opt', 'test_rt_load_upload', 'test_cbwin_snap', 'test_nvn_lifetime', 'test_object_cache', 'test_sampler_cache', 'test_ds_set_cache', 'test_output_scale', 'test_fast_hash', 'test_vc_radix_sort', 'test_rpcompat_cache', 'test_dyn_ubo_policy', 'test_gres_wt_policy', 'test_gfast_win', 'test_ubo_marks', 'test_vk_divisor', 'test_glsl_input_att', 'test_panvk_cs_hangs', 'test_gp_attachments', 'test_benchmark_trace', 'test_benchmark_core', 'test_bc_parallel', 'test_native_gate', 'test_motion', 'test_warm_cache_fastpath', 'test_mali_cpu_affinity', 'test_mali_40fps_pacer', 'test_physics_190', 'test_yaz0_fast', 'test_classic_roaa', 'test_narrow_barriers', 'test_hdr_tonemap', 'test_sgsr1_pq', 'test_edge_aa', 'test_audio_51', 'test_shader_meta_cache', 'test_shader_pack', 'test_astc_pack', 'test_romfs_precompile', 'test_pso_synth', 'test_no_vanish_budget', 'test_wide_gamut', 'test_vc_crc32_filter', 'test_shader_linear_varying', 'test_tex_hash_smooth', 'test_save_context', 'test_save_prewarm_idx', 'test_spv_prewarm_pool')) {
        if (-not (Test-Path -LiteralPath "tools/$testName.c")) { continue }
        if (-not $haveVulkanHeaders -and $vulkanTests -contains $testName) { Write-Host "SKIP: $testName (no android/deps/out: build the app once)"; continue }
        if (-not $haveSdlHeaders -and $testName -eq 'test_motion') { Write-Host "SKIP: $testName (no android/deps/out: build the app once)"; continue }
        $extraSources = @()
        if ($testName -eq 'test_native_gate') { $extraSources = @('runtime/native_gate.S') }
        if ($testName -eq 'test_bc_eac') { $extraSources = @('runtime/nvn/bc_eac.c') }
        if ($testName -in @('test_bc_shadow', 'test_bc_copy')) { $extraSources = @('runtime/nvn/bc_eac.c', 'runtime/nvn/vulkan/astc_pack.c', 'third_party/lz4/lz4.c', '-Ithird_party/lz4', '-DLARECOMP_STANDALONE_TEST', '-DLARECOMP_LINK_ASTC_PACK', '-march=armv8.1-a+crc') }
        if ($testName -eq 'test_view_format') { $extraSources = @('runtime/nvn/vulkan/astc_pack.c', 'third_party/lz4/lz4.c', '-Ithird_party/lz4', '-DLARECOMP_STANDALONE_TEST', '-DLARECOMP_LINK_ASTC_PACK', '-march=armv8.1-a+crc') }
        if ($testName -eq 'test_classic_roaa') { $extraSources = @('-DLARECOMP_STANDALONE_TEST', '-march=armv8.1-a+crc') }
        if ($testName -eq 'test_rt_load_upload') { $extraSources = @('runtime/nvn/bc_eac.c', 'runtime/nvn/vulkan/astc_pack.c', 'third_party/lz4/lz4.c', '-Ithird_party/lz4', '-DLARECOMP_STANDALONE_TEST', '-DLARECOMP_LINK_ASTC_PACK', '-march=armv8.1-a+crc') }
        if ($testName -eq 'test_shader_pack') { $extraSources = @('runtime/nvn/vulkan/shader_pack.c', '-DLARECOMP_STANDALONE_TEST', '-march=armv8.1-a+crc', '-lz') }
        if ($testName -eq 'test_astc_pack') { $extraSources = @('runtime/nvn/vulkan/astc_pack.c', 'third_party/lz4/lz4.c', '-Ithird_party/lz4', '-DLARECOMP_STANDALONE_TEST', '-march=armv8.1-a+crc') }
        if ($testName -eq 'test_romfs_precompile') { $extraSources = @('runtime/nvn/vulkan/romfs_precompile.c', 'runtime/nvn/vulkan/pipe_manifest.c', 'runtime/nvn/vulkan/pso_synth.c', 'runtime/nvn/maxwell/translate.c', 'runtime/botw_formats.c', '-DLARECOMP_STANDALONE_TEST', '-march=armv8.1-a+crc') }
        if ($testName -eq 'test_pso_synth') { $extraSources = @('runtime/nvn/vulkan/pso_synth.c', '-DLARECOMP_STANDALONE_TEST') }
        if ($testName -eq 'test_vc_crc32_filter') { $extraSources = @('-march=armv8.1-a+crc') }
        if ($testName -eq 'test_output_scale') { $extraSources = @('runtime/nvn/output_scale.c') }
        if ($testName -eq 'test_save_context') { $extraSources = @('runtime/nvn/vulkan/save_context.c', '-DLARECOMP_STANDALONE_TEST') }
        if ($testName -eq 'test_save_prewarm_idx') { $extraSources = @('runtime/nvn/vulkan/save_prewarm_idx.c', 'runtime/nvn/vulkan/save_context.c', 'runtime/nvn/vulkan/pipe_manifest.c', 'runtime/nvn/vulkan/pso_synth.c', '-DLARECOMP_STANDALONE_TEST', '-march=armv8.1-a+crc') }
        if ($testName -eq 'test_spv_prewarm_pool') { $extraSources = @('runtime/nvn/vulkan/spv_prewarm_pool.c', '-DLARECOMP_STANDALONE_TEST', '-march=armv8.1-a+crc', '-pthread') }
        & $compilerPath --target=aarch64-linux-android30 -O1 -g -ffunction-sections -fdata-sections '-Wl,--gc-sections' -Wno-format -Iruntime -Iruntime/nvn -Iandroid/deps/out/include -Iandroid/deps/out/volk -DVK_NO_PROTOTYPES "tools/$testName.c" $extraSources -lm -o "android/out/$testName"
        if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $testName" }
        & $adbPath @deviceArgs push "android/out/$testName" "$deviceDir/$testName"
        if ($LASTEXITCODE -ne 0) { throw "Upload failed: $testName" }
        & $adbPath @deviceArgs shell chmod 755 "$deviceDir/$testName"
        if ($LASTEXITCODE -ne 0) { throw "Could not make executable: $testName" }
        & $adbPath @deviceArgs shell "cd $deviceDir && ./$testName"
        if ($LASTEXITCODE -ne 0) { throw "Regression failed: $testName" }
    }
} finally {
    Pop-Location
}
