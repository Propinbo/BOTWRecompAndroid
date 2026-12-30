// Cumulative per-frame synchronous No-Vanish wait budget for residual cold PSO misses on vk-render.
// Included from runtime/nvn/vulkan/exec.c and tools/test_no_vanish_budget.c.
#pragma once

#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

enum {
    VK_NO_VANISH_DEFAULT_US = 2000u,    /* 2.0 ms cumulative cap per frame */
    VK_NO_VANISH_MAX_US     = 8000u,    /* 8.0 ms hard ceiling */
    VK_ZERO_SKIP_DEFAULT_US = 300000u,  /* 300 ms cumulative per-frame ceiling when AOT is Ready */
    VK_ZERO_SKIP_MAX_US     = 1000000u, /* 1000 ms hard ceiling */
};

static inline bool vk_no_vanish_parse_ms(const char *env_val, uint64_t *out_ns) {
    if (!env_val || !*env_val) return false;
    char *end = NULL;
    errno = 0;
    double ms = strtod(env_val, &end);
    if (end == env_val || !isfinite(ms)) return false;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
    if (*end != '\0') return false;
    uint64_t ns = 0;
    if (errno == ERANGE) {
        ns = (ms >= (double)VK_NO_VANISH_MAX_US / 1000.0 || ms == HUGE_VAL)
                 ? (uint64_t)VK_NO_VANISH_MAX_US * 1000ull
                 : 0ull;
    } else if (ms <= 0.0) {
        ns = 0ull;
    } else {
        double us = ms * 1000.0;
        if (us > (double)VK_NO_VANISH_MAX_US) us = (double)VK_NO_VANISH_MAX_US;
        ns = (uint64_t)(us * 1000.0 + 0.5);
    }
    if (out_ns) *out_ns = ns;
    return true;
}

static inline uint64_t vk_no_vanish_budget_ns(const char *env_val) {
    uint64_t ns = 0;
    if (vk_no_vanish_parse_ms(env_val, &ns)) return ns;
    return (uint64_t)VK_NO_VANISH_DEFAULT_US * 1000ull;
}

typedef struct {
    uint64_t frame;
    uint64_t spent_ns;
    uint64_t limit_ns;
} VkNoVanishBudget;

static inline uint64_t vk_no_vanish_remaining_ns(VkNoVanishBudget *b, uint64_t frame) {
    if (!b || b->limit_ns == 0) return 0;
    if (b->frame != frame) {
        b->frame = frame;
        b->spent_ns = 0;
    }
    return (b->spent_ns < b->limit_ns) ? (b->limit_ns - b->spent_ns) : 0;
}

static inline void vk_no_vanish_account(VkNoVanishBudget *b, uint64_t frame, uint64_t dt_ns) {
    if (!b) return;
    if (b->frame != frame) {
        b->frame = frame;
        b->spent_ns = 0;
    }
    if (dt_ns > UINT64_MAX - b->spent_ns) b->spent_ns = UINT64_MAX;
    else b->spent_ns += dt_ns;
}

static inline void vk_no_vanish_reset(VkNoVanishBudget *b) {
    if (!b) return;
    b->frame = ~0ull;
    b->spent_ns = 0;
}

static inline bool vk_zero_skip_parse_ms(const char *env_val, uint64_t *out_ns) {
    if (!env_val || !*env_val) return false;
    char *end = NULL;
    errno = 0;
    double ms = strtod(env_val, &end);
    if (end == env_val || !isfinite(ms)) return false;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
    if (*end != '\0') return false;
    uint64_t ns = 0;
    if (errno == ERANGE) {
        ns = (ms >= (double)VK_ZERO_SKIP_MAX_US / 1000.0 || ms == HUGE_VAL)
                 ? (uint64_t)VK_ZERO_SKIP_MAX_US * 1000ull
                 : 0ull;
    } else if (ms <= 0.0) {
        ns = 0ull;
    } else {
        double us = ms * 1000.0;
        if (us > (double)VK_ZERO_SKIP_MAX_US) us = (double)VK_ZERO_SKIP_MAX_US;
        ns = (uint64_t)(us * 1000.0 + 0.5);
    }
    if (out_ns) *out_ns = ns;
    return true;
}

static inline uint64_t vk_zero_skip_budget_ns(const char *env_val) {
    uint64_t ns = 0;
    if (vk_zero_skip_parse_ms(env_val, &ns)) return ns;
    return (uint64_t)VK_ZERO_SKIP_DEFAULT_US * 1000ull;
}

typedef VkNoVanishBudget VkZeroSkipBudget;

static inline uint64_t vk_zero_skip_remaining_ns(VkZeroSkipBudget *b, uint64_t frame) {
    return vk_no_vanish_remaining_ns(b, frame);
}

static inline void vk_zero_skip_account(VkZeroSkipBudget *b, uint64_t frame, uint64_t dt_ns) {
    vk_no_vanish_account(b, frame, dt_ns);
}

static inline void vk_zero_skip_reset(VkZeroSkipBudget *b) {
    vk_no_vanish_reset(b);
}
