// Pure C bidirectional landscape pre-rotation math for Vulkan ROTATE_90 (0x2, mode 2) and ROTATE_270 (0x8, mode 1).
// Shared by device.c, exec.c, imgui_impl_vulkan.cpp, and standalone unit tests (tools/test_prerot_math.c).
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

// Logical landscape framebuffer is (W, H) e.g. 2772x1272; physical portrait swapchain is (H, W) e.g. 1272x2772.
// rot_mode == 0: identity (no pre-rotation)
// rot_mode == 2: VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR (0x2): portrait (px, py) = (H - ly, lx)
// rot_mode == 1: VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR (0x8): portrait (px, py) = (ly, W - lx)

static inline void vk_prerot_rect_f(int rot_mode, float W, float H,
                                    float x, float y, float w, float h,
                                    float *rx, float *ry, float *rw, float *rh) {
    if (rot_mode == 2) {
        *rx = H - (y + h);
        *ry = x;
        *rw = h;
        *rh = w;
    } else if (rot_mode == 1) {
        *rx = y;
        *ry = W - (x + w);
        *rw = h;
        *rh = w;
    } else {
        *rx = x;
        *ry = y;
        *rw = w;
        *rh = h;
    }
}

// Convert a logical landscape clip rect [x0, x1] x [y0, y1] (in [0..W] x [0..H]) into a clamped
// physical VkRect2D (ox, oy, sw, sh). Returns false if the resulting rect is empty.
static inline bool vk_prerot_scissor(int rot_mode, int32_t W, int32_t H,
                                     float x0, float y0, float x1, float y1,
                                     int32_t *ox, int32_t *oy, uint32_t *sw, uint32_t *sh) {
    if (W <= 0 || H <= 0 || !(x1 > x0 && y1 > y0)) return false;
    if (x0 < 0.0f) x0 = 0.0f;
    if (y0 < 0.0f) y0 = 0.0f;
    if (x1 > (float)W) x1 = (float)W;
    if (y1 > (float)H) y1 = (float)H;
    if (!(x1 > x0 && y1 > y0)) return false;

    float px0, py0, px1, py1;
    int32_t phys_w, phys_h;
    if (rot_mode == 2) {
        px0 = (float)H - y1;
        px1 = (float)H - y0;
        py0 = x0;
        py1 = x1;
        phys_w = H;
        phys_h = W;
    } else if (rot_mode == 1) {
        px0 = y0;
        px1 = y1;
        py0 = (float)W - x1;
        py1 = (float)W - x0;
        phys_w = H;
        phys_h = W;
    } else {
        px0 = x0;
        px1 = x1;
        py0 = y0;
        py1 = y1;
        phys_w = W;
        phys_h = H;
    }

    int32_t ix0 = (int32_t)floorf(px0);
    int32_t iy0 = (int32_t)floorf(py0);
    int32_t ix1 = (int32_t)ceilf(px1);
    int32_t iy1 = (int32_t)ceilf(py1);
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > phys_w) ix1 = phys_w;
    if (iy1 > phys_h) iy1 = phys_h;
    if (ix1 <= ix0 || iy1 <= iy0) return false;

    *ox = ix0;
    *oy = iy0;
    *sw = (uint32_t)(ix1 - ix0);
    *sh = (uint32_t)(iy1 - iy0);
    return true;
}

static inline void vk_prerot_ndc_2d(int rot_mode, float nx, float ny, float *rx, float *ry) {
    if (rot_mode == 2) {
        *rx = -ny;
        *ry = nx;
    } else if (rot_mode == 1) {
        *rx = ny;
        *ry = -nx;
    } else {
        *rx = nx;
        *ry = ny;
    }
}

// Map a desired logical landscape pixel (lx, ly) in [0..W-1]x[0..H-1] to its source linear pixel index
// inside a physical portrait swapchain readback buffer of dimensions (H, W).
static inline uint64_t vk_prerot_src_pixel_index(int rot_mode, uint32_t W, uint32_t H, uint32_t lx, uint32_t ly) {
    if (rot_mode == 2) {
        uint32_t px = (H - 1u) - ly;
        uint32_t py = lx;
        return (uint64_t)py * H + px;
    }
    if (rot_mode == 1) {
        uint32_t px = ly;
        uint32_t py = (W - 1u) - lx;
        return (uint64_t)py * H + px;
    }
    return (uint64_t)ly * W + lx;
}
