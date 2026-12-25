// Conservative SPIR-V->SPIR-V fragment RelaxedPrecision (FP16) optimizer for Mali-G925:
// 1. spirv_mali_cleanup: intra-block scalar StorageClassFunction store-to-load forwarding,
//    dead same-block store removal, OpBitcast identity/round-trip folding, pure SSA DCE,
//    and dead StorageClassFunction OpVariable + orphan OpName/OpDecorate removal.
// 2. spirv_mali_relaxed_fp16_ex: conservative backward/forward RelaxedPrecision decoration pass
//    explicitly excluding OpImageSampleDref*, depth samplers, FragDepth, FragCoord, derivatives,
//    OpFDiv/OpFRem/OpFMod, and SFU transcendentals.
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    MALI_SPV_OP_NOP = 0,
    MALI_SPV_OP_NAME = 5,
    MALI_SPV_OP_MEMBER_NAME = 6,
    MALI_SPV_OP_LINE = 8,
    MALI_SPV_OP_EXTENSION = 10,
    MALI_SPV_OP_EXT_INST_IMPORT = 11,
    MALI_SPV_OP_EXT_INST = 12,
    MALI_SPV_OP_ENTRY_POINT = 15,
    MALI_SPV_OP_CAPABILITY = 17,
    MALI_SPV_OP_TYPE_VOID = 19,
    MALI_SPV_OP_TYPE_BOOL = 20,
    MALI_SPV_OP_TYPE_INT = 21,
    MALI_SPV_OP_TYPE_FLOAT = 22,
    MALI_SPV_OP_TYPE_VECTOR = 23,
    MALI_SPV_OP_TYPE_MATRIX = 24,
    MALI_SPV_OP_TYPE_IMAGE = 25,
    MALI_SPV_OP_TYPE_SAMPLER = 26,
    MALI_SPV_OP_TYPE_SAMPLED_IMAGE = 27,
    MALI_SPV_OP_TYPE_ARRAY = 28,
    MALI_SPV_OP_TYPE_RUNTIME_ARRAY = 29,
    MALI_SPV_OP_TYPE_STRUCT = 30,
    MALI_SPV_OP_TYPE_POINTER = 32,
    MALI_SPV_OP_TYPE_FUNCTION = 33,
    MALI_SPV_OP_CONSTANT_TRUE = 41,
    MALI_SPV_OP_CONSTANT_FALSE = 42,
    MALI_SPV_OP_CONSTANT = 43,
    MALI_SPV_OP_CONSTANT_COMPOSITE = 44,
    MALI_SPV_OP_CONSTANT_NULL = 46,
    MALI_SPV_OP_SPEC_CONSTANT_TRUE = 48,
    MALI_SPV_OP_SPEC_CONSTANT_FALSE = 49,
    MALI_SPV_OP_SPEC_CONSTANT = 50,
    MALI_SPV_OP_SPEC_CONSTANT_COMPOSITE = 51,
    MALI_SPV_OP_SPEC_CONSTANT_OP = 52,
    MALI_SPV_OP_UNDEF = 1,
    MALI_SPV_OP_FUNCTION = 54,
    MALI_SPV_OP_FUNCTION_PARAM = 55,
    MALI_SPV_OP_FUNCTION_END = 56,
    MALI_SPV_OP_FUNCTION_CALL = 57,
    MALI_SPV_OP_VARIABLE = 59,
    MALI_SPV_OP_IMAGE_TEXEL_POINTER = 102,
    MALI_SPV_OP_LOAD = 61,
    MALI_SPV_OP_STORE = 62,
    MALI_SPV_OP_COPY_MEMORY = 63,
    MALI_SPV_OP_ACCESS_CHAIN = 65,
    MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN = 66,
    MALI_SPV_OP_PTR_ACCESS_CHAIN = 67,
    MALI_SPV_OP_ARRAY_LENGTH = 68,
    MALI_SPV_OP_DECORATE = 71,
    MALI_SPV_OP_MEMBER_DECORATE = 72,
    MALI_SPV_OP_DECORATION_GROUP = 73,
    MALI_SPV_OP_GROUP_DECORATE = 74,
    MALI_SPV_OP_GROUP_MEMBER_DECORATE = 75,
    MALI_SPV_OP_VECTOR_EXTRACT_DYNAMIC = 77,
    MALI_SPV_OP_VECTOR_INSERT_DYNAMIC = 78,
    MALI_SPV_OP_VECTOR_SHUFFLE = 79,
    MALI_SPV_OP_COMPOSITE_CONSTRUCT = 80,
    MALI_SPV_OP_COMPOSITE_EXTRACT = 81,
    MALI_SPV_OP_COMPOSITE_INSERT = 82,
    MALI_SPV_OP_COPY_OBJECT = 83,
    MALI_SPV_OP_TRANSPOSE = 84,
    MALI_SPV_OP_SAMPLED_IMAGE = 86,
    MALI_SPV_OP_IMAGE = 100,
    MALI_SPV_OP_IMAGE_WRITE = 99,
    MALI_SPV_OP_IMAGE_QUERY_FORMAT = 101,
    MALI_SPV_OP_IMAGE_QUERY_SIZE_LOD = 103,
    MALI_SPV_OP_IMAGE_QUERY_SIZE = 104,
    MALI_SPV_OP_IMAGE_QUERY_LOD = 105,
    MALI_SPV_OP_IMAGE_QUERY_LEVELS = 106,
    MALI_SPV_OP_IMAGE_QUERY_SAMPLES = 107,
    MALI_SPV_OP_CONVERT_F_TO_U = 109,
    MALI_SPV_OP_CONVERT_F_TO_S = 110,
    MALI_SPV_OP_CONVERT_S_TO_F = 111,
    MALI_SPV_OP_CONVERT_U_TO_F = 112,
    MALI_SPV_OP_BITCAST = 124,
    MALI_SPV_OP_FNEGATE = 127,
    MALI_SPV_OP_FADD = 129,
    MALI_SPV_OP_FSUB = 131,
    MALI_SPV_OP_FMUL = 133,
    MALI_SPV_OP_FDIV = 136,
    MALI_SPV_OP_FREM = 138,
    MALI_SPV_OP_FMOD = 140,
    MALI_SPV_OP_DOT = 148,
    MALI_SPV_OP_PHI = 245,
    MALI_SPV_OP_LOOP_MERGE = 246,
    MALI_SPV_OP_SELECTION_MERGE = 247,
    MALI_SPV_OP_LABEL = 248,
    MALI_SPV_OP_BRANCH = 249,
    MALI_SPV_OP_BRANCH_CONDITIONAL = 250,
    MALI_SPV_OP_SWITCH = 251,
    MALI_SPV_OP_KILL = 252,
    MALI_SPV_OP_RETURN = 253,
    MALI_SPV_OP_RETURN_VALUE = 254,
    MALI_SPV_OP_UNREACHABLE = 255,
    MALI_SPV_OP_LIFETIME_START = 256,
    MALI_SPV_OP_LIFETIME_STOP = 257,
    MALI_SPV_OP_CONTROL_BARRIER = 224,
    MALI_SPV_OP_MEMORY_BARRIER = 225,
    MALI_SPV_OP_NO_LINE = 317,
    MALI_SPV_OP_DECORATE_ID = 332,
    MALI_SPV_OP_TERMINATE_INVOCATION = 4416,
    MALI_SPV_OP_DECORATE_STRING = 5632,
    MALI_SPV_OP_MEMBER_DECORATE_STRING = 5633,
    MALI_SPV_OP_CAP_DEMOTE = 5379,
    MALI_SPV_OP_DEMOTE_TO_HELPER = 5380,
};

typedef struct {
    uint32_t total_samples;
    uint32_t relaxed_samples;
    uint32_t total_float_alu;
    uint32_t relaxed_float_alu;
    uint32_t relaxed_outputs;
    uint32_t decorated_ids;
} MaliSpvFp16Stats;

typedef struct {
    uint32_t offset;
    uint32_t wc;
    uint16_t op;
    uint8_t dead;
} MaliSpvInsn;

static inline bool mali_spv_validate_stream(const uint32_t *w, size_t nw, size_t *out_ninsns) {
    if (!w || nw < 5 || w[0] != 0x07230203u || w[3] == 0) return false;
    size_t n = 0;
    for (size_t pos = 5; pos < nw;) {
        uint32_t wc = w[pos] >> 16;
        if (!wc || pos + wc > nw) return false;
        n++;
        pos += wc;
    }
    if (out_ninsns) *out_ninsns = n;
    return true;
}

static inline bool mali_spv_op_has_result(uint16_t op, bool *has_res_ty) {
    bool rt = true;
    switch (op) {
    case MALI_SPV_OP_UNDEF:
    case MALI_SPV_OP_EXT_INST:
    case MALI_SPV_OP_FUNCTION:
    case MALI_SPV_OP_FUNCTION_PARAM:
    case MALI_SPV_OP_FUNCTION_CALL:
    case MALI_SPV_OP_VARIABLE:
    case MALI_SPV_OP_LOAD:
    case MALI_SPV_OP_ACCESS_CHAIN:
    case MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN:
    case MALI_SPV_OP_PTR_ACCESS_CHAIN:
    case MALI_SPV_OP_ARRAY_LENGTH:
    case MALI_SPV_OP_VECTOR_EXTRACT_DYNAMIC:
    case MALI_SPV_OP_VECTOR_INSERT_DYNAMIC:
    case MALI_SPV_OP_VECTOR_SHUFFLE:
    case MALI_SPV_OP_COMPOSITE_CONSTRUCT:
    case MALI_SPV_OP_COMPOSITE_EXTRACT:
    case MALI_SPV_OP_COMPOSITE_INSERT:
    case MALI_SPV_OP_COPY_OBJECT:
    case MALI_SPV_OP_TRANSPOSE:
    case MALI_SPV_OP_SAMPLED_IMAGE:
    case MALI_SPV_OP_IMAGE:
    case MALI_SPV_OP_IMAGE_TEXEL_POINTER:
    case MALI_SPV_OP_IMAGE_QUERY_FORMAT:
    case MALI_SPV_OP_IMAGE_QUERY_SIZE_LOD:
    case MALI_SPV_OP_IMAGE_QUERY_SIZE:
    case MALI_SPV_OP_IMAGE_QUERY_LOD:
    case MALI_SPV_OP_IMAGE_QUERY_LEVELS:
    case MALI_SPV_OP_IMAGE_QUERY_SAMPLES:
    case MALI_SPV_OP_PHI:
        break;
    case MALI_SPV_OP_LABEL:
        rt = false;
        break;
    default:
        if ((op >= 87 && op <= 98) || (op >= 109 && op <= 215) || (op >= 227 && op <= 240) ||
            (op >= 305 && op <= 316) || (op >= 333 && op <= 360) || (op >= 19 && op <= 33) ||
            (op >= 41 && op <= 52) || op == 11) {
            if (op == 11 || (op >= 19 && op <= 33)) rt = false;
            break;
        }
        return false;
    }
    if (has_res_ty) *has_res_ty = rt;
    return true;
}

static inline uint32_t mali_spv_result_id(const uint32_t *w, uint32_t wc, uint16_t op, uint32_t *out_res_ty) {
    bool has_rt = false;
    if (!mali_spv_op_has_result(op, &has_rt)) return 0;
    if (has_rt) {
        if (wc < 3) return 0;
        if (out_res_ty) *out_res_ty = w[1];
        return w[2];
    }
    if (wc < 2) return 0;
    if (out_res_ty) *out_res_ty = 0;
    return w[1];
}

// Visit every <id> operand word (excluding result_type / result_id) of a function-body instruction.
// Returns false if the opcode's operand layout is unrecognized so callers fail safe.
typedef void (*MaliSpvIdVisitor)(uint32_t *slot, uint32_t idx_in_insn, void *user);

static inline bool mali_spv_visit_fn_operands(uint32_t *w, uint32_t wc, const uint8_t *int_words, uint32_t bound,
                                              MaliSpvIdVisitor fn, void *user) {
    uint16_t op = (uint16_t)(w[0] & 0xFFFFu);
    switch (op) {
    case MALI_SPV_OP_NOP:
    case MALI_SPV_OP_LINE:
    case MALI_SPV_OP_NO_LINE:
    case MALI_SPV_OP_LABEL:
    case MALI_SPV_OP_FUNCTION_PARAM:
    case MALI_SPV_OP_FUNCTION_END:
    case MALI_SPV_OP_KILL:
    case MALI_SPV_OP_RETURN:
    case MALI_SPV_OP_UNREACHABLE:
    case MALI_SPV_OP_TERMINATE_INVOCATION:
    case MALI_SPV_OP_DEMOTE_TO_HELPER:
    case MALI_SPV_OP_UNDEF:
        return true;
    case MALI_SPV_OP_FUNCTION:
        if (wc < 5) return false;
        fn(&w[4], 4, user);
        return true;
    case MALI_SPV_OP_VARIABLE:
        if (wc < 4) return false;
        if (wc >= 5) fn(&w[4], 4, user);
        return true;
    case MALI_SPV_OP_LOAD:
        if (wc < 4) return false;
        fn(&w[3], 3, user);
        return true;
    case MALI_SPV_OP_STORE:
        if (wc < 3) return false;
        fn(&w[1], 1, user);
        fn(&w[2], 2, user);
        return true;
    case MALI_SPV_OP_COPY_MEMORY:
        if (wc < 3) return false;
        fn(&w[1], 1, user);
        fn(&w[2], 2, user);
        return true;
    case MALI_SPV_OP_ARRAY_LENGTH:
        if (wc < 5) return false;
        fn(&w[3], 3, user);
        return true;
    case MALI_SPV_OP_VECTOR_SHUFFLE:
        if (wc < 5) return false;
        fn(&w[3], 3, user);
        fn(&w[4], 4, user);
        return true;
    case MALI_SPV_OP_COMPOSITE_EXTRACT:
        if (wc < 4) return false;
        fn(&w[3], 3, user);
        return true;
    case MALI_SPV_OP_COMPOSITE_INSERT:
        if (wc < 5) return false;
        fn(&w[3], 3, user);
        fn(&w[4], 4, user);
        return true;
    case MALI_SPV_OP_EXT_INST:
        if (wc < 5) return false;
        fn(&w[3], 3, user);
        for (uint32_t k = 5; k < wc; k++) fn(&w[k], k, user);
        return true;
    case MALI_SPV_OP_LOOP_MERGE:
        if (wc < 4) return false;
        fn(&w[1], 1, user);
        fn(&w[2], 2, user);
        return true;
    case MALI_SPV_OP_SELECTION_MERGE:
        if (wc < 3) return false;
        fn(&w[1], 1, user);
        return true;
    case MALI_SPV_OP_BRANCH:
    case MALI_SPV_OP_RETURN_VALUE:
        if (wc < 2) return false;
        fn(&w[1], 1, user);
        return true;
    case MALI_SPV_OP_BRANCH_CONDITIONAL:
        if (wc < 4) return false;
        for (uint32_t k = 1; k <= 3; k++) fn(&w[k], k, user);
        return true;
    case MALI_SPV_OP_SWITCH: {
        if (wc < 3 || !int_words || w[1] >= bound) return false;
        fn(&w[1], 1, user);
        fn(&w[2], 2, user);
        uint32_t lw = int_words[w[1]] ? int_words[w[1]] : 1u;
        for (uint32_t k = 3; k + lw < wc; k += lw + 1u) fn(&w[k + lw], k + lw, user);
        return true;
    }
    case MALI_SPV_OP_LIFETIME_START:
    case MALI_SPV_OP_LIFETIME_STOP:
        if (wc < 2) return false;
        fn(&w[1], 1, user);
        return true;
    case MALI_SPV_OP_CONTROL_BARRIER:
    case MALI_SPV_OP_MEMORY_BARRIER:
        for (uint32_t k = 1; k < wc; k++) fn(&w[k], k, user);
        return true;
    case MALI_SPV_OP_IMAGE_WRITE:
        if (wc < 4) return false;
        fn(&w[1], 1, user);
        fn(&w[2], 2, user);
        fn(&w[3], 3, user);
        for (uint32_t k = 5; k < wc; k++) fn(&w[k], k, user);
        return true;
    case 87: case 88: case 91: case 92: case 95: case 98:
    case 305: case 306: case 309: case 310: case 313: case 316:
        if (wc < 5) return false;
        fn(&w[3], 3, user);
        fn(&w[4], 4, user);
        for (uint32_t k = 6; k < wc; k++) fn(&w[k], k, user);
        return true;
    case 89: case 90: case 93: case 94: case 96: case 97:
    case 307: case 308: case 311: case 312: case 314: case 315:
        if (wc < 6) return false;
        fn(&w[3], 3, user);
        fn(&w[4], 4, user);
        fn(&w[5], 5, user);
        for (uint32_t k = 7; k < wc; k++) fn(&w[k], k, user);
        return true;
    case MALI_SPV_OP_FUNCTION_CALL:
    case MALI_SPV_OP_ACCESS_CHAIN:
    case MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN:
    case MALI_SPV_OP_PTR_ACCESS_CHAIN:
    case MALI_SPV_OP_VECTOR_EXTRACT_DYNAMIC:
    case MALI_SPV_OP_VECTOR_INSERT_DYNAMIC:
    case MALI_SPV_OP_COMPOSITE_CONSTRUCT:
    case MALI_SPV_OP_COPY_OBJECT:
    case MALI_SPV_OP_TRANSPOSE:
    case MALI_SPV_OP_SAMPLED_IMAGE:
    case MALI_SPV_OP_IMAGE:
    case MALI_SPV_OP_IMAGE_TEXEL_POINTER:
    case MALI_SPV_OP_IMAGE_QUERY_FORMAT:
    case MALI_SPV_OP_IMAGE_QUERY_SIZE_LOD:
    case MALI_SPV_OP_IMAGE_QUERY_SIZE:
    case MALI_SPV_OP_IMAGE_QUERY_LOD:
    case MALI_SPV_OP_IMAGE_QUERY_LEVELS:
    case MALI_SPV_OP_IMAGE_QUERY_SAMPLES:
    case MALI_SPV_OP_PHI:
        for (uint32_t k = 3; k < wc; k++) fn(&w[k], k, user);
        return true;
    default:
        if ((op >= 109 && op <= 215) || (op >= 227 && op <= 240) || (op >= 333 && op <= 348) ||
            op == 357 || op == 358) {
            for (uint32_t k = 3; k < wc; k++) fn(&w[k], k, user);
            return true;
        }
        if (op >= 349 && op <= 356) {  // GroupNonUniform arithmetic ops: w[4] is GroupOperation literal
            if (wc < 5) return false;
            fn(&w[3], 3, user);
            for (uint32_t k = 5; k < wc; k++) fn(&w[k], k, user);
            return true;
        }
        return false;
    }
}

typedef struct {
    const uint32_t *alias_id;
    uint32_t bound;
} MaliSpvAliasCtx;

static inline uint32_t mali_spv_resolve(const uint32_t *alias_id, uint32_t bound, uint32_t id) {
    for (int step = 0; step < 64 && id < bound && alias_id[id]; step++) id = alias_id[id];
    return id;
}

static inline void mali_spv_remap_cb(uint32_t *slot, uint32_t idx_in_insn, void *user) {
    (void)idx_in_insn;
    MaliSpvAliasCtx *ctx = (MaliSpvAliasCtx *)user;
    *slot = mali_spv_resolve(ctx->alias_id, ctx->bound, *slot);
}

typedef struct {
    uint8_t *pinned;
    uint32_t bound;
} MaliSpvPinCtx;

static inline void mali_spv_pin_var_cb(uint32_t *slot, uint32_t idx_in_insn, void *user) {
    (void)idx_in_insn;
    MaliSpvPinCtx *ctx = (MaliSpvPinCtx *)user;
    if (*slot && *slot < ctx->bound) ctx->pinned[*slot] = 1;
}

typedef struct {
    uint32_t *use_count;
    uint32_t *var_read_count;
    uint32_t *var_store_count;
    const uint8_t *var_scalar_clean;
    uint32_t bound;
    uint16_t cur_op;
} MaliSpvUseCtx;

static inline void mali_spv_use_cb(uint32_t *slot, uint32_t idx_in_insn, void *user) {
    MaliSpvUseCtx *ctx = (MaliSpvUseCtx *)user;
    uint32_t id = *slot;
    if (!id || id >= ctx->bound) return;
    if (ctx->cur_op == MALI_SPV_OP_STORE && idx_in_insn == 1 && ctx->var_scalar_clean[id]) {
        ctx->var_store_count[id]++;
        return;
    }
    if (ctx->cur_op == MALI_SPV_OP_LOAD && idx_in_insn == 3 && ctx->var_scalar_clean[id]) {
        ctx->var_read_count[id]++;
    }
    ctx->use_count[id]++;
}

static inline bool mali_spv_is_pure_dce_op(uint16_t op, const uint32_t *w, uint32_t wc, uint32_t glsl_ext_id,
                                           const uint8_t *id_safe_load_sc) {
    switch (op) {
    case MALI_SPV_OP_LOAD:
        if (wc < 4) return false;
        if (wc >= 5 && (w[4] & 1u)) return false;  // Volatile
        return id_safe_load_sc[w[3]] != 0;
    case MALI_SPV_OP_EXT_INST:
        return glsl_ext_id && wc >= 5 && w[3] == glsl_ext_id;
    case MALI_SPV_OP_ACCESS_CHAIN:
    case MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN:
    case MALI_SPV_OP_VECTOR_EXTRACT_DYNAMIC:
    case MALI_SPV_OP_VECTOR_INSERT_DYNAMIC:
    case MALI_SPV_OP_VECTOR_SHUFFLE:
    case MALI_SPV_OP_COMPOSITE_CONSTRUCT:
    case MALI_SPV_OP_COMPOSITE_EXTRACT:
    case MALI_SPV_OP_COMPOSITE_INSERT:
    case MALI_SPV_OP_COPY_OBJECT:
    case MALI_SPV_OP_TRANSPOSE:
    case MALI_SPV_OP_BITCAST:
    case MALI_SPV_OP_PHI:
        return true;
    default:
        return (op >= 109 && op <= 205 && op != 148 && op != 150) || (op >= 148 && op <= 150) ? true : false;
    }
}

typedef struct {
    uint8_t *cand_vec;
    uint32_t *ac_base;
    uint32_t bound;
    uint16_t cur_op;
    bool cur_volatile;
    uint32_t cur_res;
    uint32_t cur_ptr;
} MaliSpvVecCheckCtx;

static inline void mali_spv_vec_check_cb(uint32_t *slot, uint32_t idx_in_insn, void *user) {
    MaliSpvVecCheckCtx *ctx = (MaliSpvVecCheckCtx *)user;
    uint32_t id = *slot;
    if (!id || id >= ctx->bound) return;
    if (ctx->cur_op == MALI_SPV_OP_STORE && idx_in_insn == 1 && !ctx->cur_volatile && ctx->cand_vec[id]) return;
    if ((ctx->cur_op == MALI_SPV_OP_ACCESS_CHAIN || ctx->cur_op == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN) &&
        idx_in_insn == 3 && ctx->cur_res < ctx->bound && ctx->ac_base[ctx->cur_res] == id) return;
    if (ctx->cur_op == MALI_SPV_OP_LOAD && idx_in_insn == 3 && !ctx->cur_volatile && ctx->ac_base[id]) return;
    if (ctx->cand_vec[id]) ctx->cand_vec[id] = 0;
    if (ctx->ac_base[id] && ctx->ac_base[id] < ctx->bound) ctx->cand_vec[ctx->ac_base[id]] = 0;
}

// Promote intra-block whole-vector temp stores (`vec4 t = texture(...); rX = t[c];`) to OpCompositeExtract
// so spirv_mali_cleanup removes the temporary vec4 variable and links texture results directly to ALU ops.
static inline bool spirv_mali_promote_vec_temps(uint32_t **io_words, size_t *io_nwords) {
    if (!io_words || !*io_words || !io_nwords) return false;
    uint32_t *w = *io_words;
    size_t nw = *io_nwords, ninsns = 0;
    if (!mali_spv_validate_stream(w, nw, &ninsns) || ninsns == 0) return false;
    uint32_t bound = w[3];

    MaliSpvInsn *insns = (MaliSpvInsn *)calloc(ninsns, sizeof *insns);
    uint8_t *ty_scalar = (uint8_t *)calloc(bound, 1);
    uint32_t *vec_elem = (uint32_t *)calloc(bound, sizeof *vec_elem);
    uint8_t *vec_len = (uint8_t *)calloc(bound, 1);
    uint32_t *ptr_pointee = (uint32_t *)calloc(bound, sizeof *ptr_pointee);
    uint8_t *ptr_is_fn = (uint8_t *)calloc(bound, 1);
    uint8_t *u32_ty = (uint8_t *)calloc(bound, 1);
    uint8_t *u32_ok = (uint8_t *)calloc(bound, 1);
    uint32_t *u32_val = (uint32_t *)calloc(bound, sizeof *u32_val);
    uint8_t *int_ty_words = (uint8_t *)calloc(bound, 1);
    uint8_t *int_val_words = (uint8_t *)calloc(bound, 1);
    uint32_t *val_type = (uint32_t *)calloc(bound, sizeof *val_type);
    uint8_t *id_has_dec = (uint8_t *)calloc(bound, 1);
    uint8_t *cand_vec = (uint8_t *)calloc(bound, 1);
    uint32_t *ac_base = (uint32_t *)calloc(bound, sizeof *ac_base);
    uint32_t *ac_idx = (uint32_t *)calloc(bound, sizeof *ac_idx);
    uint32_t *cur_vec_val = (uint32_t *)calloc(bound, sizeof *cur_vec_val);
    uint32_t *dirty_vecs = (uint32_t *)malloc(bound * sizeof *dirty_vecs);
    uint8_t *in_dirty = (uint8_t *)calloc(bound, 1);
    uint32_t *rw_vec = (uint32_t *)calloc(ninsns, sizeof *rw_vec);
    uint32_t *rw_comp = (uint32_t *)calloc(ninsns, sizeof *rw_comp);
    if (!insns || !ty_scalar || !vec_elem || !vec_len || !ptr_pointee || !ptr_is_fn || !u32_ty ||
        !u32_ok || !u32_val || !int_ty_words || !int_val_words || !val_type || !id_has_dec ||
        !cand_vec || !ac_base || !ac_idx || !cur_vec_val || !dirty_vecs || !in_dirty || !rw_vec || !rw_comp) {
        free(insns); free(ty_scalar); free(vec_elem); free(vec_len); free(ptr_pointee); free(ptr_is_fn);
        free(u32_ty); free(u32_ok); free(u32_val); free(int_ty_words); free(int_val_words);
        free(val_type); free(id_has_dec); free(cand_vec); free(ac_base); free(ac_idx);
        free(cur_vec_val); free(dirty_vecs); free(in_dirty); free(rw_vec); free(rw_comp);
        return false;
    }

    size_t pos = 5, idx = 0;
    for (; pos < nw; idx++) {
        uint32_t wc = w[pos] >> 16;
        uint16_t op = (uint16_t)(w[pos] & 0xFFFFu);
        insns[idx].offset = (uint32_t)pos;
        insns[idx].wc = wc;
        insns[idx].op = op;
        if (op == MALI_SPV_OP_TYPE_BOOL && wc >= 2 && w[pos + 1] < bound) ty_scalar[w[pos + 1]] = 1;
        else if (op == MALI_SPV_OP_TYPE_INT && wc >= 4 && w[pos + 1] < bound) {
            ty_scalar[w[pos + 1]] = 1;
            int_ty_words[w[pos + 1]] = w[pos + 2] > 32 ? 2u : 1u;
            if (w[pos + 2] == 32u) u32_ty[w[pos + 1]] = 1;
        } else if (op == MALI_SPV_OP_TYPE_FLOAT && wc >= 3 && w[pos + 1] < bound) ty_scalar[w[pos + 1]] = 1;
        else if (op == MALI_SPV_OP_TYPE_VECTOR && wc >= 4 && w[pos + 1] < bound && w[pos + 2] < bound) {
            if (ty_scalar[w[pos + 2]] && w[pos + 3] >= 2u && w[pos + 3] <= 4u) {
                vec_elem[w[pos + 1]] = w[pos + 2];
                vec_len[w[pos + 1]] = (uint8_t)w[pos + 3];
            }
        } else if (op == MALI_SPV_OP_TYPE_POINTER && wc >= 4 && w[pos + 1] < bound) {
            ptr_pointee[w[pos + 1]] = w[pos + 3];
            if (w[pos + 2] == 7u) ptr_is_fn[w[pos + 1]] = 1;
        } else if (op == MALI_SPV_OP_CONSTANT && wc == 4 && w[pos + 1] < bound && w[pos + 2] < bound && u32_ty[w[pos + 1]]) {
            u32_ok[w[pos + 2]] = 1;
            u32_val[w[pos + 2]] = w[pos + 3];
        } else if (op == MALI_SPV_OP_DECORATE || op == MALI_SPV_OP_DECORATE_ID || op == MALI_SPV_OP_DECORATE_STRING) {
            if (wc >= 2 && w[pos + 1] < bound) id_has_dec[w[pos + 1]] = 1;
        } else if (op == MALI_SPV_OP_GROUP_DECORATE) {
            for (uint32_t k = 2; k < wc; k++) if (w[pos + k] < bound) id_has_dec[w[pos + k]] = 1;
        }
        uint32_t rty = 0, rid = mali_spv_result_id(w + pos, wc, op, &rty);
        if (rid && rid < bound) {
            val_type[rid] = rty;
            if (rty < bound && int_ty_words[rty]) int_val_words[rid] = int_ty_words[rty];
        }
        pos += wc;
    }

    bool in_fn = false, ok = true;
    for (size_t i = 0; i < ninsns; i++) {
        uint16_t op = insns[i].op;
        uint32_t wc = insns[i].wc;
        uint32_t *iw = w + insns[i].offset;
        if (op == MALI_SPV_OP_FUNCTION) { in_fn = true; continue; }
        if (op == MALI_SPV_OP_FUNCTION_END) { in_fn = false; continue; }
        if (!in_fn) continue;
        if (op == MALI_SPV_OP_VARIABLE && wc == 4 && iw[3] == 7u && iw[1] < bound && iw[2] < bound && ptr_is_fn[iw[1]]) {
            uint32_t vty = ptr_pointee[iw[1]];
            if (vty < bound && vec_len[vty]) cand_vec[iw[2]] = 1;
        } else if ((op == MALI_SPV_OP_ACCESS_CHAIN || op == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN) && wc == 5) {
            uint32_t ty = iw[1], res = iw[2], base = iw[3], cidx = iw[4];
            if (ty < bound && res < bound && base < bound && cidx < bound &&
                ptr_is_fn[ty] && cand_vec[base] && u32_ok[cidx] && !id_has_dec[res]) {
                uint32_t vty = ptr_pointee[val_type[base]];
                if (vty < bound && u32_val[cidx] < vec_len[vty] && ptr_pointee[ty] == vec_elem[vty]) {
                    ac_base[res] = base;
                    ac_idx[res] = u32_val[cidx];
                }
            }
        }
    }

    MaliSpvVecCheckCtx vctx = {.cand_vec = cand_vec, .ac_base = ac_base, .bound = bound};
    in_fn = false;
    for (size_t i = 0; i < ninsns; i++) {
        uint16_t op = insns[i].op;
        uint32_t wc = insns[i].wc;
        uint32_t *iw = w + insns[i].offset;
        if (op == MALI_SPV_OP_FUNCTION) { in_fn = true; continue; }
        if (op == MALI_SPV_OP_FUNCTION_END) { in_fn = false; continue; }
        if (!in_fn || op == MALI_SPV_OP_VARIABLE) continue;
        vctx.cur_op = op;
        vctx.cur_res = mali_spv_result_id(iw, wc, op, NULL);
        vctx.cur_volatile = (op == MALI_SPV_OP_LOAD && wc >= 5 && (iw[4] & 1u)) ||
                            (op == MALI_SPV_OP_STORE && wc >= 4 && (iw[3] & 1u));
        if (op == MALI_SPV_OP_STORE && wc >= 3 && iw[1] < bound && cand_vec[iw[1]]) {
            uint32_t vty = ptr_pointee[val_type[iw[1]]];
            if (iw[2] >= bound || val_type[iw[2]] != vty || vctx.cur_volatile) cand_vec[iw[1]] = 0;
        } else if (op == MALI_SPV_OP_LOAD && wc >= 4 && iw[3] < bound && ac_base[iw[3]] && iw[2] < bound && id_has_dec[iw[2]]) {
            if (ac_base[iw[3]] < bound) cand_vec[ac_base[iw[3]]] = 0;
        }
        if (!mali_spv_visit_fn_operands(iw, wc, int_val_words, bound, mali_spv_vec_check_cb, &vctx)) {
            ok = false;
            break;
        }
    }

    size_t rw_count = 0;
    if (ok) {
        in_fn = false;
        size_t ndirty = 0;
        for (size_t i = 0; i < ninsns; i++) {
            uint16_t op = insns[i].op;
            uint32_t wc = insns[i].wc;
            uint32_t *iw = w + insns[i].offset;
            if (op == MALI_SPV_OP_FUNCTION) {
                in_fn = true;
                ndirty = 0;
                continue;
            }
            if (!in_fn) continue;
            if (op == MALI_SPV_OP_LABEL || op == MALI_SPV_OP_FUNCTION_CALL || op == MALI_SPV_OP_FUNCTION_END) {
                for (size_t d = 0; d < ndirty; d++) {
                    uint32_t vid = dirty_vecs[d];
                    cur_vec_val[vid] = 0;
                    in_dirty[vid] = 0;
                }
                ndirty = 0;
                if (op == MALI_SPV_OP_FUNCTION_END) in_fn = false;
                continue;
            }
            if (op == MALI_SPV_OP_STORE && wc >= 3 && iw[1] < bound && cand_vec[iw[1]]) {
                uint32_t v = iw[1];
                if (!in_dirty[v]) { in_dirty[v] = 1; dirty_vecs[ndirty++] = v; }
                cur_vec_val[v] = iw[2];
            } else if (op == MALI_SPV_OP_LOAD && wc >= 4 && iw[3] < bound) {
                uint32_t base = ac_base[iw[3]];
                if (base && base < bound && cand_vec[base] && cur_vec_val[base]) {
                    rw_vec[i] = cur_vec_val[base];
                    rw_comp[i] = ac_idx[iw[3]];
                    rw_count++;
                }
            }
        }
    }

    bool changed = false;
    if (ok && rw_count > 0) {
        uint32_t *nw_buf = (uint32_t *)malloc((nw + rw_count) * sizeof(uint32_t));
        if (nw_buf) {
            memcpy(nw_buf, w, 5 * sizeof(uint32_t));
            size_t o = 5;
            for (size_t i = 0; i < ninsns; i++) {
                uint32_t *iw = w + insns[i].offset;
                if (rw_vec[i]) {
                    nw_buf[o++] = (5u << 16) | MALI_SPV_OP_COMPOSITE_EXTRACT;
                    nw_buf[o++] = iw[1];
                    nw_buf[o++] = iw[2];
                    nw_buf[o++] = rw_vec[i];
                    nw_buf[o++] = rw_comp[i];
                } else {
                    memcpy(nw_buf + o, iw, insns[i].wc * sizeof(uint32_t));
                    o += insns[i].wc;
                }
            }
            free(w);
            *io_words = nw_buf;
            *io_nwords = o;
            changed = true;
        }
    }

    free(insns); free(ty_scalar); free(vec_elem); free(vec_len); free(ptr_pointee); free(ptr_is_fn);
    free(u32_ty); free(u32_ok); free(u32_val); free(int_ty_words); free(int_val_words);
    free(val_type); free(id_has_dec); free(cand_vec); free(ac_base); free(ac_idx);
    free(cur_vec_val); free(dirty_vecs); free(in_dirty); free(rw_vec); free(rw_comp);
    return changed;
}

typedef struct {
    uint32_t label_id;
    size_t start_insn;
    size_t end_insn;  // exclusive
    int succ[64];
    int nsucc;
    bool has_dyn_succ;
    bool has_local_taint;
    bool downstream_taint;
} MaliSpvBlk;

static inline bool mali_spv_dom_has(const uint64_t *dom_bits, int b, int d) {
    return ((dom_bits[(size_t)b * 8u + (size_t)(d >> 6)] >> (d & 63)) & 1ull) != 0;
}

static inline bool spirv_mali_cleanup(uint32_t **io_words, size_t *io_nwords) {
    if (!io_words || !*io_words || !io_nwords) return false;
    bool vec_promoted = spirv_mali_promote_vec_temps(io_words, io_nwords);
    uint32_t *w = *io_words;
    size_t nw = *io_nwords, ninsns = 0;
    if (!mali_spv_validate_stream(w, nw, &ninsns) || ninsns == 0) return vec_promoted;

    uint32_t bound = w[3];
    MaliSpvInsn *insns = (MaliSpvInsn *)calloc(ninsns, sizeof *insns);
    uint32_t *val_type = (uint32_t *)calloc(bound, sizeof *val_type);
    int32_t *def_insn = (int32_t *)malloc(bound * sizeof *def_insn);
    uint8_t *id_has_decorate = (uint8_t *)calloc(bound, 1);
    uint8_t *var_pinned = (uint8_t *)calloc(bound, 1);
    uint8_t *var_scalar_clean = (uint8_t *)calloc(bound, 1);
    uint32_t *var_pointee_ty = (uint32_t *)calloc(bound, sizeof *var_pointee_ty);
    uint8_t *ty_is_scalar = (uint8_t *)calloc(bound, 1);
    uint32_t *ptr_pointee = (uint32_t *)calloc(bound, sizeof *ptr_pointee);
    uint8_t *ptr_safe_load = (uint8_t *)calloc(bound, 1);
    uint8_t *id_safe_load_sc = (uint8_t *)calloc(bound, 1);
    uint8_t *int_ty_words = (uint8_t *)calloc(bound, 1);
    uint8_t *int_val_words = (uint8_t *)calloc(bound, 1);
    uint32_t *alias_id = (uint32_t *)calloc(bound, sizeof *alias_id);
    uint32_t *cur_val = (uint32_t *)calloc(bound, sizeof *cur_val);
    int32_t *last_store = (int32_t *)malloc(bound * sizeof *last_store);
    uint32_t *use_count = (uint32_t *)calloc(bound, sizeof *use_count);
    uint32_t *var_read_count = (uint32_t *)calloc(bound, sizeof *var_read_count);
    uint32_t *var_store_count = (uint32_t *)calloc(bound, sizeof *var_store_count);
    uint8_t *dead_id = (uint8_t *)calloc(bound, 1);
    uint32_t *dirty_vars = (uint32_t *)malloc(bound * sizeof *dirty_vars);
    uint8_t *in_dirty = (uint8_t *)calloc(bound, 1);
    uint8_t *const_bool_val = (uint8_t *)calloc(bound, 1);
    int32_t *def_blk = (int32_t *)malloc(bound * sizeof *def_blk);
    uint32_t *var_clean_idx = (uint32_t *)malloc(bound * sizeof *var_clean_idx);
    int32_t *lbl_to_blk = (int32_t *)malloc(bound * sizeof *lbl_to_blk);
    if (!insns || !val_type || !def_insn || !id_has_decorate || !var_pinned || !var_scalar_clean ||
        !var_pointee_ty || !ty_is_scalar || !ptr_pointee || !ptr_safe_load || !id_safe_load_sc ||
        !int_ty_words || !int_val_words || !alias_id || !cur_val || !last_store || !use_count ||
        !var_read_count || !var_store_count || !dead_id || !dirty_vars || !in_dirty ||
        !const_bool_val || !def_blk || !var_clean_idx || !lbl_to_blk) {
        free(insns); free(val_type); free(def_insn); free(id_has_decorate); free(var_pinned);
        free(var_scalar_clean); free(var_pointee_ty); free(ty_is_scalar); free(ptr_pointee);
        free(ptr_safe_load); free(id_safe_load_sc); free(int_ty_words); free(int_val_words);
        free(alias_id); free(cur_val); free(last_store); free(use_count); free(var_read_count);
        free(var_store_count); free(dead_id); free(dirty_vars); free(in_dirty);
        free(const_bool_val); free(def_blk); free(var_clean_idx); free(lbl_to_blk);
        return vec_promoted;
    }
    for (uint32_t i = 0; i < bound; i++) {
        def_insn[i] = -1;
        last_store[i] = -1;
        def_blk[i] = -1;
        var_clean_idx[i] = UINT32_MAX;
        lbl_to_blk[i] = -1;
    }

    uint32_t glsl_ext_id = 0;
    MaliSpvPinCtx pctx = {.pinned = var_pinned, .bound = bound};
    size_t pos = 5, idx = 0;
    bool in_fn = false, ok = true;
    int32_t cur_def_blk = -2;
    for (; pos < nw; idx++) {
        uint32_t wc = w[pos] >> 16;
        uint16_t op = (uint16_t)(w[pos] & 0xFFFFu);
        insns[idx].offset = (uint32_t)pos;
        insns[idx].wc = wc;
        insns[idx].op = op;

        if (op == MALI_SPV_OP_EXT_INST_IMPORT && wc >= 6) {
            if (!strncmp((const char *)&w[pos + 2], "GLSL.std.450", 13)) glsl_ext_id = w[pos + 1];
        } else if (op == MALI_SPV_OP_TYPE_BOOL && wc >= 2 && w[pos + 1] < bound) {
            ty_is_scalar[w[pos + 1]] = 1;
        } else if (op == MALI_SPV_OP_CONSTANT_FALSE && wc >= 3 && w[pos + 2] < bound) {
            const_bool_val[w[pos + 2]] = 1u;
        } else if (op == MALI_SPV_OP_CONSTANT_TRUE && wc >= 3 && w[pos + 2] < bound) {
            const_bool_val[w[pos + 2]] = 2u;
        } else if (op == MALI_SPV_OP_TYPE_INT && wc >= 4 && w[pos + 1] < bound) {
            ty_is_scalar[w[pos + 1]] = 1;
            int_ty_words[w[pos + 1]] = w[pos + 2] > 32 ? 2u : 1u;
        } else if (op == MALI_SPV_OP_TYPE_FLOAT && wc >= 3 && w[pos + 1] < bound) {
            ty_is_scalar[w[pos + 1]] = 1;
        } else if (op == MALI_SPV_OP_TYPE_POINTER && wc >= 4 && w[pos + 1] < bound) {
            ptr_pointee[w[pos + 1]] = w[pos + 3];
            uint32_t sc = w[pos + 2];
            if (sc == 0 || sc == 1 || sc == 2 || sc == 6 || sc == 7 || sc == 9) ptr_safe_load[w[pos + 1]] = 1;
        } else if (op == MALI_SPV_OP_DECORATE || op == MALI_SPV_OP_DECORATE_ID || op == MALI_SPV_OP_DECORATE_STRING) {
            if (wc >= 2 && w[pos + 1] < bound) id_has_decorate[w[pos + 1]] = 1;
        } else if (op == MALI_SPV_OP_GROUP_DECORATE) {
            for (uint32_t k = 2; k < wc; k++)
                if (w[pos + k] < bound) id_has_decorate[w[pos + k]] = 1;
        }

        if (op == MALI_SPV_OP_FUNCTION) { in_fn = true; cur_def_blk = -2; }
        else if (op == MALI_SPV_OP_FUNCTION_END) { in_fn = false; cur_def_blk = -2; }
        else if (in_fn && op == MALI_SPV_OP_LABEL) cur_def_blk = cur_def_blk < 0 ? 0 : cur_def_blk + 1;

        uint32_t res_ty = 0, res_id = mali_spv_result_id(w + pos, wc, op, &res_ty);
        if (res_id && res_id < bound) {
            val_type[res_id] = res_ty;
            def_insn[res_id] = (int32_t)idx;
            def_blk[res_id] = in_fn ? cur_def_blk : -2;
            if (res_ty < bound) {
                if (int_ty_words[res_ty]) int_val_words[res_id] = int_ty_words[res_ty];
                if (ptr_safe_load[res_ty]) id_safe_load_sc[res_id] = 1;
            }
        }
        if (in_fn && op != MALI_SPV_OP_FUNCTION) {
            if (op == MALI_SPV_OP_LOAD) {
                if (wc >= 5 && (w[pos + 4] & 1u) && w[pos + 3] < bound) var_pinned[w[pos + 3]] = 1;
            } else if (op == MALI_SPV_OP_STORE) {
                if (wc >= 4 && (w[pos + 3] & 1u) && w[pos + 1] < bound) var_pinned[w[pos + 1]] = 1;
                if (wc >= 3 && w[pos + 2] < bound) var_pinned[w[pos + 2]] = 1;
            } else if (op != MALI_SPV_OP_VARIABLE) {
                if (!mali_spv_visit_fn_operands(w + pos, wc, int_val_words, bound, mali_spv_pin_var_cb, &pctx)) {
                    ok = false;
                    break;
                }
            }
        }
        pos += wc;
    }

    bool any_change = vec_promoted;
    if (ok) {
        for (size_t i = 0; i < ninsns; i++) {
            if (insns[i].op != MALI_SPV_OP_VARIABLE || insns[i].wc < 4) continue;
            uint32_t *iw = w + insns[i].offset;
            if (iw[3] != 7u) continue;  // StorageClassFunction
            uint32_t ty = iw[1], vid = iw[2];
            if (ty < bound && vid < bound && ptr_pointee[ty] < bound && ty_is_scalar[ptr_pointee[ty]] && !var_pinned[vid]) {
                var_scalar_clean[vid] = 1;
                var_pointee_ty[vid] = ptr_pointee[ty];
            }
        }

        // Process each function: optional dominance-verified CFG reaching-value forwarding, then linear pass.
        MaliSpvAliasCtx actx = {.alias_id = alias_id, .bound = bound};
        for (size_t fn_start = 0; fn_start < ninsns; fn_start++) {
            if (insns[fn_start].op != MALI_SPV_OP_FUNCTION) continue;
            size_t fn_end = fn_start + 1;
            int fn_nblk = 0;
            uint32_t fn_nclean = 0;
            while (fn_end < ninsns && insns[fn_end].op != MALI_SPV_OP_FUNCTION_END) {
                if (insns[fn_end].op == MALI_SPV_OP_LABEL) fn_nblk++;
                else if (insns[fn_end].op == MALI_SPV_OP_VARIABLE && insns[fn_end].wc >= 4) {
                    uint32_t vid = w[insns[fn_end].offset + 2];
                    if (vid < bound && var_scalar_clean[vid]) var_clean_idx[vid] = fn_nclean++;
                }
                fn_end++;
            }

            // Build bounded CFG + dominator bitsets + reaching-value table when fn_nblk in (1..512].
            bool use_cfg = fn_nblk > 1 && fn_nblk <= 512 && fn_nclean > 0 && (size_t)fn_nblk * fn_nclean <= 131072u;
            uint32_t *cfg_in_val = NULL;
            uint8_t *blk_reach = NULL;
            uint64_t *dom_bits = NULL;
            uint32_t *fn_clean_vids = NULL;
            if (use_cfg) {
                MaliSpvBlk *blks = (MaliSpvBlk *)calloc((size_t)fn_nblk, sizeof *blks);
                uint32_t *cfg_out_val = (uint32_t *)malloc((size_t)fn_nblk * fn_nclean * sizeof(uint32_t));
                int *bfs_q = (int *)malloc((size_t)fn_nblk * sizeof(int));
                int *preds = (int *)malloc((size_t)fn_nblk * 64u * sizeof(int));
                int *npreds = (int *)calloc((size_t)fn_nblk, sizeof(int));
                cfg_in_val = (uint32_t *)calloc((size_t)fn_nblk * fn_nclean, sizeof(uint32_t));
                blk_reach = (uint8_t *)calloc((size_t)fn_nblk, 1);
                dom_bits = (uint64_t *)calloc((size_t)fn_nblk * 8u, sizeof(uint64_t));
                fn_clean_vids = (uint32_t *)calloc(fn_nclean, sizeof(uint32_t));
                if (!blks || !cfg_out_val || !bfs_q || !preds || !npreds || !cfg_in_val || !blk_reach || !dom_bits || !fn_clean_vids) {
                    free(blks); free(cfg_out_val); free(bfs_q); free(preds); free(npreds);
                    free(cfg_in_val); free(blk_reach); free(dom_bits); free(fn_clean_vids);
                    cfg_in_val = NULL; blk_reach = NULL; dom_bits = NULL; fn_clean_vids = NULL;
                    use_cfg = false;
                } else {
                    int cb = -1;
                    for (size_t i = fn_start; i < fn_end; i++) {
                        uint16_t op = insns[i].op;
                        uint32_t *iw = w + insns[i].offset;
                        if (op == MALI_SPV_OP_VARIABLE && insns[i].wc >= 4 && iw[2] < bound && var_clean_idx[iw[2]] < fn_nclean) {
                            fn_clean_vids[var_clean_idx[iw[2]]] = iw[2];
                        } else if (op == MALI_SPV_OP_LABEL) {
                            if (cb >= 0) blks[cb].end_insn = i;
                            cb++;
                            blks[cb].label_id = iw[1];
                            blks[cb].start_insn = i;
                            if (iw[1] < bound) lbl_to_blk[iw[1]] = cb;
                        }
                    }
                    if (cb >= 0) blks[cb].end_insn = fn_end;
                    for (int b = 0; b < fn_nblk; b++) {
                        for (size_t i = blks[b].start_insn; i < blks[b].end_insn; i++) {
                            uint16_t op = insns[i].op;
                            uint32_t wc = insns[i].wc;
                            uint32_t *iw = w + insns[i].offset;
                            if (op == MALI_SPV_OP_BRANCH && wc >= 2 && iw[1] < bound && lbl_to_blk[iw[1]] >= 0) {
                                int s = lbl_to_blk[iw[1]];
                                if (blks[b].nsucc < 64) blks[b].succ[blks[b].nsucc++] = s;
                            } else if (op == MALI_SPV_OP_BRANCH_CONDITIONAL && wc >= 4) {
                                // Keep ALL syntactic CFG edges (even constant-bool) so spirv-val dominance is always respected.
                                for (int k = 2; k <= 3; k++) {
                                    if (iw[k] < bound && lbl_to_blk[iw[k]] >= 0) {
                                        int s = lbl_to_blk[iw[k]];
                                        if (blks[b].nsucc < 64) blks[b].succ[blks[b].nsucc++] = s;
                                    }
                                }
                            } else if (op == MALI_SPV_OP_SWITCH && wc >= 3) {
                                if (iw[2] < bound && lbl_to_blk[iw[2]] >= 0 && blks[b].nsucc < 64)
                                    blks[b].succ[blks[b].nsucc++] = lbl_to_blk[iw[2]];
                                uint32_t lw = (iw[1] < bound && int_val_words[iw[1]]) ? int_val_words[iw[1]] : 1u;
                                for (uint32_t k = 3; k + lw < wc; k += lw + 1u) {
                                    uint32_t tgt = iw[k + lw];
                                    if (tgt < bound && lbl_to_blk[tgt] >= 0 && blks[b].nsucc < 64)
                                        blks[b].succ[blks[b].nsucc++] = lbl_to_blk[tgt];
                                }
                            }
                        }
                    }
                    int qh = 0, qt = 0;
                    blk_reach[0] = 1;
                    bfs_q[qt++] = 0;
                    while (qh < qt) {
                        int u = bfs_q[qh++];
                        for (int s = 0; s < blks[u].nsucc; s++) {
                            int v = blks[u].succ[s];
                            if (!blk_reach[v]) { blk_reach[v] = 1; bfs_q[qt++] = v; }
                        }
                    }
                    bool pred_overflow = false;
                    for (int u = 0; u < fn_nblk; u++) {
                        if (!blk_reach[u]) continue;
                        for (int s = 0; s < blks[u].nsucc; s++) {
                            int v = blks[u].succ[s];
                            if (!blk_reach[v]) continue;
                            if (npreds[v] < 64) preds[(size_t)v * 64u + (size_t)npreds[v]++] = u;
                            else pred_overflow = true;
                        }
                    }
                    if (!pred_overflow) {
                        dom_bits[0] = 1ull;
                        for (int b = 1; b < fn_nblk; b++) {
                            if (!blk_reach[b]) continue;
                            for (int k = 0; k < fn_nblk; k++) dom_bits[(size_t)b * 8u + (size_t)(k >> 6)] |= 1ull << (k & 63);
                        }
                        for (bool dchg = true; dchg;) {
                            dchg = false;
                            for (int b = 1; b < fn_nblk; b++) {
                                if (!blk_reach[b] || npreds[b] == 0) continue;
                                uint64_t next_d[8];
                                for (int w_i = 0; w_i < 8; w_i++) next_d[w_i] = dom_bits[(size_t)preds[(size_t)b * 64u] * 8u + (size_t)w_i];
                                for (int p_i = 1; p_i < npreds[b]; p_i++) {
                                    int p = preds[(size_t)b * 64u + (size_t)p_i];
                                    for (int w_i = 0; w_i < 8; w_i++) next_d[w_i] &= dom_bits[(size_t)p * 8u + (size_t)w_i];
                                }
                                next_d[b >> 6] |= 1ull << (b & 63);
                                for (int w_i = 0; w_i < 8; w_i++) {
                                    if (dom_bits[(size_t)b * 8u + (size_t)w_i] != next_d[w_i]) {
                                        dom_bits[(size_t)b * 8u + (size_t)w_i] = next_d[w_i];
                                        dchg = true;
                                    }
                                }
                            }
                        }
                        size_t ncells = (size_t)fn_nblk * fn_nclean;
                        for (size_t k = 0; k < ncells; k++) cfg_out_val[k] = UINT32_MAX;
                        for (int iter = 0; iter < 16; iter++) {
                            bool fchg = false;
                            for (int b = 0; b < fn_nblk; b++) {
                                if (!blk_reach[b]) continue;
                                uint32_t *in_row = &cfg_in_val[(size_t)b * fn_nclean];
                                if (b == 0 || npreds[b] == 0) {
                                    for (uint32_t c = 0; c < fn_nclean; c++) in_row[c] = 0;
                                } else {
                                    for (uint32_t c = 0; c < fn_nclean; c++) {
                                        uint32_t agreed = UINT32_MAX;
                                        for (int p_i = 0; p_i < npreds[b]; p_i++) {
                                            uint32_t pv = cfg_out_val[(size_t)preds[(size_t)b * 64u + (size_t)p_i] * fn_nclean + c];
                                            if (pv == 0u) { agreed = 0u; break; }
                                            if (pv == UINT32_MAX) continue;
                                            if (agreed == UINT32_MAX) agreed = pv;
                                            else if (agreed != pv) { agreed = 0u; break; }
                                        }
                                        if (agreed == UINT32_MAX) agreed = 0u;
                                        if (agreed != 0u) {
                                            int32_t db = agreed < bound ? def_blk[agreed] : -1;
                                            if (!(db == -2 || (db >= 0 && db != b && mali_spv_dom_has(dom_bits, b, db)))) agreed = 0u;
                                        }
                                        in_row[c] = agreed;
                                    }
                                }
                                uint32_t *out_row = &cfg_out_val[(size_t)b * fn_nclean];
                                uint32_t tmp_row_chg = 0;
                                memcpy(dirty_vars, in_row, fn_nclean * sizeof(uint32_t));  // temp row buffer (reused safely before linear pass)
                                for (size_t i = blks[b].start_insn; i < blks[b].end_insn; i++) {
                                    uint16_t op = insns[i].op;
                                    uint32_t *iw = w + insns[i].offset;
                                    if (op == MALI_SPV_OP_FUNCTION_CALL) {
                                        memset(dirty_vars, 0, fn_nclean * sizeof(uint32_t));
                                    } else if (op == MALI_SPV_OP_STORE && insns[i].wc >= 3 && iw[1] < bound && var_clean_idx[iw[1]] < fn_nclean) {
                                        if (iw[2] < bound && val_type[iw[2]] == var_pointee_ty[iw[1]]) {
                                            dirty_vars[var_clean_idx[iw[1]]] = iw[2];
                                        } else {
                                            dirty_vars[var_clean_idx[iw[1]]] = 0;
                                        }
                                    }
                                }
                                for (uint32_t c = 0; c < fn_nclean; c++) {
                                    if (out_row[c] != dirty_vars[c]) { out_row[c] = dirty_vars[c]; tmp_row_chg = 1; }
                                }
                                if (tmp_row_chg) fchg = true;
                            }
                            if (!fchg) break;
                        }
                        // Strict post-pass validation: reject any in_val not matching ALL reachable predecessors.
                        for (int b = 1; b < fn_nblk; b++) {
                            if (!blk_reach[b]) continue;
                            uint32_t *in_row = &cfg_in_val[(size_t)b * fn_nclean];
                            for (uint32_t c = 0; c < fn_nclean; c++) {
                                uint32_t v = in_row[c];
                                if (!v) continue;
                                for (int p_i = 0; p_i < npreds[b]; p_i++) {
                                    if (cfg_out_val[(size_t)preds[(size_t)b * 64u + (size_t)p_i] * fn_nclean + c] != v) {
                                        in_row[c] = 0u;
                                        break;
                                    }
                                }
                            }
                        }
                    } else {
                        memset(cfg_in_val, 0, (size_t)fn_nblk * fn_nclean * sizeof(uint32_t));
                    }
                    for (int b = 0; b < fn_nblk; b++) {
                        if (blks[b].label_id < bound) lbl_to_blk[blks[b].label_id] = -1;
                    }
                }
                free(blks); free(cfg_out_val); free(bfs_q); free(preds); free(npreds);
            }

            size_t ndirty = 0;
            memset(cur_val, 0, bound * sizeof *cur_val);
            memset(in_dirty, 0, bound);
            for (uint32_t k = 0; k < bound; k++) last_store[k] = -1;
            int32_t lin_blk = -1;

            for (size_t i = fn_start + 1; i < fn_end; i++) {
                uint16_t op = insns[i].op;
                uint32_t wc = insns[i].wc;
                uint32_t *iw = w + insns[i].offset;
                if (op == MALI_SPV_OP_LABEL || op == MALI_SPV_OP_FUNCTION_CALL) {
                    for (size_t d = 0; d < ndirty; d++) {
                        uint32_t vid = dirty_vars[d];
                        cur_val[vid] = 0;
                        last_store[vid] = -1;
                        in_dirty[vid] = 0;
                    }
                    ndirty = 0;
                    if (op == MALI_SPV_OP_LABEL) {
                        lin_blk++;
                        if (use_cfg && cfg_in_val && fn_clean_vids && lin_blk >= 0 && lin_blk < fn_nblk && blk_reach[lin_blk]) {
                            const uint32_t *in_row = &cfg_in_val[(size_t)lin_blk * fn_nclean];
                            for (uint32_t c = 0; c < fn_nclean; c++) {
                                uint32_t v = in_row[c], vid = fn_clean_vids[c];
                                if (v && vid < bound) {
                                    cur_val[vid] = v;
                                    last_store[vid] = -1;  // never delete predecessor block's store
                                    in_dirty[vid] = 1;
                                    dirty_vars[ndirty++] = vid;
                                }
                            }
                        }
                        continue;
                    }
                }
                mali_spv_visit_fn_operands(iw, wc, int_val_words, bound, mali_spv_remap_cb, &actx);

                if (op == MALI_SPV_OP_STORE && wc >= 3) {
                    uint32_t ptr = iw[1], val = iw[2];
                    if (ptr < bound && var_scalar_clean[ptr] && val < bound && val_type[val] == var_pointee_ty[ptr]) {
                        if (last_store[ptr] >= 0) {
                            insns[last_store[ptr]].dead = 1;
                            any_change = true;
                        }
                        if (!in_dirty[ptr]) { in_dirty[ptr] = 1; dirty_vars[ndirty++] = ptr; }
                        cur_val[ptr] = val;
                        last_store[ptr] = (int32_t)i;
                    }
                } else if (op == MALI_SPV_OP_LOAD && wc >= 4) {
                    uint32_t ty = iw[1], res = iw[2], ptr = iw[3];
                    if (ptr < bound && var_scalar_clean[ptr] && res < bound) {
                        uint32_t fwd = cur_val[ptr] ? mali_spv_resolve(alias_id, bound, cur_val[ptr]) : 0;
                        bool dom_ok = false;
                        if (fwd && fwd < bound && val_type[fwd] == ty && !id_has_decorate[res]) {
                            int32_t db = def_blk[fwd];
                            if (db == -2) dom_ok = true;
                            else if (db >= 0 && db == lin_blk) dom_ok = (def_insn[fwd] >= 0 && (size_t)def_insn[fwd] < i);
                            else if (db >= 0 && use_cfg && dom_bits && lin_blk >= 0 && lin_blk < fn_nblk && blk_reach[lin_blk]) {
                                dom_ok = mali_spv_dom_has(dom_bits, lin_blk, db);
                            }
                        }
                        if (dom_ok) {
                            alias_id[res] = fwd;
                            insns[i].dead = 1;
                            dead_id[res] = 1;
                            any_change = true;
                        } else {
                            if (!in_dirty[ptr]) { in_dirty[ptr] = 1; dirty_vars[ndirty++] = ptr; }
                            cur_val[ptr] = res;
                            last_store[ptr] = -1;
                        }
                    }
                } else if (op == MALI_SPV_OP_BITCAST && wc >= 4) {
                    uint32_t ty = iw[1], res = iw[2], src = iw[3];
                    if (res < bound && src < bound && !id_has_decorate[res]) {
                        if (val_type[src] == ty) {
                            alias_id[res] = src;
                            insns[i].dead = 1;
                            dead_id[res] = 1;
                            any_change = true;
                        } else if (def_insn[src] >= 0 && !insns[def_insn[src]].dead &&
                                   insns[def_insn[src]].op == MALI_SPV_OP_BITCAST) {
                            uint32_t inner = mali_spv_resolve(alias_id, bound, w[insns[def_insn[src]].offset + 3]);
                            if (inner < bound && val_type[inner] == ty) {
                                alias_id[res] = inner;
                                insns[i].dead = 1;
                                dead_id[res] = 1;
                                any_change = true;
                            }
                        }
                    }
                }
            }

            for (size_t i = fn_start; i < fn_end; i++) {
                if (insns[i].op == MALI_SPV_OP_VARIABLE && insns[i].wc >= 4) {
                    uint32_t vid = w[insns[i].offset + 2];
                    if (vid < bound) var_clean_idx[vid] = UINT32_MAX;
                }
            }
            free(cfg_in_val); free(blk_reach); free(dom_bits); free(fn_clean_vids);
            fn_start = fn_end;
        }

        // Propagate any alias references inside OpPhi back-edges or cross-block uses across the module.
        for (size_t i = 0; i < ninsns; i++) {
            if (insns[i].dead) continue;
            if (insns[i].op == MALI_SPV_OP_FUNCTION) { in_fn = true; continue; }
            if (insns[i].op == MALI_SPV_OP_FUNCTION_END) { in_fn = false; continue; }
            if (in_fn) mali_spv_visit_fn_operands(w + insns[i].offset, insns[i].wc, int_val_words, bound, mali_spv_remap_cb, &actx);
        }

        // Iterative fixpoint pure-SSA DCE + write-only scalar StorageClassFunction variable elimination.
        for (int iter = 0; iter < 64; iter++) {
            memset(use_count, 0, bound * sizeof *use_count);
            memset(var_read_count, 0, bound * sizeof *var_read_count);
            memset(var_store_count, 0, bound * sizeof *var_store_count);
            MaliSpvUseCtx uctx = {
                .use_count = use_count,
                .var_read_count = var_read_count,
                .var_store_count = var_store_count,
                .var_scalar_clean = var_scalar_clean,
                .bound = bound,
            };
            in_fn = false;
            for (size_t i = 0; i < ninsns; i++) {
                if (insns[i].dead) continue;
                uint16_t op = insns[i].op;
                if (op == MALI_SPV_OP_FUNCTION) { in_fn = true; continue; }
                if (op == MALI_SPV_OP_FUNCTION_END) { in_fn = false; continue; }
                if (!in_fn || op == MALI_SPV_OP_VARIABLE) continue;
                uctx.cur_op = op;
                mali_spv_visit_fn_operands(w + insns[i].offset, insns[i].wc, int_val_words, bound, mali_spv_use_cb, &uctx);
            }
            bool round_changed = false;
            in_fn = false;
            for (size_t i = 0; i < ninsns; i++) {
                if (insns[i].dead) continue;
                uint16_t op = insns[i].op;
                uint32_t *iw = w + insns[i].offset;
                if (op == MALI_SPV_OP_FUNCTION) { in_fn = true; continue; }
                if (op == MALI_SPV_OP_FUNCTION_END) { in_fn = false; continue; }
                if (!in_fn) continue;
                if (op == MALI_SPV_OP_STORE && insns[i].wc >= 3) {
                    uint32_t ptr = iw[1];
                    if (ptr < bound && var_scalar_clean[ptr] && var_read_count[ptr] == 0) {
                        insns[i].dead = 1;
                        round_changed = true;
                    }
                } else if (op == MALI_SPV_OP_VARIABLE && insns[i].wc >= 4 && iw[3] == 7u) {
                    uint32_t vid = iw[2];
                    if (vid < bound && var_scalar_clean[vid] && use_count[vid] == 0 &&
                        var_read_count[vid] == 0 && var_store_count[vid] == 0) {
                        insns[i].dead = 1;
                        dead_id[vid] = 1;
                        round_changed = true;
                    }
                } else if (mali_spv_is_pure_dce_op(op, iw, insns[i].wc, glsl_ext_id, id_safe_load_sc)) {
                    uint32_t rid = mali_spv_result_id(iw, insns[i].wc, op, NULL);
                    if (rid && rid < bound && use_count[rid] == 0) {
                        insns[i].dead = 1;
                        dead_id[rid] = 1;
                        round_changed = true;
                    }
                }
            }
            if (!round_changed) break;
            any_change = true;
        }

        if (any_change) {
            for (size_t i = 0; i < ninsns; i++) {
                uint16_t op = insns[i].op;
                if ((op == MALI_SPV_OP_NAME || op == MALI_SPV_OP_MEMBER_NAME || op == MALI_SPV_OP_DECORATE ||
                     op == MALI_SPV_OP_MEMBER_DECORATE || op == MALI_SPV_OP_DECORATE_ID ||
                     op == MALI_SPV_OP_DECORATE_STRING || op == MALI_SPV_OP_MEMBER_DECORATE_STRING) &&
                    insns[i].wc >= 2 && w[insns[i].offset + 1] < bound && dead_id[w[insns[i].offset + 1]]) {
                    insns[i].dead = 1;
                }
            }
            size_t out_pos = 5;
            for (size_t i = 0; i < ninsns; i++) {
                if (insns[i].dead) continue;
                memmove(w + out_pos, w + insns[i].offset, insns[i].wc * sizeof(uint32_t));
                out_pos += insns[i].wc;
            }
            *io_nwords = out_pos;
        }
    }

    free(insns); free(val_type); free(def_insn); free(id_has_decorate); free(var_pinned);
    free(var_scalar_clean); free(var_pointee_ty); free(ty_is_scalar); free(ptr_pointee);
    free(ptr_safe_load); free(id_safe_load_sc); free(int_ty_words); free(int_val_words);
    free(alias_id); free(cur_val); free(last_store); free(use_count); free(var_read_count);
    free(var_store_count); free(dead_id); free(dirty_vars); free(in_dirty);
    free(const_bool_val); free(def_blk); free(var_clean_idx); free(lbl_to_blk);
    return any_change;
}

static inline bool mali_spv_f32_in_fp16(float v) {
    return isfinite(v) && fabsf(v) <= 65504.0f;
}

static inline float mali_spv_bits_to_f32(uint32_t bits) {
    float f = 0.0f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

static inline bool mali_spv_fp_is_sample_non_dref(uint16_t op) {
    switch (op) {
    case 87: case 88: case 91: case 92: case 95: case 96: return true;
    default: return false;
    }
}

static inline bool mali_spv_fp_is_sample_or_query(uint16_t op) {
    return (op >= 87 && op <= 98) || (op >= 305 && op <= 316) || op == MALI_SPV_OP_IMAGE_QUERY_LOD;
}

static inline bool mali_spv_fp_sample_has_extra_id_at_5(uint16_t op) {
    switch (op) {
    case 89: case 90: case 93: case 94: case 96: case 97:
    case 307: case 308: case 311: case 312: case 314: case 315:
        return true;
    default:
        return false;
    }
}

static inline bool mali_spv_fp_is_safe_arith_op(uint16_t op) {
    switch (op) {
    case MALI_SPV_OP_FNEGATE:
    case MALI_SPV_OP_FADD:
    case MALI_SPV_OP_FSUB:
    case MALI_SPV_OP_FMUL:
    case MALI_SPV_OP_DOT:
        return true;
    default:
        return false;
    }
}

static inline bool mali_spv_fp_is_glsl_safe(uint32_t ext_op) {
    switch (ext_op) {
    case 4:   // FAbs
    case 37:  // FMin
    case 40:  // FMax
    case 43:  // FClamp
    case 46:  // FMix
    case 50:  // Fma
        return true;
    default:
        return false;
    }
}

static inline bool mali_spv_fp_is_glsl_bwd_sfu(uint32_t e) {
    return (e >= 13u && e <= 35u) || (e >= 51u && e <= 54u) || (e >= 66u && e <= 72u);
}

static inline bool mali_spv_fp_is_glsl_fwd_sfu(uint32_t e) {
    return (e >= 1u && e <= 3u) || (e >= 8u && e <= 35u) || e == 49u || (e >= 51u && e <= 54u) || (e >= 66u && e <= 72u);
}

static inline uint32_t mali_spv_fp_value_ops(const uint32_t *iw, uint32_t wc, uint16_t op, uint32_t glsl_id,
                                             uint32_t *out, uint32_t cap) {
    uint32_t n = 0;
    if (mali_spv_fp_is_safe_arith_op(op) || op == MALI_SPV_OP_FDIV || op == MALI_SPV_OP_FREM ||
        op == MALI_SPV_OP_FMOD || (op >= 109 && op <= 112) || (op >= 142 && op <= 146) ||
        (op >= 180 && op <= 191) || (op >= 207 && op <= 215)) {
        for (uint32_t k = 3; k < wc && n < cap; k++) out[n++] = iw[k];
    } else if (op == MALI_SPV_OP_EXT_INST && wc >= 6 && iw[3] == glsl_id) {
        for (uint32_t k = 5; k < wc && n < cap; k++) out[n++] = iw[k];
    } else if ((op == MALI_SPV_OP_VECTOR_SHUFFLE || op == MALI_SPV_OP_COMPOSITE_INSERT) && wc >= 5) {
        if (n < cap) out[n++] = iw[3];
        if (n < cap) out[n++] = iw[4];
    } else if (op == MALI_SPV_OP_COMPOSITE_CONSTRUCT) {
        for (uint32_t k = 3; k < wc && n < cap; k++) out[n++] = iw[k];
    } else if ((op == MALI_SPV_OP_COMPOSITE_EXTRACT || op == MALI_SPV_OP_COPY_OBJECT) && wc >= 4) {
        if (n < cap) out[n++] = iw[3];
    } else if (op == 169u && wc >= 6) {  // OpSelect
        if (n < cap) out[n++] = iw[4];
        if (n < cap) out[n++] = iw[5];
    } else if (op == MALI_SPV_OP_PHI) {
        for (uint32_t k = 3; k + 1 < wc && n < cap; k += 2) out[n++] = iw[k];
    }
    return n;
}

typedef struct {
    const uint8_t *is_u32_val;
    uint8_t *u32_non_store;
    uint32_t bound;
    uint16_t cur_op;
    uint32_t cur_ptr;
    const uint8_t *ptr_is_fn_var;
} MaliSpvU32UseCtx;

static inline void mali_spv_u32_use_cb(uint32_t *slot, uint32_t idx_in_insn, void *user) {
    MaliSpvU32UseCtx *ctx = (MaliSpvU32UseCtx *)user;
    uint32_t id = *slot;
    if (!id || id >= ctx->bound || !ctx->is_u32_val[id]) return;
    if (ctx->cur_op == MALI_SPV_OP_STORE && idx_in_insn == 2 && ctx->cur_ptr < ctx->bound && ctx->ptr_is_fn_var[ctx->cur_ptr])
        return;
    ctx->u32_non_store[id] = 1;
}

static inline bool spirv_mali_relaxed_fp16_ex(uint32_t **io_words, size_t *io_nwords, MaliSpvFp16Stats *stats_out) {
    if (stats_out) memset(stats_out, 0, sizeof *stats_out);
    if (!io_words || !*io_words || !io_nwords) return false;
    uint32_t *w = *io_words;
    size_t nw = *io_nwords, ninsns = 0;
    if (!mali_spv_validate_stream(w, nw, &ninsns) || ninsns == 0) return false;

    uint32_t bound = w[3];
    bool is_fragment = false;
    size_t insert_pos = 0;
    for (size_t pos = 5; pos < nw;) {
        uint32_t wc = w[pos] >> 16;
        uint16_t op = (uint16_t)(w[pos] & 0xFFFFu);
        if (!insert_pos && op >= 19u && op <= 39u) insert_pos = pos;
        if (op == MALI_SPV_OP_ENTRY_POINT && wc >= 4 && w[pos + 1] == 4u) is_fragment = true;
        pos += wc;
    }
    if (!is_fragment || !insert_pos) return false;

    MaliSpvInsn *insns = (MaliSpvInsn *)calloc(ninsns, sizeof *insns);
    uint8_t *is_f32_scalar = (uint8_t *)calloc(bound, 1);
    uint8_t *is_f32_vec = (uint8_t *)calloc(bound, 1);
    uint8_t *is_f32_any = (uint8_t *)calloc(bound, 1);
    uint8_t *is_u32_ty = (uint8_t *)calloc(bound, 1);
    uint8_t *is_u32_val = (uint8_t *)calloc(bound, 1);
    uint8_t *int_ty_words = (uint8_t *)calloc(bound, 1);
    uint8_t *int_val_words = (uint8_t *)calloc(bound, 1);
    uint8_t *is_depth_img_ty = (uint8_t *)calloc(bound, 1);
    uint32_t *ptr_sc = (uint32_t *)malloc(bound * sizeof *ptr_sc);
    uint32_t *ptr_pointee = (uint32_t *)calloc(bound, sizeof *ptr_pointee);
    uint32_t *var_sc = (uint32_t *)malloc(bound * sizeof *var_sc);
    uint32_t *var_elem_ty = (uint32_t *)calloc(bound, sizeof *var_elem_ty);
    uint8_t *ptr_is_fn_var = (uint8_t *)calloc(bound, 1);
    uint32_t *val_type = (uint32_t *)calloc(bound, sizeof *val_type);
    int32_t *def_insn = (int32_t *)malloc(bound * sizeof *def_insn);
    uint32_t *builtin_id = (uint32_t *)calloc(bound, sizeof *builtin_id);
    uint8_t *has_dec_skip = (uint8_t *)calloc(bound, 1);
    uint8_t *f32_const_ok = (uint8_t *)calloc(bound, 1);
    float *f32_const_val = (float *)calloc(bound, sizeof *f32_const_val);
    uint8_t *f32_clamp01_const = (uint8_t *)calloc(bound, 1);
    uint8_t *u32_const_ok = (uint8_t *)calloc(bound, 1);
    uint32_t *u32_const_val = (uint32_t *)calloc(bound, sizeof *u32_const_val);
    uint8_t *u32_non_store = (uint8_t *)calloc(bound, 1);
    uint8_t *bwd_taint = (uint8_t *)calloc(bound, 1);
    uint8_t *fwd_taint = (uint8_t *)calloc(bound, 1);
    uint8_t *is_fclamp01 = (uint8_t *)calloc(ninsns, 1);
    uint8_t *is_safe_samp = (uint8_t *)calloc(ninsns, 1);
    uint8_t *is_wl_alu = (uint8_t *)calloc(ninsns, 1);
    uint8_t *is_real_alu = (uint8_t *)calloc(ninsns, 1);
    uint8_t *relaxed = (uint8_t *)calloc(bound, 1);
    uint8_t *kept = (uint8_t *)calloc(bound, 1);
    if (!insns || !is_f32_scalar || !is_f32_vec || !is_f32_any || !is_u32_ty || !is_u32_val ||
        !int_ty_words || !int_val_words || !is_depth_img_ty || !ptr_sc || !ptr_pointee || !var_sc ||
        !var_elem_ty || !ptr_is_fn_var || !val_type || !def_insn || !builtin_id || !has_dec_skip ||
        !f32_const_ok || !f32_const_val || !f32_clamp01_const || !u32_const_ok ||
        !u32_const_val || !u32_non_store || !bwd_taint || !fwd_taint || !is_fclamp01 ||
        !is_safe_samp || !is_wl_alu || !is_real_alu || !relaxed || !kept) {
        free(insns); free(is_f32_scalar); free(is_f32_vec); free(is_f32_any); free(is_u32_ty); free(is_u32_val);
        free(int_ty_words); free(int_val_words); free(is_depth_img_ty); free(ptr_sc); free(ptr_pointee);
        free(var_sc); free(var_elem_ty); free(ptr_is_fn_var); free(val_type); free(def_insn); free(builtin_id);
        free(has_dec_skip); free(f32_const_ok); free(f32_const_val); free(f32_clamp01_const);
        free(u32_const_ok); free(u32_const_val); free(u32_non_store); free(bwd_taint); free(fwd_taint);
        free(is_fclamp01); free(is_safe_samp); free(is_wl_alu); free(is_real_alu); free(relaxed); free(kept);
        return false;
    }
    for (uint32_t i = 0; i < bound; i++) { ptr_sc[i] = UINT32_MAX; var_sc[i] = UINT32_MAX; def_insn[i] = -1; }

    uint32_t glsl_id = 0;
    for (size_t pos = 5, idx = 0; pos < nw; idx++, pos += (w[pos] >> 16)) {
        uint32_t wc = w[pos] >> 16;
        uint16_t op = (uint16_t)(w[pos] & 0xFFFFu);
        const uint32_t *iw = w + pos;
        insns[idx].offset = (uint32_t)pos;
        insns[idx].wc = wc;
        insns[idx].op = op;

        if (op == MALI_SPV_OP_EXT_INST_IMPORT && wc >= 6 && !strncmp((const char *)&iw[2], "GLSL.std.450", 13)) {
            glsl_id = iw[1];
        } else if (op == MALI_SPV_OP_TYPE_FLOAT && wc >= 3 && iw[1] < bound && iw[2] == 32u) {
            is_f32_scalar[iw[1]] = 1;
            is_f32_any[iw[1]] = 1;
        } else if (op == MALI_SPV_OP_TYPE_VECTOR && wc >= 4 && iw[1] < bound && iw[2] < bound && is_f32_scalar[iw[2]]) {
            is_f32_vec[iw[1]] = 1;
            is_f32_any[iw[1]] = 1;
        } else if (op == MALI_SPV_OP_TYPE_INT && wc >= 4 && iw[1] < bound) {
            int_ty_words[iw[1]] = iw[2] > 32u ? 2u : 1u;
            if (iw[2] == 32u) is_u32_ty[iw[1]] = 1;
        } else if (op == MALI_SPV_OP_TYPE_IMAGE && wc >= 9 && iw[1] < bound) {
            if (iw[4] != 0u) is_depth_img_ty[iw[1]] = 1;  // Depth == 1 or 2
        } else if (op == MALI_SPV_OP_TYPE_SAMPLED_IMAGE && wc >= 3 && iw[1] < bound && iw[2] < bound) {
            if (is_depth_img_ty[iw[2]]) is_depth_img_ty[iw[1]] = 1;
        } else if (op == MALI_SPV_OP_TYPE_POINTER && wc >= 4 && iw[1] < bound) {
            ptr_sc[iw[1]] = iw[2];
            ptr_pointee[iw[1]] = iw[3];
        } else if (op == MALI_SPV_OP_VARIABLE && wc >= 4 && iw[2] < bound) {
            var_sc[iw[2]] = iw[3];
            if (iw[1] < bound) var_elem_ty[iw[2]] = ptr_pointee[iw[1]];
            if (iw[3] == 7u) ptr_is_fn_var[iw[2]] = 1;
        } else if (op == MALI_SPV_OP_DECORATE && wc >= 3 && iw[1] < bound) {
            if (iw[2] == 11u && wc >= 4) builtin_id[iw[1]] = iw[3];  // BuiltIn
            else if (iw[2] == 0u || iw[2] == 42u) has_dec_skip[iw[1]] = 1;  // RelaxedPrecision / NoContraction
        } else if (op == MALI_SPV_OP_CONSTANT && wc == 4 && iw[1] < bound && iw[2] < bound) {
            if (is_f32_scalar[iw[1]]) {
                float f = mali_spv_bits_to_f32(iw[3]);
                if (mali_spv_f32_in_fp16(f)) {
                    f32_const_ok[iw[2]] = 1;
                    f32_const_val[iw[2]] = f;
                    if (f >= 0.0f && f <= 1.0f) f32_clamp01_const[iw[2]] = 1;
                }
            } else if (is_u32_ty[iw[1]]) {
                u32_const_ok[iw[2]] = 1;
                u32_const_val[iw[2]] = iw[3];
            }
        } else if (op == MALI_SPV_OP_CONSTANT_NULL && wc == 3 && iw[1] < bound && iw[2] < bound && is_f32_any[iw[1]]) {
            f32_const_ok[iw[2]] = 1;
            f32_clamp01_const[iw[2]] = 1;
        } else if (op == MALI_SPV_OP_CONSTANT_COMPOSITE && wc >= 4 && iw[1] < bound && iw[2] < bound && is_f32_vec[iw[1]]) {
            bool all_fp16 = true, all_01 = true;
            for (uint32_t k = 3; k < wc; k++) {
                uint32_t cid = iw[k];
                if (cid >= bound || !f32_const_ok[cid]) { all_fp16 = false; all_01 = false; break; }
                if (!f32_clamp01_const[cid]) all_01 = false;
            }
            if (all_fp16) f32_const_ok[iw[2]] = 1;
            if (all_01) f32_clamp01_const[iw[2]] = 1;
        }

        uint32_t rty = 0, rid = mali_spv_result_id(iw, wc, op, &rty);
        if (rid && rid < bound) {
            val_type[rid] = rty;
            def_insn[rid] = (int32_t)idx;
            if (rty < bound) {
                if (int_ty_words[rty]) int_val_words[rid] = int_ty_words[rty];
                if (is_u32_ty[rty]) is_u32_val[rid] = 1;
            }
        }
    }

    // Helper: base variable ID and StorageClass of a pointer chain.
    MaliSpvU32UseCtx uctx = {
        .is_u32_val = is_u32_val, .u32_non_store = u32_non_store,
        .bound = bound, .ptr_is_fn_var = ptr_is_fn_var,
    };
    bool in_fn = false, ok = true;
    for (size_t i = 0; i < ninsns; i++) {
        uint16_t op = insns[i].op;
        if (op == MALI_SPV_OP_FUNCTION) { in_fn = true; continue; }
        if (op == MALI_SPV_OP_FUNCTION_END) { in_fn = false; continue; }
        if (!in_fn || op == MALI_SPV_OP_VARIABLE) continue;
        uctx.cur_op = op;
        uctx.cur_ptr = (op == MALI_SPV_OP_STORE && insns[i].wc >= 3) ? w[insns[i].offset + 1] : 0;
        if (!mali_spv_visit_fn_operands(w + insns[i].offset, insns[i].wc, int_val_words, bound, mali_spv_u32_use_cb, &uctx)) {
            ok = false;
            break;
        }
    }

    if (ok) {
        // Resolve whether an ID is a [0..1] FClamp literal (direct float const, OpConstantNull/Composite, or OpBitcast(uint const)).
        for (size_t i = 0; i < ninsns; i++) {
            uint16_t op = insns[i].op;
            uint32_t wc = insns[i].wc;
            const uint32_t *iw = w + insns[i].offset;
            if (op == MALI_SPV_OP_EXT_INST && wc >= 8 && iw[3] == glsl_id && iw[4] == 43u &&
                iw[1] < bound && is_f32_any[iw[1]]) {
                uint32_t lo = iw[6], hi = iw[7];
                bool lo_ok = false, hi_ok = false;
                if (lo < bound) {
                    if (f32_clamp01_const[lo]) lo_ok = true;
                    else if (def_insn[lo] >= 0 && insns[def_insn[lo]].op == MALI_SPV_OP_BITCAST) {
                        uint32_t src = w[insns[def_insn[lo]].offset + 3];
                        if (src < bound && u32_const_ok[src]) {
                            float f = mali_spv_bits_to_f32(u32_const_val[src]);
                            if (isfinite(f) && f >= 0.0f && f <= 1.0f) lo_ok = true;
                        }
                    }
                }
                if (hi < bound) {
                    if (f32_clamp01_const[hi]) hi_ok = true;
                    else if (def_insn[hi] >= 0 && insns[def_insn[hi]].op == MALI_SPV_OP_BITCAST) {
                        uint32_t src = w[insns[def_insn[hi]].offset + 3];
                        if (src < bound && u32_const_ok[src]) {
                            float f = mali_spv_bits_to_f32(u32_const_val[src]);
                            if (isfinite(f) && f >= 0.0f && f <= 1.0f) hi_ok = true;
                        }
                    }
                }
                if (lo_ok && hi_ok) is_fclamp01[i] = 1;
            }
            if (mali_spv_fp_is_sample_non_dref(op) && wc >= 4 && iw[1] < bound && is_f32_any[iw[1]] && iw[3] < bound) {
                uint32_t sit = val_type[iw[3]];
                if (sit < bound && !is_depth_img_ty[sit]) is_safe_samp[i] = 1;
            }
            if (wc >= 3 && iw[1] < bound && is_f32_any[iw[1]]) {
                if (mali_spv_fp_is_safe_arith_op(op)) {
                    is_wl_alu[i] = 1;
                    is_real_alu[i] = 1;
                } else if (op == MALI_SPV_OP_VECTOR_SHUFFLE || op == MALI_SPV_OP_COMPOSITE_CONSTRUCT ||
                           op == MALI_SPV_OP_COMPOSITE_EXTRACT || op == MALI_SPV_OP_COMPOSITE_INSERT ||
                           op == MALI_SPV_OP_COPY_OBJECT) {
                    is_wl_alu[i] = 1;
                } else if (op == MALI_SPV_OP_EXT_INST && wc >= 6 && iw[3] == glsl_id && mali_spv_fp_is_glsl_safe(iw[4])) {
                    is_wl_alu[i] = 1;
                    is_real_alu[i] = 1;
                }
            }
        }

        // Seed backward and forward FP32 taint.
        for (size_t i = 0; i < ninsns; i++) {
            uint16_t op = insns[i].op;
            uint32_t wc = insns[i].wc;
            const uint32_t *iw = w + insns[i].offset;

            if (mali_spv_fp_is_sample_or_query(op)) {
                uint32_t mask_pos = mali_spv_fp_sample_has_extra_id_at_5(op) ? 6u : 5u;
                for (uint32_t k = 4; k < wc; k++) {
                    if (k == mask_pos) continue;
                    if (iw[k] < bound) bwd_taint[iw[k]] = 1;
                }
            } else if (op == MALI_SPV_OP_IMAGE_WRITE) {
                for (uint32_t k = 2; k < wc; k++) {
                    if (k == 4) continue;  // optional ImageOperands mask
                    if (iw[k] < bound) bwd_taint[iw[k]] = 1;
                }
            } else if (op == MALI_SPV_OP_ACCESS_CHAIN || op == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN ||
                       op == MALI_SPV_OP_PTR_ACCESS_CHAIN) {
                for (uint32_t k = 4; k < wc; k++) if (iw[k] < bound) bwd_taint[iw[k]] = 1;
            } else if (op == MALI_SPV_OP_STORE && wc >= 3) {
                uint32_t base = iw[1];
                for (int step = 0; step < 16 && base < bound && def_insn[base] >= 0; step++) {
                    uint16_t bop = insns[def_insn[base]].op;
                    if (bop == MALI_SPV_OP_ACCESS_CHAIN || bop == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN ||
                        bop == MALI_SPV_OP_PTR_ACCESS_CHAIN)
                        base = w[insns[def_insn[base]].offset + 3];
                    else break;
                }
                uint32_t sc = base < bound ? var_sc[base] : UINT32_MAX;
                if ((base < bound && builtin_id[base] == 22u) || sc == 12u || sc == 5349u) {
                    if (iw[2] < bound) bwd_taint[iw[2]] = 1;
                }
            } else if (op == MALI_SPV_OP_FDIV || op == MALI_SPV_OP_FREM || op == MALI_SPV_OP_FMOD ||
                       op == MALI_SPV_OP_CONVERT_F_TO_U || op == MALI_SPV_OP_CONVERT_F_TO_S ||
                       (op >= 180u && op <= 191u) || (op >= 207u && op <= 215u)) {
                for (uint32_t k = 3; k < wc; k++) if (iw[k] < bound) bwd_taint[iw[k]] = 1;
            } else if (op == MALI_SPV_OP_EXT_INST && wc >= 6 && iw[3] == glsl_id && mali_spv_fp_is_glsl_bwd_sfu(iw[4])) {
                for (uint32_t k = 5; k < wc; k++) if (iw[k] < bound) bwd_taint[iw[k]] = 1;
            } else if (op == MALI_SPV_OP_BITCAST && wc >= 4 && iw[1] < bound && iw[2] < bound && iw[3] < bound) {
                if (is_u32_ty[iw[1]] && u32_non_store[iw[2]]) bwd_taint[iw[3]] = 1;
            }

            // Forward taint seeds
            if (op == MALI_SPV_OP_LOAD && wc >= 4 && iw[2] < bound) {
                uint32_t base = iw[3];
                for (int step = 0; step < 16 && base < bound && def_insn[base] >= 0; step++) {
                    uint16_t bop = insns[def_insn[base]].op;
                    if (bop == MALI_SPV_OP_ACCESS_CHAIN || bop == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN ||
                        bop == MALI_SPV_OP_PTR_ACCESS_CHAIN)
                        base = w[insns[def_insn[base]].offset + 3];
                    else break;
                }
                if (base < bound && builtin_id[base] == 15u) fwd_taint[iw[2]] = 1;  // FragCoord
            } else if (op == MALI_SPV_OP_FDIV || op == MALI_SPV_OP_FREM || op == MALI_SPV_OP_FMOD ||
                       op == MALI_SPV_OP_CONVERT_S_TO_F || op == MALI_SPV_OP_CONVERT_U_TO_F ||
                       (op >= 207u && op <= 215u)) {
                if (wc >= 3 && iw[2] < bound) fwd_taint[iw[2]] = 1;
            } else if (op == MALI_SPV_OP_EXT_INST && wc >= 6 && iw[3] == glsl_id && mali_spv_fp_is_glsl_fwd_sfu(iw[4])) {
                if (iw[2] < bound) fwd_taint[iw[2]] = 1;
            }
        }

        // Propagate backward taint through float SSA (stops at OpBitcast, OpLoad, OpImageSample*).
        for (bool chg = true; chg;) {
            chg = false;
            for (uint32_t rid = 1; rid < bound; rid++) {
                if (!bwd_taint[rid] || def_insn[rid] < 0) continue;
                size_t di = (size_t)def_insn[rid];
                uint16_t op = insns[di].op;
                if (op == MALI_SPV_OP_BITCAST || op == MALI_SPV_OP_LOAD || mali_spv_fp_is_sample_or_query(op)) continue;
                uint32_t ops[16];
                uint32_t nops = mali_spv_fp_value_ops(w + insns[di].offset, insns[di].wc, op, glsl_id, ops, 16);
                for (uint32_t k = 0; k < nops; k++) {
                    if (ops[k] < bound && !bwd_taint[ops[k]]) { bwd_taint[ops[k]] = 1; chg = true; }
                }
            }
        }

        // Propagate forward taint (stops at FClamp(0..1) and OpBitcast).
        for (bool chg = true; chg;) {
            chg = false;
            for (size_t i = 0; i < ninsns; i++) {
                uint16_t op = insns[i].op;
                if (is_fclamp01[i] || op == MALI_SPV_OP_BITCAST || insns[i].wc < 3) continue;
                uint32_t rid = mali_spv_result_id(w + insns[i].offset, insns[i].wc, op, NULL);
                if (!rid || rid >= bound || fwd_taint[rid]) continue;
                uint32_t ops[16];
                uint32_t nops = mali_spv_fp_value_ops(w + insns[i].offset, insns[i].wc, op, glsl_id, ops, 16);
                for (uint32_t k = 0; k < nops; k++) {
                    if (ops[k] < bound && fwd_taint[ops[k]]) { fwd_taint[rid] = 1; chg = true; break; }
                }
            }
        }

        // Seed safe samples and untainted FClamp(0..1).
        for (size_t i = 0; i < ninsns; i++) {
            if (is_safe_samp[i] || is_fclamp01[i]) {
                uint32_t rid = w[insns[i].offset + 2];
                if (rid < bound && !bwd_taint[rid]) relaxed[rid] = 1;
            }
        }

        // Backward (into whitelisted untainted ALU chains ending at FClamp01) + forward propagation.
        for (bool chg = true; chg;) {
            chg = false;
            for (uint32_t r = 1; r < bound; r++) {
                if (!relaxed[r] || def_insn[r] < 0 || !is_wl_alu[def_insn[r]]) continue;
                size_t di = (size_t)def_insn[r];
                uint32_t ops[16];
                uint32_t nops = mali_spv_fp_value_ops(w + insns[di].offset, insns[di].wc, insns[di].op, glsl_id, ops, 16);
                for (uint32_t k = 0; k < nops; k++) {
                    uint32_t u = ops[k];
                    if (u >= bound || relaxed[u] || bwd_taint[u] || fwd_taint[u] || def_insn[u] < 0) continue;
                    size_t udi = (size_t)def_insn[u];
                    if (!is_wl_alu[udi]) continue;
                    uint32_t uops[16];
                    uint32_t nuops = mali_spv_fp_value_ops(w + insns[udi].offset, insns[udi].wc, insns[udi].op, glsl_id, uops, 16);
                    bool clean_inputs = nuops > 0;
                    for (uint32_t m = 0; m < nuops; m++) {
                        if (uops[m] >= bound || bwd_taint[uops[m]] || fwd_taint[uops[m]]) { clean_inputs = false; break; }
                    }
                    if (clean_inputs) { relaxed[u] = 1; chg = true; }
                }
            }
            for (size_t i = 0; i < ninsns; i++) {
                if (!is_wl_alu[i]) continue;
                uint32_t rid = w[insns[i].offset + 2];
                if (rid >= bound || relaxed[rid] || bwd_taint[rid] || fwd_taint[rid]) continue;
                uint32_t ops[16];
                uint32_t nops = mali_spv_fp_value_ops(w + insns[i].offset, insns[i].wc, insns[i].op, glsl_id, ops, 16);
                if (nops == 0) continue;
                bool has_rel = false, all_ok = true;
                for (uint32_t k = 0; k < nops; k++) {
                    uint32_t u = ops[k];
                    if (u < bound && relaxed[u]) { has_rel = true; continue; }
                    bool neutral = false;
                    if (u < bound) {
                        if (f32_const_ok[u]) neutral = true;
                        else if (def_insn[u] >= 0) {
                            size_t udi = (size_t)def_insn[u];
                            const uint32_t *uiw = w + insns[udi].offset;
                            if (insns[udi].op == MALI_SPV_OP_BITCAST && uiw[3] < bound) {
                                uint32_t bs = uiw[3];
                                if (u32_const_ok[bs] && mali_spv_f32_in_fp16(mali_spv_bits_to_f32(u32_const_val[bs]))) {
                                    neutral = true;
                                } else if (def_insn[bs] >= 0 && insns[def_insn[bs]].op == MALI_SPV_OP_LOAD) {
                                    uint32_t bptr = w[insns[def_insn[bs]].offset + 3];
                                    for (int s = 0; s < 16 && bptr < bound && def_insn[bptr] >= 0; s++) {
                                        uint16_t bop = insns[def_insn[bptr]].op;
                                        if (bop == MALI_SPV_OP_ACCESS_CHAIN || bop == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN ||
                                            bop == MALI_SPV_OP_PTR_ACCESS_CHAIN)
                                            bptr = w[insns[def_insn[bptr]].offset + 3];
                                        else break;
                                    }
                                    if (bptr < bound && var_sc[bptr] == 2u) neutral = true;  // StorageClassUniform
                                }
                            } else if (insns[udi].op == MALI_SPV_OP_LOAD) {
                                uint32_t bptr = uiw[3];
                                for (int s = 0; s < 16 && bptr < bound && def_insn[bptr] >= 0; s++) {
                                    uint16_t bop = insns[def_insn[bptr]].op;
                                    if (bop == MALI_SPV_OP_ACCESS_CHAIN || bop == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN ||
                                        bop == MALI_SPV_OP_PTR_ACCESS_CHAIN)
                                        bptr = w[insns[def_insn[bptr]].offset + 3];
                                    else break;
                                }
                                if (bptr < bound && var_sc[bptr] == 1u && builtin_id[bptr] != 15u) neutral = true;  // StorageClassInput != FragCoord
                            }
                        }
                    }
                    if (!neutral) { all_ok = false; break; }
                }
                if (has_rel && all_ok) { relaxed[rid] = 1; chg = true; }
            }
        }

        // Identify candidate relaxed StorageClassOutput variables (all stores must write relaxed or safe fp16 const, >=1 relaxed).
        uint8_t *out_has_rel = (uint8_t *)calloc(bound, 1);
        uint8_t *out_bad = (uint8_t *)calloc(bound, 1);
        uint8_t *feeds_cand_out = (uint8_t *)calloc(bound, 1);
        if (out_has_rel && out_bad && feeds_cand_out) {
            for (size_t i = 0; i < ninsns; i++) {
                if (insns[i].op != MALI_SPV_OP_STORE || insns[i].wc < 3) continue;
                const uint32_t *iw = w + insns[i].offset;
                uint32_t base = iw[1];
                for (int s = 0; s < 16 && base < bound && def_insn[base] >= 0; s++) {
                    uint16_t bop = insns[def_insn[base]].op;
                    if (bop == MALI_SPV_OP_ACCESS_CHAIN || bop == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN ||
                        bop == MALI_SPV_OP_PTR_ACCESS_CHAIN)
                        base = w[insns[def_insn[base]].offset + 3];
                    else break;
                }
                if (base >= bound || var_sc[base] != 3u) continue;  // StorageClassOutput
                if (!is_f32_any[var_elem_ty[base]] || builtin_id[base] == 22u) { out_bad[base] = 1; continue; }
                uint32_t val = iw[2];
                if (val < bound && relaxed[val]) out_has_rel[base] = 1;
                else if (!(val < bound && f32_const_ok[val])) out_bad[base] = 1;
            }
            for (size_t i = 0; i < ninsns; i++) {
                if (insns[i].op != MALI_SPV_OP_STORE || insns[i].wc < 3) continue;
                const uint32_t *iw = w + insns[i].offset;
                uint32_t base = iw[1];
                for (int s = 0; s < 16 && base < bound && def_insn[base] >= 0; s++) {
                    uint16_t bop = insns[def_insn[base]].op;
                    if (bop == MALI_SPV_OP_ACCESS_CHAIN || bop == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN ||
                        bop == MALI_SPV_OP_PTR_ACCESS_CHAIN)
                        base = w[insns[def_insn[base]].offset + 3];
                    else break;
                }
                if (base < bound && var_sc[base] == 3u && out_has_rel[base] && !out_bad[base] && iw[2] < bound && relaxed[iw[2]]) {
                    feeds_cand_out[iw[2]] = 1;
                }
            }
        }

        // Anti-FCVT island pruning via undirected connected components over relaxed SSA def-use edges.
        uint32_t nrel = 0;
        uint32_t *rel_ids = (uint32_t *)malloc(bound * sizeof *rel_ids);
        int32_t *rel_map = (int32_t *)malloc(bound * sizeof *rel_map);
        if (rel_ids && rel_map) {
            for (uint32_t id = 0; id < bound; id++) {
                if (relaxed[id]) { rel_map[id] = (int32_t)nrel; rel_ids[nrel++] = id; }
                else rel_map[id] = -1;
            }
            if (nrel > 0) {
                uint32_t *deg = (uint32_t *)calloc(nrel, sizeof *deg);
                uint32_t edge_tot = 0;
                for (uint32_t r = 0; r < nrel; r++) {
                    int32_t di = def_insn[rel_ids[r]];
                    if (di < 0) continue;
                    uint32_t ops[16];
                    uint32_t nops = mali_spv_fp_value_ops(w + insns[di].offset, insns[di].wc, insns[di].op, glsl_id, ops, 16);
                    for (uint32_t k = 0; k < nops; k++) {
                        if (ops[k] < bound && rel_map[ops[k]] >= 0) {
                            uint32_t u = (uint32_t)rel_map[ops[k]];
                            deg[r]++;
                            deg[u]++;
                            edge_tot += 2u;
                        }
                    }
                }
                uint32_t *off = (uint32_t *)calloc(nrel + 1u, sizeof *off);
                uint32_t *cur = (uint32_t *)calloc(nrel, sizeof *cur);
                uint32_t *adj = edge_tot ? (uint32_t *)malloc(edge_tot * sizeof *adj) : NULL;
                uint32_t *q = (uint32_t *)malloc(nrel * sizeof *q);
                uint8_t *vis = (uint8_t *)calloc(nrel, 1);
                if (off && cur && q && vis && (!edge_tot || adj)) {
                    for (uint32_t r = 0; r < nrel; r++) off[r + 1u] = off[r] + deg[r];
                    memcpy(cur, off, nrel * sizeof(uint32_t));
                    for (uint32_t r = 0; r < nrel; r++) {
                        int32_t di = def_insn[rel_ids[r]];
                        if (di < 0) continue;
                        uint32_t ops[16];
                        uint32_t nops = mali_spv_fp_value_ops(w + insns[di].offset, insns[di].wc, insns[di].op, glsl_id, ops, 16);
                        for (uint32_t k = 0; k < nops; k++) {
                            if (ops[k] < bound && rel_map[ops[k]] >= 0) {
                                uint32_t u = (uint32_t)rel_map[ops[k]];
                                adj[cur[r]++] = u;
                                adj[cur[u]++] = r;
                            }
                        }
                    }
                    for (uint32_t r = 0; r < nrel; r++) {
                        if (vis[r]) continue;
                        uint32_t qh = 0, qt = 0, alu_cnt = 0;
                        bool has_samp = false, has_out = false;
                        vis[r] = 1;
                        q[qt++] = r;
                        while (qh < qt) {
                            uint32_t u = q[qh++], uid = rel_ids[u];
                            int32_t di = def_insn[uid];
                            if (di >= 0) {
                                if (is_safe_samp[di]) has_samp = true;
                                if (is_real_alu[di]) alu_cnt++;
                            }
                            if (feeds_cand_out && feeds_cand_out[uid]) has_out = true;
                            for (uint32_t e = off[u]; e < off[u + 1u]; e++) {
                                uint32_t v = adj[e];
                                if (!vis[v]) { vis[v] = 1; q[qt++] = v; }
                            }
                        }
                        if (has_samp || has_out || alu_cnt >= 2u) {
                            for (uint32_t k = 0; k < qt; k++) kept[rel_ids[q[k]]] = 1;
                        }
                    }
                }
                free(deg); free(off); free(cur); free(adj); free(q); free(vis);
            }
        }
        free(rel_ids); free(rel_map);

        // Keep StorageClassOutput variables whose relaxed stores survived island pruning.
        uint32_t n_kept_out = 0;
        if (out_has_rel && out_bad) {
            for (uint32_t ov = 1; ov < bound; ov++) {
                if (var_sc[ov] == 3u && out_has_rel[ov] && !out_bad[ov]) {
                    bool still_ok = true, has_kept_st = false;
                    for (size_t i = 0; i < ninsns; i++) {
                        if (insns[i].op != MALI_SPV_OP_STORE || insns[i].wc < 3) continue;
                        const uint32_t *iw = w + insns[i].offset;
                        uint32_t base = iw[1];
                        for (int s = 0; s < 16 && base < bound && def_insn[base] >= 0; s++) {
                            uint16_t bop = insns[def_insn[base]].op;
                            if (bop == MALI_SPV_OP_ACCESS_CHAIN || bop == MALI_SPV_OP_IN_BOUNDS_ACCESS_CHAIN ||
                                bop == MALI_SPV_OP_PTR_ACCESS_CHAIN)
                                base = w[insns[def_insn[base]].offset + 3];
                            else break;
                        }
                        if (base != ov) continue;
                        if (iw[2] < bound && kept[iw[2]]) has_kept_st = true;
                        else if (!(iw[2] < bound && f32_const_ok[iw[2]])) { still_ok = false; break; }
                    }
                    if (still_ok && has_kept_st) {
                        kept[ov] = 1;
                        n_kept_out++;
                    }
                }
            }
        }
        free(out_has_rel); free(out_bad); free(feeds_cand_out);

        uint32_t n_dec = 0, tot_s = 0, rel_s = 0, tot_a = 0, rel_a = 0;
        for (size_t i = 0; i < ninsns; i++) {
            uint32_t rid = (insns[i].wc >= 3) ? w[insns[i].offset + 2] : 0;
            if (is_safe_samp[i]) {
                tot_s++;
                if (rid < bound && kept[rid]) rel_s++;
            }
            if (is_real_alu[i]) {
                tot_a++;
                if (rid < bound && kept[rid]) rel_a++;
            }
        }
        for (uint32_t id = 1; id < bound; id++) {
            if (kept[id] && !has_dec_skip[id]) n_dec++;
        }
        if (stats_out) {
            stats_out->total_samples = tot_s;
            stats_out->relaxed_samples = rel_s;
            stats_out->total_float_alu = tot_a;
            stats_out->relaxed_float_alu = rel_a;
            stats_out->relaxed_outputs = n_kept_out;
            stats_out->decorated_ids = n_dec;
        }

        if (n_dec > 0) {
            uint32_t *out = (uint32_t *)malloc((nw + (size_t)n_dec * 3u) * sizeof(uint32_t));
            if (out) {
                memcpy(out, w, insert_pos * sizeof(uint32_t));
                size_t o = insert_pos;
                for (uint32_t id = 1; id < bound; id++) {
                    if (!kept[id] || has_dec_skip[id]) continue;
                    out[o++] = (3u << 16) | MALI_SPV_OP_DECORATE;
                    out[o++] = id;
                    out[o++] = 0u;  // RelaxedPrecision
                }
                memcpy(out + o, w + insert_pos, (nw - insert_pos) * sizeof(uint32_t));
                free(w);
                *io_words = out;
                *io_nwords = o + (nw - insert_pos);
                free(insns); free(is_f32_scalar); free(is_f32_vec); free(is_f32_any); free(is_u32_ty); free(is_u32_val);
                free(int_ty_words); free(int_val_words); free(is_depth_img_ty); free(ptr_sc); free(ptr_pointee);
                free(var_sc); free(var_elem_ty); free(ptr_is_fn_var); free(val_type); free(def_insn); free(builtin_id);
                free(has_dec_skip); free(f32_const_ok); free(f32_const_val); free(f32_clamp01_const);
                free(u32_const_ok); free(u32_const_val); free(u32_non_store); free(bwd_taint); free(fwd_taint);
                free(is_fclamp01); free(is_safe_samp); free(is_wl_alu); free(is_real_alu); free(relaxed); free(kept);
                return true;
            }
        }
    }

    free(insns); free(is_f32_scalar); free(is_f32_vec); free(is_f32_any); free(is_u32_ty); free(is_u32_val);
    free(int_ty_words); free(int_val_words); free(is_depth_img_ty); free(ptr_sc); free(ptr_pointee);
    free(var_sc); free(var_elem_ty); free(ptr_is_fn_var); free(val_type); free(def_insn); free(builtin_id);
    free(has_dec_skip); free(f32_const_ok); free(f32_const_val); free(f32_clamp01_const);
    free(u32_const_ok); free(u32_const_val); free(u32_non_store); free(bwd_taint); free(fwd_taint);
    free(is_fclamp01); free(is_safe_samp); free(is_wl_alu); free(is_real_alu); free(relaxed); free(kept);
    return false;
}

static inline bool spirv_mali_relaxed_fp16(uint32_t **io_words, size_t *io_nwords) {
    return spirv_mali_relaxed_fp16_ex(io_words, io_nwords, NULL);
}
