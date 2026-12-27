// Pure C perceptual Wide Color Gamut (Rec.709 -> Display P3) expansion reference math.
// Matches hdr_tonemap.frag / present.frag / imgui_p3.frag identically with zero Vulkan/Android dependencies.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#ifndef GAMUT_MODES_DEFINED
#define GAMUT_MODES_DEFINED 1
enum {
    GAMUT_REC709 = 0,     // Original Rec.709 / sRGB (identity, default)
    GAMUT_P3_NATURAL = 1, // Natural Wide (Display P3): Oklab chroma expansion w/ neutral & skin [25..65 deg] protection
    GAMUT_P3_VIVID = 2,   // Vivid (Switch OLED): 72% matrix blend toward native Display P3 primaries
};
#endif

static inline float vk_wcg_smoothstep(float e0, float e1, float x) {
    float t = (x - e0) / (e1 - e0);
    if (!(t > 0.0f)) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

// D65 Linear Rec.709 -> Linear Display P3 matrix (row sums exact 1.0 -> D65 white invariant).
static inline void vk_wcg_rec709_to_p3(float r, float g, float b, float out[3]) {
    out[0] = 0.8224620f * r + 0.1775380f * g;
    out[1] = 0.0331942f * r + 0.9668058f * g;
    out[2] = 0.0170826f * r + 0.0723974f * g + 0.9105200f * b;
}

// Exact inverse D65 Linear Display P3 -> Linear extended Rec.709 matrix (row sums exact 1.0).
static inline void vk_wcg_p3_to_rec709(float r, float g, float b, float out[3]) {
    out[0] =  1.2249402f * r - 0.2249402f * g;
    out[1] = -0.0420569f * r + 1.0420569f * g;
    out[2] = -0.0196376f * r - 0.0786360f * g + 1.0982736f * b;
}

// D65 Display P3 luminance (Y).
static inline float vk_wcg_p3_luma(float r, float g, float b) {
    return 0.2289746f * r + 0.6917385f * g + 0.0792869f * b;
}

// Perceptual Wide Color Gamut expansion operating on post-tonemap linear Rec.709 RGB (>= 0).
// Outputs signed extended linear Rec.709 RGB whose Display P3 projection is strictly inside the positive P3 cone:
//   - GAMUT_REC709: exact identity.
//   - GAMUT_P3_NATURAL: Oklab chroma expansion (+26% peak) with neutral protection (C <= 0.025 -> 0% shift),
//     skin-hue protection ([25..65 deg] in Oklab -> 85% attenuated), and C1-smooth P3 gamut-boundary roll-off.
//   - GAMUT_P3_VIVID: 72% blend between colorimetric Rec.709-in-P3 and native Display P3 primaries (Switch OLED look).
static inline void vk_wcg_expand_rec709(float r, float g, float b, int mode, float out[3]) {
    if (mode <= GAMUT_REC709) {
        out[0] = r; out[1] = g; out[2] = b;
        return;
    }
    float cr = r > 0.0f ? r : 0.0f;
    float cg = g > 0.0f ? g : 0.0f;
    float cb = b > 0.0f ? b : 0.0f;
    float s_norm = fmaxf(1.0f, fmaxf(cr, fmaxf(cg, cb)));
    float inv_s = 1.0f / s_norm;
    float nr = cr * inv_s, ng = cg * inv_s, nb = cb * inv_s;

    if (mode == GAMUT_P3_VIVID) {
        float p3_id[3];
        vk_wcg_rec709_to_p3(nr, ng, nb, p3_id);
        const float w = 0.72f;
        float p3[3] = {
            p3_id[0] + (nr - p3_id[0]) * w,
            p3_id[1] + (ng - p3_id[1]) * w,
            p3_id[2] + (nb - p3_id[2]) * w,
        };
        float e709[3];
        vk_wcg_p3_to_rec709(p3[0], p3[1], p3[2], e709);
        out[0] = e709[0] * s_norm;
        out[1] = e709[1] * s_norm;
        out[2] = e709[2] * s_norm;
        return;
    }

    // GAMUT_P3_NATURAL: Bjorn Ottosson linear Rec.709 -> Oklab (L, a, b)
    float l = 0.4122214708f * nr + 0.5363325363f * ng + 0.0514459929f * nb;
    float m = 0.2119034982f * nr + 0.6806995451f * ng + 0.1073969566f * nb;
    float s = 0.0883024619f * nr + 0.2817188376f * ng + 0.6299787005f * nb;
    float l_ = cbrtf(l > 0.0f ? l : 0.0f);
    float m_ = cbrtf(m > 0.0f ? m : 0.0f);
    float s_ = cbrtf(s > 0.0f ? s : 0.0f);
    float L = 0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_;
    float a = 1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_;
    float b_ok = 0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_;

    float C = sqrtf(a * a + b_ok * b_ok);
    if (!(C > 1e-6f)) {
        out[0] = cr; out[1] = cg; out[2] = cb;
        return;
    }
    float w_neu = vk_wcg_smoothstep(0.025f, 0.065f, C);
    if (w_neu <= 0.0f) {
        out[0] = cr; out[1] = cg; out[2] = cb;
        return;
    }
    float h_deg = atan2f(b_ok, a) * 57.2957795f;
    float dh = fabsf(h_deg - 45.0f);
    if (dh > 180.0f) dh = 360.0f - dh;
    float skin_mask = 1.0f - vk_wcg_smoothstep(20.0f, 35.0f, dh);
    float w_skin = 1.0f - 0.85f * skin_mask;
    float gain = 1.0f + 0.26f * w_neu * w_skin;
    float a2 = a * gain;
    float b2 = b_ok * gain;

    float l2 = L + 0.3963377774f * a2 + 0.2158037573f * b2;
    float m2 = L - 0.1055613458f * a2 - 0.0638541728f * b2;
    float s2 = L - 0.0894841775f * a2 - 1.2914855480f * b2;
    float l3 = l2 * l2 * l2;
    float m3 = m2 * m2 * m2;
    float s3 = s2 * s2 * s2;
    float r7 =  4.0767416621f * l3 - 3.3077115913f * m3 + 0.2309699292f * s3;
    float g7 = -1.2684380046f * l3 + 2.6097574011f * m3 - 0.3413193965f * s3;
    float b7 = -0.0041960863f * l3 - 0.7034186147f * m3 + 1.7076147010f * s3;

    float p3[3];
    vk_wcg_rec709_to_p3(r7, g7, b7, p3);
    float Y = vk_wcg_p3_luma(p3[0], p3[1], p3[2]);
    if (Y < 0.0f) Y = 0.0f;
    float min_p3 = fminf(p3[0], fminf(p3[1], p3[2]));
    float d_lo = Y - min_p3;
    if (Y > 1e-6f && d_lo > 0.90f * Y) {
        float excess = (d_lo / Y - 0.90f) / 0.10f;
        float target_ratio = 0.90f + 0.10f * tanhf(excess);
        float k = (target_ratio * Y) / d_lo;
        p3[0] = Y + (p3[0] - Y) * k;
        p3[1] = Y + (p3[1] - Y) * k;
        p3[2] = Y + (p3[2] - Y) * k;
    }
    float max_p3 = fmaxf(p3[0], fmaxf(p3[1], p3[2]));
    if (max_p3 > 1.0f && Y < 0.9999f) {
        float k_hi = (1.0f - Y) / fmaxf(max_p3 - Y, 1e-6f);
        if (k_hi < 0.0f) k_hi = 0.0f;
        if (k_hi < 1.0f) {
            p3[0] = Y + (p3[0] - Y) * k_hi;
            p3[1] = Y + (p3[1] - Y) * k_hi;
            p3[2] = Y + (p3[2] - Y) * k_hi;
        }
    }
    if (p3[0] < 0.0f) p3[0] = 0.0f;
    if (p3[1] < 0.0f) p3[1] = 0.0f;
    if (p3[2] < 0.0f) p3[2] = 0.0f;

    float e709[3];
    vk_wcg_p3_to_rec709(p3[0], p3[1], p3[2], e709);
    out[0] = e709[0] * s_norm;
    out[1] = e709[1] * s_norm;
    out[2] = e709[2] * s_norm;
}

// Signed-safe luminance-ratio display-2.2 toe for HDR10/scRGB present (preserves hue & negative extended Rec.709).
// Do NOT use on SDR Display P3 (VK_HDR_SC_SDR_P3), which uses pure sRGB/P3 OETF.
static inline void vk_wcg_sdr_to_disp22_lum(float *r, float *g, float *b, float (*disp22_fn)(float)) {
    float Y = 0.2126f * (*r) + 0.7152f * (*g) + 0.0722f * (*b);
    if (Y > 1e-6f && Y < 1.0f) {
        float scale = disp22_fn(Y) / Y;
        *r *= scale;
        *g *= scale;
        *b *= scale;
    }
}
