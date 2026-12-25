// Policy helpers for Mali-G925 fragment SPIR-V RelaxedPrecision (FP16) optimization.
// Strips all Maxwell/discard/demote passes cleanly: applies strictly to existing fragment SPIR-V modules
// on non-BC + ASTC + shaderFloat16 devices (Android Mali), keeping Adreno/Turnip and desktop untouched.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "device_compat.h"

static inline bool vk_mali_fp16_frag_want(bool has_bc, bool has_astc_ldr, bool has_shader_float16,
                                          const char *env, bool setting_val, const char **why_out) {
    if (has_bc || !has_astc_ldr || !has_shader_float16) {
        if (why_out) {
            *why_out = has_bc ? "BC supported (!BC && ASTC gate)"
                : !has_astc_ldr ? "no ASTC_LDR (!BC && ASTC gate)"
                                : "no shaderFloat16";
        }
        return false;
    }
    bool env_val = false;
    if (vk_compat_parse_env_bool(env, &env_val)) {
        if (why_out) *why_out = env_val ? "LARECOMP_MALI_FP16_FRAG=1" : "LARECOMP_MALI_FP16_FRAG=0";
        return env_val;
    }
    if (why_out) *why_out = setting_val ? "settings.fp16_frag=1" : "default off";
    return setting_val;
}
