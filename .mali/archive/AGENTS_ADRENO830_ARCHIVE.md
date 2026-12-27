# Archived Engineering Notes: Snapdragon 8 Elite / Adreno 830 (Turnip V39)

Archived from `AGENTS.md` (former Section 6B) on `2026-12-27` when AYN Odin 3 (`SM8750`, Stage H `3f420b7`, tag `archive/20261210/odin3-local-ultra`) and OnePlus 13 (`CPH2653`) were retired from active physical R&D. Preserved verbatim for historical reference and upstream Adreno/Turnip non-regression context.

---

## 6B. Snapdragon 8 Elite / Adreno 830 (Turnip V39) Engineering Notes

- **Oryon `6+2` L2-only topology (zero L3 cache):** `cpu0..5` share one 12 MB L2 (`384–3532.8 MHz`, `cap=792`) and `cpu6..7` share a second 12 MB L2 (`1017.6–4320 MHz`, `cap=1024`), with no shared L3 cache (`index3` absent). Without pinning (`0-7`), render/game threads ping-pong across clusters (`prime_pct` `25%–89%`); isolate Guest Core 0 + Render/Present onto `cpu6..7`, hot Guest Cores 1..2 onto `cpu2..5`, and workers onto `cpu0..1`, while keeping `4+3+1` Mali topology untouched.
- **Native `1080p` (`1:1`) + Low-Power (`< 6–7.5 W`) & scope cuts:** `1440p` @ `40 FPS` drew `~17 W` (`77.2 °C`), so target **Native `1080p` (`100%` `1:1` bypass)** plus `16px`-aligned sub-native scales (`65%/68%/70%` and optional `85%` `1632x912` `SGSR1`); drop `>100%` SSAA/bicubic downsampling and drop custom Mesa Turnip builds. Always scale ADPF target duration dynamically to active FPS (`~21.5–22.5 ms` at 40 FPS, not `16.67 ms` 60 FPS).
- **`gpu_heap` cached (`0xf`) vs `transient ring` (`0x7`):** Turnip V39 exposes `VK_EXT_map_memory_placed`, placing `gpu_heap 3120 MB` at `340000000` on memory type 1 (`0xf`, `HOST_CACHED`), while `transient ring` allocates memory type 0 (`0x7`, WC). Keep CPU reads off `transient ring` and validate WC vs cached staging empirically at `1080p @ 40 FPS`.
- **`tu_autotune` GMEM vs `TU_DEBUG=gmem` pass-fragmentation trap:** Turnip `tu_autotune` selectively runs heavy passes in GMEM (`plateau` `1080p` default `14.50 ms` / `6.50 W` vs `TU_DEBUG=sysmem` `16.21 ms` / `8.77 W`). Never force global `TU_DEBUG=gmem` (`33.64–44.03 ms`, `~20 W` across `140–214` fragmented passes/frame); feed cleaner passes into `tu_autotune` via pass merging, `STORE_OP_NONE`, `VK_EXT_attachment_feedback_loop_layout`, and LRZ recovery.
- **Keep `IR3_SHADER_DEBUG=nouboopt` OFF on `a8xx` (regression check):** Unlike Adreno `840+`, `a830` renders shadows cleanly without `nouboopt`; forcing it bloats `cat6` loads `3.7–10.1x` (`+1.53 ms`, `+1.05 W`). Do not add custom `nouboopt` workarounds; preserve a unit regression check keeping `nouboopt` off on `a830`.
