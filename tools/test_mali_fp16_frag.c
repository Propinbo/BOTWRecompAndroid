// Native C unit tests + real-SPIR-V rewrite tool for Mali-G925 fragment RelaxedPrecision (FP16) optimization:
//   1) vk_mali_fp16_frag_want() gate matrix (!BC && ASTC_LDR && shaderFloat16, env 0/1 overrides, setting_val)
//   2) spirv_mali_cleanup() + spirv_mali_relaxed_fp16_ex() safe color-chain decoration + UV exclusion
//   3) Exclusion of OpImageSampleDref*, depth images, FragDepth, FragCoord, and OpDPdx/OpDPdy derivative chains
//   4) Optional CLI mode: --rewrite <in.spv> <out.spv> for host spirv-val sweep on real game shaders
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/nvn/vulkan/mali_shader_opt.h"
#include "../runtime/nvn/vulkan/spirv_mali_fp16.h"

enum {
    DEC_BUILTIN = 11u,
    DEC_LOCATION = 30u,
    DEC_BINDING = 33u,
    DEC_DESCRIPTOR_SET = 34u,
};

typedef struct {
    uint32_t *w;
    size_t n;
    size_t cap;
} SpvBuf;

static void spv_push(SpvBuf *b, uint32_t v) {
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 256;
        b->w = (uint32_t *)realloc(b->w, b->cap * sizeof(uint32_t));
        assert(b->w != NULL);
    }
    b->w[b->n++] = v;
}

static void spv_insn2(SpvBuf *b, uint16_t op, uint32_t a) {
    spv_push(b, (2u << 16) | op);
    spv_push(b, a);
}

static void spv_insn3(SpvBuf *b, uint16_t op, uint32_t a, uint32_t c) {
    spv_push(b, (3u << 16) | op);
    spv_push(b, a);
    spv_push(b, c);
}

static void spv_insn4(SpvBuf *b, uint16_t op, uint32_t a, uint32_t c, uint32_t d) {
    spv_push(b, (4u << 16) | op);
    spv_push(b, a);
    spv_push(b, c);
    spv_push(b, d);
}

static void spv_insn5(SpvBuf *b, uint16_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e) {
    spv_push(b, (5u << 16) | op);
    spv_push(b, a);
    spv_push(b, c);
    spv_push(b, d);
    spv_push(b, e);
}

static void spv_insn7(SpvBuf *b, uint16_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g) {
    spv_push(b, (7u << 16) | op);
    spv_push(b, a);
    spv_push(b, c);
    spv_push(b, d);
    spv_push(b, e);
    spv_push(b, f);
    spv_push(b, g);
}

static bool has_relaxed_dec(const uint32_t *w, size_t n, uint32_t id) {
    for (size_t i = 5; i < n;) {
        uint32_t wc = w[i] >> 16;
        uint16_t op = (uint16_t)(w[i] & 0xFFFFu);
        if (!wc || i + wc > n) break;
        if (op == MALI_SPV_OP_DECORATE && wc >= 3 && w[i + 1] == id && w[i + 2] == 0u) return true;
        i += wc;
    }
    return false;
}

static uint32_t float_bits(float v) {
    uint32_t u = 0;
    memcpy(&u, &v, 4);
    return u;
}

static void spv_emit_frag_preamble(SpvBuf *b, uint32_t bound, const uint32_t *iface_vars, size_t n_iface) {
    spv_push(b, 0x07230203u);  // Magic
    spv_push(b, 0x00010000u);  // SPIR-V 1.0
    spv_push(b, 0u);
    spv_push(b, bound);
    spv_push(b, 0u);
    spv_insn2(b, 17u, 1u);  // OpCapability Shader
    // OpExtInstImport id=1 "GLSL.std.450" (4 words: "GLSL", ".std", ".450", "\0")
    spv_push(b, (6u << 16) | 11u);
    spv_push(b, 1u);
    spv_push(b, 0x4C534C47u);  // "GLSL"
    spv_push(b, 0x6474732Eu);  // ".std"
    spv_push(b, 0x3035342Eu);  // ".450"
    spv_push(b, 0u);
    spv_insn3(b, 14u, 0u, 1u);  // OpMemoryModel Logical GLSL450
    // OpEntryPoint Fragment (4), fn=2, "main" (0x6E69616D, 0), interfaces...
    spv_push(b, (uint32_t)((5u + n_iface) << 16) | MALI_SPV_OP_ENTRY_POINT);
    spv_push(b, 4u);
    spv_push(b, 2u);
    spv_push(b, 0x6E69616Du);
    spv_push(b, 0u);
    for (size_t i = 0; i < n_iface; i++) spv_push(b, iface_vars[i]);
    spv_insn3(b, 16u, 2u, 7u);  // OpExecutionMode main OriginUpperLeft
}

static void test_policy(void) {
    const char *why = NULL;
    // Desktop / Turnip (has BC): always blocked
    assert(!vk_mali_fp16_frag_want(true, true, true, "1", true, &why));
    assert(why != NULL);
    // Missing ASTC_LDR or shaderFloat16: blocked
    assert(!vk_mali_fp16_frag_want(false, false, true, "1", true, &why));
    assert(!vk_mali_fp16_frag_want(false, true, false, "1", true, &why));
    // Mali (!BC && ASTC_LDR && shaderFloat16): setting and env precedence
    assert(!vk_mali_fp16_frag_want(false, true, true, NULL, false, &why));
    assert(vk_mali_fp16_frag_want(false, true, true, NULL, true, &why));
    assert(vk_mali_fp16_frag_want(false, true, true, "1", false, &why));
    assert(!vk_mali_fp16_frag_want(false, true, true, "0", true, &why));
}

static void test_safe_color_and_uv_exclusion(void) {
    // IDs: 1=glsl, 2=main, 3=void, 4=fn_ty, 5=f32, 6=v2f32, 7=v4f32, 8=img2d, 9=samp_img,
    // 10=ptr_uc, 11=ptr_in_v2, 12=ptr_out_v4, 13=var_tex, 14=var_uv, 15=var_out,
    // 16=c0, 17=c1, 18=c05, 19=vc0, 20=vc1, 21=vc05,
    // 22=lbl, 23=loaded_tex, 24=uv_in, 25=uv_scaled, 26=samp, 27=mul_res, 28=add_res, 29=clamped
    SpvBuf b = {0};
    uint32_t iface[2] = {14u, 15u};
    spv_emit_frag_preamble(&b, 30u, iface, 2u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 13u, DEC_DESCRIPTOR_SET, 0u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 13u, DEC_BINDING, 0u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 14u, DEC_LOCATION, 0u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 15u, DEC_LOCATION, 0u);

    spv_insn2(&b, 19u, 3u);                          // OpTypeVoid
    spv_insn3(&b, 33u, 4u, 3u);                      // OpTypeFunction
    spv_insn3(&b, MALI_SPV_OP_TYPE_FLOAT, 5u, 32u);  // f32
    spv_insn4(&b, MALI_SPV_OP_TYPE_VECTOR, 6u, 5u, 2u);  // v2f32
    spv_insn4(&b, MALI_SPV_OP_TYPE_VECTOR, 7u, 5u, 4u);  // v4f32
    // OpTypeImage id=8 sampledType=5 dim=1(2D) depth=0 arrayed=0 ms=0 sampled=1 fmt=0(Unknown)
    spv_push(&b, (9u << 16) | MALI_SPV_OP_TYPE_IMAGE);
    spv_push(&b, 8u); spv_push(&b, 5u); spv_push(&b, 1u); spv_push(&b, 0u);
    spv_push(&b, 0u); spv_push(&b, 0u); spv_push(&b, 1u); spv_push(&b, 0u);
    spv_insn3(&b, MALI_SPV_OP_TYPE_SAMPLED_IMAGE, 9u, 8u);
    spv_insn4(&b, MALI_SPV_OP_TYPE_POINTER, 10u, 0u, 9u);   // UniformConstant
    spv_insn4(&b, MALI_SPV_OP_TYPE_POINTER, 11u, 1u, 6u);   // Input v2
    spv_insn4(&b, MALI_SPV_OP_TYPE_POINTER, 12u, 3u, 7u);   // Output v4
    spv_insn4(&b, MALI_SPV_OP_VARIABLE, 10u, 13u, 0u);
    spv_insn4(&b, MALI_SPV_OP_VARIABLE, 11u, 14u, 1u);
    spv_insn4(&b, MALI_SPV_OP_VARIABLE, 12u, 15u, 3u);

    spv_insn4(&b, MALI_SPV_OP_CONSTANT, 5u, 16u, float_bits(0.0f));
    spv_insn4(&b, MALI_SPV_OP_CONSTANT, 5u, 17u, float_bits(1.0f));
    spv_insn4(&b, MALI_SPV_OP_CONSTANT, 5u, 18u, float_bits(0.5f));
    spv_insn7(&b, MALI_SPV_OP_CONSTANT_COMPOSITE, 7u, 19u, 16u, 16u, 16u, 16u);
    spv_insn7(&b, MALI_SPV_OP_CONSTANT_COMPOSITE, 7u, 20u, 17u, 17u, 17u, 17u);
    spv_insn7(&b, MALI_SPV_OP_CONSTANT_COMPOSITE, 7u, 21u, 18u, 18u, 18u, 18u);

    spv_insn5(&b, 54u, 3u, 2u, 0u, 4u);  // OpFunction
    spv_insn2(&b, MALI_SPV_OP_LABEL, 22u);
    spv_insn4(&b, MALI_SPV_OP_LOAD, 9u, 23u, 13u);
    spv_insn4(&b, MALI_SPV_OP_LOAD, 6u, 24u, 14u);
    // UV calculation feeding texture coordinate must remain FP32!
    spv_insn5(&b, MALI_SPV_OP_FADD, 6u, 25u, 24u, 24u);
    spv_insn5(&b, 87u, 7u, 26u, 23u, 25u);  // OpImageSampleImplicitLod
    spv_insn5(&b, MALI_SPV_OP_FMUL, 7u, 27u, 26u, 21u);
    spv_insn5(&b, MALI_SPV_OP_FADD, 7u, 28u, 27u, 26u);
    spv_push(&b, (8u << 16) | MALI_SPV_OP_EXT_INST);
    spv_push(&b, 7u); spv_push(&b, 29u); spv_push(&b, 1u); spv_push(&b, 43u);  // FClamp
    spv_push(&b, 28u); spv_push(&b, 19u); spv_push(&b, 20u);
    spv_insn3(&b, MALI_SPV_OP_STORE, 15u, 29u);
    spv_insn2(&b, 253u, 0u);  // trim below to wc=1
    b.n--; b.w[b.n - 1] = (1u << 16) | MALI_SPV_OP_RETURN;
    spv_push(&b, (1u << 16) | 56u);  // OpFunctionEnd

    spirv_mali_cleanup(&b.w, &b.n);
    MaliSpvFp16Stats st = {0};
    bool ok = spirv_mali_relaxed_fp16_ex(&b.w, &b.n, &st);
    assert(ok);
    assert(st.relaxed_samples == 1u);
    assert(st.relaxed_float_alu == 3u);
    assert(st.decorated_ids >= 4u);
    assert(has_relaxed_dec(b.w, b.n, 26u));   // sampled color
    assert(has_relaxed_dec(b.w, b.n, 27u));   // FMul
    assert(has_relaxed_dec(b.w, b.n, 28u));   // FAdd
    assert(has_relaxed_dec(b.w, b.n, 29u));   // FClamp
    assert(!has_relaxed_dec(b.w, b.n, 24u));  // UV load excluded
    assert(!has_relaxed_dec(b.w, b.n, 25u));  // UV math excluded
    free(b.w);
}

static void test_unsafe_exclusions(void) {
    // Covers: Depth Dref sampler, FragDepth store, FragCoord forward taint, OpDPdx derivative taint.
    // IDs:
    // 1=glsl, 2=main, 3=void, 4=fn_ty, 5=f32, 6=v2, 7=v4, 8=depth_img, 9=depth_samp_img,
    // 10=ptr_uc_depth, 11=ptr_in_v4(FragCoord), 12=ptr_in_v2(uv), 13=ptr_out_v4, 14=ptr_out_f32(FragDepth),
    // 15=var_depth_tex, 16=var_fc, 17=var_uv, 18=var_col_out, 19=var_depth_out,
    // 20=c0, 21=c1, 22=c05, 23=vc0, 24=vc1,
    // 25=lbl, 26=dtex, 27=uv, 28=fc, 29=fc_add, 30=dref_cmp, 31=dref_res, 32=fd_val, 33=dpdx_res, 34=dpdx_add,
    // 35=col_vec, 36=clamped
    SpvBuf b = {0};
    uint32_t iface[4] = {16u, 17u, 18u, 19u};
    spv_emit_frag_preamble(&b, 37u, iface, 4u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 15u, DEC_DESCRIPTOR_SET, 0u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 15u, DEC_BINDING, 0u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 16u, DEC_BUILTIN, 15u);  // FragCoord
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 17u, DEC_LOCATION, 0u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 18u, DEC_LOCATION, 0u);
    spv_insn4(&b, MALI_SPV_OP_DECORATE, 19u, DEC_BUILTIN, 22u);  // FragDepth

    spv_insn2(&b, 19u, 3u);
    spv_insn3(&b, 33u, 4u, 3u);
    spv_insn3(&b, MALI_SPV_OP_TYPE_FLOAT, 5u, 32u);
    spv_insn4(&b, MALI_SPV_OP_TYPE_VECTOR, 6u, 5u, 2u);
    spv_insn4(&b, MALI_SPV_OP_TYPE_VECTOR, 7u, 5u, 4u);
    // depth=1 image
    spv_push(&b, (9u << 16) | MALI_SPV_OP_TYPE_IMAGE);
    spv_push(&b, 8u); spv_push(&b, 5u); spv_push(&b, 1u); spv_push(&b, 1u);
    spv_push(&b, 0u); spv_push(&b, 0u); spv_push(&b, 1u); spv_push(&b, 0u);
    spv_insn3(&b, MALI_SPV_OP_TYPE_SAMPLED_IMAGE, 9u, 8u);
    spv_insn4(&b, MALI_SPV_OP_TYPE_POINTER, 10u, 0u, 9u);
    spv_insn4(&b, MALI_SPV_OP_TYPE_POINTER, 11u, 1u, 7u);
    spv_insn4(&b, MALI_SPV_OP_TYPE_POINTER, 12u, 1u, 6u);
    spv_insn4(&b, MALI_SPV_OP_TYPE_POINTER, 13u, 3u, 7u);
    spv_insn4(&b, MALI_SPV_OP_TYPE_POINTER, 14u, 3u, 5u);
    spv_insn4(&b, MALI_SPV_OP_VARIABLE, 10u, 15u, 0u);
    spv_insn4(&b, MALI_SPV_OP_VARIABLE, 11u, 16u, 1u);
    spv_insn4(&b, MALI_SPV_OP_VARIABLE, 12u, 17u, 1u);
    spv_insn4(&b, MALI_SPV_OP_VARIABLE, 13u, 18u, 3u);
    spv_insn4(&b, MALI_SPV_OP_VARIABLE, 14u, 19u, 3u);

    spv_insn4(&b, MALI_SPV_OP_CONSTANT, 5u, 20u, float_bits(0.0f));
    spv_insn4(&b, MALI_SPV_OP_CONSTANT, 5u, 21u, float_bits(1.0f));
    spv_insn4(&b, MALI_SPV_OP_CONSTANT, 5u, 22u, float_bits(0.5f));
    spv_insn7(&b, MALI_SPV_OP_CONSTANT_COMPOSITE, 7u, 23u, 20u, 20u, 20u, 20u);
    spv_insn7(&b, MALI_SPV_OP_CONSTANT_COMPOSITE, 7u, 24u, 21u, 21u, 21u, 21u);

    spv_insn5(&b, 54u, 3u, 2u, 0u, 4u);
    spv_insn2(&b, MALI_SPV_OP_LABEL, 25u);
    spv_insn4(&b, MALI_SPV_OP_LOAD, 9u, 26u, 15u);
    spv_insn4(&b, MALI_SPV_OP_LOAD, 6u, 27u, 17u);
    spv_insn4(&b, MALI_SPV_OP_LOAD, 7u, 28u, 16u);
    // Forward taint from FragCoord
    spv_insn5(&b, MALI_SPV_OP_FADD, 7u, 29u, 28u, 24u);
    // Dref compare & sample (OpImageSampleDrefExplicitLod = 90)
    spv_insn5(&b, MALI_SPV_OP_FMUL, 5u, 30u, 22u, 21u);
    spv_insn7(&b, 90u, 5u, 31u, 26u, 27u, 30u, 2u);  // ExplicitLod
    spv_push(&b, 20u);  // Lod = 0.0 (patch wc 7->8)
    b.w[b.n - 8] = (8u << 16) | 90u;
    // FragDepth backward taint
    spv_insn5(&b, MALI_SPV_OP_FMUL, 5u, 32u, 31u, 22u);
    spv_insn3(&b, MALI_SPV_OP_STORE, 19u, 32u);
    // OpDPdx (207) forward + backward taint
    spv_insn4(&b, 207u, 6u, 33u, 27u);
    spv_insn5(&b, MALI_SPV_OP_FADD, 6u, 34u, 33u, 27u);
    // Assemble output from FragCoord-tainted 29 (still forward-tainted!)
    spv_push(&b, (7u << 16) | MALI_SPV_OP_COMPOSITE_CONSTRUCT);
    spv_push(&b, 7u); spv_push(&b, 35u);
    spv_push(&b, 31u); spv_push(&b, 31u); spv_push(&b, 20u); spv_push(&b, 21u);
    spv_push(&b, (8u << 16) | MALI_SPV_OP_EXT_INST);
    spv_push(&b, 7u); spv_push(&b, 36u); spv_push(&b, 1u); spv_push(&b, 43u);  // FClamp
    spv_push(&b, 29u); spv_push(&b, 23u); spv_push(&b, 24u);
    spv_insn3(&b, MALI_SPV_OP_STORE, 18u, 36u);
    spv_push(&b, (1u << 16) | MALI_SPV_OP_RETURN);
    spv_push(&b, (1u << 16) | 56u);

    spirv_mali_cleanup(&b.w, &b.n);
    MaliSpvFp16Stats st = {0};
    bool ok = spirv_mali_relaxed_fp16_ex(&b.w, &b.n, &st);
    assert(!ok || (!has_relaxed_dec(b.w, b.n, 29u) && !has_relaxed_dec(b.w, b.n, 30u) &&
                   !has_relaxed_dec(b.w, b.n, 31u) && !has_relaxed_dec(b.w, b.n, 32u) &&
                   !has_relaxed_dec(b.w, b.n, 33u) && !has_relaxed_dec(b.w, b.n, 34u) &&
                   !has_relaxed_dec(b.w, b.n, 35u)));
    assert(!has_relaxed_dec(b.w, b.n, 31u));
    assert(!has_relaxed_dec(b.w, b.n, 32u));
    assert(!has_relaxed_dec(b.w, b.n, 29u));
    assert(!has_relaxed_dec(b.w, b.n, 33u));
    assert(!has_relaxed_dec(b.w, b.n, 34u));
    free(b.w);
}

static int rewrite_cli(const char *in_path, const char *out_path) {
    FILE *fi = fopen(in_path, "rb");
    if (!fi) { perror(in_path); return 2; }
    if (fseek(fi, 0, SEEK_END) != 0) { fclose(fi); return 2; }
    long sz = ftell(fi);
    if (sz <= 20 || (sz & 3) != 0 || fseek(fi, 0, SEEK_SET) != 0) { fclose(fi); return 2; }
    size_t nw = (size_t)sz / 4;
    uint32_t *w = (uint32_t *)malloc((size_t)sz);
    if (!w || fread(w, 1, (size_t)sz, fi) != (size_t)sz) { fclose(fi); free(w); return 2; }
    fclose(fi);

    spirv_mali_cleanup(&w, &nw);
    MaliSpvFp16Stats st = {0};
    bool chg = spirv_mali_relaxed_fp16_ex(&w, &nw, &st);

    FILE *fo = fopen(out_path, "wb");
    if (!fo) { perror(out_path); free(w); return 2; }
    bool wok = fwrite(w, 4, nw, fo) == nw;
    fclose(fo);
    free(w);
    if (!wok) return 2;
    printf("rewrite: changed=%d words=%zu dec=%u alu=%u/%u samples=%u/%u\n",
           chg ? 1 : 0, nw, st.decorated_ids, st.relaxed_float_alu, st.total_float_alu,
           st.relaxed_samples, st.total_samples);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && strcmp(argv[1], "--rewrite") == 0)
        return rewrite_cli(argv[2], argv[3]);
    test_policy();
    test_safe_color_and_uv_exclusion();
    test_unsafe_exclusions();
    printf("test_mali_fp16_frag: PASS\n");
    return 0;
}
