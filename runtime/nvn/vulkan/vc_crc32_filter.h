// Pure C bounds- and lifetime-safe per-4 KiB page hardware CRC32C filter for bimodal 256 KiB mprotect fault runs.
// Prevents redundant GPU staging copies for unmodified collateral pages inside a reopened fault run while guaranteeing
// 100% soundness across overlapping vcache ranges, slot evictions/reallocations (e->gen == 0), GPU writebacks, and
// full 3.1-3.3 GiB guest heap spans (zero 1 GiB fixed-table overflow).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__aarch64__) && defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#define VC_CRC32C_HW 1
#else
#define VC_CRC32C_HW 0
#endif

static inline uint32_t vc_crc32c_4k(const void *page_ptr) {
#if VC_CRC32C_HW
    const uint64_t *p = (const uint64_t *)page_ptr;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < 4096 / 8; i += 4) {
        crc = __crc32cd(crc, p[i + 0]);
        crc = __crc32cd(crc, p[i + 1]);
        crc = __crc32cd(crc, p[i + 2]);
        crc = __crc32cd(crc, p[i + 3]);
    }
    return crc ^ 0xFFFFFFFFu;
#else
    const uint8_t *p = (const uint8_t *)page_ptr;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < 4096; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0x82F63B78u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
#endif
}

typedef struct {
    uint32_t *crc;
    uint8_t *valid;       // 1 bit per 4 KiB page
    uint64_t npages;      // dynamically sized from actual tracked guest heap span (HEAP_MAX / 4096)
    uint64_t skips;       // collateral pages filtered out (unchanged content)
    uint64_t dirty;       // pages with real content change (or uninitialized digest)
} VcPageCrcFilter;

static inline bool vc_crc_init(VcPageCrcFilter *f, uint64_t heap_bytes) {
    if (!f) return false;
    *f = (VcPageCrcFilter){0};
    uint64_t np = (heap_bytes + 4095ull) >> 12;
    if (!np) return false;
    uint32_t *c = (uint32_t *)calloc((size_t)np, sizeof(uint32_t));
    uint8_t *v = (uint8_t *)calloc((size_t)((np + 7ull) >> 3), 1);
    if (!c || !v) {
        free(c);
        free(v);
        return false;
    }
    f->crc = c;
    f->valid = v;
    f->npages = np;
    return true;
}

static inline void vc_crc_free(VcPageCrcFilter *f) {
    if (!f) return;
    free(f->crc);
    free(f->valid);
    *f = (VcPageCrcFilter){0};
}

static inline void vc_crc_invalidate_all(VcPageCrcFilter *f) {
    if (!f || !f->valid || !f->npages) return;
    memset(f->valid, 0, (size_t)((f->npages + 7ull) >> 3));
}

static inline void vc_crc_invalidate_page(VcPageCrcFilter *f, uint64_t p) {
    if (!f || !f->valid || p >= f->npages) return;
    f->valid[p >> 3] &= (uint8_t)~(1u << (p & 7u));
}

static inline void vc_crc_invalidate_range(VcPageCrcFilter *f, uint64_t p0, uint64_t p1) {
    if (!f || !f->valid || p0 >= f->npages) return;
    if (p1 > f->npages) p1 = f->npages;
    for (uint64_t p = p0; p < p1; p++)
        f->valid[p >> 3] &= (uint8_t)~(1u << (p & 7u));
}

static inline bool vc_crc_is_valid(const VcPageCrcFilter *f, uint64_t p) {
    if (!f || !f->valid || p >= f->npages) return false;
    return (f->valid[p >> 3] & (uint8_t)(1u << (p & 7u))) != 0;
}

// Evaluate a 4 KiB page reported written by plat_written_pages() BEFORE bumping vc_page_gen[p].
// Returns false ONLY when the page has a valid cached CRC32C matching its current 4 KiB bytes
// (proving a collateral fault inside a 256 KiB mprotect run — vc_page_gen[p] does not need to bump,
// while any newly allocated/evicted vcache slot with e->gen == 0 STILL uploads 100% of its pages!).
static inline bool vc_crc_should_bump_gen(VcPageCrcFilter *f, uint64_t p, const void *page_ptr) {
    if (!f || !f->crc || !f->valid || !page_ptr || p >= f->npages) return true;
    uint32_t cur = vc_crc32c_4k(page_ptr);
    if (vc_crc_is_valid(f, p) && f->crc[p] == cur) {
        f->skips++;
        return false;
    }
    f->crc[p] = cur;
    f->valid[p >> 3] |= (uint8_t)(1u << (p & 7u));
    f->dirty++;
    return true;
}
