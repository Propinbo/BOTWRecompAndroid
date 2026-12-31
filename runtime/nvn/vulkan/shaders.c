// GLSL -> SPIR-V (shaderc), descriptor layouts from the SPIR-V itself, translated NVN programs, built-in shaders.
#include <pthread.h>
#include <shaderc/shaderc.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "shaders.h"
#include "shader_cache.h"
#include "shader_pack.h"
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#ifdef __ANDROID__
#include <stdatomic.h>
#endif

void vk_shaders_init(void) {  // (compilers are per thread: check shaderc works at all)
    shaderc_compiler_t c = shaderc_compiler_initialize();
    if (!c) FATAL("shaderc_compiler_initialize failed\n");
    shaderc_compiler_release(c);
}

static shaderc_shader_kind kind_of(int stage) {
    return stage == STAGE_VERTEX ? shaderc_vertex_shader : stage == STAGE_FRAGMENT ? shaderc_fragment_shader : shaderc_compute_shader;
}

// SPIR-V disk cache: cache/spirv/<hash of stage + source + compile mode>.spv, so a known shader costs a file read instead of a
// GLSL compile (the driver's pipeline cache only covers the step after this one).
#ifndef __ANDROID__  // (Android: shader_cache.h vk_shader_source_hash, which also keys LARECOMP_VK_OPT)
static uint64_t src_hash(const char *src, int stage) {
    uint64_t h = (0xcbf29ce484222325ull ^ (uint64_t)stage) + 3;  // + version of the post-processing (no_contraction)
    for (const char *p = src; *p; p++) { h ^= (uint8_t)*p; h *= 0x100000001B3ull; }
    return h;
}
#endif

static _Atomic uint64_t spirv_misses, spirv_hits;  // (hle/benchmark.c: disk cache misses and hits)
uint64_t vk_spirv_misses(void) { return atomic_load_explicit(&spirv_misses, memory_order_relaxed); }
uint64_t vk_spirv_hits(void) { return atomic_load_explicit(&spirv_hits, memory_order_relaxed); }

static uint32_t *cache_load_loose(uint64_t h, size_t *nwords) {
    char path[320];
    snprintf(path, sizeof path, "%s/%016llx.spv", vk_shader_pack_loose_dir(), (unsigned long long)h);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint32_t *d = n > 20 && n <= 16 * 1024 * 1024 && n % 4 == 0 ? malloc((size_t)n) : NULL;
    if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    if (d && !vk_shader_cache_framed(d, (size_t)n / 4)) {
        LOG("[shader-cache] ignoring malformed entry %016llx; recompiling\n", (unsigned long long)h);
        free(d); d = NULL;
    }
    if (d) *nwords = (size_t)n / 4;
    return d;
}

static uint32_t *cache_load(uint64_t h, size_t *nwords) {
    ShaderPack *pk = vk_shader_pack_global();
    if (pk) {
        size_t sz = 0;
        uint8_t *raw = shader_pack_load(pk, SHADER_PACK_KIND_SPV, h, 0, &sz, NULL, NULL);
        if (raw) {
            if ((sz & 3u) == 0 && vk_shader_cache_framed((const uint32_t *)raw, sz / 4)) {
                *nwords = sz / 4;
                return (uint32_t *)raw;
            }
            free(raw);
        }
        if (!vk_shader_pack_allow_loose_fallback()) return NULL;
        uint32_t *loose = cache_load_loose(h, nwords);
        if (loose) shader_pack_store(pk, SHADER_PACK_KIND_SPV, 0, h, 0, (uint32_t)*nwords, 0, loose, *nwords * 4, false);
        return loose;
    }
    return cache_load_loose(h, nwords);
}

static pthread_once_t cache_dirs_once = PTHREAD_ONCE_INIT;
static void cache_dirs_init(void) { mkdir("cache", 0755); mkdir("cache/spirv", 0755); }
void vk_shader_cache_ensure_dirs(void) { pthread_once(&cache_dirs_once, cache_dirs_init); }
uint32_t *vk_spirv_load_cached(uint64_t h, size_t *nwords) {
    if (getenv("LARECOMP_VK_NO_SPIRV_CACHE") != NULL) return NULL;
    return cache_load(h, nwords);
}
bool vk_spirv_has_cached(uint64_t h) {
    if (!h || getenv("LARECOMP_VK_NO_SPIRV_CACHE") != NULL) return false;
    ShaderPack *pk = vk_shader_pack_global();
    if (pk) {
        if (shader_pack_has(pk, SHADER_PACK_KIND_SPV, h, 0)) return true;
        if (!vk_shader_pack_allow_loose_fallback()) return false;
    }
    char path[320];
    snprintf(path, sizeof path, "%s/%016llx.spv", vk_shader_pack_loose_dir(), (unsigned long long)h);
#ifdef _WIN32
    return _access(path, 4) == 0;
#else
    return access(path, R_OK) == 0;
#endif
}

static void cache_store(uint64_t h, const uint32_t *spv, size_t nwords) {
    ShaderPack *pk = vk_shader_pack_global();
    if (pk) {
        shader_pack_store(pk, SHADER_PACK_KIND_SPV, 0, h, 0, (uint32_t)nwords, 0, spv, nwords * 4, false);
        return;
    }
    pthread_once(&cache_dirs_once, cache_dirs_init);
    char path[64], tmp[80];
    snprintf(path, sizeof path, "cache/spirv/%016llx.spv", (unsigned long long)h);
    snprintf(tmp, sizeof tmp, "%s.%llx", path, (unsigned long long)(uintptr_t)&cache_dirs_once ^ (unsigned long long)(uintptr_t)spv);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    bool ok = fwrite(spv, 4, nwords, f) == nwords;
    if (fclose(f) != 0) ok = false;
    if (!ok || rename(tmp, path) != 0) remove(tmp);  // (another thread may have stored it first)
}

// Vertex shaders: every float add/sub/mul/div/fma gets NoContraction, so no compiler fuses or splits them. Depth
// pre-pass and colour pass are different shaders computing the same position, and the colour pass tests EQUAL:
// any difference in fusing leaves holes (foliage flickered black). GLSL's `precise gl_Position` only covers what
// glslang traces back from the position, which the translated register code defeats.
static bool float_arith(const uint32_t *w, uint32_t wc, uint32_t op) {
    switch (op) {
    case 127: case 129: case 131: case 133: case 136:  // FNegate FAdd FSub FMul FDiv
    case 142: case 143: case 144: case 145: case 146: case 148:  // vector/matrix products, Dot
        return true;
    case 12: return wc >= 5 && w[4] == 50;  // ExtInst GLSL.std.450 Fma
    default: return false;
    }
}

static uint32_t *no_contraction(uint32_t *spv, size_t *nwords) {
    enum { OP_DECORATE = 71, DEC_NO_CONTRACTION = 42 };
    size_t n = *nwords, insert = 0, count = 0;
    uint32_t bound = spv[3];
    uint8_t *done = calloc(bound, 1);  // already decorated (glslang does it for what it traces from precise)
    if (!done) return spv;
    for (size_t i = 5; i < n;) {
        uint32_t wc = spv[i] >> 16, op = spv[i] & 0xFFFF;
        if (!wc) break;
        if (!insert && op >= 19 && op <= 39) insert = i;  // first type declaration: end of the annotations
        if (op == OP_DECORATE && wc >= 3 && spv[i + 2] == DEC_NO_CONTRACTION && spv[i + 1] < bound) done[spv[i + 1]] = 1;
        i += wc;
    }
    for (size_t i = 5; i < n;) {
        uint32_t wc = spv[i] >> 16, op = spv[i] & 0xFFFF;
        if (!wc) break;
        if (float_arith(spv + i, wc, op) && spv[i + 2] < bound && !done[spv[i + 2]]) count++;
        i += wc;
    }
    if (!insert || !count) { free(done); return spv; }
    uint32_t *out = malloc((n + count * 3) * 4);
    if (!out) { free(done); return spv; }
    memcpy(out, spv, insert * 4);
    size_t o = insert;
    for (size_t i = 5; i < n;) {
        uint32_t wc = spv[i] >> 16, op = spv[i] & 0xFFFF;
        if (!wc) break;
        if (float_arith(spv + i, wc, op) && spv[i + 2] < bound && !done[spv[i + 2]]) {
            done[spv[i + 2]] = 1;
            out[o++] = 3u << 16 | OP_DECORATE;
            out[o++] = spv[i + 2];  // result id
            out[o++] = DEC_NO_CONTRACTION;
        }
        i += wc;
    }
    memcpy(out + o, spv + insert, (n - insert) * 4);
    *nwords = o + (n - insert);
    free(done);
    free(spv);
    return out;
}

// SPIR-V words of src, or NULL (error logged with the source). *nwords set on success. Thread-safe: one shaderc
// compiler per thread (a shared one behind a lock serialised all the pipeline workers).
// No spirv-opt by default: it rewrote the depth pre-pass and colour-pass vertex shaders differently enough that
// their depths stopped matching (EQUAL test: black holes in foliage), and it was most of the compile time; the
// driver optimises anyway. LARECOMP_VK_OPT=1 turns it back on (experiments).
// Debug names (OpSource, OpSourceExtension, OpName, OpMemberName, OpString, OpLine, OpNoLine, OpModuleProcessed):
// glslang writes one for every register variable, ~16 % of a translated shader's SPIR-V, read by no driver
// (SavageWindRecomp's).
static void strip_names(uint32_t *spv, size_t *nwords) {
    size_t o = 5;
    for (size_t i = 5; i < *nwords;) {
        uint32_t wc = spv[i] >> 16, op = spv[i] & 0xFFFF;
        if (!wc || i + wc > *nwords) return;  // (malformed: left as it is from here)
        bool name = op == 3 || op == 4 || op == 5 || op == 6 || op == 7 || op == 8 || op == 317 || op == 330;
        if (!name) { memmove(spv + o, spv + i, wc * 4); o += wc; }
        i += wc;
    }
    *nwords = o;
}

uint32_t *vk_glsl_to_spirv_ex(const char *src, int stage, const char *name, size_t *nwords, uint64_t *out_hash) {
    bool optimized = getenv("LARECOMP_VK_OPT") != NULL;
#ifdef __ANDROID__
    uint64_t h = vk_shader_source_hash(src, stage, optimized);
    uint32_t api = g_vk.api ? g_vk.api : VK_API_VERSION_1_3;  // (0: no device yet - as 1.3)
    if (api < VK_API_VERSION_1_3) h ^= (uint64_t)api << 32;  // (older SPIR-V for a device below 1.3, below)
#else
    uint64_t h = src_hash(src, stage);
#endif
    if (out_hash) *out_hash = h;
    bool nocache = getenv("LARECOMP_VK_NO_SPIRV_CACHE") != NULL;
    uint32_t *out = nocache ? NULL : cache_load(h, nwords);
    if (out) atomic_fetch_add_explicit(&spirv_hits, 1, memory_order_relaxed);
    else atomic_fetch_add_explicit(&spirv_misses, 1, memory_order_relaxed);
    if (out) return out;
    static __thread shaderc_compiler_t comp;
    if (!comp) comp = shaderc_compiler_initialize();
    shaderc_compile_options_t o = shaderc_compile_options_initialize();
#ifdef __ANDROID__  // (SPIR-V 1.6 for 1.3; 1.5 / 1.3 for a device below it, device.c COMPAT_EXT)
    shaderc_compile_options_set_target_env(o, shaderc_target_env_vulkan,
                                           api >= VK_API_VERSION_1_3 ? shaderc_env_version_vulkan_1_3
                                           : api >= VK_API_VERSION_1_2 ? shaderc_env_version_vulkan_1_2
                                                                            : shaderc_env_version_vulkan_1_1);
#else
    shaderc_compile_options_set_target_env(o, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
#endif
    shaderc_compile_options_set_optimization_level(o, optimized ? shaderc_optimization_level_performance
                                                                                  : shaderc_optimization_level_zero);
#ifdef __ANDROID__
    uint64_t fpcr = vk_fp_host("shaderc");  // (FPCR 0: device.c vk_fp_host)
#endif
    shaderc_compilation_result_t r = shaderc_compile_into_spv(comp, src, strlen(src), kind_of(stage), name, "main", o);
#ifdef __ANDROID__
    vk_fp_put(fpcr);
#endif
    shaderc_compile_options_release(o);
    if (!r) { LOG("[shader] %s: compiler returned no result\n", name); return NULL; }
    if (shaderc_result_get_compilation_status(r) != shaderc_compilation_status_success) {
        static int nlog;
        if (nlog++ < 20) LOG("[shader] %s: GLSL compile failed:\n%s\n%s\n", name, shaderc_result_get_error_message(r), src);
    } else {
        size_t n = shaderc_result_get_length(r);
        out = malloc(n);
        if (!out) {
            LOG("[shader] %s: cannot allocate %zu SPIR-V bytes\n", name, n);
            shaderc_result_release(r);
            return NULL;
        }
        memcpy(out, shaderc_result_get_bytes(r), n);
        *nwords = n / 4;
        strip_names(out, nwords);
        if (stage == STAGE_VERTEX) out = no_contraction(out, nwords);
        if (!nocache) cache_store(h, out, *nwords);
    }
    shaderc_result_release(r);
    return out;
}

void *vk_shaderc_worker_create(void **out_opts) {
    shaderc_compiler_t c = shaderc_compiler_initialize();
    if (!c) return NULL;
    shaderc_compile_options_t o = shaderc_compile_options_initialize();
    if (!o) {
        shaderc_compiler_release(c);
        return NULL;
    }
    bool optimized = getenv("LARECOMP_VK_OPT") != NULL;
#ifdef __ANDROID__
    uint32_t api = g_vk.api ? g_vk.api : VK_API_VERSION_1_3;
    shaderc_compile_options_set_target_env(o, shaderc_target_env_vulkan,
                                           api >= VK_API_VERSION_1_3 ? shaderc_env_version_vulkan_1_3
                                           : api >= VK_API_VERSION_1_2 ? shaderc_env_version_vulkan_1_2
                                                                       : shaderc_env_version_vulkan_1_1);
#else
    shaderc_compile_options_set_target_env(o, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
#endif
    shaderc_compile_options_set_optimization_level(o, optimized ? shaderc_optimization_level_performance
                                                                : shaderc_optimization_level_zero);
    if (out_opts) *out_opts = (void *)o;
    else shaderc_compile_options_release(o);
    return (void *)c;
}

void vk_shaderc_worker_destroy(void *comp, void *opts) {
    if (opts) shaderc_compile_options_release((shaderc_compile_options_t)opts);
    if (comp) shaderc_compiler_release((shaderc_compiler_t)comp);
}

uint32_t *vk_glsl_to_spirv_worker(void *comp_ptr, void *opts_ptr, const char *src, int stage, const char *name,
                                  size_t *nwords, uint64_t *out_hash) {
    if (!comp_ptr || !opts_ptr || !src || !nwords) return NULL;
    bool optimized = getenv("LARECOMP_VK_OPT") != NULL;
#ifdef __ANDROID__
    uint64_t h = vk_shader_source_hash(src, stage, optimized);
    uint32_t api = g_vk.api ? g_vk.api : VK_API_VERSION_1_3;
    if (api < VK_API_VERSION_1_3) h ^= (uint64_t)api << 32;
#else
    uint64_t h = src_hash(src, stage);
#endif
    if (out_hash) *out_hash = h;
    bool nocache = getenv("LARECOMP_VK_NO_SPIRV_CACHE") != NULL;
    uint32_t *out = nocache ? NULL : cache_load(h, nwords);
    if (out) {
        atomic_fetch_add_explicit(&spirv_hits, 1, memory_order_relaxed);
        return out;
    }
    atomic_fetch_add_explicit(&spirv_misses, 1, memory_order_relaxed);
#ifdef __ANDROID__
    uint64_t fpcr = vk_fp_host("shaderc");
#endif
    shaderc_compilation_result_t r = shaderc_compile_into_spv(
        (shaderc_compiler_t)comp_ptr, src, strlen(src), kind_of(stage), name, "main",
        (shaderc_compile_options_t)opts_ptr);
#ifdef __ANDROID__
    vk_fp_put(fpcr);
#endif
    if (!r) return NULL;
    if (shaderc_result_get_compilation_status(r) == shaderc_compilation_status_success) {
        size_t n = shaderc_result_get_length(r);
        out = malloc(n);
        if (out) {
            memcpy(out, shaderc_result_get_bytes(r), n);
            *nwords = n / 4;
            strip_names(out, nwords);
            if (stage == STAGE_VERTEX) out = no_contraction(out, nwords);
            if (!nocache) cache_store(h, out, *nwords);
        }
    }
    shaderc_result_release(r);
    return out;
}

uint32_t *vk_glsl_to_spirv(const char *src, int stage, const char *name, size_t *nwords) {
    return vk_glsl_to_spirv_ex(src, stage, name, nwords, NULL);
}

VkShaderModule vk_module(const uint32_t *spv, size_t nwords) {
    VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = nwords * 4, .pCode = spv};
    VkShaderModule m;
    extern long long vk_mnow(void);
    extern void vk_mgrow_add(int what, long long since);
    long long mg0 = vk_mnow();
    VkResult result = vkCreateShaderModule(g_vk.dev, &ci, NULL, &m);
    vk_mgrow_add(0, mg0);  // (exec.c MG_MODULE)
    if (result != VK_SUCCESS) LOG("[shader] vkCreateShaderModule failed: %d (%zu words)\n", result, nwords);
    return result == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

VkShaderModule vk_compile_glsl(const char *src, int stage, const char *name) {
    size_t n;
    uint32_t *spv = vk_glsl_to_spirv(src, stage, name, &n);
    if (!spv) return VK_NULL_HANDLE;
    VkShaderModule m = vk_module(spv, n);
    free(spv);
    return m;
}

// ================================================================== reflection
// Just enough SPIR-V parsing to list the descriptor bindings a module declares (set, binding, type).
enum { OP_TYPE_IMAGE = 25, OP_TYPE_SAMPLER = 26, OP_TYPE_SAMPLED_IMAGE = 27, OP_TYPE_ARRAY = 28, OP_TYPE_RUNTIME_ARRAY = 29,
       OP_TYPE_STRUCT = 30, OP_TYPE_POINTER = 32, OP_VARIABLE = 59, OP_DECORATE = 71 };
enum { DEC_BLOCK = 2, DEC_BUFFER_BLOCK = 3, DEC_BINDING = 33, DEC_SET = 34 };
enum { DIM_SUBPASS_DATA = 6 };  // (OpTypeImage's Dim: subpassInput, LARECOMP_FEEDBACK_INPUT_ATT)
enum { SC_UNIFORM_CONSTANT = 0, SC_UNIFORM = 2, SC_STORAGE_BUFFER = 12 };

int vk_reflect(const uint32_t *spv, size_t n, VkBindingInfo *out, int max) {
    if (n < 5 || spv[0] != 0x07230203) return 0;
    uint32_t bound = spv[3];
    int32_t *binding = malloc(bound * sizeof *binding), *set = malloc(bound * sizeof *set);
    uint8_t *flags = calloc(bound, 1);    // 1 Block, 2 BufferBlock, 4 image with Dim SubpassData
    uint32_t *op = calloc(bound, sizeof *op), *ref = calloc(bound, sizeof *ref), *sc = calloc(bound, sizeof *sc);
    for (uint32_t i = 0; i < bound; i++) binding[i] = set[i] = -1;
    for (size_t i = 5; i < n;) {
        uint32_t wc = spv[i] >> 16, o = spv[i] & 0xFFFF;
        if (!wc) break;
        const uint32_t *w = spv + i;
        if (o == OP_DECORATE && wc >= 3 && w[1] < bound) {
            if (w[2] == DEC_BINDING && wc >= 4) binding[w[1]] = (int32_t)w[3];
            else if (w[2] == DEC_SET && wc >= 4) set[w[1]] = (int32_t)w[3];
            else if (w[2] == DEC_BLOCK) flags[w[1]] |= 1;
            else if (w[2] == DEC_BUFFER_BLOCK) flags[w[1]] |= 2;
        } else if ((o == OP_TYPE_IMAGE || o == OP_TYPE_SAMPLER || o == OP_TYPE_SAMPLED_IMAGE || o == OP_TYPE_STRUCT) && wc >= 2 && w[1] < bound) {
            op[w[1]] = o;
            if (o == OP_TYPE_IMAGE && wc >= 4 && w[3] == DIM_SUBPASS_DATA) flags[w[1]] |= 4;  // (subpassInput: an input attachment)
        } else if ((o == OP_TYPE_ARRAY || o == OP_TYPE_RUNTIME_ARRAY) && wc >= 3 && w[1] < bound) {
            op[w[1]] = o;
            ref[w[1]] = w[2];
        } else if (o == OP_TYPE_POINTER && wc >= 4 && w[1] < bound) {
            op[w[1]] = o;
            sc[w[1]] = w[2];
            ref[w[1]] = w[3];
        } else if (o == OP_VARIABLE && wc >= 4 && w[2] < bound && w[1] < bound) {
            op[w[2]] = o;
            ref[w[2]] = w[1];  // pointer type
            sc[w[2]] = w[3];
        }
        i += wc;
    }
    int cnt = 0;
    for (uint32_t id = 0; id < bound && cnt < max; id++) {
        if (op[id] != OP_VARIABLE || binding[id] < 0) continue;
        uint32_t t = ref[ref[id]];  // pointee
        while (t < bound && (op[t] == OP_TYPE_ARRAY || op[t] == OP_TYPE_RUNTIME_ARRAY)) t = ref[t];
        VkDescriptorType dt;
        if (t >= bound) continue;
        if (op[t] == OP_TYPE_SAMPLED_IMAGE) dt = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        else if (op[t] == OP_TYPE_IMAGE) dt = (flags[t] & 4) ? VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        else if (op[t] == OP_TYPE_SAMPLER) dt = VK_DESCRIPTOR_TYPE_SAMPLER;
        else if (op[t] == OP_TYPE_STRUCT && (sc[id] == SC_STORAGE_BUFFER || (flags[t] & 2))) dt = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        else if (op[t] == OP_TYPE_STRUCT && sc[id] == SC_UNIFORM) dt = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        else continue;
        out[cnt++] = (VkBindingInfo){(uint32_t)(set[id] < 0 ? 0 : set[id]), (uint32_t)binding[id], dt};
    }
    free(binding); free(set); free(flags); free(op); free(ref); free(sc);
    return cnt;
}

VkDescriptorSetLayout vk_set_layout(const VkBindingInfo *b, int n, uint32_t set, VkShaderStageFlags stages) {
    VkDescriptorSetLayoutBinding lb[96];
    uint32_t k = 0;
    for (int i = 0; i < n && k < 96; i++)
        if (b[i].set == set) {
            VkShaderStageFlags sf = b[i].type == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT ? VK_SHADER_STAGE_FRAGMENT_BIT : stages;
            lb[k++] = (VkDescriptorSetLayoutBinding){b[i].binding, b[i].type, 1, sf, NULL};
        }
    VkDescriptorSetLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = k, .pBindings = lb};
    VkDescriptorSetLayout l;
    VK_CHECK(vkCreateDescriptorSetLayout(g_vk.dev, &ci, NULL, &l));
    return l;
}

// ================================================================== built-in shaders
static const char *builtin_src(const char *name, int *stage) {
    if (!strcmp(name, "present.vert")) {
        *stage = STAGE_VERTEX;
        // pv[0].x: flip (lower-left origin), pv[0].y: turn a quarter (1: ROTATE_270 / 0x8, 2: ROTATE_90 / 0x2,
        // device.c pre-rotation), pv[1]: uv crop (origin, size). Fullscreen triangle; Vulkan NDC y points down.
        // Rotate portrait p -> logical landscape u FIRST, then apply source flip_y on logical landscape u.y.
        return "#version 450\n"
               "layout(push_constant) uniform P { vec4 a; vec4 crop; } pc;\n"
               "layout(location = 0) out vec2 uv;\n"
               "void main() {\n"
               "  vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
               "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
               "  vec2 u = pc.a.y > 1.5 ? vec2(p.y, 1.0 - p.x) : pc.a.y > 0.5 ? vec2(1.0 - p.y, p.x) : p;\n"
               "  if (pc.a.x > 0.5) u.y = 1.0 - u.y;\n"
               "  uv = pc.crop.xy + u * pc.crop.zw;\n"
               "}\n";
    }
    if (!strcmp(name, "present.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D t;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 crop; vec4 f0; vec4 f1; } pc;\n"
               "layout(location = 0) in vec2 uv;\n"
               "layout(location = 0) out vec4 o;\n"
               "vec3 srgbToLin(vec3 c) {\n"
               "  vec3 lo = c / 12.92;\n"
               "  vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.04045)));\n"
               "}\n"
               "vec3 linToSrgb(vec3 c) {\n"
               "  vec3 lo = c * 12.92;\n"
               "  vec3 hi = 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055;\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.0031308)));\n"
               "}\n"
               "float sdrToDisp22Scalar(float c) {\n"
               "  float x = clamp(c, 0.0, 1.0);\n"
               "  float q = sqrt(sqrt(x));\n"
               "  float lo = x * x * (q * (523.319188 + q * (-1003.980516 + 1537.665662 * q)));\n"
               "  float u = q - 1.0;\n"
               "  float hi = x * (1.0 + u * (-0.1020385 + u * (0.4901741 + u * (3.9910403 + u * (9.0610167 + 9.211117 * u)))));\n"
               "  return clamp(x > 0.0031308 ? hi : lo, 0.0, 1.0);\n"
               "}\n"
               "vec3 applyColorAdj(vec3 c, bool isLin) {\n"
               "  if (abs(pc.f1.y - 1.0) < 1e-4 && abs(pc.f1.z - 1.0) < 1e-4 && abs(pc.f1.w - 1.0) < 1e-4) return c;\n"
               "  float l = max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 0.0);\n"
               "  vec3 x = mix(vec3(l), c, pc.f1.y);\n"
               "  if (isLin) {\n"
               "    float y0 = max(dot(x, vec3(0.2126, 0.7152, 0.0722)), 0.0);\n"
               "    if (y0 > 1e-6) {\n"
               "      float y1 = y0;\n"
               "      if (abs(pc.f1.z - 1.0) > 1e-4) y1 = 0.18 * pow(max(y1 / 0.18, 1e-6), pc.f1.z);\n"
               "      if (abs(pc.f1.w - 1.0) > 1e-4) y1 = pow(max(y1, 1e-6), pc.f1.w);\n"
               "      x *= (y1 / y0);\n"
               "    }\n"
               "    return x;\n"
               "  }\n"
               "  x = (x - 0.5) * pc.f1.z + 0.5;\n"
               "  return pow(clamp(x, 0.0, 1.0), vec3(pc.f1.w));\n"
               "}\n"
               "vec3 pqOetf(vec3 L) {\n"
               "  vec3 x = clamp(L, 0.0, 1.0);\n"
               "  vec3 lm = mix(vec3(0.0), exp2(0.1593017578125 * log2(max(x, vec3(1e-10)))), greaterThan(x, vec3(0.0)));\n"
               "  vec3 num = vec3(0.8359375) + 18.8515625 * lm;\n"
               "  vec3 den = vec3(1.0) + 18.6875 * lm;\n"
               "  return mix(vec3(0.0), exp2(78.84375 * log2(max(num / den, vec3(1e-10)))), greaterThan(x, vec3(0.0)));\n"
               "}\n"
               "void main() {\n"
               "  vec3 c = texture(t, uv).rgb;\n"
               "  if (pc.f0.x < 0.5) {\n"
               "    if (pc.f0.y > 0.5) {\n"
               "      if (pc.f1.y > 0.0) c = applyColorAdj(c, true);\n"
               "      vec3 enc = linToSrgb(clamp(c, 0.0, 1.0));\n"
               "      float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
               "      float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
               "      vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), enc);\n"
               "      o = vec4(clamp(enc + vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask, 0.0, 1.0), 1.0);\n"
               "      return;\n"
               "    }\n"
               "    if (pc.f1.y > 0.0) c = applyColorAdj(c, false);\n"
               "    o = vec4(c, 1.0);\n"
               "    return;\n"
               "  }\n"
               "  c = clamp(c, vec3(-65504.0), vec3(65504.0));\n"
               "  if (pc.f0.y <= 0.5) c = srgbToLin(max(c, 0.0));\n"
               "  if (pc.f1.y > 0.0) c = applyColorAdj(c, true);\n"
               "  if (pc.f0.x > 2.5) {\n"
               "    // VK_HDR_SC_SDR_P3: 10-bit / 8-bit DISPLAY_P3_NONLINEAR_EXT (NO sdrToDisp22; pure sRGB/P3 OETF)\n"
               "    vec3 p3 = clamp(vec3(\n"
               "      0.8224620 * c.r + 0.1775380 * c.g,\n"
               "      0.0331942 * c.r + 0.9668058 * c.g,\n"
               "      0.0170826 * c.r + 0.0723974 * c.g + 0.9105200 * c.b), 0.0, 1.0);\n"
               "    vec3 enc = linToSrgb(p3);\n"
               "    float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
               "    float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
               "    vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), enc);\n"
               "    o = vec4(clamp(enc + vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask, 0.0, 1.0), 1.0);\n"
               "    return;\n"
               "  }\n"
               "  // HDR10 PQ / scRGB: luminance-ratio display-2.2 toe preserves extended Rec.709 hue & negative channels\n"
               "  float Y = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
               "  if (Y > 1e-6 && Y < 1.0) c *= (sdrToDisp22Scalar(Y) / Y);\n"
               "  float pw = max(pc.f0.z, 1.0);\n"
               "  float peakRatio = max(pc.f0.w / pw, 1.0);\n"
               "  float maxC = max(c.r, max(c.g, c.b));\n"
               "  if (maxC > peakRatio) c *= (peakRatio / maxC);\n"
               "  if (pc.f0.x < 1.5) {\n"
               "    vec3 c20 = max(vec3(\n"
               "      dot(c, vec3(0.6274039, 0.3292830, 0.0433131)),\n"
               "      dot(c, vec3(0.0690973, 0.9195404, 0.0113623)),\n"
               "      dot(c, vec3(0.0163914, 0.0880133, 0.8955953))), 0.0);\n"
               "    vec3 pq = pqOetf(c20 * (pw / 10000.0));\n"
               "    float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
               "    float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
               "    vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), pq);\n"
               "    vec3 dither = vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask;\n"
               "    o = vec4(clamp(pq + dither, 0.0, 1.0), 1.0);\n"
               "  } else {\n"
               "    float scrgbScale = pc.f1.x > 0.0 ? pc.f1.x : (pw / 80.0);\n"
               "    o = vec4(c * scrgbScale, 1.0);\n"
               "  }\n"
               "}\n";
    }
    if (!strcmp(name, "scene_copy.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D t0;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "void main() { o = textureLod(t0, gl_FragCoord.xy * pc.a.xy, 0.0); }\n";
    }
    // Pre-upscale AFBC-safe Morphological Silhouette Edge AA (exec.c scene_upscale):
    // pc.a = (1/w, 1/h, w, h), pc.b.x = pq_scale (> 0 for linear HDR FP16, 0 for SDR).
    // Preserves low-contrast interior textures and 1px/2x2/3x3 sparks bit-identically while smoothing
    // high-contrast geometric stair-steps with Karis inverse-luma HDR weighting.
    if (!strcmp(name, "edge_aa.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 310 es\n"
               "precision mediump float;\n"
               "precision highp int;\n"
               "layout(set = 0, binding = 0) uniform highp sampler2D t0;\n"
               "layout(push_constant) uniform P { highp vec4 a; highp vec4 b; } pc;\n"
               "layout(location = 0) out highp vec4 o;\n"
               "float lum(highp vec3 c, highp float pqScale) {\n"
               "  highp float l = max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 0.0);\n"
               "  if (pqScale > 0.0) {\n"
               "    highp float y = l * (pqScale * 71.42857);\n"
               "    return sqrt(y / (y + 1.0));\n"
               "  }\n"
               "  if (pqScale < 0.0) return sqrt(min(l, 1.0));\n"
               "  return min(l, 1.0);\n"
               "}\n"
               "highp vec4 tx(ivec2 p) { return texelFetch(t0, clamp(p, ivec2(0), ivec2(pc.a.zw) - 1), 0); }\n"
               "void main() {\n"
               "  ivec2 p = ivec2(gl_FragCoord.xy);\n"
               "  highp float pqScale = pc.b.x;\n"
               "  highp vec4 cM = tx(p);\n"
               "  highp vec4 cN = tx(p + ivec2(0, -1));\n"
               "  highp vec4 cS = tx(p + ivec2(0, 1));\n"
               "  highp vec4 cW = tx(p + ivec2(-1, 0));\n"
               "  highp vec4 cE = tx(p + ivec2(1, 0));\n"
               "  float lM = lum(cM.rgb, pqScale);\n"
               "  float lN = lum(cN.rgb, pqScale), lS = lum(cS.rgb, pqScale);\n"
               "  float lW = lum(cW.rgb, pqScale), lE = lum(cE.rgb, pqScale);\n"
               "  float lMin = min(lM, min(min(lN, lS), min(lW, lE)));\n"
               "  float lMax = max(lM, max(max(lN, lS), max(lW, lE)));\n"
               "  float range = lMax - lMin;\n"
               "  if (range < max(0.125, lMax * 0.22)) { o = cM; return; }\n"
               "  if ((lN < lM && lS < lM && lE < lM && lW < lM) ||\n"
               "      (lN > lM && lS > lM && lE > lM && lW > lM)) { o = cM; return; }\n"
               "  float lNW = lum(tx(p + ivec2(-1, -1)).rgb, pqScale);\n"
               "  float lNE = lum(tx(p + ivec2(1, -1)).rgb, pqScale);\n"
               "  float lSW = lum(tx(p + ivec2(-1, 1)).rgb, pqScale);\n"
               "  float lSE = lum(tx(p + ivec2(1, 1)).rgb, pqScale);\n"
               "  float edgeH = abs(lN + lS - 2.0 * lM) * 2.0 + abs(lNW + lSW - 2.0 * lW) + abs(lNE + lSE - 2.0 * lE);\n"
               "  float edgeV = abs(lE + lW - 2.0 * lM) * 2.0 + abs(lNW + lNE - 2.0 * lN) + abs(lSW + lSE - 2.0 * lS);\n"
               "  bool isHoriz = edgeH >= edgeV;\n"
               "  float lNeg = isHoriz ? lN : lW, lPos = isHoriz ? lS : lE;\n"
               "  float gNeg = abs(lNeg - lM), gPos = abs(lPos - lM);\n"
               "  bool dirPos = gPos >= gNeg;\n"
               "  float grad = dirPos ? gPos : gNeg;\n"
               "  if (grad < 0.125 || grad < range * 0.40) { o = cM; return; }\n"
               "  float lSteep = dirPos ? lPos : lNeg;\n"
               "  highp vec4 cSteep = isHoriz ? (dirPos ? cS : cN) : (dirPos ? cE : cW);\n"
               "  float lEdge = 0.5 * (lM + lSteep);\n"
               "  float gradThresh = 0.25 * grad;\n"
               "  ivec2 stepPerp = isHoriz ? ivec2(0, dirPos ? 1 : -1) : ivec2(dirPos ? 1 : -1, 0);\n"
               "  ivec2 stepTan = isHoriz ? ivec2(1, 0) : ivec2(0, 1);\n"
               "  bool doneNeg = false, donePos = false;\n"
               "  float distNeg = 4.0, distPos = 4.0, endNeg = 0.0, endPos = 0.0;\n"
               "  for (int s = 1; s <= 3; s++) {\n"
               "    float fs = float(s);\n"
               "    if (!doneNeg) {\n"
               "      ivec2 pNeg = p - s * stepTan;\n"
               "      float l0 = lum(tx(pNeg).rgb, pqScale);\n"
               "      float l1 = lum(tx(pNeg + stepPerp).rgb, pqScale);\n"
               "      float d = 0.5 * (l0 + l1) - lEdge;\n"
               "      if (abs(d) >= gradThresh) { endNeg = d; distNeg = fs; doneNeg = true; }\n"
               "    }\n"
               "    if (!donePos) {\n"
               "      ivec2 pPos = p + s * stepTan;\n"
               "      float l0 = lum(tx(pPos).rgb, pqScale);\n"
               "      float l1 = lum(tx(pPos + stepPerp).rgb, pqScale);\n"
               "      float d = 0.5 * (l0 + l1) - lEdge;\n"
               "      if (abs(d) >= gradThresh) { endPos = d; distPos = fs; donePos = true; }\n"
               "    }\n"
               "    if (doneNeg && donePos) break;\n"
               "  }\n"
               "  if (!doneNeg && !donePos) { o = cM; return; }\n"
               "  if (doneNeg && donePos && ((endNeg < 0.0) == (endPos < 0.0))) { o = cM; return; }\n"
               "  bool centerNeg = (lM - lEdge) < 0.0;\n"
               "  bool useNeg = !donePos || (doneNeg && (distNeg < distPos || (distNeg == distPos && ((endNeg < 0.0) != centerNeg))));\n"
               "  float endChosen = useNeg ? endNeg : endPos;\n"
               "  if ((endChosen < 0.0) == centerNeg) { o = cM; return; }\n"
               "  float dMin = useNeg ? distNeg : distPos;\n"
               "  float edgeBlend = clamp(0.5 - (dMin - 0.5) / (distNeg + distPos), 0.0, 0.5);\n"
               "  if (edgeBlend <= 0.0) { o = cM; return; }\n"
               "  if (pqScale > 0.0) {\n"
               "    highp float linM = max(dot(cM.rgb, vec3(0.2126, 0.7152, 0.0722)), 0.0);\n"
               "    highp float linO = max(dot(cSteep.rgb, vec3(0.2126, 0.7152, 0.0722)), 0.0);\n"
               "    highp float wM = (1.0 - edgeBlend) / (1.0 + linM);\n"
               "    highp float wO = edgeBlend / (1.0 + linO);\n"
               "    o = vec4((cM.rgb * wM + cSteep.rgb * wO) / max(wM + wO, 1e-6), cM.a);\n"
               "  } else {\n"
               "    o = vec4(mix(cM.rgb, cSteep.rgb, edgeBlend), cM.a);\n"
               "  }\n"
               "}\n";
    }
    if (!strcmp(name, "present_a.frag")) {  // (debug pass dumps: alpha kept)
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D t;\n"
               "layout(location = 0) in vec2 uv;\n"
               "layout(location = 0) out vec4 o;\n"
               "void main() { o = texture(t, uv); }\n";
    }
    // Settings > Video > "Scaling filter: Bicubic" (exec.c vk_present_draw, only when the final image is scaled up):
    // Catmull-Rom (B = 0, C = 0.5) over the 4x4 texels around uv, in 9 bilinear reads - each pair of middle texels
    // shares one read placed by their weights, so the sampler blends them (Sigg & Hadwiger, GPU Gems 2 ch. 20; written
    // from the formula). Its negative lobes overshoot at hard edges (a light rim around the HUD's text): the result is
    // kept inside the 2x2 texels around uv, so the edge stays steep and no halo is drawn.
    if (!strcmp(name, "present_bicubic.frag") || !strcmp(name, "scene_bicubic.frag")) {
        *stage = STAGE_FRAGMENT;
        // (scene_bicubic: the same as a post pass, for the Upscaler - uv from the pixel, a.xy = 1 / the output's size - with
        // the scene's own alpha)
        const bool scene = !strcmp(name, "scene_bicubic.frag");
#define BICUBIC(IN, HELPERS, UV, OUT) \
        "#version 450\n" \
               "layout(set = 0, binding = 0) uniform sampler2D t;\n" \
               IN \
               "layout(location = 0) out vec4 o;\n" \
               "vec3 rd(float x, float y) { return textureLod(t, vec2(x, y), 0.0).rgb; }\n" \
               HELPERS \
               "void main() {\n" \
               UV \
               "  vec2 size = vec2(textureSize(t, 0)), inv = 1.0 / size;\n" \
               "  vec2 p = uv * size - 0.5, c = floor(p), f = p - c;\n" \
               "  vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));\n" \
               "  vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);\n" \
               "  vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));\n" \
               "  vec2 w3 = f * f * (-0.5 + 0.5 * f);\n" \
               "  vec2 w12 = w1 + w2;\n" \
               "  vec2 a = (c - 0.5) * inv, m = (c + 0.5 + w2 / w12) * inv, b = (c + 2.5) * inv;\n" \
               "  vec3 r = (rd(a.x, a.y) * w0.x + rd(m.x, a.y) * w12.x + rd(b.x, a.y) * w3.x) * w0.y\n" \
               "         + (rd(a.x, m.y) * w0.x + rd(m.x, m.y) * w12.x + rd(b.x, m.y) * w3.x) * w12.y\n" \
               "         + (rd(a.x, b.y) * w0.x + rd(m.x, b.y) * w12.x + rd(b.x, b.y) * w3.x) * w3.y;\n" \
               /* Exact texel centers via textureLod (no texelFetch + texture mixing and no implicit LOD derivatives across */ \
               /* floor(p) jumps, which flickered on Mali-G720 r49p1 AFBC targets, #784) */ \
               "  vec2 hi = size - 1.0;\n" \
               "  vec2 c0 = (clamp(c, vec2(0.0), hi) + 0.5) * inv;\n" \
               "  vec2 c1 = (clamp(c + 1.0, vec2(0.0), hi) + 0.5) * inv;\n" \
               "  vec3 t00 = rd(c0.x, c0.y), t10 = rd(c1.x, c0.y), t01 = rd(c0.x, c1.y), t11 = rd(c1.x, c1.y);\n" \
               "  vec3 col = clamp(r, min(min(t00, t10), min(t01, t11)), max(max(t00, t10), max(t01, t11)));\n" \
               OUT \
               "}\n"
        return scene ? BICUBIC("layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n", "",
                               "  vec2 uv = gl_FragCoord.xy * pc.a.xy;\n",
                               "  o = vec4(col, textureLod(t, uv, 0.0).a);\n")
                     : BICUBIC("layout(push_constant) uniform P { vec4 a; vec4 crop; vec4 f0; vec4 f1; } pc;\n"
                               "layout(location = 0) in vec2 uv;\n",
                               "vec3 srgbToLin(vec3 c) {\n"
                               "  vec3 lo = c / 12.92;\n"
                               "  vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));\n"
                               "  return mix(lo, hi, greaterThan(c, vec3(0.04045)));\n"
                               "}\n"
                               "vec3 linToSrgb(vec3 c) {\n"
                               "  vec3 lo = c * 12.92;\n"
                               "  vec3 hi = 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055;\n"
                               "  return mix(lo, hi, greaterThan(c, vec3(0.0031308)));\n"
                               "}\n"
                               "float sdrToDisp22Scalar(float c) {\n"
                               "  float x = clamp(c, 0.0, 1.0);\n"
                               "  float q = sqrt(sqrt(x));\n"
                               "  float lo = x * x * (q * (523.319188 + q * (-1003.980516 + 1537.665662 * q)));\n"
                               "  float u = q - 1.0;\n"
                               "  float hi = x * (1.0 + u * (-0.1020385 + u * (0.4901741 + u * (3.9910403 + u * (9.0610167 + 9.211117 * u)))));\n"
                               "  return clamp(x > 0.0031308 ? hi : lo, 0.0, 1.0);\n"
                               "}\n"
                               "vec3 pqOetf(vec3 L) {\n"
                               "  vec3 x = clamp(L, 0.0, 1.0);\n"
                               "  vec3 lm = mix(vec3(0.0), exp2(0.1593017578125 * log2(max(x, vec3(1e-10)))), greaterThan(x, vec3(0.0)));\n"
                               "  vec3 num = vec3(0.8359375) + 18.8515625 * lm;\n"
                               "  vec3 den = vec3(1.0) + 18.6875 * lm;\n"
                               "  return mix(vec3(0.0), exp2(78.84375 * log2(max(num / den, vec3(1e-10)))), greaterThan(x, vec3(0.0)));\n"
                               "}\n",
                               "",
                               "  if (pc.f0.x < 0.5) {\n"
                               "    if (pc.f0.y > 0.5) {\n"
                               "      vec3 enc = linToSrgb(clamp(col, 0.0, 1.0));\n"
                               "      float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
                               "      float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
                               "      vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), enc);\n"
                               "      col = clamp(enc + vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask, 0.0, 1.0);\n"
                               "    }\n"
                               "    o = vec4(col, 1.0);\n"
                               "    return;\n"
                               "  }\n"
                               "  col = clamp(col, vec3(-65504.0), vec3(65504.0));\n"
                               "  if (pc.f0.y <= 0.5) col = srgbToLin(max(col, 0.0));\n"
                               "  if (pc.f0.x > 2.5) {\n"
                               "    vec3 p3 = clamp(vec3(\n"
                               "      0.8224620 * col.r + 0.1775380 * col.g,\n"
                               "      0.0331942 * col.r + 0.9668058 * col.g,\n"
                               "      0.0170826 * col.r + 0.0723974 * col.g + 0.9105200 * col.b), 0.0, 1.0);\n"
                               "    vec3 enc = linToSrgb(p3);\n"
                               "    float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
                               "    float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
                               "    vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), enc);\n"
                               "    o = vec4(clamp(enc + vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask, 0.0, 1.0), 1.0);\n"
                               "    return;\n"
                               "  }\n"
                               "  float Y = dot(col, vec3(0.2126, 0.7152, 0.0722));\n"
                               "  if (Y > 1e-6 && Y < 1.0) col *= (sdrToDisp22Scalar(Y) / Y);\n"
                               "  float pw = max(pc.f0.z, 1.0);\n"
                               "  float peakRatio = max(pc.f0.w / pw, 1.0);\n"
                               "  float maxC = max(col.r, max(col.g, col.b));\n"
                               "  if (maxC > peakRatio) col *= (peakRatio / maxC);\n"
                               "  if (pc.f0.x < 1.5) {\n"
                               "    vec3 c20 = max(vec3(\n"
                               "      dot(col, vec3(0.6274039, 0.3292830, 0.0433131)),\n"
                               "      dot(col, vec3(0.0690973, 0.9195404, 0.0113623)),\n"
                               "      dot(col, vec3(0.0163914, 0.0880133, 0.8955953))), 0.0);\n"
                               "    vec3 pq = pqOetf(c20 * (pw / 10000.0));\n"
                               "    float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
                               "    float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
                               "    vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), pq);\n"
                               "    vec3 dither = vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask;\n"
                               "    o = vec4(clamp(pq + dither, 0.0, 1.0), 1.0);\n"
                               "  } else {\n"
                               "    float scrgbScale = pc.f1.x > 0.0 ? pc.f1.x : (pw / 80.0);\n"
                               "    o = vec4(col * scrgbScale, 1.0);\n"
                               "  }\n");
#undef BICUBIC
    }
    // ---- post passes before the present (Video tab "Anti-aliasing" / "Upscaler"): exec.c vk_present_draw.
    // Each draws a fullscreen triangle into an image the size of its output; push constants: two vec4.
    if (!strcmp(name, "post.vert")) {
        *stage = STAGE_VERTEX;
        return "#version 450\n"
               "void main() {\n"
               "  vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
               "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
               "}\n";
    }
    // FXAA (Video tab "Anti-aliasing"), one pass in the manner of FXAA 3.11's quality path (Timothy Lottes, NVIDIA):
    // the luma contrast around the pixel picks it; the edge's direction is the stronger of the row / column second
    // differences; the edge is walked both ways until its luma leaves the edge's mean, and the pixel is moved across it
    // by how near it is to the nearer end (or by the 3x3 neighbourhood's sub-pixel blend, whichever is more). a = (1 /
    // size, size).
    // The default since 2026-11-16 is a lighter one: the colour math mediump (GLSL ES: RelaxedPrecision, fp16 where the
    // driver does it; texture coordinates highp), FXAA 3.11's default threshold for skipping a pixel (contrast under
    // 1/16 or under 1/8 of its brightest neighbour; it was the "ultra" 1/32, which sent every faint edge down the slow
    // path) and its fastest search, preset 12 (5 steps of 1, 1.5, 2, 4, 12 instead of 10). LARECOMP_FXAA_FULL=1: the
    // previous one below.
    static int fxaa_full = -1;
    if (fxaa_full < 0) fxaa_full = getenv("LARECOMP_FXAA_FULL") && atoi(getenv("LARECOMP_FXAA_FULL")) != 0;
    if (!strcmp(name, "fxaa.frag") && !fxaa_full) {
        *stage = STAGE_FRAGMENT;
        return "#version 310 es\n"
               "precision mediump float;\n"
               "precision highp int;\n"
               "layout(set = 0, binding = 0) uniform highp sampler2D t0;\n"
               "layout(push_constant) uniform P { highp vec4 a; highp vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "float lu(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
               "vec3 at(highp vec2 uv) { return textureLod(t0, uv, 0.0).rgb; }\n"
               "float la(highp vec2 uv) { return lu(at(uv)); }\n"
               "const float steps[5] = float[](1.0, 1.5, 2.0, 4.0, 12.0);\n"
               "void main() {\n"
               "  highp vec2 px = pc.a.xy, uv = gl_FragCoord.xy * px;\n"
               "  vec3 cM = at(uv);\n"
               "  float lM = lu(cM), lN = la(uv + vec2(0.0, -px.y)), lS = la(uv + vec2(0.0, px.y));\n"
               "  float lE = la(uv + vec2(px.x, 0.0)), lW = la(uv + vec2(-px.x, 0.0));\n"
               "  float mx = max(lM, max(max(lN, lS), max(lE, lW))), mn = min(lM, min(min(lN, lS), min(lE, lW)));\n"
               "  float range = mx - mn;\n"
               "  if (range < max(0.0625, mx * 0.125)) { o = vec4(cM, 1.0); return; }\n"
               "  float lNW = la(uv - px), lSE = la(uv + px);\n"
               "  float lNE = la(uv + vec2(px.x, -px.y)), lSW = la(uv + vec2(-px.x, px.y));\n"
               "  float sub = (2.0 * (lN + lS + lE + lW) + lNW + lNE + lSW + lSE) / 12.0;\n"
               "  float subBlend = smoothstep(0.0, 1.0, clamp(abs(sub - lM) / range, 0.0, 1.0));\n"
               "  subBlend = subBlend * subBlend * 0.75;\n"
               "  float hor = 2.0 * abs(lN + lS - 2.0 * lM) + abs(lNE + lSE - 2.0 * lE) + abs(lNW + lSW - 2.0 * lW);\n"
               "  float ver = 2.0 * abs(lE + lW - 2.0 * lM) + abs(lNE + lNW - 2.0 * lN) + abs(lSE + lSW - 2.0 * lS);\n"
               "  bool isH = hor >= ver;\n"
               "  float pL = isH ? lS : lE, nL = isH ? lN : lW;\n"
               "  float pG = abs(pL - lM), nG = abs(nL - lM);\n"
               "  highp float stepLen = isH ? px.y : px.x;\n"
               "  float opp = pL, grad = pG;\n"
               "  if (pG < nG) { stepLen = -stepLen; opp = nL; grad = nG; }\n"
               "  highp vec2 uvE = uv + (isH ? vec2(0.0, stepLen * 0.5) : vec2(stepLen * 0.5, 0.0));\n"
               "  highp vec2 es = isH ? vec2(px.x, 0.0) : vec2(0.0, px.y);\n"
               "  float edgeL = (lM + opp) * 0.5, thr = grad * 0.25;\n"
               "  highp vec2 puv = uvE + es, nuv = uvE - es;\n"
               "  float pD = la(puv) - edgeL, nD = la(nuv) - edgeL;\n"
               "  bool pEnd = abs(pD) >= thr, nEnd = abs(nD) >= thr;\n"
               "  for (int i = 1; i < 5 && !(pEnd && nEnd); i++) {\n"
               "    if (!pEnd) { puv += es * steps[i]; pD = la(puv) - edgeL; pEnd = abs(pD) >= thr; }\n"
               "    if (!nEnd) { nuv -= es * steps[i]; nD = la(nuv) - edgeL; nEnd = abs(nD) >= thr; }\n"
               "  }\n"
               "  highp float pDist = isH ? puv.x - uv.x : puv.y - uv.y, nDist = isH ? uv.x - nuv.x : uv.y - nuv.y;\n"
               "  highp float shortest = min(pDist, nDist);\n"
               "  bool sgn = pDist <= nDist ? pD >= 0.0 : nD >= 0.0;\n"
               "  float edgeBlend = sgn == (lM - edgeL >= 0.0) ? 0.0 : float(0.5 - shortest / (pDist + nDist));\n"
               "  float f = max(subBlend, edgeBlend);\n"
               "  o = vec4(at(uv + (isH ? vec2(0.0, stepLen * f) : vec2(stepLen * f, 0.0))), 1.0);\n"
               "}\n";
    }
    if (!strcmp(name, "fxaa.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D t0;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "float lu(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
               "vec3 at(vec2 uv) { return textureLod(t0, uv, 0.0).rgb; }\n"
               "float la(vec2 uv) { return lu(at(uv)); }\n"
               "const float steps[10] = float[](1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0);\n"
               "void main() {\n"
               "  vec2 px = pc.a.xy, uv = gl_FragCoord.xy * px;\n"
               "  vec3 cM = at(uv);\n"
               "  float lM = lu(cM), lN = la(uv + vec2(0.0, -px.y)), lS = la(uv + vec2(0.0, px.y));\n"
               "  float lE = la(uv + vec2(px.x, 0.0)), lW = la(uv + vec2(-px.x, 0.0));\n"
               "  float mx = max(lM, max(max(lN, lS), max(lE, lW))), mn = min(lM, min(min(lN, lS), min(lE, lW)));\n"
               "  float range = mx - mn;\n"
               "  if (range < max(0.0312, mx * 0.125)) { o = vec4(cM, 1.0); return; }\n"
               "  float lNW = la(uv - px), lSE = la(uv + px);\n"
               "  float lNE = la(uv + vec2(px.x, -px.y)), lSW = la(uv + vec2(-px.x, px.y));\n"
               "  float sub = (2.0 * (lN + lS + lE + lW) + lNW + lNE + lSW + lSE) / 12.0;\n"
               "  float subBlend = smoothstep(0.0, 1.0, clamp(abs(sub - lM) / range, 0.0, 1.0));\n"
               "  subBlend = subBlend * subBlend * 0.75;\n"
               "  float hor = 2.0 * abs(lN + lS - 2.0 * lM) + abs(lNE + lSE - 2.0 * lE) + abs(lNW + lSW - 2.0 * lW);\n"
               "  float ver = 2.0 * abs(lE + lW - 2.0 * lM) + abs(lNE + lNW - 2.0 * lN) + abs(lSE + lSW - 2.0 * lS);\n"
               "  bool isH = hor >= ver;\n"
               "  float pL = isH ? lS : lE, nL = isH ? lN : lW;\n"
               "  float pG = abs(pL - lM), nG = abs(nL - lM);\n"
               "  float stepLen = isH ? px.y : px.x, opp = pL, grad = pG;\n"
               "  if (pG < nG) { stepLen = -stepLen; opp = nL; grad = nG; }\n"
               "  vec2 uvE = uv + (isH ? vec2(0.0, stepLen * 0.5) : vec2(stepLen * 0.5, 0.0));\n"
               "  vec2 es = isH ? vec2(px.x, 0.0) : vec2(0.0, px.y);\n"
               "  float edgeL = (lM + opp) * 0.5, thr = grad * 0.25;\n"
               "  vec2 puv = uvE + es, nuv = uvE - es;\n"
               "  float pD = la(puv) - edgeL, nD = la(nuv) - edgeL;\n"
               "  bool pEnd = abs(pD) >= thr, nEnd = abs(nD) >= thr;\n"
               "  for (int i = 1; i < 10 && !(pEnd && nEnd); i++) {\n"
               "    if (!pEnd) { puv += es * steps[i]; pD = la(puv) - edgeL; pEnd = abs(pD) >= thr; }\n"
               "    if (!nEnd) { nuv -= es * steps[i]; nD = la(nuv) - edgeL; nEnd = abs(nD) >= thr; }\n"
               "  }\n"
               "  float pDist = isH ? puv.x - uv.x : puv.y - uv.y, nDist = isH ? uv.x - nuv.x : uv.y - nuv.y;\n"
               "  float shortest = min(pDist, nDist);\n"
               "  bool sgn = pDist <= nDist ? pD >= 0.0 : nD >= 0.0;\n"
               "  float edgeBlend = sgn == (lM - edgeL >= 0.0) ? 0.0 : 0.5 - shortest / (pDist + nDist);\n"
               "  float f = max(subBlend, edgeBlend);\n"
               "  o = vec4(at(uv + (isH ? vec2(0.0, stepLen * f) : vec2(stepLen * f, 0.0))), 1.0);\n"
               "}\n";
    }
    // SMAA 1x (third_party/smaa, runtime/nvn/smaa_data.c): the reference SMAA.hlsl in its GLSL mode, High preset,
    // with an entry point per pass. a = SMAA_RT_METRICS (1 / size, size). The vertex-stage offset helpers run per
    // pixel here. Luma edges (t0 = colour) -> blending weights (t0 = edges, t1 = area, t2 = search) -> neighbourhood
    // blending (t0 = colour, t1 = weights). Vulkan's texture origin is top-left, as SMAA expects (no flips).
    if (!strncmp(name, "smaa_", 5)) {
        *stage = STAGE_FRAGMENT;
        static char *src[3];
        int k = !strcmp(name, "smaa_edge.frag") ? 0 : !strcmp(name, "smaa_weight.frag") ? 1 : !strcmp(name, "smaa_blend.frag") ? 2 : -1;
        if (k < 0) return NULL;
        if (!src[k]) {
            extern const char smaa_hlsl_src[];
            static const char *head =
                "#version 450\n"
                "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
                "#define SMAA_RT_METRICS pc.a\n"
                "#define SMAA_GLSL_4\n"
                "#define SMAA_PRESET_HIGH\n";
            static const char *mains[3] = {
                "layout(set = 0, binding = 0) uniform sampler2D t0;\n"
                "layout(location = 0) out vec4 o;\n"
                "void main() {\n"
                "  vec2 uv = gl_FragCoord.xy * SMAA_RT_METRICS.xy;\n"
                "  vec4 off[3];\n"
                "  SMAAEdgeDetectionVS(uv, off);\n"
                "  o = vec4(SMAALumaEdgeDetectionPS(uv, off, t0), 0.0, 0.0);\n"
                "}\n",
                "layout(set = 0, binding = 0) uniform sampler2D t0;\n"
                "layout(set = 0, binding = 1) uniform sampler2D t1;\n"
                "layout(set = 0, binding = 2) uniform sampler2D t2;\n"
                "layout(location = 0) out vec4 o;\n"
                "void main() {\n"
                "  vec2 uv = gl_FragCoord.xy * SMAA_RT_METRICS.xy, pix;\n"
                "  vec4 off[3];\n"
                "  SMAABlendingWeightCalculationVS(uv, pix, off);\n"
                "  o = SMAABlendingWeightCalculationPS(uv, pix, off, t0, t1, t2, vec4(0.0));\n"
                "}\n",
                "layout(set = 0, binding = 0) uniform sampler2D t0;\n"
                "layout(set = 0, binding = 1) uniform sampler2D t1;\n"
                "layout(location = 0) out vec4 o;\n"
                "void main() {\n"
                "  vec2 uv = gl_FragCoord.xy * SMAA_RT_METRICS.xy;\n"
                "  vec4 off;\n"
                "  SMAANeighborhoodBlendingVS(uv, off);\n"
                "  o = vec4(SMAANeighborhoodBlendingPS(uv, off, t0, t1).rgb, 1.0);\n"
                "}\n"};
            size_t n = strlen(head) + strlen(smaa_hlsl_src) + strlen(mains[k]) + 1;
            src[k] = malloc(n);
            snprintf(src[k], n, "%s%s%s", head, smaa_hlsl_src, mains[k]);
        }
        return src[k];
    }
    // AMD FidelityFX Super Resolution 1 (MIT), EASU: edge-adaptive upscale. a = (in / out scale xy, offset zw),
    // b.xy = input size (alpha: bilinear, for the 3D scene's composite: exec.c scene_upscale). 12 taps around the
    // source pixel, direction / edge length from luma, Lanczos-2-like weights stretched along the edge, clamped to the
    // nearest 4 (no ringing).
    // The default since 2026-11-16 is a lighter EASU, after the ideas in atyuwen's "Optimizing FSR" (written anew here
    // from FSR 1, not from that post's code): the edge analysis runs once, on the luma bilinearly interpolated at the
    // sample point, instead of at the 4 nearest texels and blended; where the luma has no edge (|dir|^2 < 1/128) the
    // result is the plain bilinear of the 4 nearest texels and the 12 Lanczos weights are skipped; the colour math is
    // mediump (RelaxedPrecision: fp16 where the driver does it), coordinates highp. Still 12 texelFetch: a bilinear
    // sampler on the 3D scene's A2B10G10R10 image misread on Turnip (see sgsr1.frag). The deringing clamp stays.
    // LARECOMP_EASU_FULL=1: the full one below.
    static int easu_full = -1;
    if (easu_full < 0) easu_full = getenv("LARECOMP_EASU_FULL") && atoi(getenv("LARECOMP_EASU_FULL")) != 0;
    if (!strcmp(name, "easu.frag") && !easu_full) {
        *stage = STAGE_FRAGMENT;
        return "#version 310 es\n"
               "precision mediump float;\n"
               "precision highp int;\n"
               "layout(set = 0, binding = 0) uniform highp sampler2D t;\n"
               "layout(push_constant) uniform P { highp vec4 a; highp vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "vec3 tap(ivec2 p) { return texelFetch(t, clamp(p, ivec2(0), ivec2(pc.b.xy) - 1), 0).rgb; }\n"
               "float lum(vec3 c) { return c.g + 0.5 * (c.r + c.b); }\n"
               "void tapf(inout vec3 ac, inout float aw, vec2 off, vec2 dir, vec2 len2, float lob, float clp, vec3 c) {\n"
               "  vec2 v = vec2(dot(off, dir), dot(off, vec2(-dir.y, dir.x))) * len2;\n"
               "  float d2 = min(dot(v, v), clp);\n"
               "  float wb = 0.4 * d2 - 1.0, wa = lob * d2 - 1.0;\n"
               "  wb *= wb; wa *= wa;\n"
               "  float w = (1.5625 * wb - 0.5625) * wa;\n"
               "  ac += c * w; aw += w;\n"
               "}\n"
               "void main() {\n"
               "  highp vec2 hp = floor(gl_FragCoord.xy) * pc.a.xy + pc.a.zw;\n"
               "  float alpha = texture(t, (hp + 0.5) / pc.b.xy).a;\n"
               "  highp vec2 fpf = floor(hp);\n"
               "  vec2 pp = vec2(hp - fpf);\n"
               "  ivec2 fp = ivec2(fpf);\n"
               "  //    b c\n"
               "  //  e f g h\n"
               "  //  i j k l\n"
               "  //    n o\n"
               "  vec3 bC = tap(fp + ivec2(0, -1)), cC = tap(fp + ivec2(1, -1));\n"
               "  vec3 eC = tap(fp + ivec2(-1, 0)), fC = tap(fp), gC = tap(fp + ivec2(1, 0)), hC = tap(fp + ivec2(2, 0));\n"
               "  vec3 iC = tap(fp + ivec2(-1, 1)), jC = tap(fp + ivec2(0, 1)), kC = tap(fp + ivec2(1, 1)), lC = tap(fp + ivec2(2, 1));\n"
               "  vec3 nC = tap(fp + ivec2(0, 2)), oC = tap(fp + ivec2(1, 2));\n"
               "  float bL = lum(bC), cL = lum(cC), eL = lum(eC), fL = lum(fC), gL = lum(gC), hL = lum(hC);\n"
               "  float iL = lum(iC), jL = lum(jC), kL = lum(kC), lL = lum(lC), nL = lum(nC), oL = lum(oC);\n"
               "  vec4 w = vec4((1.0 - pp.x) * (1.0 - pp.y), pp.x * (1.0 - pp.y), (1.0 - pp.x) * pp.y, pp.x * pp.y);\n"
               // the luma cross around the sample point (up, left, centre, right, down), each bilinear over its 2x2
               "  float xU = dot(w, vec4(bL, cL, fL, gL)), xL = dot(w, vec4(eL, fL, iL, jL)), xM = dot(w, vec4(fL, gL, jL, kL));\n"
               "  float xR = dot(w, vec4(gL, hL, kL, lL)), xD = dot(w, vec4(jL, kL, nL, oL));\n"
               "  float dx = xR - xL, dy = xD - xU;\n"
               "  vec2 dir = vec2(dx, dy);\n"
               "  float dr = dot(dir, dir);\n"
               "  vec3 bil = fC * w.x + gC * w.y + jC * w.z + kC * w.w;\n"
               "  if (dr < 1.0 / 128.0) { o = vec4(bil, alpha); return; }\n"
               "  float lx = clamp(abs(dx) / max(max(abs(xR - xM), abs(xM - xL)), 1.0 / 1024.0), 0.0, 1.0);\n"
               "  float ly = clamp(abs(dy) / max(max(abs(xD - xM), abs(xM - xU)), 1.0 / 1024.0), 0.0, 1.0);\n"
               "  float len = (lx * lx + ly * ly) * 0.5; len *= len;\n"
               "  dir *= inversesqrt(dr);\n"
               "  float stretch = 1.0 / max(abs(dir.x), abs(dir.y));\n"
               "  vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);\n"
               "  float lob = 0.5 - 0.29 * len, clp = 1.0 / lob;\n"
               "  vec3 mn = min(min(fC, gC), min(jC, kC)), mx = max(max(fC, gC), max(jC, kC));\n"
               "  vec3 ac = vec3(0.0);\n"
               "  float aw = 0.0;\n"
               "  tapf(ac, aw, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, bC);\n"
               "  tapf(ac, aw, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, cC);\n"
               "  tapf(ac, aw, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, iC);\n"
               "  tapf(ac, aw, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, jC);\n"
               "  tapf(ac, aw, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, fC);\n"
               "  tapf(ac, aw, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, eC);\n"
               "  tapf(ac, aw, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, kC);\n"
               "  tapf(ac, aw, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, lC);\n"
               "  tapf(ac, aw, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, hC);\n"
               "  tapf(ac, aw, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, gC);\n"
               "  tapf(ac, aw, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, oC);\n"
               "  tapf(ac, aw, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, nC);\n"
               // (weights summing to ~0: the bilinear result, as for the flat case)
               "  o = vec4(aw > 1.0 / 1024.0 ? min(mx, max(mn, ac / aw)) : bil, alpha);\n"
               "}\n";
    }
    if (!strcmp(name, "easu.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D t;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "vec3 tap(ivec2 p) { return texelFetch(t, clamp(p, ivec2(0), ivec2(pc.b.xy) - 1), 0).rgb; }\n"
               "float lum(vec3 c) { return c.g + 0.5 * (c.r + c.b); }\n"
               "void setf(inout vec2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {\n"
               "  float dx = lD - lB, dy = lE - lA;\n"
               "  float lx = clamp(abs(dx) / max(max(abs(lD - lC), abs(lC - lB)), 1.0 / 65536.0), 0.0, 1.0);\n"
               "  float ly = clamp(abs(dy) / max(max(abs(lE - lC), abs(lC - lA)), 1.0 / 65536.0), 0.0, 1.0);\n"
               "  dir += vec2(dx, dy) * w;\n"
               "  len += (lx * lx + ly * ly) * w;\n"
               "}\n"
               "void tapf(inout vec3 ac, inout float aw, vec2 off, vec2 dir, vec2 len2, float lob, float clp, vec3 c) {\n"
               "  vec2 v = vec2(dot(off, dir), dot(off, vec2(-dir.y, dir.x))) * len2;\n"
               "  float d2 = min(dot(v, v), clp);\n"
               "  float wb = 0.4 * d2 - 1.0, wa = lob * d2 - 1.0;\n"
               "  wb *= wb; wa *= wa;\n"
               "  float w = (1.5625 * wb - 0.5625) * wa;\n"
               "  ac += c * w; aw += w;\n"
               "}\n"
               "void main() {\n"
               "  vec2 pp = floor(gl_FragCoord.xy) * pc.a.xy + pc.a.zw;\n"
               "  float alpha = texture(t, (pp + 0.5) / pc.b.xy).a;\n"
               "  vec2 fpf = floor(pp); pp -= fpf;\n"
               "  ivec2 fp = ivec2(fpf);\n"
               "  //    b c\n"
               "  //  e f g h\n"
               "  //  i j k l\n"
               "  //    n o\n"
               "  vec3 bC = tap(fp + ivec2(0, -1)), cC = tap(fp + ivec2(1, -1));\n"
               "  vec3 eC = tap(fp + ivec2(-1, 0)), fC = tap(fp), gC = tap(fp + ivec2(1, 0)), hC = tap(fp + ivec2(2, 0));\n"
               "  vec3 iC = tap(fp + ivec2(-1, 1)), jC = tap(fp + ivec2(0, 1)), kC = tap(fp + ivec2(1, 1)), lC = tap(fp + ivec2(2, 1));\n"
               "  vec3 nC = tap(fp + ivec2(0, 2)), oC = tap(fp + ivec2(1, 2));\n"
               "  float bL = lum(bC), cL = lum(cC), eL = lum(eC), fL = lum(fC), gL = lum(gC), hL = lum(hC);\n"
               "  float iL = lum(iC), jL = lum(jC), kL = lum(kC), lL = lum(lC), nL = lum(nC), oL = lum(oC);\n"
               "  vec2 dir = vec2(0.0);\n"
               "  float len = 0.0;\n"
               "  setf(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);\n"
               "  setf(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);\n"
               "  setf(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);\n"
               "  setf(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);\n"
               "  float dr = dot(dir, dir);\n"
               "  bool zro = dr < 1.0 / 32768.0;\n"
               "  dir = zro ? vec2(1.0, 0.0) : dir * inversesqrt(dr);\n"
               "  len = len * 0.5; len *= len;\n"
               "  float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));\n"
               "  vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);\n"
               "  float lob = 0.5 - 0.29 * len, clp = 1.0 / lob;\n"
               "  vec3 mn = min(min(fC, gC), min(jC, kC)), mx = max(max(fC, gC), max(jC, kC));\n"
               "  vec3 ac = vec3(0.0);\n"
               "  float aw = 0.0;\n"
               "  tapf(ac, aw, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, bC);\n"
               "  tapf(ac, aw, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, cC);\n"
               "  tapf(ac, aw, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, iC);\n"
               "  tapf(ac, aw, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, jC);\n"
               "  tapf(ac, aw, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, fC);\n"
               "  tapf(ac, aw, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, eC);\n"
               "  tapf(ac, aw, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, kC);\n"
               "  tapf(ac, aw, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, lC);\n"
               "  tapf(ac, aw, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, hC);\n"
               "  tapf(ac, aw, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, gC);\n"
               "  tapf(ac, aw, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, oC);\n"
               "  tapf(ac, aw, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, nC);\n"
               // (weights summing to ~0 on a saturated patch: NaN, and min / max of a NaN may give black - a black dash
               // by a white rock in the scene at 50%; the nearest texel there)
               "  o = vec4(aw > 1.0 / 65536.0 ? min(mx, max(mn, ac / aw)) : fC, alpha);\n"
               "}\n";
    }
    // Video > Color (exec.c post_process, the last pass): saturation (Rec.709 luma weights, on the gamma-encoded
    // values), contrast around 0.5, brightness as a midtone gamma pow(c, 1 / brightness). a = (saturation, contrast,
    // 1 / brightness). Alpha untouched.
    if (!strcmp(name, "color.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D ps0;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "void main() {\n"
               "  vec4 c = texelFetch(ps0, ivec2(gl_FragCoord.xy), 0);\n"
               "  float l = max(dot(c.rgb, vec3(0.2126, 0.7152, 0.0722)), 0.0);\n"
               "  if (pc.a.w > 0.5) {\n"
               "    vec3 x = mix(vec3(l), c.rgb, pc.a.x);\n"
               "    float y0 = max(dot(x, vec3(0.2126, 0.7152, 0.0722)), 0.0);\n"
               "    if (y0 > 1e-6) {\n"
               "      float y1 = y0;\n"
               "      if (abs(pc.a.y - 1.0) > 1e-4) y1 = 0.18 * pow(max(y1 / 0.18, 1e-6), pc.a.y);\n"
               "      if (abs(pc.a.z - 1.0) > 1e-4) y1 = pow(max(y1, 1e-6), pc.a.z);\n"
               "      x *= (y1 / y0);\n"
               "    }\n"
               "    o = vec4(clamp(x, vec3(-65000.0), vec3(65000.0)), c.a);\n"
               "    return;\n"
               "  }\n"
               "  vec3 x = mix(vec3(l), c.rgb, pc.a.x);\n"
               "  x = (x - 0.5) * pc.a.y + 0.5;\n"
               "  x = pow(clamp(x, 0.0, 1.0), vec3(pc.a.z));\n"
               "  o = vec4(x, c.a);\n"
               "}\n";
    }
    // Snapdragon Game Super Resolution 1 (sgsr/v1/include/glsl/sgsr1_shader_mobile_edge_direction.frag of
    // github.com/SnapdragonStudios/snapdragon-gsr: Copyright (c) 2025, Qualcomm Innovation Center, Inc. All rights
    // reserved. SPDX-License-Identifier: BSD-3-Clause), its default mode (RGBA, luma from green, no edge direction):
    // one pass, a bilinear sample sharpened where the 12 texels around it show an edge (Lanczos-2-like weights from
    // their deviation from the mean). a = (1 / input size, input size), b.xy = output size. Alpha: the bilinear
    // sample's (the 3D scene's composite: exec.c scene_upscale), where SGSR writes 1. Its gathers and its bilinear
    // sample are texelFetch here (Vulkan's own rules: texel centers, (i0,j1) (i1,j1) (i1,j0) (i0,j0), clamp): on the 3D
    // scene's A2B10G10R10 image textureGather and the sampler gave Turnip (Adreno 830) a blurred, speckled image, the
    // same shader through the sampler was right on the RGBA8 final image.
    if (!strcmp(name, "sgsr1.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D ps0;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "vec4 tx(ivec2 p) { return texelFetch(ps0, clamp(p, ivec2(0), ivec2(pc.a.zw) - 1), 0); }\n"
               "float pqLuma(vec3 c) { return max(dot(c, vec3(0.299, 0.587, 0.114)), 0.0); }\n"
               "float pqLuma1(vec3 c, float pqScale) {\n"
               "  float l = pqLuma(c);\n"
               "  if (pqScale > 0.0) return 1.3333333 * sqrt(sqrt(max(l * pqScale, 0.0)));\n"
               "  if (pqScale < 0.0) return sqrt(clamp(l, 0.0, 1.0));\n"
               "  return l;\n"
               "}\n"
               "float pqLumaInv1(float u, float pqScale) {\n"
               "  float q = max(u, 0.0) * 0.75;\n"
               "  float q2 = q * q;\n"
               "  return (q2 * q2) / pqScale;\n"
               "}\n"
               "float gx(ivec2 p, float pqScale) { return pqLuma1(tx(p).rgb, pqScale); }\n"
               "float fastLanczos2(float x) { float wA = x - 4.0; float wB = x * wA - wA; wA *= wA; return wB * wA; }\n"
               "vec2 weightY(float dx, float dy, float c, float std) {\n"
               "  float x = min((dx * dx + dy * dy) * 0.55 + clamp(abs(c) * std, 0.0, 1.0), 4.0);\n"
               "  float w = fastLanczos2(x);\n"
               "  return vec2(w, w * c);\n"
               "}\n"
               "void main() {\n"
               "  vec2 vi_zw = pc.a.zw;\n"
               "  vec2 uv = gl_FragCoord.xy / pc.b.xy;\n"
               "  vec2 x = uv * vi_zw - 0.5;\n"
               "  vec2 pl = fract(x);\n"
               "  ivec2 i = ivec2(floor(x));\n"
               "  vec4 c00 = tx(i);\n"
               "  vec4 c10 = tx(i + ivec2(1, 0));\n"
               "  vec4 c01 = tx(i + ivec2(0, 1));\n"
               "  vec4 c11 = tx(i + ivec2(1, 1));\n"
               "  float alpha = mix(mix(c00.a, c10.a, pl.x), mix(c01.a, c11.a, pl.x), pl.y);\n"
               "  float pqScale = pc.b.w;\n"
               "  vec3 p00 = c00.rgb, p10 = c10.rgb, p01 = c01.rgb, p11 = c11.rgb;\n"
               "  vec3 color = mix(mix(p00, p10, pl.x), mix(p01, p11, pl.x), pl.y);\n"
               "  float l00 = pqLuma1(p00, pqScale), l10 = pqLuma1(p10, pqScale);\n"
               "  float l01 = pqLuma1(p01, pqScale), l11 = pqLuma1(p11, pqScale);\n"
               "  float lC = mix(mix(l00, l10, pl.x), mix(l01, l11, pl.x), pl.y);\n"
               "  float edgeThr = pqScale > 0.0 ? 0.045 : (8.0 / 255.0);\n"
               "  float edgeVote = abs(l00 - l01) + abs(lC - l01) + abs(lC - l00);\n"
               "  if (edgeVote > edgeThr) {\n"
               "    vec4 left = vec4(gx(i + ivec2(-1, 1), pqScale), l01, l00, gx(i + ivec2(-1, 0), pqScale));\n"
               "    vec4 right = vec4(l11, gx(i + ivec2(2, 1), pqScale), gx(i + ivec2(2, 0), pqScale), l10);\n"
               "    vec4 upDown = vec4(gx(i + ivec2(0, -1), pqScale), gx(i + ivec2(1, -1), pqScale),\n"
               "                       gx(i + ivec2(1, 2), pqScale), gx(i + ivec2(0, 2), pqScale));\n"
               "    float mean = (left.y + left.z + right.x + right.w) * 0.25;\n"
               "    left -= vec4(mean); right -= vec4(mean); upDown -= vec4(mean);\n"
               "    float cdelta = lC - mean;\n"
               "    float sum = abs(left.x) + abs(left.y) + abs(left.z) + abs(left.w) + abs(right.x) + abs(right.y) +\n"
               "                abs(right.z) + abs(right.w) + abs(upDown.x) + abs(upDown.y) + abs(upDown.z) + abs(upDown.w);\n"
               "    float sumMean = 1.014185e+01 / max(sum, 1e-6);\n"
               "    float std = sumMean * sumMean;\n"
               "    vec2 aWY = weightY(pl.x, pl.y + 1.0, upDown.x, std);\n"
               "    aWY += weightY(pl.x - 1.0, pl.y + 1.0, upDown.y, std);\n"
               "    aWY += weightY(pl.x - 1.0, pl.y - 2.0, upDown.z, std);\n"
               "    aWY += weightY(pl.x, pl.y - 2.0, upDown.w, std);\n"
               "    aWY += weightY(pl.x + 1.0, pl.y - 1.0, left.x, std);\n"
               "    aWY += weightY(pl.x, pl.y - 1.0, left.y, std);\n"
               "    aWY += weightY(pl.x, pl.y, left.z, std);\n"
               "    aWY += weightY(pl.x + 1.0, pl.y, left.w, std);\n"
               "    aWY += weightY(pl.x - 1.0, pl.y - 1.0, right.x, std);\n"
               "    aWY += weightY(pl.x - 2.0, pl.y - 1.0, right.y, std);\n"
               "    aWY += weightY(pl.x - 2.0, pl.y, right.z, std);\n"
               "    aWY += weightY(pl.x - 1.0, pl.y, right.w, std);\n"
               "    float finalY = (aWY.x > 1e-4) ? (aWY.y / aWY.x) : cdelta;\n"
               "    float maxY = max(max(left.y, left.z), max(right.x, right.w));\n"
               "    float minY = min(min(left.y, left.z), min(right.x, right.w));\n"
               "    float sharp = pc.b.z > 0.0 ? pc.b.z : 1.15;\n"
               "    if (pqScale > 0.0) {\n"
               "      float lr = maxY - minY;\n"
               "      sharp *= mix(1.0, 0.35, smoothstep(0.22, 0.45, lr));\n"
               "    } else if (pqScale < 0.0) {\n"
               "      float lr = maxY - minY;\n"
               "      sharp *= mix(1.0, 0.35, smoothstep(0.38, 0.78, lr));\n"
               "    }\n"
               "    float deltaY = clamp(sharp * finalY, minY, maxY) - cdelta;\n"
               "    float maxDelta = pqScale > 0.0 ? 0.040 : (23.0 / 255.0);\n"
               "    deltaY = clamp(deltaY, -maxDelta, maxDelta);\n"
               "    vec3 mnRGB = min(min(p00, p10), min(p01, p11));\n"
               "    vec3 mxRGB = max(max(p00, p10), max(p01, p11));\n"
               "    if (pqScale > 0.0) {\n"
               "      float linBil = pqLuma(color);\n"
               "      if (linBil > 1e-5) {\n"
               "        float minY2x2 = min(min(l00, l10), min(l01, l11));\n"
               "        float maxY2x2 = max(max(l00, l10), max(l01, l11));\n"
               "        float pqNew = clamp(lC + deltaY, minY2x2, maxY2x2);\n"
               "        float linNew = pqLumaInv1(pqNew, pqScale);\n"
               "        color = clamp(color * (linNew / linBil), mnRGB, mxRGB);\n"
               "      }\n"
               "    } else if (pqScale < 0.0) {\n"
               "      // Linear 10-bit SDR Display P3: perceptual sqrt-luma sharpen applied multiplicatively to preserve hue\n"
               "      float linBil = pqLuma(color);\n"
               "      if (linBil > 1e-4) {\n"
               "        float minY2x2 = min(min(l00, l10), min(l01, l11));\n"
               "        float maxY2x2 = max(max(l00, l10), max(l01, l11));\n"
               "        float pqNew = clamp(lC + deltaY, minY2x2, maxY2x2);\n"
               "        float linNew = pqNew * pqNew;\n"
               "        color = clamp(color * (linNew / max(linBil, 1e-4)), mnRGB, mxRGB);\n"
               "      }\n"
               "    } else {\n"
               "      color = clamp(color + deltaY, mnRGB, mxRGB);\n"
               "    }\n"
               "  }\n"
               "  o = vec4(color, alpha);\n"
               "}\n";
    }
    // FSR 1 RCAS: contrast-adaptive sharpening of the EASU output (same size). a.x = sharpness (exp2(-stops)),
    // b.xy = image size. The lobe is limited so the result stays inside the neighbours' range; noise is damped.
    if (!strcmp(name, "rcas.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D t;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "vec3 tap(ivec2 p) { return texelFetch(t, clamp(p, ivec2(0), ivec2(pc.b.xy) - 1), 0).rgb; }\n"
               "float lum(vec3 c) { return c.g + 0.5 * (c.r + c.b); }\n"
               "void main() {\n"
               "  ivec2 ip = ivec2(gl_FragCoord.xy);\n"
               "  //    b\n"
               "  //  d e f\n"
               "  //    h\n"
               "  vec3 b = tap(ip + ivec2(0, -1)), d = tap(ip + ivec2(-1, 0)), e = tap(ip), f = tap(ip + ivec2(1, 0)), h = tap(ip + ivec2(0, 1));\n"
               "  float bL = lum(b), dL = lum(d), eL = lum(e), fL = lum(f), hL = lum(h);\n"
               "  float nz = 0.25 * (bL + dL + fL + hL) - eL;\n"
               "  float rng = max(max(max(bL, dL), max(eL, fL)), hL) - min(min(min(bL, dL), min(eL, fL)), hL);\n"
               "  nz = 1.0 - 0.5 * clamp(abs(nz) / max(rng, 1.0 / 65536.0), 0.0, 1.0);\n"
               "  vec3 mn4 = min(min(b, d), min(f, h)), mx4 = max(max(b, d), max(f, h));\n"
               "  vec3 hitMin = min(mn4, e) / max(4.0 * mx4, vec3(1.0 / 65536.0));\n"
               "  vec3 hitMax = (1.0 - max(mx4, e)) / min(4.0 * mn4 - 4.0, vec3(-1.0 / 65536.0));\n"
               "  vec3 lobeRGB = max(-hitMin, hitMax);\n"
               "  float lobe = max(-(0.25 - 1.0 / 16.0), min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * pc.a.x * nz;\n"
               "  o = vec4((lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0), texelFetch(t, ip, 0).a);\n"
               "}\n";
    }
    if (!strcmp(name, "hdr_tonemap.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\n"
               "layout(set = 0, binding = 0) uniform sampler2D t0;\n"
               "layout(set = 0, binding = 1) uniform sampler2D t1;\n"
               "layout(push_constant) uniform P { vec4 p0; vec4 p1; vec4 ltint0; vec4 ltint1; vec4 p2; } pc;\n"
               "layout(location = 0) out vec4 c0;\n"
               "vec3 rec709ToP3(vec3 c) {\n"
               "  return vec3(\n"
               "    0.8224620 * c.r + 0.1775380 * c.g,\n"
               "    0.0331942 * c.r + 0.9668058 * c.g,\n"
               "    0.0170826 * c.r + 0.0723974 * c.g + 0.9105200 * c.b);\n"
               "}\n"
               "vec3 p3ToRec709(vec3 p) {\n"
               "  return vec3(\n"
               "     1.2249402 * p.r - 0.2249402 * p.g,\n"
               "    -0.0420569 * p.r + 1.0420569 * p.g,\n"
               "    -0.0196376 * p.r - 0.0786360 * p.g + 1.0982736 * p.b);\n"
               "}\n"
               "vec3 linToSrgb(vec3 c) {\n"
               "  vec3 lo = c * 12.92;\n"
               "  vec3 hi = 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055;\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.0031308)));\n"
               "}\n"
               "vec3 expandGamut(vec3 col, float gmode, bool outP3) {\n"
               "  if (gmode < 0.5) return outP3 ? clamp(rec709ToP3(max(col, vec3(0.0))), 0.0, 1.0) : col;\n"
               "  vec3 c = max(col, vec3(0.0));\n"
               "  if (max(c.r, max(c.g, c.b)) <= 1e-6) return vec3(0.0);\n"
               "  float sNorm = max(1.0, max(c.r, max(c.g, c.b)));\n"
               "  vec3 cn = c / sNorm;\n"
               "  if (gmode > 1.5) {\n"
               "    vec3 p3Id = rec709ToP3(cn);\n"
               "    vec3 p3 = mix(p3Id, cn, 0.72);\n"
               "    return outP3 ? clamp(p3 * sNorm, 0.0, 1.0) : (p3ToRec709(p3) * sNorm);\n"
               "  }\n"
               "  float l = 0.4122214708 * cn.r + 0.5363325363 * cn.g + 0.0514459929 * cn.b;\n"
               "  float m = 0.2119034982 * cn.r + 0.6806995451 * cn.g + 0.1073969566 * cn.b;\n"
               "  float s = 0.0883024619 * cn.r + 0.2817188376 * cn.g + 0.6299787005 * cn.b;\n"
               "  vec3 lms = pow(max(vec3(l, m, s), vec3(0.0)), vec3(1.0 / 3.0));\n"
               "  float L = 0.2104542553 * lms.x + 0.7936177850 * lms.y - 0.0040720468 * lms.z;\n"
               "  float a = 1.9779984951 * lms.x - 2.4285922050 * lms.y + 0.4505937099 * lms.z;\n"
               "  float b = 0.0259040371 * lms.x + 0.7827717662 * lms.y - 0.8086757660 * lms.z;\n"
               "  float C = sqrt(a * a + b * b);\n"
               "  if (!(C > 1e-6)) return outP3 ? clamp(rec709ToP3(c), 0.0, 1.0) : c;\n"
               "  float wNeu = smoothstep(0.025, 0.065, C);\n"
               "  if (wNeu <= 0.0) return outP3 ? clamp(rec709ToP3(c), 0.0, 1.0) : c;\n"
               "  float hDeg = atan(b, a) * 57.2957795;\n"
               "  float dh = abs(hDeg - 45.0);\n"
               "  if (dh > 180.0) dh = 360.0 - dh;\n"
               "  float skinMask = 1.0 - smoothstep(20.0, 35.0, dh);\n"
               "  float gain = 1.0 + 0.26 * wNeu * (1.0 - 0.85 * skinMask);\n"
               "  a *= gain; b *= gain;\n"
               "  float l2 = L + 0.3963377774 * a + 0.2158037573 * b;\n"
               "  float m2 = L - 0.1055613458 * a - 0.0638541728 * b;\n"
               "  float s2 = L - 0.0894841775 * a - 1.2914855480 * b;\n"
               "  float l3 = l2 * l2 * l2, m3 = m2 * m2 * m2, s3 = s2 * s2 * s2;\n"
               "  vec3 c7 = vec3(\n"
               "     4.0767416621 * l3 - 3.3077115913 * m3 + 0.2309699292 * s3,\n"
               "    -1.2684380046 * l3 + 2.6097574011 * m3 - 0.3413193965 * s3,\n"
               "    -0.0041960863 * l3 - 0.7034186147 * m3 + 1.7076147010 * s3);\n"
               "  vec3 p3 = rec709ToP3(c7);\n"
               "  float Y = max(dot(p3, vec3(0.2289746, 0.6917385, 0.0792869)), 0.0);\n"
               "  float minP3 = min(p3.r, min(p3.g, p3.b));\n"
               "  float dLo = Y - minP3;\n"
               "  if (Y > 1e-6 && dLo > 0.90 * Y) {\n"
               "    float targetR = 0.90 + 0.10 * tanh((dLo / Y - 0.90) / 0.10);\n"
               "    p3 = vec3(Y) + (p3 - vec3(Y)) * ((targetR * Y) / dLo);\n"
               "  }\n"
               "  float maxP3 = max(p3.r, max(p3.g, p3.b));\n"
               "  if (maxP3 > 1.0 && Y < 0.9999) {\n"
               "    float kHi = clamp((1.0 - Y) / max(maxP3 - Y, 1e-6), 0.0, 1.0);\n"
               "    p3 = vec3(Y) + (p3 - vec3(Y)) * kHi;\n"
               "  }\n"
               "  vec3 p3c = max(p3, vec3(0.0));\n"
               "  return outP3 ? clamp(p3c * sNorm, 0.0, 1.0) : (p3ToRec709(p3c) * sNorm);\n"
               "}\n"
               "void main() {\n"
               "  vec2 uv = gl_FragCoord.xy * pc.p0.xy;\n"
               "  vec3 s = min(max(texture(t0, uv).rgb, 0.0), vec3(10000.0)) + min(max(texture(t1, uv).rgb, 0.0), vec3(10000.0));\n"
               "  float L = 0.2989 * s.r + pc.p0.z * s.g + pc.p0.w * s.b;\n"
               "  float L_sdr = L > 0.0 ? (1.0 - exp(-L)) : 0.0;\n"
               "  float sdrScale = L > 1e-6 ? (L_sdr / L) : 0.0;\n"
               "  float peak = max(pc.p1.w, 1.0);\n"
               "  float gmode = pc.p2.x;\n"
               "  float desat = L_sdr * L_sdr;\n"
               "  if (peak > 1.0001 && gmode > 0.5) desat *= mix(1.0, 0.35, smoothstep(0.85, 2.0, L));\n"
               "  vec3 tm_sdr = clamp(mix(s * sdrScale, vec3(1.0) - exp(-s), desat), vec3(0.0), vec3(1.0));\n"
               "  float avg = clamp(tm_sdr.r * (2.0 / 3.0) + (tm_sdr.g + tm_sdr.b) * pc.p1.x, 0.0, 2.0);\n"
               "  float om = avg - 1.0;\n"
               "  float sat = (1.0 - om * om) * pc.p1.z + pc.p1.y;\n"
               "  float Msdr = max(tm_sdr.r, max(tm_sdr.g, tm_sdr.b));\n"
               "  vec3 col = max(mix(vec3(Msdr), tm_sdr, sat), vec3(0.0));\n"
               "  if (peak > 1.0001) {\n"
               "    float sMax = max(s.r, max(s.g, s.b));\n"
               "    float L_eff = max(L, sMax * 0.5);\n"
               "    const float K = 0.85;\n"
               "    if (L_eff > K) {\n"
               "      const float kSdr = 1.0 - exp(-0.85);\n"
               "      const float kSlope = exp(-0.85);\n"
               "      float H = max(peak - kSdr, kSlope);\n"
               "      float L_hdr = kSdr + H * tanh((L_eff - K) * (kSlope / H));\n"
               "      float gain = L_hdr / max(1.0 - exp(-L_eff), 1e-6);\n"
               "      col *= gain;\n"
               "    }\n"
               "    float tStart = (gmode > 0.5 ? 0.85 : 0.70) * peak;\n"
               "    float mx = max(col.r, max(col.g, col.b));\n"
               "    if (mx > tStart) {\n"
               "      float u = (mx - tStart) / max(peak - tStart, 1e-4);\n"
               "      float desatW = gmode > 0.5 ? (0.25 * tanh(u * 0.75)) : (0.45 * tanh(u * 0.85));\n"
               "      col = mix(col, vec3(mx), desatW);\n"
               "    }\n"
               "    float mx2 = max(col.r, max(col.g, col.b));\n"
               "    if (mx2 > peak) col *= (peak / mx2);\n"
               "  }\n"
               "  if (pc.ltint0.w > 0.0) {\n"
               "    float lum = dot(col, vec3(0.299, 0.587, 0.114));\n"
               "    float pl = lum > 0.0 ? pow(max(lum, 1e-6), pc.ltint1.w) : (pc.ltint1.w == 0.0 ? 1.0 : 0.0);\n"
               "    col = max(mix(col, pc.ltint0.rgb * pl + pc.ltint1.rgb * lum, pc.ltint0.w), vec3(0.0));\n"
               "  }\n"
               "  bool outP3 = pc.p2.y > 0.5;\n"
               "  col = expandGamut(col, gmode, outP3);\n"
               "  c0 = vec4(col, 0.0);\n"
               "}\n";
    }
    if (!strcmp(name, "imgui_rot90.vert") || !strcmp(name, "imgui_rot270.vert")) {
        *stage = STAGE_VERTEX;
        bool r90 = !strcmp(name, "imgui_rot90.vert");
        return r90
            ? "#version 450 core\n"
              "layout(location = 0) in vec2 aPos;\n"
              "layout(location = 1) in vec2 aUV;\n"
              "layout(location = 2) in vec4 aColor;\n"
              "layout(push_constant) uniform uPushConstant { vec2 uScale; vec2 uTranslate; } pc;\n"
              "out gl_PerVertex { vec4 gl_Position; };\n"
              "layout(location = 0) out struct { vec4 Color; vec2 UV; } Out;\n"
              "void main() {\n"
              "  Out.Color = aColor;\n"
              "  Out.UV = aUV;\n"
              "  vec2 ndc = aPos * pc.uScale + pc.uTranslate;\n"
              "  gl_Position = vec4(-ndc.y, ndc.x, 0.0, 1.0);\n"
              "}\n"
            : "#version 450 core\n"
              "layout(location = 0) in vec2 aPos;\n"
              "layout(location = 1) in vec2 aUV;\n"
              "layout(location = 2) in vec4 aColor;\n"
              "layout(push_constant) uniform uPushConstant { vec2 uScale; vec2 uTranslate; } pc;\n"
              "out gl_PerVertex { vec4 gl_Position; };\n"
              "layout(location = 0) out struct { vec4 Color; vec2 UV; } Out;\n"
              "void main() {\n"
              "  Out.Color = aColor;\n"
              "  Out.UV = aUV;\n"
              "  vec2 ndc = aPos * pc.uScale + pc.uTranslate;\n"
              "  gl_Position = vec4(ndc.y, -ndc.x, 0.0, 1.0);\n"
              "}\n";
    }
    if (!strcmp(name, "present_fp16.frag")) {
        *stage = STAGE_FRAGMENT;
        // Explicit FP16 color path for Mali-G1-Ultra 2x FP16 ALU; UVs, PQ exp2/log2, and IGN phase stay FP32.
        return "#version 450\n"
               "#extension GL_EXT_shader_explicit_arithmetic_types_float16 : enable\n"
               "layout(set = 0, binding = 0) uniform sampler2D t;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 crop; vec4 f0; vec4 f1; } pc;\n"
               "layout(location = 0) in vec2 uv;\n"
               "layout(location = 0) out vec4 o;\n"
               "f16vec3 srgbToLin16(f16vec3 c) {\n"
               "  vec3 f = vec3(c);\n"
               "  vec3 lo = f / 12.92;\n"
               "  vec3 hi = pow((f + 0.055) / 1.055, vec3(2.4));\n"
               "  return f16vec3(mix(lo, hi, greaterThan(f, vec3(0.04045))));\n"
               "}\n"
               "vec3 linToSrgb(vec3 c) {\n"
               "  vec3 lo = c * 12.92;\n"
               "  vec3 hi = 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055;\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.0031308)));\n"
               "}\n"
               "float sdrToDisp22Scalar(float c) {\n"
               "  float x = clamp(c, 0.0, 1.0);\n"
               "  float q = sqrt(sqrt(x));\n"
               "  float lo = x * x * (q * (523.319188 + q * (-1003.980516 + 1537.665662 * q)));\n"
               "  float u = q - 1.0;\n"
               "  float hi = x * (1.0 + u * (-0.1020385 + u * (0.4901741 + u * (3.9910403 + u * (9.0610167 + 9.211117 * u)))));\n"
               "  return clamp(x > 0.0031308 ? hi : lo, 0.0, 1.0);\n"
               "}\n"
               "f16vec3 applyColorAdj16(f16vec3 c, bool isLin) {\n"
               "  if (abs(pc.f1.y - 1.0) < 1e-4 && abs(pc.f1.z - 1.0) < 1e-4 && abs(pc.f1.w - 1.0) < 1e-4) return c;\n"
               "  float16_t l = max(dot(c, f16vec3(0.2126hf, 0.7152hf, 0.0722hf)), 0.0hf);\n"
               "  f16vec3 x = mix(f16vec3(l), c, float16_t(pc.f1.y));\n"
               "  if (isLin) {\n"
               "    vec3 xf = vec3(x);\n"
               "    float y0 = max(dot(xf, vec3(0.2126, 0.7152, 0.0722)), 0.0);\n"
               "    if (y0 > 1e-6) {\n"
               "      float y1 = y0;\n"
               "      if (abs(pc.f1.z - 1.0) > 1e-4) y1 = 0.18 * pow(max(y1 / 0.18, 1e-6), pc.f1.z);\n"
               "      if (abs(pc.f1.w - 1.0) > 1e-4) y1 = pow(max(y1, 1e-6), pc.f1.w);\n"
               "      xf *= min(y1 / y0, 65000.0);\n"
               "    }\n"
               "    return f16vec3(clamp(xf, vec3(-65000.0), vec3(65000.0)));\n"
               "  }\n"
               "  vec3 xf = (vec3(x) - 0.5) * pc.f1.z + 0.5;\n"
               "  return f16vec3(pow(clamp(xf, 0.0, 1.0), vec3(pc.f1.w)));\n"
               "}\n"
               "vec3 pqOetf(vec3 L) {\n"
               "  vec3 x = clamp(L, 0.0, 1.0);\n"
               "  vec3 lm = mix(vec3(0.0), exp2(0.1593017578125 * log2(max(x, vec3(1e-10)))), greaterThan(x, vec3(0.0)));\n"
               "  vec3 num = vec3(0.8359375) + 18.8515625 * lm;\n"
               "  vec3 den = vec3(1.0) + 18.6875 * lm;\n"
               "  return mix(vec3(0.0), exp2(78.84375 * log2(max(num / den, vec3(1e-10)))), greaterThan(x, vec3(0.0)));\n"
               "}\n"
               "void main() {\n"
               "  f16vec3 c = f16vec3(texture(t, uv).rgb);\n"
               "  if (pc.f0.x < 0.5) {\n"
               "    if (pc.f0.y > 0.5) {\n"
               "      if (pc.f1.y > 0.0) c = applyColorAdj16(c, true);\n"
               "      vec3 enc = linToSrgb(clamp(vec3(c), 0.0, 1.0));\n"
               "      float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
               "      float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
               "      vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), enc);\n"
               "      o = vec4(clamp(enc + vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask, 0.0, 1.0), 1.0);\n"
               "      return;\n"
               "    }\n"
               "    if (pc.f1.y > 0.0) c = applyColorAdj16(c, false);\n"
               "    o = vec4(vec3(c), 1.0);\n"
               "    return;\n"
               "  }\n"
               "  c = clamp(c, f16vec3(-65504.0hf), f16vec3(65504.0hf));\n"
               "  if (pc.f0.y <= 0.5) c = srgbToLin16(max(c, f16vec3(0.0hf)));\n"
               "  if (pc.f1.y > 0.0) c = applyColorAdj16(c, true);\n"
               "  if (pc.f0.x > 2.5) {\n"
               "    f16vec3 p3 = clamp(f16vec3(\n"
               "      0.8224620hf * c.r + 0.1775380hf * c.g,\n"
               "      0.0331942hf * c.r + 0.9668058hf * c.g,\n"
               "      0.0170826hf * c.r + 0.0723974hf * c.g + 0.9105200hf * c.b), f16vec3(0.0hf), f16vec3(1.0hf));\n"
               "    vec3 enc = linToSrgb(vec3(p3));\n"
               "    float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
               "    float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
               "    vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), enc);\n"
               "    o = vec4(clamp(enc + vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask, 0.0, 1.0), 1.0);\n"
               "    return;\n"
               "  }\n"
               "  float Y = float(dot(c, f16vec3(0.2126hf, 0.7152hf, 0.0722hf)));\n"
               "  if (Y > 1e-6 && Y < 1.0) c *= float16_t(sdrToDisp22Scalar(Y) / Y);\n"
               "  float pw = max(pc.f0.z, 1.0);\n"
               "  float16_t peakRatio = float16_t(max(pc.f0.w / pw, 1.0));\n"
               "  float16_t maxC = max(c.r, max(c.g, c.b));\n"
               "  if (maxC > peakRatio && maxC <= 65504.0hf) c *= (peakRatio / maxC);\n"
               "  else if (!(maxC <= 65504.0hf)) c = f16vec3(peakRatio);\n"
               "  if (pc.f0.x < 1.5) {\n"
               "    f16vec3 c20 = max(f16vec3(\n"
               "      dot(c, f16vec3(0.6274039hf, 0.3292830hf, 0.0433131hf)),\n"
               "      dot(c, f16vec3(0.0690973hf, 0.9195404hf, 0.0113623hf)),\n"
               "      dot(c, f16vec3(0.0163914hf, 0.0880133hf, 0.8955953hf))), f16vec3(0.0hf));\n"
               "    vec3 pq = pqOetf(vec3(c20) * (pw / 10000.0));\n"
               "    float ign1 = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
               "    float ign2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));\n"
               "    vec3 dmask = smoothstep(vec3(0.002), vec3(0.015), pq);\n"
               "    o = vec4(clamp(pq + vec3((ign1 + ign2 - 1.0) / 1023.0) * dmask, 0.0, 1.0), 1.0);\n"
               "  } else {\n"
               "    float scrgbScale = pc.f1.x > 0.0 ? pc.f1.x : (pw / 80.0);\n"
               "    o = vec4(vec3(c) * scrgbScale, 1.0);\n"
               "  }\n"
               "}\n";
    }
    if (!strcmp(name, "sgsr1_fp16.frag")) {
        *stage = STAGE_FRAGMENT;
        // Explicit FP16 color/Lanczos2 math for Mali-G1-Ultra 2x FP16 ALU; coordinates & texel indices stay FP32/int32.
        return "#version 450\n"
               "#extension GL_EXT_shader_explicit_arithmetic_types_float16 : enable\n"
               "layout(set = 0, binding = 0) uniform sampler2D ps0;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "f16vec4 tx(ivec2 p) { return f16vec4(texelFetch(ps0, clamp(p, ivec2(0), ivec2(pc.a.zw) - 1), 0)); }\n"
               "float16_t pqLuma(f16vec3 c) { return max(dot(c, f16vec3(0.299hf, 0.587hf, 0.114hf)), 0.0hf); }\n"
               "float16_t pqLuma1(f16vec3 c, float pqScale) {\n"
               "  float16_t l = pqLuma(c);\n"
               "  if (pqScale > 0.0) return float16_t(1.3333333 * sqrt(sqrt(max(float(l) * pqScale, 0.0))));\n"
               "  if (pqScale < 0.0) return float16_t(sqrt(clamp(float(l), 0.0, 1.0)));\n"
               "  return l;\n"
               "}\n"
               "float pqLumaInv1(float u, float pqScale) {\n"
               "  float q = max(u, 0.0) * 0.75;\n"
               "  float q2 = q * q;\n"
               "  return (q2 * q2) / pqScale;\n"
               "}\n"
               "float16_t gx(ivec2 p, float pqScale) { return pqLuma1(tx(p).rgb, pqScale); }\n"
               "float16_t fastLanczos2(float16_t x) { float16_t wA = x - 4.0hf; float16_t wB = x * wA - wA; wA *= wA; return wB * wA; }\n"
               "f16vec2 weightY(float16_t dx, float16_t dy, float16_t c, float16_t std) {\n"
               "  float16_t x = min((dx * dx + dy * dy) * 0.55hf + clamp(abs(c) * std, 0.0hf, 1.0hf), 4.0hf);\n"
               "  float16_t w = fastLanczos2(x);\n"
               "  return f16vec2(w, w * c);\n"
               "}\n"
               "void main() {\n"
               "  vec2 vi_zw = pc.a.zw;\n"
               "  vec2 uv = gl_FragCoord.xy / pc.b.xy;\n"
               "  vec2 x = uv * vi_zw - 0.5;\n"
               "  f16vec2 pl = f16vec2(fract(x));\n"
               "  ivec2 i = ivec2(floor(x));\n"
               "  f16vec4 c00 = tx(i);\n"
               "  f16vec4 c10 = tx(i + ivec2(1, 0));\n"
               "  f16vec4 c01 = tx(i + ivec2(0, 1));\n"
               "  f16vec4 c11 = tx(i + ivec2(1, 1));\n"
               "  float16_t alpha = mix(mix(c00.a, c10.a, pl.x), mix(c01.a, c11.a, pl.x), pl.y);\n"
               "  float pqScale = pc.b.w;\n"
               "  f16vec3 p00 = c00.rgb, p10 = c10.rgb, p01 = c01.rgb, p11 = c11.rgb;\n"
               "  f16vec3 color = mix(mix(p00, p10, pl.x), mix(p01, p11, pl.x), pl.y);\n"
               "  float16_t l00 = pqLuma1(p00, pqScale), l10 = pqLuma1(p10, pqScale);\n"
               "  float16_t l01 = pqLuma1(p01, pqScale), l11 = pqLuma1(p11, pqScale);\n"
               "  float16_t lC = mix(mix(l00, l10, pl.x), mix(l01, l11, pl.x), pl.y);\n"
               "  float16_t edgeThr = pqScale > 0.0 ? 0.045hf : float16_t(8.0 / 255.0);\n"
               "  float16_t edgeVote = abs(l00 - l01) + abs(lC - l01) + abs(lC - l00);\n"
               "  if (edgeVote > edgeThr) {\n"
               "    f16vec4 left = f16vec4(gx(i + ivec2(-1, 1), pqScale), l01, l00, gx(i + ivec2(-1, 0), pqScale));\n"
               "    f16vec4 right = f16vec4(l11, gx(i + ivec2(2, 1), pqScale), gx(i + ivec2(2, 0), pqScale), l10);\n"
               "    f16vec4 upDown = f16vec4(gx(i + ivec2(0, -1), pqScale), gx(i + ivec2(1, -1), pqScale),\n"
               "                             gx(i + ivec2(1, 2), pqScale), gx(i + ivec2(0, 2), pqScale));\n"
               "    float16_t mean = (left.y + left.z + right.x + right.w) * 0.25hf;\n"
               "    left -= f16vec4(mean); right -= f16vec4(mean); upDown -= f16vec4(mean);\n"
               "    float16_t cdelta = lC - mean;\n"
               "    float sum = float(abs(left.x) + abs(left.y) + abs(left.z) + abs(left.w) + abs(right.x) + abs(right.y) +\n"
               "                      abs(right.z) + abs(right.w) + abs(upDown.x) + abs(upDown.y) + abs(upDown.z) + abs(upDown.w));\n"
               "    float sumMean = 1.014185e+01 / max(sum, 1e-6);\n"
               "    float16_t std = float16_t(min(sumMean * sumMean, 65000.0));\n"
               "    f16vec2 aWY = weightY(pl.x, pl.y + 1.0hf, upDown.x, std);\n"
               "    aWY += weightY(pl.x - 1.0hf, pl.y + 1.0hf, upDown.y, std);\n"
               "    aWY += weightY(pl.x - 1.0hf, pl.y - 2.0hf, upDown.z, std);\n"
               "    aWY += weightY(pl.x, pl.y - 2.0hf, upDown.w, std);\n"
               "    aWY += weightY(pl.x + 1.0hf, pl.y - 1.0hf, left.x, std);\n"
               "    aWY += weightY(pl.x, pl.y - 1.0hf, left.y, std);\n"
               "    aWY += weightY(pl.x, pl.y, left.z, std);\n"
               "    aWY += weightY(pl.x + 1.0hf, pl.y, left.w, std);\n"
               "    aWY += weightY(pl.x - 1.0hf, pl.y - 1.0hf, right.x, std);\n"
               "    aWY += weightY(pl.x - 2.0hf, pl.y - 1.0hf, right.y, std);\n"
               "    aWY += weightY(pl.x - 2.0hf, pl.y, right.z, std);\n"
               "    aWY += weightY(pl.x - 1.0hf, pl.y, right.w, std);\n"
               "    float16_t finalY = (aWY.x > 1e-4hf) ? (aWY.y / aWY.x) : cdelta;\n"
               "    float16_t maxY = max(max(left.y, left.z), max(right.x, right.w));\n"
               "    float16_t minY = min(min(left.y, left.z), min(right.x, right.w));\n"
               "    float16_t sharp = float16_t(pc.b.z > 0.0 ? pc.b.z : 1.15);\n"
               "    if (pqScale > 0.0) {\n"
               "      float16_t lr = maxY - minY;\n"
               "      sharp *= mix(1.0hf, 0.35hf, float16_t(smoothstep(0.22, 0.45, float(lr))));\n"
               "    } else if (pqScale < 0.0) {\n"
               "      float16_t lr = maxY - minY;\n"
               "      sharp *= mix(1.0hf, 0.35hf, float16_t(smoothstep(0.38, 0.78, float(lr))));\n"
               "    }\n"
               "    float16_t deltaY = clamp(sharp * finalY, minY, maxY) - cdelta;\n"
               "    float16_t maxDelta = pqScale > 0.0 ? 0.040hf : float16_t(23.0 / 255.0);\n"
               "    deltaY = clamp(deltaY, -maxDelta, maxDelta);\n"
               "    f16vec3 mnRGB = min(min(p00, p10), min(p01, p11));\n"
               "    f16vec3 mxRGB = max(max(p00, p10), max(p01, p11));\n"
               "    if (pqScale > 0.0) {\n"
               "      float linBil = float(pqLuma(color));\n"
               "      if (linBil > 1e-5) {\n"
               "        float16_t minY2x2 = min(min(l00, l10), min(l01, l11));\n"
               "        float16_t maxY2x2 = max(max(l00, l10), max(l01, l11));\n"
               "        float pqNew = float(clamp(lC + deltaY, minY2x2, maxY2x2));\n"
               "        float linNew = pqLumaInv1(pqNew, pqScale);\n"
               "        color = clamp(color * float16_t(linNew / linBil), mnRGB, mxRGB);\n"
               "      }\n"
               "    } else if (pqScale < 0.0) {\n"
               "      float linBil = float(pqLuma(color));\n"
               "      if (linBil > 1e-4) {\n"
               "        float16_t minY2x2 = min(min(l00, l10), min(l01, l11));\n"
               "        float16_t maxY2x2 = max(max(l00, l10), max(l01, l11));\n"
               "        float pqNew = float(clamp(lC + deltaY, minY2x2, maxY2x2));\n"
               "        float linNew = pqNew * pqNew;\n"
               "        color = clamp(color * float16_t(linNew / max(linBil, 1e-4)), mnRGB, mxRGB);\n"
               "      }\n"
               "    } else {\n"
               "      color = clamp(color + deltaY, mnRGB, mxRGB);\n"
               "    }\n"
               "  }\n"
               "  o = vec4(vec3(color), float(alpha));\n"
               "}\n";
    }
    if (!strcmp(name, "edge_aa_fp16.frag")) {
        *stage = STAGE_FRAGMENT;
        // Explicit FP16 color/luma/edge-walk math; texelFetch coordinates stay ivec2 (FP32/int32).
        return "#version 450\n"
               "#extension GL_EXT_shader_explicit_arithmetic_types_float16 : enable\n"
               "layout(set = 0, binding = 0) uniform sampler2D t0;\n"
               "layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n"
               "layout(location = 0) out vec4 o;\n"
               "float16_t lum(f16vec3 c, float pqScale) {\n"
               "  float l = max(float(dot(c, f16vec3(0.2126hf, 0.7152hf, 0.0722hf))), 0.0);\n"
               "  if (pqScale > 0.0) {\n"
               "    float y = l * (pqScale * 71.42857);\n"
               "    return float16_t(sqrt(y / (y + 1.0)));\n"
               "  }\n"
               "  if (pqScale < 0.0) return float16_t(sqrt(min(l, 1.0)));\n"
               "  return float16_t(min(l, 1.0));\n"
               "}\n"
               "f16vec4 tx(ivec2 p) { return f16vec4(texelFetch(t0, clamp(p, ivec2(0), ivec2(pc.a.zw) - 1), 0)); }\n"
               "void main() {\n"
               "  ivec2 p = ivec2(gl_FragCoord.xy);\n"
               "  float pqScale = pc.b.x;\n"
               "  f16vec4 cM = tx(p);\n"
               "  f16vec4 cN = tx(p + ivec2(0, -1)), cS = tx(p + ivec2(0, 1));\n"
               "  f16vec4 cW = tx(p + ivec2(-1, 0)), cE = tx(p + ivec2(1, 0));\n"
               "  float16_t lM = lum(cM.rgb, pqScale);\n"
               "  float16_t lN = lum(cN.rgb, pqScale), lS = lum(cS.rgb, pqScale);\n"
               "  float16_t lW = lum(cW.rgb, pqScale), lE = lum(cE.rgb, pqScale);\n"
               "  float16_t lMin = min(lM, min(min(lN, lS), min(lW, lE)));\n"
               "  float16_t lMax = max(lM, max(max(lN, lS), max(lW, lE)));\n"
               "  float16_t range = lMax - lMin;\n"
               "  if (range < max(0.125hf, lMax * 0.22hf)) { o = vec4(cM); return; }\n"
               "  if ((lN < lM && lS < lM && lE < lM && lW < lM) ||\n"
               "      (lN > lM && lS > lM && lE > lM && lW > lM)) { o = vec4(cM); return; }\n"
               "  float16_t lNW = lum(tx(p + ivec2(-1, -1)).rgb, pqScale), lNE = lum(tx(p + ivec2(1, -1)).rgb, pqScale);\n"
               "  float16_t lSW = lum(tx(p + ivec2(-1, 1)).rgb, pqScale), lSE = lum(tx(p + ivec2(1, 1)).rgb, pqScale);\n"
               "  float16_t edgeH = abs(lN + lS - 2.0hf * lM) * 2.0hf + abs(lNW + lSW - 2.0hf * lW) + abs(lNE + lSE - 2.0hf * lE);\n"
               "  float16_t edgeV = abs(lE + lW - 2.0hf * lM) * 2.0hf + abs(lNW + lNE - 2.0hf * lN) + abs(lSW + lSE - 2.0hf * lS);\n"
               "  bool isHoriz = edgeH >= edgeV;\n"
               "  float16_t lNeg = isHoriz ? lN : lW, lPos = isHoriz ? lS : lE;\n"
               "  float16_t gNeg = abs(lNeg - lM), gPos = abs(lPos - lM);\n"
               "  bool dirPos = gPos >= gNeg;\n"
               "  float16_t grad = dirPos ? gPos : gNeg;\n"
               "  if (grad < 0.125hf || grad < range * 0.40hf) { o = vec4(cM); return; }\n"
               "  float16_t lSteep = dirPos ? lPos : lNeg;\n"
               "  f16vec4 cSteep = isHoriz ? (dirPos ? cS : cN) : (dirPos ? cE : cW);\n"
               "  float16_t lEdge = 0.5hf * (lM + lSteep);\n"
               "  float16_t gradThresh = 0.25hf * grad;\n"
               "  ivec2 stepPerp = isHoriz ? ivec2(0, dirPos ? 1 : -1) : ivec2(dirPos ? 1 : -1, 0);\n"
               "  ivec2 stepTan = isHoriz ? ivec2(1, 0) : ivec2(0, 1);\n"
               "  bool doneNeg = false, donePos = false;\n"
               "  float16_t distNeg = 4.0hf, distPos = 4.0hf, endNeg = 0.0hf, endPos = 0.0hf;\n"
               "  for (int s = 1; s <= 3; s++) {\n"
               "    float16_t fs = float16_t(s);\n"
               "    if (!doneNeg) {\n"
               "      ivec2 pNeg = p - s * stepTan;\n"
               "      float16_t d = 0.5hf * (lum(tx(pNeg).rgb, pqScale) + lum(tx(pNeg + stepPerp).rgb, pqScale)) - lEdge;\n"
               "      if (abs(d) >= gradThresh) { endNeg = d; distNeg = fs; doneNeg = true; }\n"
               "    }\n"
               "    if (!donePos) {\n"
               "      ivec2 pPos = p + s * stepTan;\n"
               "      float16_t d = 0.5hf * (lum(tx(pPos).rgb, pqScale) + lum(tx(pPos + stepPerp).rgb, pqScale)) - lEdge;\n"
               "      if (abs(d) >= gradThresh) { endPos = d; distPos = fs; donePos = true; }\n"
               "    }\n"
               "    if (doneNeg && donePos) break;\n"
               "  }\n"
               "  if (!doneNeg && !donePos) { o = vec4(cM); return; }\n"
               "  if (doneNeg && donePos && ((endNeg < 0.0hf) == (endPos < 0.0hf))) { o = vec4(cM); return; }\n"
               "  bool centerNeg = (lM - lEdge) < 0.0hf;\n"
               "  bool useNeg = !donePos || (doneNeg && (distNeg < distPos || (distNeg == distPos && ((endNeg < 0.0hf) != centerNeg))));\n"
               "  float16_t endChosen = useNeg ? endNeg : endPos;\n"
               "  if ((endChosen < 0.0hf) == centerNeg) { o = vec4(cM); return; }\n"
               "  float16_t dMin = useNeg ? distNeg : distPos;\n"
               "  float16_t edgeBlend = clamp(0.5hf - (dMin - 0.5hf) / (distNeg + distPos), 0.0hf, 0.5hf);\n"
               "  if (edgeBlend <= 0.0hf) { o = vec4(cM); return; }\n"
               "  if (pqScale > 0.0) {\n"
               "    float linM = max(float(dot(cM.rgb, f16vec3(0.2126hf, 0.7152hf, 0.0722hf))), 0.0);\n"
               "    float linO = max(float(dot(cSteep.rgb, f16vec3(0.2126hf, 0.7152hf, 0.0722hf))), 0.0);\n"
               "    float wM = (1.0 - float(edgeBlend)) / (1.0 + linM);\n"
               "    float wO = float(edgeBlend) / (1.0 + linO);\n"
               "    o = vec4((vec3(cM.rgb) * wM + vec3(cSteep.rgb) * wO) / max(wM + wO, 1e-6), float(cM.a));\n"
               "  } else {\n"
               "    o = vec4(vec3(mix(cM.rgb, cSteep.rgb, edgeBlend)), float(cM.a));\n"
               "  }\n"
               "}\n";
    }
    if (!strcmp(name, "hdr_tonemap_fp16.frag")) {
        *stage = STAGE_FRAGMENT;
        // Explicit FP16 color/matrix math; UV, exp/tanh, and Oklab pow(1/3)/atan stay FP32 for >= 48 dB PSNR.
        return "#version 450\n"
               "#extension GL_EXT_shader_explicit_arithmetic_types_float16 : enable\n"
               "layout(set = 0, binding = 0) uniform sampler2D t0;\n"
               "layout(set = 0, binding = 1) uniform sampler2D t1;\n"
               "layout(push_constant) uniform P { vec4 p0; vec4 p1; vec4 ltint0; vec4 ltint1; vec4 p2; } pc;\n"
               "layout(location = 0) out vec4 c0;\n"
               "f16vec3 rec709ToP3_16(f16vec3 c) {\n"
               "  return f16vec3(\n"
               "    0.8224620hf * c.r + 0.1775380hf * c.g,\n"
               "    0.0331942hf * c.r + 0.9668058hf * c.g,\n"
               "    0.0170826hf * c.r + 0.0723974hf * c.g + 0.9105200hf * c.b);\n"
               "}\n"
               "f16vec3 p3ToRec709_16(f16vec3 p) {\n"
               "  return f16vec3(\n"
               "     1.2249402hf * p.r - 0.2249402hf * p.g,\n"
               "    -0.0420569hf * p.r + 1.0420569hf * p.g,\n"
               "    -0.0196376hf * p.r - 0.0786360hf * p.g + 1.0982736hf * p.b);\n"
               "}\n"
               "vec3 linToSrgb(vec3 c) {\n"
               "  vec3 lo = c * 12.92;\n"
               "  vec3 hi = 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055;\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.0031308)));\n"
               "}\n"
               "f16vec3 expandGamut16(f16vec3 col, float gmode, bool outP3) {\n"
               "  if (gmode < 0.5) return outP3 ? clamp(rec709ToP3_16(max(col, f16vec3(0.0hf))), f16vec3(0.0hf), f16vec3(1.0hf)) : col;\n"
               "  f16vec3 c = max(col, f16vec3(0.0hf));\n"
               "  if (max(c.r, max(c.g, c.b)) <= 1e-5hf) return f16vec3(0.0hf);\n"
               "  float16_t sNorm = max(1.0hf, max(c.r, max(c.g, c.b)));\n"
               "  f16vec3 cn = c / sNorm;\n"
               "  if (gmode > 1.5) {\n"
               "    f16vec3 p3Id = rec709ToP3_16(cn);\n"
               "    f16vec3 p3 = mix(p3Id, cn, 0.72hf);\n"
               "    return outP3 ? clamp(p3 * sNorm, f16vec3(0.0hf), f16vec3(1.0hf)) : (p3ToRec709_16(p3) * sNorm);\n"
               "  }\n"
               "  vec3 cnf = vec3(cn);\n"
               "  vec3 lms0 = vec3(\n"
               "    0.4122214708 * cnf.r + 0.5363325363 * cnf.g + 0.0514459929 * cnf.b,\n"
               "    0.2119034982 * cnf.r + 0.6806995451 * cnf.g + 0.1073969566 * cnf.b,\n"
               "    0.0883024619 * cnf.r + 0.2817188376 * cnf.g + 0.6299787005 * cnf.b);\n"
               "  vec3 lms = pow(max(lms0, vec3(0.0)), vec3(1.0 / 3.0));\n"
               "  float L = 0.2104542553 * lms.x + 0.7936177850 * lms.y - 0.0040720468 * lms.z;\n"
               "  float a = 1.9779984951 * lms.x - 2.4285922050 * lms.y + 0.4505937099 * lms.z;\n"
               "  float b = 0.0259040371 * lms.x + 0.7827717662 * lms.y - 0.8086757660 * lms.z;\n"
               "  float C = sqrt(a * a + b * b);\n"
               "  if (!(C > 1e-6)) return outP3 ? clamp(rec709ToP3_16(c), f16vec3(0.0hf), f16vec3(1.0hf)) : c;\n"
               "  float wNeu = smoothstep(0.025, 0.065, C);\n"
               "  if (wNeu <= 0.0) return outP3 ? clamp(rec709ToP3_16(c), f16vec3(0.0hf), f16vec3(1.0hf)) : c;\n"
               "  float hDeg = atan(b, a) * 57.2957795;\n"
               "  float dh = abs(hDeg - 45.0);\n"
               "  if (dh > 180.0) dh = 360.0 - dh;\n"
               "  float gain = 1.0 + 0.26 * wNeu * (1.0 - 0.85 * (1.0 - smoothstep(20.0, 35.0, dh)));\n"
               "  a *= gain; b *= gain;\n"
               "  float l2 = L + 0.3963377774 * a + 0.2158037573 * b;\n"
               "  float m2 = L - 0.1055613458 * a - 0.0638541728 * b;\n"
               "  float s2 = L - 0.0894841775 * a - 1.2914855480 * b;\n"
               "  float l3 = l2 * l2 * l2, m3 = m2 * m2 * m2, s3 = s2 * s2 * s2;\n"
               "  f16vec3 c7 = f16vec3(\n"
               "     4.0767416621 * l3 - 3.3077115913 * m3 + 0.2309699292 * s3,\n"
               "    -1.2684380046 * l3 + 2.6097574011 * m3 - 0.3413193965 * s3,\n"
               "    -0.0041960863 * l3 - 0.7034186147 * m3 + 1.7076147010 * s3);\n"
               "  f16vec3 p3 = rec709ToP3_16(c7);\n"
               "  float16_t Y = max(dot(p3, f16vec3(0.2289746hf, 0.6917385hf, 0.0792869hf)), 0.0hf);\n"
               "  float16_t minP3 = min(p3.r, min(p3.g, p3.b));\n"
               "  float16_t dLo = Y - minP3;\n"
               "  if (Y > 1e-4hf && dLo > 0.90hf * Y) {\n"
               "    float targetR = 0.90 + 0.10 * tanh((float(dLo) / float(Y) - 0.90) / 0.10);\n"
               "    p3 = f16vec3(Y) + (p3 - f16vec3(Y)) * float16_t((targetR * float(Y)) / float(dLo));\n"
               "  }\n"
               "  float16_t maxP3 = max(p3.r, max(p3.g, p3.b));\n"
               "  if (maxP3 > 1.0hf && Y < 0.999hf) {\n"
               "    float16_t kHi = clamp((1.0hf - Y) / max(maxP3 - Y, 1e-4hf), 0.0hf, 1.0hf);\n"
               "    p3 = f16vec3(Y) + (p3 - f16vec3(Y)) * kHi;\n"
               "  }\n"
               "  f16vec3 p3c = max(p3, f16vec3(0.0hf));\n"
               "  return outP3 ? clamp(p3c * sNorm, f16vec3(0.0hf), f16vec3(1.0hf)) : (p3ToRec709_16(p3c) * sNorm);\n"
               "}\n"
               "void main() {\n"
               "  vec2 uv = gl_FragCoord.xy * pc.p0.xy;\n"
               "  vec3 s = min(max(texture(t0, uv).rgb, 0.0), vec3(10000.0)) + min(max(texture(t1, uv).rgb, 0.0), vec3(10000.0));\n"
               "  float L = 0.2989 * s.r + pc.p0.z * s.g + pc.p0.w * s.b;\n"
               "  float L_sdr = L > 0.0 ? (1.0 - exp(-L)) : 0.0;\n"
               "  float sdrScale = L > 1e-6 ? (L_sdr / L) : 0.0;\n"
               "  float peak = max(pc.p1.w, 1.0);\n"
               "  float gmode = pc.p2.x;\n"
               "  float desat = L_sdr * L_sdr;\n"
               "  if (peak > 1.0001 && gmode > 0.5) desat *= mix(1.0, 0.35, smoothstep(0.85, 2.0, L));\n"
               "  f16vec3 tm_sdr = f16vec3(clamp(mix(s * sdrScale, vec3(1.0) - exp(-s), desat), vec3(0.0), vec3(1.0)));\n"
               "  float16_t avg = clamp(tm_sdr.r * float16_t(2.0 / 3.0) + (tm_sdr.g + tm_sdr.b) * float16_t(pc.p1.x), 0.0hf, 2.0hf);\n"
               "  float16_t om = avg - 1.0hf;\n"
               "  float16_t sat = (1.0hf - om * om) * float16_t(pc.p1.z) + float16_t(pc.p1.y);\n"
               "  float16_t Msdr = max(tm_sdr.r, max(tm_sdr.g, tm_sdr.b));\n"
               "  f16vec3 col = max(mix(f16vec3(Msdr), tm_sdr, sat), f16vec3(0.0hf));\n"
               "  if (peak > 1.0001) {\n"
               "    float sMax = max(s.r, max(s.g, s.b));\n"
               "    float L_eff = max(L, sMax * 0.5);\n"
               "    const float K = 0.85;\n"
               "    if (L_eff > K) {\n"
               "      const float kSdr = 1.0 - exp(-0.85);\n"
               "      const float kSlope = exp(-0.85);\n"
               "      float H = max(peak - kSdr, kSlope);\n"
               "      float L_hdr = kSdr + H * tanh((L_eff - K) * (kSlope / H));\n"
               "      col *= float16_t(L_hdr / max(1.0 - exp(-L_eff), 1e-6));\n"
               "    }\n"
               "    float16_t tStart = float16_t((gmode > 0.5 ? 0.85 : 0.70) * peak);\n"
               "    float16_t mx = max(col.r, max(col.g, col.b));\n"
               "    if (mx > tStart) {\n"
               "      float u = (float(mx) - float(tStart)) / max(peak - float(tStart), 1e-4);\n"
               "      float16_t desatW = float16_t(gmode > 0.5 ? (0.25 * tanh(u * 0.75)) : (0.45 * tanh(u * 0.85)));\n"
               "      col = mix(col, f16vec3(mx), desatW);\n"
               "    }\n"
               "    float16_t mx2 = max(col.r, max(col.g, col.b));\n"
               "    if (mx2 > float16_t(peak)) col *= (float16_t(peak) / mx2);\n"
               "  }\n"
               "  if (pc.ltint0.w > 0.0) {\n"
               "    float lum = float(dot(col, f16vec3(0.299hf, 0.587hf, 0.114hf)));\n"
               "    float pl = lum > 0.0 ? pow(max(lum, 1e-6), pc.ltint1.w) : (pc.ltint1.w == 0.0 ? 1.0 : 0.0);\n"
               "    col = f16vec3(max(mix(vec3(col), pc.ltint0.rgb * pl + pc.ltint1.rgb * lum, pc.ltint0.w), vec3(0.0)));\n"
               "  }\n"
               "  bool outP3 = pc.p2.y > 0.5;\n"
               "  col = expandGamut16(col, gmode, outP3);\n"
               "  c0 = vec4(vec3(col), 0.0);\n"
               "}\n";
    }
    if (!strcmp(name, "imgui_p3.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450 core\n"
               "layout(location = 0) out vec4 fColor;\n"
               "layout(set = 0, binding = 0) uniform sampler2D sTexture;\n"
               "layout(location = 0) in struct { vec4 Color; vec2 UV; } In;\n"
               "vec3 srgbToLin(vec3 c) {\n"
               "  vec3 lo = c / 12.92;\n"
               "  vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.04045)));\n"
               "}\n"
               "vec3 linToSrgb(vec3 c) {\n"
               "  vec3 lo = c * 12.92;\n"
               "  vec3 hi = 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055;\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.0031308)));\n"
               "}\n"
               "void main() {\n"
               "  vec4 col = In.Color * texture(sTexture, In.UV.st);\n"
               "  vec3 lin = srgbToLin(max(col.rgb, 0.0));\n"
               "  vec3 p3 = clamp(vec3(\n"
               "    0.8224620 * lin.r + 0.1775380 * lin.g,\n"
               "    0.0331942 * lin.r + 0.9668058 * lin.g,\n"
               "    0.0170826 * lin.r + 0.0723974 * lin.g + 0.9105200 * lin.b), 0.0, 1.0);\n"
               "  fColor = vec4(linToSrgb(p3), col.a);\n"
               "}\n";
    }
    if (!strcmp(name, "imgui_hdr10.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450 core\n"
               "layout(constant_id = 0) const float PAPER_WHITE_NITS = 140.0;\n"
               "layout(location = 0) out vec4 fColor;\n"
               "layout(set = 0, binding = 0) uniform sampler2D sTexture;\n"
               "layout(location = 0) in struct { vec4 Color; vec2 UV; } In;\n"
               "vec3 srgbToLin(vec3 c) {\n"
               "  vec3 lo = c / 12.92;\n"
               "  vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.04045)));\n"
               "}\n"
               "vec3 pqOetf(vec3 L) {\n"
               "  vec3 x = clamp(L, 0.0, 1.0);\n"
               "  vec3 lm = mix(vec3(0.0), exp2(0.1593017578125 * log2(max(x, vec3(1e-10)))), greaterThan(x, vec3(0.0)));\n"
               "  vec3 num = vec3(0.8359375) + 18.8515625 * lm;\n"
               "  vec3 den = vec3(1.0) + 18.6875 * lm;\n"
               "  return mix(vec3(0.0), exp2(78.84375 * log2(max(num / den, vec3(1e-10)))), greaterThan(x, vec3(0.0)));\n"
               "}\n"
               "void main() {\n"
               "  vec4 col = In.Color * texture(sTexture, In.UV.st);\n"
               "  vec3 lin = srgbToLin(max(col.rgb, 0.0));\n"
               "  vec3 c20 = max(vec3(\n"
               "    dot(lin, vec3(0.6274039, 0.3292830, 0.0433131)),\n"
               "    dot(lin, vec3(0.0690973, 0.9195404, 0.0113623)),\n"
               "    dot(lin, vec3(0.0163914, 0.0880133, 0.8955953))), 0.0);\n"
               "  fColor = vec4(pqOetf(c20 * (PAPER_WHITE_NITS / 10000.0)), col.a);\n"
               "}\n";
    }
    if (!strcmp(name, "imgui_scrgb.frag")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450 core\n"
               "layout(constant_id = 0) const float PAPER_WHITE_NITS = 140.0;\n"
               "layout(location = 0) out vec4 fColor;\n"
               "layout(set = 0, binding = 0) uniform sampler2D sTexture;\n"
               "layout(location = 0) in struct { vec4 Color; vec2 UV; } In;\n"
               "vec3 srgbToLin(vec3 c) {\n"
               "  vec3 lo = c / 12.92;\n"
               "  vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));\n"
               "  return mix(lo, hi, greaterThan(c, vec3(0.04045)));\n"
               "}\n"
               "void main() {\n"
               "  vec4 col = In.Color * texture(sTexture, In.UV.st);\n"
               "  vec3 lin = srgbToLin(max(col.rgb, 0.0)) * (PAPER_WHITE_NITS / 80.0);\n"
               "  fColor = vec4(lin, col.a);\n"
               "}\n";
    }
    if (!strcmp(name, "clear.vert")) {
        *stage = STAGE_VERTEX;
        return "#version 450\n"
               "layout(push_constant) uniform P { vec4 c; vec4 d; } pc;\n"
               "void main() {\n"
               "  vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
               "  gl_Position = vec4(p * 2.0 - 1.0, pc.d.x, 1.0);\n"
               "}\n";
    }
    // clear.frag.<f|i|u><index>: writes the push-constant colour to colour target <index>
    if (!strncmp(name, "clear.frag.", 11)) {
        *stage = STAGE_FRAGMENT;
        static __thread char buf[512];
        char k = name[11];
        int idx = atoi(name + 12);
        const char *ty = k == 'i' ? "ivec4" : k == 'u' ? "uvec4" : "vec4";
        const char *cv = k == 'i' ? "floatBitsToInt(pc.c)" : k == 'u' ? "floatBitsToUint(pc.c)" : "pc.c";
        snprintf(buf, sizeof buf,
                 "#version 450\n"
                 "layout(push_constant) uniform P { vec4 c; vec4 d; } pc;\n"
                 "layout(location = %d) out %s o;\n"
                 "void main() { o = %s; }\n", idx, ty, cv);
        return buf;
    }
    if (!strcmp(name, "clear.frag.none")) {
        *stage = STAGE_FRAGMENT;
        return "#version 450\nvoid main() {}\n";
    }
    return NULL;
}

VkShaderModule vk_builtin_shader(const char *name) {
    static struct { char name[32]; VkShaderModule m; } cache[64];
    static int n;
    for (int i = 0; i < n; i++) if (!strcmp(cache[i].name, name)) return cache[i].m;
    int stage = 0;
    const char *src = builtin_src(name, &stage);
    if (!src) FATAL("no built-in shader %s\n", name);
    VkShaderModule m = vk_compile_glsl(src, stage, name);
    if (!m) FATAL("built-in shader %s failed to compile\n", name);
    if (n < 64) { snprintf(cache[n].name, sizeof cache[n].name, "%s", name); cache[n++].m = m; }
    return m;
}
