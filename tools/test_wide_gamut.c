#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define VK_VERSION_1_0 1
typedef enum VkFormat {
    VK_FORMAT_UNDEFINED = 0,
    VK_FORMAT_R8G8B8A8_UNORM = 37,
    VK_FORMAT_B8G8R8A8_UNORM = 44,
    VK_FORMAT_A2B10G10R10_UNORM_PACK32 = 64,
    VK_FORMAT_R16G16B16A16_SFLOAT = 97,
} VkFormat;
typedef enum VkColorSpaceKHR {
    VK_COLOR_SPACE_SRGB_NONLINEAR_KHR = 0,
    VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT = 1000104001,
    VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT = 1000104002,
    VK_COLOR_SPACE_HDR10_ST2084_EXT = 1000104008,
} VkColorSpaceKHR;
typedef struct VkSurfaceFormatKHR {
    VkFormat format;
    VkColorSpaceKHR colorSpace;
} VkSurfaceFormatKHR;

#include "../runtime/nvn/vulkan/hdr_tonemap.h"
#include "../runtime/nvn/vulkan/wide_gamut.h"

static int fails = 0;
#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); fails++; } } while (0)

static float rgb_chroma_oklab(float r, float g, float b) {
    float l = 0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b;
    float m = 0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b;
    float s = 0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b;
    float l_ = cbrtf(fmaxf(l, 0.0f)), m_ = cbrtf(fmaxf(m, 0.0f)), s_ = cbrtf(fmaxf(s, 0.0f));
    float a = 1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_;
    float bk = 0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_;
    return sqrtf(a * a + bk * bk);
}

int main(void) {
    // 1. Matrix round-trip M_P3_to_709 * M_709_to_P3 == I
    for (int i = 0; i < 3; i++) {
        float v[3] = {i == 0 ? 1.0f : 0.0f, i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f};
        float p3[3], back[3];
        vk_wcg_rec709_to_p3(v[0], v[1], v[2], p3);
        vk_wcg_p3_to_rec709(p3[0], p3[1], p3[2], back);
        for (int j = 0; j < 3; j++) {
            CHECK(fabsf(back[j] - v[j]) < 1e-5f, "M_P3_to_709 * M_709_to_P3 identity");
        }
    }

    // 2. GAMUT_REC709 bit-exact identity
    {
        float o[3];
        vk_wcg_expand_rec709(0.18f, 0.62f, 0.31f, GAMUT_REC709, o);
        CHECK(o[0] == 0.18f && o[1] == 0.62f && o[2] == 0.31f, "GAMUT_REC709 exact identity");
    }

    // 3. Neutral invariance across [0.0..4.0] in BOTH Natural & Vivid
    const float greys[] = {0.0f, 0.01f, 0.18f, 0.5f, 1.0f, 2.5f, 4.0f};
    for (size_t i = 0; i < sizeof greys / sizeof greys[0]; i++) {
        float v = greys[i], o1[3], o2[3];
        vk_wcg_expand_rec709(v, v, v, GAMUT_P3_NATURAL, o1);
        vk_wcg_expand_rec709(v, v, v, GAMUT_P3_VIVID, o2);
        CHECK(fabsf(o1[0] - v) < 1e-5f && fabsf(o1[1] - v) < 1e-5f && fabsf(o1[2] - v) < 1e-5f, "Natural neutral invariant");
        CHECK(fabsf(o2[0] - v) < 1e-5f && fabsf(o2[1] - v) < 1e-5f && fabsf(o2[2] - v) < 1e-5f, "Vivid neutral invariant");
    }

    // 4. Skin-hue protection [25..65 deg] vs lush Hyrule green foliage
    {
        // Warm skin tone in linear Rec.709 (sRGB ~ (0.85, 0.66, 0.52) -> linear (0.69, 0.39, 0.23))
        float skin_in[3] = {0.69f, 0.39f, 0.23f}, skin_out[3];
        vk_wcg_expand_rec709(skin_in[0], skin_in[1], skin_in[2], GAMUT_P3_NATURAL, skin_out);
        float c_skin_in = rgb_chroma_oklab(skin_in[0], skin_in[1], skin_in[2]);
        float c_skin_out = rgb_chroma_oklab(skin_out[0], skin_out[1], skin_out[2]);
        float skin_rel = (c_skin_out - c_skin_in) / c_skin_in;

        // Hyrule grass green in linear Rec.709 (0.14, 0.42, 0.09)
        float grn_in[3] = {0.14f, 0.42f, 0.09f}, grn_out[3];
        vk_wcg_expand_rec709(grn_in[0], grn_in[1], grn_in[2], GAMUT_P3_NATURAL, grn_out);
        float c_grn_in = rgb_chroma_oklab(grn_in[0], grn_in[1], grn_in[2]);
        float c_grn_out = rgb_chroma_oklab(grn_out[0], grn_out[1], grn_out[2]);
        float grn_rel = (c_grn_out - c_grn_in) / c_grn_in;

        CHECK(skin_rel >= -1e-4f && skin_rel < 0.06f, "Skin tone chroma expansion tightly protected (<6%)");
        CHECK(grn_rel > 0.15f && grn_rel < 0.30f, "Grass green chroma expands naturally (+15..30%)");
        CHECK(skin_rel < grn_rel * 0.25f, "Skin protection ratio <25% of green expansion");
    }

    // 5. Strict Display P3 containment (min P3 >= 0) across Rec.709 corners & bright HDR emissives
    const float samples[][3] = {
        {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
        {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 1.0f},
        {0.2f, 1.5f, 6.0f}, // Sheikah blue emissive
        {5.0f, 1.2f, 0.1f}, // Eldin lava emissive
        {0.6f, 2.5f, 4.0f}, // Master Sword glow
    };
    for (size_t i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        for (int m = GAMUT_P3_NATURAL; m <= GAMUT_P3_VIVID; m++) {
            float e709[3], p3[3], rec20[3];
            vk_wcg_expand_rec709(samples[i][0], samples[i][1], samples[i][2], m, e709);
            vk_wcg_rec709_to_p3(e709[0], e709[1], e709[2], p3);
            CHECK(p3[0] >= -1e-4f && p3[1] >= -1e-4f && p3[2] >= -1e-4f, "P3 projection strictly non-negative");
            vk_hdr_rec709_to_rec2020(e709[0], e709[1], e709[2], rec20);
            CHECK(rec20[0] >= 0.0f && rec20[1] >= 0.0f && rec20[2] >= 0.0f, "Rec.2020 projection non-negative");
        }
    }

    // 6. Luminance-ratio sdrToDisp22 preserves chromaticity and matches scalar on neutrals
    {
        float r = 0.18f, g = 0.18f, b = 0.18f;
        vk_wcg_sdr_to_disp22_lum(&r, &g, &b, vk_hdr_sdr_to_disp22);
        float ref = vk_hdr_sdr_to_disp22(0.18f);
        CHECK(fabsf(r - ref) < 1e-6f && fabsf(g - ref) < 1e-6f && fabsf(b - ref) < 1e-6f, "disp22_lum matches scalar on neutral");

        // Signed extended green (-0.08, 0.55, -0.02): ratio preserved without clamping negative channels!
        float er = -0.08f, eg = 0.55f, eb = -0.02f;
        float ratio_before = er / eg;
        vk_wcg_sdr_to_disp22_lum(&er, &eg, &eb, vk_hdr_sdr_to_disp22);
        CHECK(er < 0.0f && fabsf((er / eg) - ratio_before) < 1e-5f, "disp22_lum preserves signed extended chromaticity");
    }

    // 7. Surface format selection: SDR P3 prefers 10-bit A2B10G10R10 DISPLAY_P3_NONLINEAR_EXT, falls back to RGBA8
    {
        VkSurfaceFormatKHR fmts[] = {
            {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
            {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
            {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT},
            {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT},
            {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT},
        };
        VkSurfaceFormatKHR sf = {0};
        uint8_t k0 = vk_select_display_surface_format(fmts, 5, 0, GAMUT_REC709, true, true, &sf);
        CHECK(k0 == VK_HDR_SC_NONE && sf.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, "SDR Rec.709 selects SRGB");

        uint8_t k1 = vk_select_display_surface_format(fmts, 5, 0, GAMUT_P3_NATURAL, true, true, &sf);
        CHECK(k1 == VK_HDR_SC_SDR_P3 && sf.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 &&
              sf.colorSpace == VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT, "SDR P3 selects 10-bit DISPLAY_P3_NONLINEAR");

        uint8_t k2 = vk_select_display_surface_format(fmts, 3, 0, GAMUT_P3_VIVID, true, true, &sf);
        CHECK(k2 == VK_HDR_SC_SDR_P3 && sf.format == VK_FORMAT_R8G8B8A8_UNORM &&
              sf.colorSpace == VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT, "SDR P3 falls back to RGBA8 DISPLAY_P3_NONLINEAR");

        uint8_t k3 = vk_select_display_surface_format(fmts, 5, 2, GAMUT_P3_NATURAL, true, true, &sf);
        CHECK(k3 == VK_HDR_SC_HDR10_PQ && sf.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT, "HDR10 still wins over SDR P3");
    }

    if (fails) {
        fprintf(stderr, "test_wide_gamut: %d FAIL(s)\n", fails);
        return 1;
    }
    printf("test_wide_gamut: PASS\n");
    return 0;
}
