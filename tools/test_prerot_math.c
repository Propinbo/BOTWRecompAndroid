#include <math.h>
#include <stdio.h>
#include "../runtime/nvn/vulkan/prerot_math.h"

static int fails = 0;
#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); fails++; } } while (0)

int main(void) {
    const int32_t W = 2772, H = 1272;

    // 1. Viewport rotation for aspect-pillared 16:9 box inside 2772x1272 (x=255, y=0, w=2262, h=1272)
    {
        float rx, ry, rw, rh;
        vk_prerot_rect_f(2, (float)W, (float)H, 255.0f, 0.0f, 2262.0f, 1272.0f, &rx, &ry, &rw, &rh);
        CHECK(fabsf(rx - 0.0f) < 1e-4f && fabsf(ry - 255.0f) < 1e-4f &&
              fabsf(rw - 1272.0f) < 1e-4f && fabsf(rh - 2262.0f) < 1e-4f, "ROTATE_90 aspect viewport");

        vk_prerot_rect_f(1, (float)W, (float)H, 255.0f, 0.0f, 2262.0f, 1272.0f, &rx, &ry, &rw, &rh);
        CHECK(fabsf(rx - 0.0f) < 1e-4f && fabsf(ry - (2772.0f - 2517.0f)) < 1e-4f &&
              fabsf(rw - 1272.0f) < 1e-4f && fabsf(rh - 2262.0f) < 1e-4f, "ROTATE_270 aspect viewport");
    }

    // 2. Asymmetric ImGui scissor clip [x0=100, y0=50, x1=900, y1=400] in BOTH ROTATE_90 (0x2) & ROTATE_270 (0x8)
    {
        int32_t ox, oy; uint32_t sw, sh;
        // ROTATE_90: px = [1272-400, 1272-50] = [872, 1222] (w=350), py = [100, 900] (h=800)
        CHECK(vk_prerot_scissor(2, W, H, 100.0f, 50.0f, 900.0f, 400.0f, &ox, &oy, &sw, &sh), "ROTATE_90 scissor valid");
        CHECK(ox == 872 && oy == 100 && sw == 350 && sh == 800, "ROTATE_90 scissor exact bounds");

        // ROTATE_270: px = [50, 400] (w=350), py = [2772-900, 2772-100] = [1872, 2672] (h=800)
        CHECK(vk_prerot_scissor(1, W, H, 100.0f, 50.0f, 900.0f, 400.0f, &ox, &oy, &sw, &sh), "ROTATE_270 scissor valid");
        CHECK(ox == 50 && oy == 1872 && sw == 350 && sh == 800, "ROTATE_270 scissor exact bounds");

        // Out-of-bounds clamp and empty rejection
        CHECK(vk_prerot_scissor(2, W, H, -50.0f, -20.0f, 3000.0f, 1500.0f, &ox, &oy, &sw, &sh), "ROTATE_90 clamp full");
        CHECK(ox == 0 && oy == 0 && sw == (uint32_t)H && sh == (uint32_t)W, "ROTATE_90 clamped to physical HxW");
        CHECK(!vk_prerot_scissor(1, W, H, 500.0f, 500.0f, 400.0f, 600.0f, &ox, &oy, &sw, &sh), "Empty scissor rejected");
    }

    // 3. ImGui vertex NDC rotation matches present.vert corner mapping for BOTH 90 & 270
    {
        // Logical top-left (-1, -1) -> ROTATE_90 (+1, -1) [portrait top-right], ROTATE_270 (-1, +1) [portrait bottom-left]
        float rx, ry;
        vk_prerot_ndc_2d(2, -1.0f, -1.0f, &rx, &ry);
        CHECK(rx == 1.0f && ry == -1.0f, "ROTATE_90 NDC top-left -> portrait top-right");
        vk_prerot_ndc_2d(1, -1.0f, -1.0f, &rx, &ry);
        CHECK(rx == -1.0f && ry == 1.0f, "ROTATE_270 NDC top-left -> portrait bottom-left");

        // Logical bottom-left (-1, +1) -> ROTATE_90 (-1, -1) [portrait top-left]
        vk_prerot_ndc_2d(2, -1.0f, 1.0f, &rx, &ry);
        CHECK(rx == -1.0f && ry == -1.0f, "ROTATE_90 NDC bottom-left -> portrait top-left");
        // Logical top-right (+1, -1) -> ROTATE_270 (-1, -1) [portrait top-left]
        vk_prerot_ndc_2d(1, 1.0f, -1.0f, &rx, &ry);
        CHECK(rx == -1.0f && ry == -1.0f, "ROTATE_270 NDC top-right -> portrait top-left");
    }

    // 4. Readback un-rotation index bijection on 4x2 landscape <-> 2x4 portrait
    {
        uint32_t w = 4, h = 2;
        // ROTATE_90: landscape (0,0) -> portrait (px=1, py=0) -> idx 1; landscape (0,1) -> (px=0, py=0) -> idx 0
        CHECK(vk_prerot_src_pixel_index(2, w, h, 0, 0) == 1, "ROTATE_90 readback (0,0)");
        CHECK(vk_prerot_src_pixel_index(2, w, h, 0, 1) == 0, "ROTATE_90 readback (0,1)");
        CHECK(vk_prerot_src_pixel_index(2, w, h, 3, 0) == 7, "ROTATE_90 readback (3,0)");
        // ROTATE_270: landscape (0,0) -> portrait (px=0, py=3) -> idx 6; landscape (3,0) -> (px=0, py=0) -> idx 0
        CHECK(vk_prerot_src_pixel_index(1, w, h, 0, 0) == 6, "ROTATE_270 readback (0,0)");
        CHECK(vk_prerot_src_pixel_index(1, w, h, 3, 0) == 0, "ROTATE_270 readback (3,0)");
        CHECK(vk_prerot_src_pixel_index(1, w, h, 0, 1) == 7, "ROTATE_270 readback (0,1)");
    }

    // NaN / invalid extent scissor guards
    {
        int32_t ox, oy; uint32_t sw, sh;
        CHECK(!vk_prerot_scissor(2, 2772, 1272, 0.0f / 0.0f, 0.0f, 100.0f, 100.0f, &ox, &oy, &sw, &sh), "NaN scissor rejected");
        CHECK(!vk_prerot_scissor(1, 0, 1272, 0.0f, 0.0f, 100.0f, 100.0f, &ox, &oy, &sw, &sh), "zero-width scissor rejected");
    }

    if (fails) {
        fprintf(stderr, "test_prerot_math: %d FAIL(s)\n", fails);
        return 1;
    }
    printf("test_prerot_math: PASS\n");
    return 0;
}
