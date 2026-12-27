---
description: Build and benchmark a custom oryon-1 ThinLTO + LLVM PGO Adreno 830 Turnip driver in WSL2 and optionally activate it on Odin 3
---

# Custom Turnip Odin 3 Driver Build Workflow

Repeatable WSL2 native-ext4 pipeline producing an AdrenoTools schema v1 Vulkan driver (`libvulkan_freedreno.so`, `MIN_API=28`, `-mcpu=oryon-1`, `-O3`, `ThinLTO`, continuous `LLVM PGO`, surgical KGSL/UBWC/LRZ + A830 fixes, zero DX12 `mesh_shader` / `wave32` bloat).

> [!IMPORTANT]
> Build **only** inside WSL2 native ext4 (`$HOME/turnip-odin3-build/`), never on `/mnt/c/` NTFS.
> Keep `BOTWRecompAndroid` C/Java/Gradle sources clean; custom drivers override via `--es env` (`LARECOMP_VK_DRIVER`) during testing until final activation.

## 1. Sync Build Scripts to WSL2 & Build Base ThinLTO Driver

// turbo
```powershell
$wcmd = @'
set -euo pipefail
DST="$HOME/turnip-odin3-build"
mkdir -p "$DST/scripts" "$DST/out" "$DST/pgo/raw_cold" "$DST/pgo/raw_warm"
REPO="$(pwd -P)/.mali/odin3-pivot/drivers/turnip-build"
cp -f "$REPO/build_turnip_odin3.sh" "$DST/scripts/build_turnip_odin3.sh"
cp -f "$REPO/apply_odin3_a830_patches.py" "$DST/scripts/apply_odin3_a830_patches.py"
sed -i 's/\r$//' "$DST/scripts/build_turnip_odin3.sh" "$DST/scripts/apply_odin3_a830_patches.py"
chmod +x "$DST/scripts/build_turnip_odin3.sh"
"$DST/scripts/build_turnip_odin3.sh" --mode lto --mutable-ubwc --tag odin3-lto-ubwc --out-zip "$DST/out/Turnip-Odin3-LTO-UBWC.zip"
'@
$wb64 = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes(($wcmd -replace "`r`n", "`n")))
wsl -d Ubuntu-26.04 -- bash -lc "echo $wb64 | base64 -d | bash"
```

## 2. Build Instrumented PGO-Gen Driver (Continuous Mmap Mode)

`BOTWRecompAndroid` registers `quick_exit_handler()` in `atexit()`, which invokes `_exit(0)` before a loaded driver's `atexit` handler runs. Instrumentation therefore requires `-fprofile-continuous` + `-Wl,-mllvm,-runtime-counter-relocation` so counters stream directly into `.profraw` via `%c`.

// turbo
```powershell
$wcmd = @'
set -euo pipefail
DST="$HOME/turnip-odin3-build"
"$DST/scripts/build_turnip_odin3.sh" --mode pgo-gen --mutable-ubwc --tag odin3-pgo-gen --out-zip "$DST/out/Turnip-Odin3-PGO-Gen.zip"
'@
$wb64 = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes(($wcmd -replace "`r`n", "`n")))
wsl -d Ubuntu-26.04 -- bash -lc "echo $wb64 | base64 -d | bash"
```

## 3. Collect Cold + Warm Profiles on Odin 3 & Merge `.profdata`

Run cold pass (GPL warmup + scene shader compiles) and warm pass (`plateau,zora-plaza,kakariko-day`) sequentially on isolated scratch:

```powershell
# Pre-Stage-E / Pre-Update save backup check
python -B .mali/odin3-pivot/stage_e_harness.py safety-check --label PRE_PGO_TRAIN

# Cold training pass
python -B .mali/odin3-pivot/stage_e_harness.py bench-driver `
  --driver-id odin3_pgo_gen `
  --zip .mali/odin3-pivot/drivers/candidates/Turnip-Odin3-PGO-Gen.zip `
  --run-prefix E4_pgo_train_cold --only-cold-pass --cold-warmup-s 12 --cold-window-s 8 --cooldown-min 10 `
  --pgo-profraw-dir /data/user/0/com.botwrecomp.android/cache/pgo_turnip_cold `
  --extra-env LLVM_PROFILE_FILE=/data/user/0/com.botwrecomp.android/cache/pgo_turnip_cold/turnip-%p-%m%c.profraw

# Warm training pass (reuses warmed scratch cache)
python -B .mali/odin3-pivot/stage_e_harness.py bench-driver `
  --driver-id odin3_pgo_gen `
  --zip .mali/odin3-pivot/drivers/candidates/Turnip-Odin3-PGO-Gen.zip `
  --run-prefix E4_pgo_train_warm --skip-cold-pass --reuse-scratch --warm-window-s 25 --cooldown-min 10 `
  --pgo-profraw-dir /data/user/0/com.botwrecomp.android/cache/pgo_turnip_warm `
  --extra-env LLVM_PROFILE_FILE=/data/user/0/com.botwrecomp.android/cache/pgo_turnip_warm/turnip-%p-%m%c.profraw
```

Pull `.profraw` via binary-safe `tar` into `/data/local/tmp` -> `adb pull` (never PowerShell `>` stdout redirection), merge with NDK `llvm-profdata merge`, and confirm non-zero top counts via `llvm-profdata show --topn=25`.

## 4. Build Final `Turnip-Odin3-BOTW.zip` (`pgo-use`) & Benchmark

// turbo
```powershell
$wcmd = @'
set -euo pipefail
DST="$HOME/turnip-odin3-build"
"$DST/scripts/build_turnip_odin3.sh" `
  --mode pgo-use `
  --profdata "$DST/pgo/turnip-odin3-botw.profdata" `
  --mutable-ubwc `
  --disable-fs-tex-prefetch `
  --tag odin3-pgo-nopref `
  --out-zip "$DST/out/Turnip-Odin3-BOTW.zip"
'@
$wb64 = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes(($wcmd -replace "`r`n", "`n")))
wsl -d Ubuntu-26.04 -- bash -lc "echo $wb64 | base64 -d | bash"
```

Benchmark candidate against current installed driver before promoting:

```powershell
python -B .mali/odin3-pivot/stage_e_harness.py bench-driver `
  --driver-id odin3_pgo_nopref `
  --zip .mali/odin3-pivot/drivers/candidates/Turnip-Odin3-PGO-NoPrefetch.zip `
  --run-prefix E5_odin3_pgo_nopref --cold-window-s 6 --warm-window-s 20 --cooldown-min 20
```

## 5. Activate or Roll Back on Odin 3

```powershell
# Activate custom driver + propagate warmed Vulkan pipeline cache + live launcher check
python -B .mali/odin3-pivot/stage_e_harness.py activate-driver `
  --zip .mali/odin3-pivot/drivers/Turnip-Odin3-BOTW.zip `
  --warm-cache-driver-id odin3_pgo_nopref

# Clean temporary PGO/scratch dirs and verify 26/26 saves & SPIR-V integrity
python -B .mali/odin3-pivot/stage_e_harness.py cleanup-scratch --allow-activated

# Instant rollback to backed-up Turnip Gen8 V39 Patched + pre-Stage-E cache
python -B .mali/odin3-pivot/stage_e_harness.py restore-v39 --restore-cache
```
