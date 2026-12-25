// Features already requested unconditionally by this backend. Diagnose them before vkCreateDevice.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#if !defined(VK_VERSION_1_0)
#include <vulkan/vulkan_core.h>
#endif

// Mali/BOTW warm pipeline cache exceeds 64 MiB (~67+ MiB); allow 192 MiB with atomic writes.
#define VK_BACKEND_PIPELINE_CACHE_MAX (192u * 1024u * 1024u)

static inline size_t vk_backend_pipeline_cache_limit_from_env(const char *e) {
    if (e && *e) {
        while (*e == ' ' || *e == '\t') e++;
        if (*e >= '0' && *e <= '9') {
            long mb = 0;
            while (*e >= '0' && *e <= '9') {
                if (mb < 1000000L) mb = mb * 10L + (*e - '0');
                e++;
            }
            if (mb < 16) mb = 16;
            if (mb > 512) mb = 512;
            return (size_t)mb * 1024u * 1024u;
        }
    }
    return (size_t)VK_BACKEND_PIPELINE_CACHE_MAX;
}

#if !defined(__wasm__) && defined(__STDC_HOSTED__) && __STDC_HOSTED__
#include <stdlib.h>
static inline size_t vk_backend_pipeline_cache_limit(void) {
    return vk_backend_pipeline_cache_limit_from_env(getenv("LARECOMP_PIPELINE_CACHE_MAX_MB"));
}
#else
static inline size_t vk_backend_pipeline_cache_limit(void) { return (size_t)VK_BACKEND_PIPELINE_CACHE_MAX; }
#endif

static inline uint32_t vk_backend_read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
// Only the public header is checked; opaque driver payload integrity is not established here.
static inline VkBool32 vk_backend_cache_compatible_ex(const uint8_t *p, size_t size, size_t max_size,
                                                      const VkPhysicalDeviceProperties *gpu) {
    if (!p || size < 32 || size > max_size) return VK_FALSE;
    if (vk_backend_read_le32(p) != 32 || vk_backend_read_le32(p + 4) != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
        vk_backend_read_le32(p + 8) != gpu->vendorID || vk_backend_read_le32(p + 12) != gpu->deviceID) return VK_FALSE;
    for (unsigned i = 0; i < VK_UUID_SIZE; i++) if (p[16 + i] != gpu->pipelineCacheUUID[i]) return VK_FALSE;
    return VK_TRUE;
}

static inline VkBool32 vk_backend_cache_compatible(const uint8_t *p, size_t size, const VkPhysicalDeviceProperties *gpu) {
    return vk_backend_cache_compatible_ex(p, size, vk_backend_pipeline_cache_limit(), gpu);
}

static inline VkCompositeAlphaFlagBitsKHR vk_backend_composite_alpha(VkCompositeAlphaFlagsKHR supported) {
    const VkCompositeAlphaFlagBitsKHR preferred[] = {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR};
    for (unsigned i = 0; i < sizeof preferred / sizeof *preferred; i++)
        if (supported & preferred[i]) return preferred[i];
    return (VkCompositeAlphaFlagBitsKHR)0;
}

static inline VkImageUsageFlags vk_backend_swapchain_usage(VkImageUsageFlags supported) {
    if (!(supported & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) return 0;
    // Rendering requires color attachment; transfer-source is only for window screenshots. No transfer-dst commands.
    return VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (supported & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
}

static inline VkBool32 vk_backend_queue_supported(const VkQueueFamilyProperties *queue, VkResult result, VkBool32 present) {
    const VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    return result == VK_SUCCESS && present && queue->queueCount && (queue->queueFlags & required) == required;
}

// Samplers use VK_FORMAT_UNDEFINED, so both bits are needed for the existing custom-border path.
static inline VkBool32 vk_backend_border_supported(const VkPhysicalDeviceCustomBorderColorFeaturesEXT *features) {
    return features->customBorderColors && features->customBorderColorWithoutFormat;
}

static inline const char *vk_missing_backend_feature(const VkPhysicalDeviceVulkan11Features *v11,
                                                     const VkPhysicalDeviceVulkan12Features *v12,
                                                     const VkPhysicalDeviceVulkan13Features *v13) {
    (void)v11;  // (16-bit storage is optional: no shader declares it, and the Adreno 610 under Turnip lacks it)
    if (!v12->timelineSemaphore) return "timelineSemaphore";
    if (!v12->samplerMirrorClampToEdge) return "samplerMirrorClampToEdge";
    // (scalarBlockLayout: optional - no shader of ours needs it, device.c OPT_SBL; dynamicRendering: optional -
    // classic render passes without it, rpcompat.c; synchronization2, demote and terminate optional too: device.c
    // OPT_SYNC2 / OPT_DEMOTE / OPT_TERM)
    if (!v13->maintenance4) return "maintenance4";
    return 0;
}

static inline bool vk_compat_is_digit(char c) { return c >= '0' && c <= '9'; }
static inline bool vk_compat_is_alnum(char c) {
    return vk_compat_is_digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

// Parse ARM proprietary Mali major revision token ("v1.r49p1..." -> 49, "r38p1..." -> 38); -1 if absent.
static inline int vk_arm_driver_major(const char *info) {
    if (!info) return -1;
    for (const char *p = info; *p; p++) {
        if (*p != 'r') continue;
        if (p > info && vk_compat_is_alnum(p[-1])) continue;
        if (!vk_compat_is_digit(p[1])) continue;
        unsigned long ver = 0;
        const char *q = p + 1;
        while (vk_compat_is_digit(*q)) {
            if (ver < 100000ul) ver = ver * 10ul + (unsigned long)(*q - '0');
            q++;
        }
        if (*q == 'p' && vk_compat_is_digit(q[1])) return (int)ver;
    }
    return -1;
}

static inline const char *vk_compat_skip_ws(const char *s) {
    while (s && (*s == ' ' || (*s >= '\t' && *s <= '\r'))) s++;
    return s;
}

// Parse an optional integer env switch ("0" -> false, nonzero digits -> true). Rejects empty or trailing garbage.
static inline bool vk_compat_parse_env_bool(const char *s, bool *out) {
    if (!s || !out) return false;
    s = vk_compat_skip_ws(s);
    if (!*s) return false;
    if (*s == '+' || *s == '-') s++;
    if (!vk_compat_is_digit(*s)) return false;
    bool nonzero = false;
    while (vk_compat_is_digit(*s)) {
        if (*s != '0') nonzero = true;
        s++;
    }
    s = vk_compat_skip_ws(s);
    if (*s) return false;
    *out = nonzero;
    return true;
}

static inline bool vk_dyn_render_auto_default(uint32_t driver_id, const char *driver_info, bool have_driver_props) {
    return !(have_driver_props && driver_id == VK_DRIVER_ID_ARM_PROPRIETARY && vk_arm_driver_major(driver_info) >= 49);
}

// Default dynamic rendering off on ARM Mali proprietary r49+ (vkCmdBeginRendering triggers
// per-pass Scudo mmap/munmap churn in libGLES_mali.so; classic VkRenderPass avoids it).
// Precedence: valid LARECOMP_NO_DYNAMIC_RENDERING env > settings (0=off, 1=on, -1=auto) > driver auto default.
static inline bool vk_dyn_render_want(bool supported, uint32_t driver_id, const char *driver_info,
                                      bool have_driver_props, const char *no_dr_env, int setting,
                                      const char **reason_out) {
    if (!supported) {
        if (reason_out) *reason_out = "the driver lacks it";
        return false;
    }
    bool off = false;
    if (vk_compat_parse_env_bool(no_dr_env, &off)) {
        if (reason_out) *reason_out = off ? "LARECOMP_NO_DYNAMIC_RENDERING=1" : "LARECOMP_NO_DYNAMIC_RENDERING=0";
        return !off;
    }
    if (setting >= 0) {
        if (reason_out) *reason_out = "settings";
        return setting != 0;
    }
    if (!vk_dyn_render_auto_default(driver_id, driver_info, have_driver_props)) {
        if (reason_out) *reason_out = "Mali r49+ default";
        return false;
    }
    if (reason_out) *reason_out = "default";
    return true;
}

static inline int vk_compat_atoi(const char *s) {
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    int sign = 1;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    int v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return sign * v;
}

static inline const char *vk_compat_strstr(const char *hay, const char *needle) {
    if (!hay || !needle) return NULL;
    if (!*needle) return hay;
    for (; *hay; hay++) {
        const char *h = hay, *n = needle;
        while (*h && *n && *h == *n) { h++; n++; }
        if (!*n) return hay;
    }
    return NULL;
}

// Enable IR3_SHADER_DEBUG=nouboopt only on Adreno 840..899 (Z Fold 8 red shadow workaround);
// Adreno 830 renders shadows cleanly without it and loses ~1.5 ms / ~1.0 W if forced.
static inline bool vk_adreno_needs_nouboopt(const char *model) {
    const char *a = vk_compat_strstr(model, "Adreno");
    if (!a) return false;
    while (*a && (*a < '0' || *a > '9')) a++;
    int n = vk_compat_atoi(a);
    return n >= 840 && n < 900;
}

static inline bool vk_gpl_want(bool ext_and_fast_link_ok, uint32_t driver_id, bool has_driver_props, const char *env) {
    if (!ext_and_fast_link_ok) return false;
    if (env && *env) return vk_compat_atoi(env) != 0;
    return has_driver_props && driver_id == 18u;
}

static inline VkFormat vk_format_srgb_twin(VkFormat vf) {
    switch (vf) {
        case VK_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_SRGB;
        case VK_FORMAT_R8G8B8A8_SRGB:  return VK_FORMAT_R8G8B8A8_UNORM;
        case VK_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_SRGB;
        case VK_FORMAT_B8G8R8A8_SRGB:  return VK_FORMAT_B8G8R8A8_UNORM;
        case VK_FORMAT_A8B8G8R8_UNORM_PACK32: return VK_FORMAT_A8B8G8R8_SRGB_PACK32;
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32:  return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
        default: return VK_FORMAT_UNDEFINED;
    }
}

static inline bool vk_rt_format_list_want(bool is_mali, bool is_turnip, const char *env,
                                          const char *legacy_no_mutable, const char **why_out) {
    const char *why = "default off";
    bool on = false;
    if (env && *env) {
        on = vk_compat_atoi(env) != 0;
        why = on ? "LARECOMP_VK_RT_FORMAT_LIST=1" : "LARECOMP_VK_RT_FORMAT_LIST=0";
    } else if (legacy_no_mutable && *legacy_no_mutable) {
        on = true;
        why = "LARECOMP_VK_NO_MUTABLE";
    } else if (is_mali) {
        on = true;
        why = "automatic: Mali AFBC";
    } else if (is_turnip) {
        on = true;
        why = "automatic: Turnip UBWC";
    }
    if (why_out) *why_out = why;
    return on;
}

static inline bool vk_rt_use_format_list(bool rt_list, bool depthfmt, uint32_t tex_flags, VkFormat twin,
                                         bool has_format_list) {
    return rt_list && !depthfmt && ((tex_flags & 9u) != 0u) && (twin == VK_FORMAT_UNDEFINED || has_format_list);
}

// Pure swapchain HDR surface selection helper (unit-testable via tools/test_hdr_tonemap.c).
// want_mode mirrors settings HDR_* (0=Off, 1=Auto, 2=HDR10 PQ, 3=scRGB). Returns kind (0=SDR, 1=HDR10 PQ, 2=scRGB).
static inline uint8_t vk_select_hdr_surface_format(const VkSurfaceFormatKHR *fmts, uint32_t nf,
                                                   int want_mode, bool has_colorspace_ext, bool panel_hdr,
                                                   VkSurfaceFormatKHR *out_sf) {
    if (!fmts || !nf || !out_sf) return 0;
    *out_sf = fmts[0];
    if (nf == 1 && fmts[0].format == VK_FORMAT_UNDEFINED) out_sf->format = VK_FORMAT_B8G8R8A8_UNORM;

    bool try_hdr = (want_mode > 0) && has_colorspace_ext && panel_hdr;
    if (try_hdr) {
        int idx_pq = -1, idx_scrgb = -1;
        for (uint32_t i = 0; i < nf; i++) {
            if (idx_pq < 0 && fmts[i].format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 &&
                fmts[i].colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT)
                idx_pq = (int)i;
            if (idx_scrgb < 0 && fmts[i].format == VK_FORMAT_R16G16B16A16_SFLOAT &&
                fmts[i].colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT)
                idx_scrgb = (int)i;
        }
        if (want_mode == 3) {
            if (idx_scrgb >= 0) { *out_sf = fmts[idx_scrgb]; return 2; }
            if (idx_pq >= 0) { *out_sf = fmts[idx_pq]; return 1; }
        } else {
            if (idx_pq >= 0) { *out_sf = fmts[idx_pq]; return 1; }
            if (idx_scrgb >= 0) { *out_sf = fmts[idx_scrgb]; return 2; }
        }
    }
    for (uint32_t i = 0; i < nf; i++) {
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM && fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            *out_sf = fmts[i];
            break;
        }
    }
    return 0;
}

static inline bool vk_hdr_promote_rt_target(bool hdr_active, bool fp16_ok, bool depthfmt, uint8_t target,
                                            uint32_t depth, uint32_t layers, uint32_t samples,
                                            uint32_t flags, uint32_t nvn_fmt, uint8_t rs_group,
                                            bool *is_display_0x25_out) {
    if (is_display_0x25_out) *is_display_0x25_out = false;
    if (!hdr_active || !fp16_ok || depthfmt || target != 1 || depth != 1 || layers != 1 || samples > 1) return false;
    if ((flags & 1u) && nvn_fmt == 0x25u) {
        if (is_display_0x25_out) *is_display_0x25_out = true;
        return true;
    }
    if (rs_group != 0 && (flags & 9u) && nvn_fmt == 0x3Du) return true;
    return false;
}

// Identify BOTW sun shadow cascade array (896x896 D16 x 3 layers) and its gather downsample (448x448 R16 x 3 layers).
static inline bool vk_is_botw_shadow_target(uint32_t target, uint32_t width, uint32_t height, uint32_t layers,
                                            uint32_t samples, uint32_t format) {
    if (target != 4u || layers != 3u || samples > 1u) return false;
    return (width == 896u && height == 896u && format == 0x32u) ||
           (width == 448u && height == 448u && format == 0x6u);
}

// Identify BOTW half-resolution (800x450) render targets used for ambient occlusion, linear depth, and lighting.
// Exact 800x450 compressible non-display 2D / 2D-array targets keep bloom (640x360) and HUD (960x540) untouched.
static inline bool vk_is_botw_half_scene_target(uint32_t target, uint32_t width, uint32_t height, uint32_t samples,
                                                uint32_t flags) {
    return (target == 1u || target == 4u) && samples <= 1u && (flags & 8u) != 0u && (flags & 1u) == 0u &&
           width == 800u && height == 450u;
}

// Identify BOTW quarter-resolution (400x225 f0x1) SSAO blur scratch targets (allocated without COMPRESSIBLE flags).
static inline bool vk_is_botw_ssao_quarter_target(uint32_t target, uint32_t width, uint32_t height, uint32_t samples,
                                                  uint32_t format) {
    return target == 1u && samples <= 1u && width == 400u && height == 225u && format == 0x1u;
}
