// Pure-C 2-way set-associative descriptor-set cache with ARM64 128-bit non-linear (MUL+UMULH) hashing
// and atomic per-NvnTexEntry format fast-skip flag helpers.
// Included from runtime/nvn/vulkan/exec.c and unit tests (zero Vulkan device dependencies).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum {
    DS_SET_CACHE_SETS = 4096,
    DS_SET_CACHE_WAYS = 2,
};

typedef struct {
    uint64_t seq;
    uint64_t h1;
    uint64_t h2;
    uint64_t handle;  // VkDescriptorSet stored as opaque uint64_t for standalone host/Bionic testing
} DsSetCacheWay;

typedef struct {
    DsSetCacheWay ways[DS_SET_CACHE_SETS][DS_SET_CACHE_WAYS];
    uint8_t victim[DS_SET_CACHE_SETS];  // 1-bit true 2-way LRU victim selector
} DsSetCache;

// Non-linear 64x64 -> 128-bit wyhash/mum fold: compiles to single MUL + UMULH on ARM64 Cortex-X925.
// Avoids GF(2) linear cancellation on paired/repeated 64-bit descriptor handles while cutting multiply count vs dual-FNV.
static inline void ds_hash_init(uint64_t layout_bits, uint64_t *h1, uint64_t *h2) {
    *h1 = layout_bits ^ 0x9E3779B97F4A7C15ull;
    *h2 = (layout_bits * 0xBF58476D1CE4E5B9ull) ^ 0xC2B2AE3D27D4EB4Full;
}

static inline void ds_hash_mix128(uint64_t *h1, uint64_t *h2, uint64_t w0, uint64_t w1) {
#if defined(__SIZEOF_INT128__)
    uint64_t a = w0 ^ *h1 ^ 0xA0761D6478BD642Full;
    uint64_t b = w1 ^ *h2 ^ 0xE7037ED1A0B428DBull;
    __uint128_t prod = (__uint128_t)a * (__uint128_t)b;
    uint64_t lo = (uint64_t)prod;
    uint64_t hi = (uint64_t)(prod >> 64);
    *h1 = lo ^ (hi >> 1) ^ a;
    *h2 = hi ^ (lo << 1) ^ b;
#else
    uint64_t a = (w0 ^ *h1 ^ 0xA0761D6478BD642Full) * 0x9E3779B97F4A7C15ull;
    uint64_t b = (w1 ^ *h2 ^ 0xE7037ED1A0B428DBull) * 0xFF51AFD7ED558CCDull;
    a ^= a >> 29;
    b ^= b >> 33;
    *h1 = a ^ b;
    *h2 = (a * 0xBF58476D1CE4E5B9ull) ^ (b + 0x94D049BB133111EBull);
#endif
}

static inline uint32_t ds_set_cache_index(uint64_t h1, uint64_t h2) {
    return (uint32_t)((h1 ^ (h1 >> 32) ^ (h2 >> 17)) & (DS_SET_CACHE_SETS - 1u));
}

static inline bool ds_set_cache_lookup(DsSetCache *c, uint64_t seq, uint64_t h1, uint64_t h2,
                                       uint32_t *out_idx, uint64_t *out_handle) {
    uint32_t idx = ds_set_cache_index(h1, h2);
    if (out_idx) *out_idx = idx;
    DsSetCacheWay *w = c->ways[idx];
    if (w[0].seq == seq && w[0].h1 == h1 && w[0].h2 == h2) {
        c->victim[idx] = 1u;
        if (out_handle) *out_handle = w[0].handle;
        return true;
    }
    if (w[1].seq == seq && w[1].h1 == h1 && w[1].h2 == h2) {
        c->victim[idx] = 0u;
        if (out_handle) *out_handle = w[1].handle;
        return true;
    }
    return false;
}

static inline void ds_set_cache_insert(DsSetCache *c, uint32_t idx, uint64_t seq, uint64_t h1, uint64_t h2,
                                       uint64_t handle) {
    DsSetCacheWay *w = c->ways[idx];
    uint32_t way;
    if (w[0].seq != seq) way = 0u;
    else if (w[1].seq != seq) way = 1u;
    else way = c->victim[idx] & 1u;
    w[way].seq = seq;
    w[way].h1 = h1;
    w[way].h2 = h2;
    w[way].handle = handle;
    c->victim[idx] = (uint8_t)(way ^ 1u);
}

static inline void ds_set_cache_reset(DsSetCache *c) {
    memset(c, 0, sizeof *c);
}

// Per-NvnTexEntry cached format fast-skip bits (atomic release on register/clear, acquire on vk-render read).
enum {
    NVN_TEX_FF_VALID     = 1u << 0,
    NVN_TEX_FF_LINEAR_OK = 1u << 1,  // vk_format_filters_linear(tfmt) == true -> skip stage_fill_soft_linear
    NVN_TEX_FF_INT_FMT   = 1u << 2,  // vk_format_int_kind(tfmt) != 0 -> needs tex_int_kinds inspection
};

static inline void nvn_tex_ff_clear(uint8_t *flags) {
    __atomic_store_n(flags, 0u, __ATOMIC_RELEASE);
}

static inline bool nvn_tex_ff_read(const uint8_t *flags, const uint32_t *gen,
                                   uint32_t cur_gen, uint8_t *out_flags) {
    uint8_t f = __atomic_load_n(flags, __ATOMIC_ACQUIRE);
    if (!(f & NVN_TEX_FF_VALID)) return false;
    uint32_t g = __atomic_load_n(gen, __ATOMIC_RELAXED);
    if (g != cur_gen) return false;
    // Re-check flags after reading gen so a concurrent slot_apply clear cannot pair old gen with stale bits.
    if (__atomic_load_n(flags, __ATOMIC_ACQUIRE) != f) return false;
    *out_flags = f;
    return true;
}

static inline void nvn_tex_ff_write(uint8_t *flags, uint32_t *gen,
                                    uint32_t cur_gen, bool linear_ok, bool is_int_fmt) {
    uint8_t f = (uint8_t)(NVN_TEX_FF_VALID |
                          (linear_ok ? NVN_TEX_FF_LINEAR_OK : 0u) |
                          (is_int_fmt ? NVN_TEX_FF_INT_FMT : 0u));
    __atomic_store_n(gen, cur_gen, __ATOMIC_RELAXED);
    __atomic_store_n(flags, f, __ATOMIC_RELEASE);
}
