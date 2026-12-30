// Stage S13 Gate 3: Multi-core startup RomFS shader precompiler & batched flat-RSS PipeKey prewarmer.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if defined(__linux__) || defined(__ANDROID__)
#include <sched.h>
#include <sys/resource.h>
#endif

#include "../../botw_formats.h"
#include "../maxwell/shader.h"
#include "pack_crc32c.h"
#include "pso_synth.h"
#include "romfs_precompile.h"

#if defined(__ANDROID__) && !defined(LARECOMP_STANDALONE_TEST)
#include <SDL3/SDL.h>
#include "../../mods.h"
#include "../../paths.h"
#include "../../romfs_build.h"
#include "../../rt.h"
#include "../../settings.h"
#include "pipe_manifest.h"
#include "shader_meta_cache.h"
#include "shader_pack.h"
#include "shaders.h"
#include "vk.h"
#if defined(__has_include)
#if __has_include("benchmark_commit.h")
#include "benchmark_commit.h"
#endif
#endif
#ifndef MW_PREPARE_ID
#define MW_PREPARE_ID "unknown"
#endif
#define PC_LOG(...) LOG(__VA_ARGS__)
#define PC_RUNTIME 1
#else
#define PC_LOG(...) ((void)0)
#define PC_RUNTIME 0
#endif

/* [prepare-id begin] Which shaders the game's files have (benchmark_commit.cmake hashes it, MW_PREPARE_ID): after a change
 * here the players' files are looked through again, and what is new is prepared. */
static inline uint16_t rd_le16(const uint8_t *p) {
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}
static inline uint32_t rd_le32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
static inline int32_t rd_le32s(const uint8_t *p) {
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}
static inline uint64_t rd_le64(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, 8);
    return v;
}

#ifdef __ANDROID__
static uint64_t pc_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#endif

static void pc_hash128(const void *data, size_t len, uint32_t tag1, uint32_t tag2,
                       uint64_t *out_h1, uint64_t *out_h2) {
    uint32_t c1 = vk_pack_crc32c_update(0xA5A55A5Au ^ tag1, data, len);
    const uint8_t *b = (const uint8_t *)data;
    uint64_t a = 0xcbf29ce484222325ull ^ ((uint64_t)tag1 << 32) ^ (uint64_t)len;
    uint64_t c = 0x9E3779B97F4A7C15ull ^ ((uint64_t)tag2 << 32) ^ (uint64_t)c1;
    size_t n = len;
    for (; n >= 8; n -= 8, b += 8) {
        uint64_t w;
        memcpy(&w, b, 8);
        a = (a ^ w) * 0x9E3779B97F4A7C15ull;
        a ^= a >> 29;
        c = (c + w) * 0xBF58476D1CE4E5B9ull;
        c ^= c >> 31;
    }
    for (; n; n--, b++) {
        a = (a ^ *b) * 0x100000001B3ull;
        c = (c ^ ((uint64_t)(*b) * 0x9E3779B9ull)) * 0x94D049BB133111EBull;
    }
    a ^= ((uint64_t)c1 << 17) ^ (a >> 33);
    c ^= ((uint64_t)tag2 << 21) ^ (c >> 29);
    *out_h1 = a ? a : 1ull;
    *out_h2 = c ? c : 1ull;
}

/* ================================================================== RomfsPairSet */

void romfs_pair_set_init(RomfsPairSet *s) {
    if (s) memset(s, 0, sizeof *s);
}

void romfs_pair_set_free(RomfsPairSet *s) {
    if (!s) return;
    for (uint32_t i = 0; i < s->nblobs; i++) free(s->blobs[i].code);
    free(s->blobs);
    free(s->blob_kh1);
    free(s->blob_slot);
    free(s->pairs);
    free(s->pair_kh1);
    free(s->pair_slot);
    memset(s, 0, sizeof *s);
}

static bool blob_idx_grow(RomfsPairSet *s, size_t min_cap) {
    size_t nc = s->blob_idx_cap ? s->blob_idx_cap * 2 : 2048u;
    while (nc < min_cap) nc *= 2;
    uint64_t *nh = (uint64_t *)calloc(nc, sizeof *nh);
    uint32_t *ns = (uint32_t *)calloc(nc, sizeof *ns);
    if (!nh || !ns) { free(nh); free(ns); return false; }
    size_t mask = nc - 1;
    for (uint32_t i = 0; i < s->nblobs; i++) {
        size_t pos = (size_t)(s->blobs[i].h1 & mask);
        while (ns[pos]) pos = (pos + 1) & mask;
        nh[pos] = s->blobs[i].h1;
        ns[pos] = i + 1u;
    }
    free(s->blob_kh1);
    free(s->blob_slot);
    s->blob_kh1 = nh;
    s->blob_slot = ns;
    s->blob_idx_cap = nc;
    return true;
}

static bool pair_idx_grow(RomfsPairSet *s, size_t min_cap) {
    size_t nc = s->pair_idx_cap ? s->pair_idx_cap * 2 : 4096u;
    while (nc < min_cap) nc *= 2;
    uint64_t *nh = (uint64_t *)calloc(nc, sizeof *nh);
    uint32_t *ns = (uint32_t *)calloc(nc, sizeof *ns);
    if (!nh || !ns) { free(nh); free(ns); return false; }
    size_t mask = nc - 1;
    for (uint32_t i = 0; i < s->npairs; i++) {
        size_t pos = (size_t)(s->pairs[i].pair_h1 & mask);
        while (ns[pos]) pos = (pos + 1) & mask;
        nh[pos] = s->pairs[i].pair_h1;
        ns[pos] = i + 1u;
    }
    free(s->pair_kh1);
    free(s->pair_slot);
    s->pair_kh1 = nh;
    s->pair_slot = ns;
    s->pair_idx_cap = nc;
    return true;
}

static int romfs_intern_blob(RomfsPairSet *s, const uint8_t *code, uint32_t size,
                             uint32_t const_off, uint32_t const_sz, uint8_t stage) {
    if (!s || !code || size < 0x88u) return -1;
    uint32_t cmax = (const_off > 0x80u && const_off <= size) ? const_off : size;
    if (const_off == 0) const_sz = 0;
    else if ((uint64_t)const_off + const_sz > size) const_sz = (const_off < size) ? (size - const_off) : 0;

    if (!maxwell_precheck_supported(code, cmax, stage)) {
        s->n_filtered++;
        return -1;
    }
    uint64_t h1 = 0, h2 = 0;
    pc_hash128(code, size, (uint32_t)stage ^ (const_off << 8), const_sz, &h1, &h2);
    if (!s->blob_idx_cap || (s->nblobs + 1u) * 10u >= s->blob_idx_cap * 6u) {
        if (!blob_idx_grow(s, s->blob_idx_cap ? s->blob_idx_cap * 2 : 2048u)) return -1;
    }
    size_t mask = s->blob_idx_cap - 1;
    size_t pos = (size_t)(h1 & mask);
    while (s->blob_slot[pos]) {
        if (s->blob_kh1[pos] == h1) {
            uint32_t idx = s->blob_slot[pos] - 1u;
            const RomfsCodeBlob *b = &s->blobs[idx];
            if (b->h2 == h2 && b->stage == stage && b->size == size &&
                b->const_off == const_off && b->const_sz == const_sz &&
                memcmp(b->code, code, size) == 0)
                return (int)idx;
        }
        pos = (pos + 1) & mask;
    }
    if (s->nblobs >= s->cap_blobs) {
        uint32_t nc = s->cap_blobs ? s->cap_blobs * 2u : 512u;
        RomfsCodeBlob *nb = (RomfsCodeBlob *)realloc(s->blobs, (size_t)nc * sizeof *nb);
        if (!nb) return -1;
        s->blobs = nb;
        s->cap_blobs = nc;
    }
    uint8_t *copy = (uint8_t *)malloc(size);
    if (!copy) return -1;
    memcpy(copy, code, size);
    uint32_t idx = s->nblobs++;
    s->blobs[idx] = (RomfsCodeBlob){
        .code = copy, .size = size, .const_off = const_off, .const_sz = const_sz,
        .h1 = h1, .h2 = h2, .stage = stage,
    };
    s->blob_kh1[pos] = h1;
    s->blob_slot[pos] = idx + 1u;
    return (int)idx;
}

static bool romfs_add_pair_role(RomfsPairSet *s, uint32_t vs_idx, uint32_t fs_idx, uint8_t role) {
    if (!s || vs_idx >= s->nblobs || fs_idx >= s->nblobs) return false;
    const RomfsCodeBlob *vb = &s->blobs[vs_idx];
    const RomfsCodeBlob *fb = &s->blobs[fs_idx];
    uint64_t ph1 = vb->h1 ^ (fb->h1 * 0x9E3779B97F4A7C15ull);
    uint64_t ph2 = vb->h2 ^ (fb->h2 * 0xBF58476D1CE4E5B9ull);
    ph1 ^= ph1 >> 31;
    ph2 ^= ph2 >> 29;
    if (!ph1) ph1 = 1ull;
    if (!ph2) ph2 = 1ull;

    if (!s->pair_idx_cap || (s->npairs + 1u) * 10u >= s->pair_idx_cap * 6u) {
        if (!pair_idx_grow(s, s->pair_idx_cap ? s->pair_idx_cap * 2 : 4096u)) return false;
    }
    size_t mask = s->pair_idx_cap - 1;
    size_t pos = (size_t)(ph1 & mask);
    while (s->pair_slot[pos]) {
        if (s->pair_kh1[pos] == ph1) {
            RomfsShaderPair *p = &s->pairs[s->pair_slot[pos] - 1u];
            if (p->vs_idx == vs_idx && p->fs_idx == fs_idx) {
                if (p->role == PSO_ROLE_UNKNOWN && role != PSO_ROLE_UNKNOWN) p->role = role;
                s->n_dedup_skips++;
                return false;
            }
        }
        pos = (pos + 1) & mask;
    }
    if (s->npairs >= s->cap_pairs) {
        uint32_t nc = s->cap_pairs ? s->cap_pairs * 2u : 1024u;
        RomfsShaderPair *np = (RomfsShaderPair *)realloc(s->pairs, (size_t)nc * sizeof *np);
        if (!np) return false;
        s->pairs = np;
        s->cap_pairs = nc;
    }
    uint32_t idx = s->npairs++;
    s->pairs[idx] = (RomfsShaderPair){
        .vs_idx = vs_idx, .fs_idx = fs_idx, .pair_h1 = ph1, .pair_h2 = ph2, .role = role
    };
    s->pair_kh1[pos] = ph1;
    s->pair_slot[pos] = idx + 1u;
    return true;
}

static bool romfs_add_pair(RomfsPairSet *s, uint32_t vs_idx, uint32_t fs_idx) {
    return romfs_add_pair_role(s, vs_idx, fs_idx, PSO_ROLE_UNKNOWN);
}

/* ================================================================== BNSH & BAHS Parsers */

static void parse_nvn_control_const(const uint8_t *ctrl, size_t avail, uint32_t *out_off, uint32_t *out_sz) {
    *out_off = 0;
    *out_sz = 0;
    if (!ctrl || avail < 0x704u) return;
    if (rd_le32(ctrl) != 0x98761234u) return;
    *out_sz = rd_le32(ctrl + 0x6FCu);
    *out_off = rd_le32(ctrl + 0x700u);
}

uint32_t romfs_scan_bnsh(const uint8_t *data, size_t size, RomfsPairSet *s) {
    if (!data || !s || size < 0xA0u) return 0;
    uint32_t added = 0;
    for (size_t pos = 0; pos + 0xA0u <= size; pos += 4u) {
        if (data[pos] != 'B' || data[pos + 1] != 'N' || data[pos + 2] != 'S' || data[pos + 3] != 'H')
            continue;
        size_t b = pos;
        if (b + 0xA0u > size) break;
        if (memcmp(data + b + 0x60u, "grsc", 4) != 0) continue;
        s->n_bnsh++;
        size_t g = b + 0x60u;
        uint32_t n_var = rd_le32(data + g + 0x1Cu);
        uint64_t var_off = rd_le64(data + g + 0x20u);
        if (n_var == 0 || n_var > 250000u || var_off > size - b) continue;

        for (uint32_t v = 0; v < n_var; v++) {
            uint64_t rem = (uint64_t)(size - b);
            uint64_t v_off = (uint64_t)v * 0x40ull;
            if (var_off > rem || v_off > rem - var_off) break;
            uint64_t vo_rel = var_off + v_off;
            if (0x40ull > rem - vo_rel) break;
            uint64_t bin_rel = rd_le64(data + b + vo_rel + 0x10u);
            if (!bin_rel || bin_rel > rem || 0x40ull > rem - bin_rel) continue;
            size_t po = b + (size_t)bin_rel;
            /* Stage pointers at po+0x08: 0=VS, 1=TCS, 2=TES, 3=GS, 4=FS, 5=CS. */
            uint64_t vs_srel = rd_le64(data + po + 0x08u);
            uint64_t fs_srel = rd_le64(data + po + 0x08u + 4u * 8u);
            if (!vs_srel || !fs_srel) continue;
            if (vs_srel > rem || 0x20ull > rem - vs_srel || fs_srel > rem || 0x20ull > rem - fs_srel) continue;

            size_t vso = b + (size_t)vs_srel;
            size_t fso = b + (size_t)fs_srel;
            uint64_t v_ctrl_rel = rd_le64(data + vso + 0x08u);
            uint64_t v_code_rel = rd_le64(data + vso + 0x10u);
            uint32_t v_code_sz  = rd_le32(data + vso + 0x18u);
            uint32_t v_ctrl_sz  = rd_le32(data + vso + 0x1Cu);

            uint64_t f_ctrl_rel = rd_le64(data + fso + 0x08u);
            uint64_t f_code_rel = rd_le64(data + fso + 0x10u);
            uint32_t f_code_sz  = rd_le32(data + fso + 0x18u);
            uint32_t f_ctrl_sz  = rd_le32(data + fso + 0x1Cu);

            if (!v_code_rel || v_code_sz < 0x88u || v_code_rel > rem || (uint64_t)v_code_sz > rem - v_code_rel) continue;
            if (!f_code_rel || f_code_sz < 0x88u || f_code_rel > rem || (uint64_t)f_code_sz > rem - f_code_rel) continue;

            uint32_t vc_off = 0, vc_sz = 0, fc_off = 0, fc_sz = 0;
            if (v_ctrl_rel && v_ctrl_rel < size - b) {
                size_t avail = (size - b) - (size_t)v_ctrl_rel;
                if (v_ctrl_sz && v_ctrl_sz < avail) avail = v_ctrl_sz;
                parse_nvn_control_const(data + b + v_ctrl_rel, avail, &vc_off, &vc_sz);
            }
            if (f_ctrl_rel && f_ctrl_rel < size - b) {
                size_t avail = (size - b) - (size_t)f_ctrl_rel;
                if (f_ctrl_sz && f_ctrl_sz < avail) avail = f_ctrl_sz;
                parse_nvn_control_const(data + b + f_ctrl_rel, avail, &fc_off, &fc_sz);
            }
            int vi = romfs_intern_blob(s, data + b + v_code_rel, v_code_sz, vc_off, vc_sz, STAGE_VERTEX);
            int fi = (vi >= 0) ? romfs_intern_blob(s, data + b + f_code_rel, f_code_sz, fc_off, fc_sz, STAGE_FRAGMENT) : -1;
            if (vi >= 0 && fi >= 0 && romfs_add_pair(s, (uint32_t)vi, (uint32_t)fi)) added++;
        }
    }
    return added;
}

uint32_t romfs_scan_bahs(const uint8_t *data, size_t size, RomfsPairSet *s) {
    if (!data || !s || size < 0x160u || memcmp(data, "BAHS", 4) != 0) return 0;
    uint32_t ver = rd_le32(data + 4);
    uint32_t ho = rd_le32(data + 0x14u);
    uint32_t code_sz_tot = rd_le32(data + 0x18u);
    uint32_t code_base = rd_le32(data + 0x1Cu);
    if (ver < 8u || ver > 12u) return 0;
    if ((uint64_t)ho + 0x158ull > size || (uint64_t)code_base >= size) return 0;
    if ((uint64_t)code_base + code_sz_tot > size) code_sz_tot = (uint32_t)(size - code_base);
    s->n_bahs++;

    uint32_t tbl_sz = rd_le32(data + ho + 0x150u);
    uint32_t ec = rd_le32(data + ho + 0x154u);
    if (!ec || ec > 65536u || !tbl_sz) return 0;

    /* Pre-collect sorted 0x100-aligned code start offsets inside code section to bound each shader cleanly. */
    uint32_t p = ho + 0x158u;
    uint32_t tbl_end = ((uint64_t)ho + 0x150u + tbl_sz <= size) ? (ho + 0x150u + tbl_sz) : (uint32_t)size;
    int pending_vs = -1;
    uint32_t added = 0;

    for (uint32_t i = 0; i < ec && p + 0x20u <= tbl_end; i++) {
        uint32_t esz = rd_le32(data + p + 0x00u);
        uint32_t stg = rd_le32(data + p + 0x04u);
        uint32_t crel = rd_le32(data + p + 0x10u);
        uint32_t ctrlsz = rd_le32(data + p + 0x18u);
        int32_t ctrlrel = rd_le32s(data + p + 0x1Cu);
        if (esz < 0x20u || p + esz > tbl_end) break;

        if (stg == 0u || stg == 1u) {
            uint64_t kpos = (uint64_t)code_base + crel;
            int64_t cpos = (int64_t)p + 0x10 + (int64_t)ctrlrel;
            uint32_t coff = 0, csz = 0;
            if (cpos >= 0 && (uint64_t)cpos + 0x704ull <= size) {
                size_t avail = size - (size_t)cpos;
                if (ctrlsz && ctrlsz < avail) avail = ctrlsz;
                parse_nvn_control_const(data + cpos, avail, &coff, &csz);
            }
            if (kpos + 0x88ull <= (uint64_t)code_base + code_sz_tot) {
                /* Bound code slice to const_off+const_sz if present, or up to next 0x12345678 / 64 KiB. */
                uint32_t max_avail = (uint32_t)((uint64_t)code_base + code_sz_tot - kpos);
                uint32_t slice_sz = max_avail > 0x20000u ? 0x20000u : max_avail;
                if (coff > 0x80u && (uint64_t)coff + csz <= max_avail) {
                    uint32_t need = coff + csz;
                    if (need < slice_sz) slice_sz = need;
                } else {
                    for (uint32_t scan = 0x100u; scan + 4u <= slice_sz; scan += 0x100u) {
                        if (rd_le32(data + kpos + scan) == 0x12345678u) {
                            slice_sz = scan;
                            break;
                        }
                    }
                }
                int bi = romfs_intern_blob(s, data + kpos, slice_sz, coff, csz,
                                           stg == 0u ? STAGE_VERTEX : STAGE_FRAGMENT);
                if (stg == 0u) {
                    pending_vs = bi;
                } else {
                    if (pending_vs >= 0 && bi >= 0 && romfs_add_pair(s, (uint32_t)pending_vs, (uint32_t)bi))
                        added++;
                    pending_vs = -1;
                }
            } else {
                pending_vs = -1;
            }
        } else {
            pending_vs = -1;
        }
        p += esz;
    }
    return added;
}

static bool has_suffix_ci(const char *s, const char *suf) {
    size_t sl = strlen(s), fl = strlen(suf);
    if (sl < fl) return false;
    const char *p = s + (sl - fl);
    for (size_t i = 0; i < fl; i++) {
        char a = p[i], b = suf[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return false;
    }
    return true;
}

static uint8_t role_from_member_name(const char *nm, uint8_t fallback) {
    if (!nm || !*nm) return fallback;
    if (strstr(nm, "GameResident")) return PSO_ROLE_RESIDENT_VFX;
    if (strstr(nm, "Common.sblarc") || strncmp(nm, "Layout/", 7) == 0) return PSO_ROLE_LAYOUT_UI;
    if (strstr(nm, "uking_mat")) return PSO_ROLE_UKING_MAT;
    if (strstr(nm, "uking_terrain") || strstr(nm, "tera_resource")) return PSO_ROLE_TERRAIN;
    if (strstr(nm, "uking_grass") || strstr(nm, "uking_tree") || strstr(nm, "uking_flower")) return PSO_ROLE_FOLIAGE;
    if (strstr(nm, "agl_resource") || strstr(nm, "gsys_resource") || strstr(nm, "U-King") || strstr(nm, "uking_sys"))
        return PSO_ROLE_AGL_SYS;
    if (has_suffix_ci(nm, ".sesetlist")) return PSO_ROLE_EFFECT;
    return fallback;
}

uint32_t romfs_scan_blob_role(const uint8_t *data, size_t size, int max_depth, uint8_t role, RomfsPairSet *s) {
    if (!data || !s || size < 16u || max_depth < 0) return 0;
    uint8_t *dec = NULL;
    if (memcmp(data, "Yaz0", 4) == 0) {
        size_t dn = 0;
        dec = yaz0_decompress(data, size, &dn);
        if (!dec || dn < 16u) { free(dec); return 0; }
        data = dec;
        size = dn;
    }
    uint32_t before_n = s->npairs;
    uint32_t added = 0;
    if (memcmp(data, "SARC", 4) == 0 && max_depth > 0) {
        SarcArchive arc;
        if (sarc_read(data, size, false, &arc)) {
            for (int i = 0; i < arc.count; i++) {
                const char *nm = arc.files[i].name ? arc.files[i].name : "";
                if (has_suffix_ci(nm, ".sbfsha") || has_suffix_ci(nm, ".bfsha") ||
                    has_suffix_ci(nm, ".sharcb") || has_suffix_ci(nm, ".ssarc") ||
                    has_suffix_ci(nm, ".sarc") || has_suffix_ci(nm, ".pack") ||
                    has_suffix_ci(nm, ".sesetlist") || has_suffix_ci(nm, ".sblarc") ||
                    (arc.files[i].size >= 4 &&
                     (memcmp(arc.files[i].data, "FSHA", 4) == 0 ||
                      memcmp(arc.files[i].data, "BNSH", 4) == 0 ||
                      memcmp(arc.files[i].data, "BAHS", 4) == 0 ||
                      memcmp(arc.files[i].data, "VFXB", 4) == 0))) {
                    uint8_t mr = role_from_member_name(nm, role);
                    added += romfs_scan_blob_role(arc.files[i].data, arc.files[i].size, max_depth - 1, mr, s);
                }
            }
            sarc_free(&arc);
        }
    } else if (memcmp(data, "BAHS", 4) == 0) {
        added += romfs_scan_bahs(data, size, s);
    } else {
        added += romfs_scan_bnsh(data, size, s);
    }
    if (role != PSO_ROLE_UNKNOWN) {
        for (uint32_t i = before_n; i < s->npairs; i++)
            if (s->pairs[i].role == PSO_ROLE_UNKNOWN) s->pairs[i].role = role;
    }
    free(dec);
    return added;
}

uint32_t romfs_scan_blob(const uint8_t *data, size_t size, int max_depth, RomfsPairSet *s) {
    return romfs_scan_blob_role(data, size, max_depth, PSO_ROLE_UNKNOWN, s);
}

/* [prepare-id end] */

/* ================================================================== PrecompileState (<50 ms fast-skip) */

int precompile_state_load_all(const char *path, PrecompileState *out, int max) {
    if (!path || !*path || !out || max <= 0) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int n = 0;
    PrecompileState st;
    while (n < max && fread(&st, sizeof st, 1, f) == 1) {
        if (memcmp(st.magic, PRECOMPILE_STATE_MAGIC, 8) != 0 || st.version != PRECOMPILE_STATE_VERSION ||
            vk_pack_crc32c(&st, offsetof(PrecompileState, crc32c)) != st.crc32c)
            break;
        out[n++] = st;
    }
    fclose(f);
    return n;
}

bool precompile_state_load(const char *path, PrecompileState *out) {
    if (!out) return false;
    memset(out, 0, sizeof *out);
    return precompile_state_load_all(path, out, 1) == 1;
}

static bool precompile_state_write(const char *path, PrecompileState *st, int n) {
    for (int i = 0; i < n; i++) {
        memcpy(st[i].magic, PRECOMPILE_STATE_MAGIC, 8);
        st[i].version = PRECOMPILE_STATE_VERSION;
        st[i].crc32c = vk_pack_crc32c(&st[i], offsetof(PrecompileState, crc32c));
    }
    char tmp[320];
    if (snprintf(tmp, sizeof tmp, "%s.tmp.%u", path, (unsigned)getpid()) >= (int)sizeof tmp)
        return false;
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(st, sizeof *st, (size_t)n, f) == (size_t)n && fflush(f) == 0;
#ifndef _WIN32
    if (ok && fsync(fileno(f)) != 0) ok = false;
#endif
    if (fclose(f) != 0) ok = false;
    if (!ok || rename(tmp, path) != 0) {
        remove(tmp);
        return false;
    }
    return true;
}

bool precompile_state_save(const char *path, const PrecompileState *st_in) {
    if (!path || !*path || !st_in) return false;
    PrecompileState all[PRECOMPILE_STATE_MAX + 1], old[PRECOMPILE_STATE_MAX];
    int nold = precompile_state_load_all(path, old, PRECOMPILE_STATE_MAX), n = 1;
    all[0] = *st_in;
    for (int i = 0; i < nold && n < PRECOMPILE_STATE_MAX; i++)
        if (old[i].romfs_fp != st_in->romfs_fp) all[n++] = old[i];
    return precompile_state_write(path, all, n);
}

int precompile_state_live_tags(const char *path, uint32_t current, uint32_t *tags, int max) {
    if (!current || max <= 0) return 0;
    PrecompileState st[PRECOMPILE_STATE_MAX];
    int n = precompile_state_load_all(path, st, PRECOMPILE_STATE_MAX), nt = 0, kept = 0;
    tags[nt++] = current;
    for (int i = 0; i < n; i++) {
        int t = 0;
        while (t < nt && tags[t] != st[i].pack_tag) t++;
        if (t == nt) {
            if (nt == max || !st[i].pack_tag) continue;
            tags[nt++] = st[i].pack_tag;
        }
        st[kept++] = st[i];
    }
    if (kept < n && !precompile_state_write(path, st, kept)) return 0;  /* (it would promise shaders about to go) */
    return nt;
}

bool precompile_state_matches(const PrecompileState *st, uint64_t romfs_fp, uint32_t driver_epoch,
                              bool pcache_empty, uint32_t uncompiled_pipes) {
    if (!st || !romfs_fp || !driver_epoch) return false;
    if (st->romfs_fp != romfs_fp) return false;
    if (st->driver_epoch != driver_epoch) return false;
    if (pcache_empty || uncompiled_pipes > 0) return false;
    return true;
}

/* ================================================================== Runtime Coordinator (Android) */

#if PC_RUNTIME

extern void vk_exec_prepare_maxwell_globals(void);
extern uint32_t vk_exec_precompile_pipe_batch_cache(VkPipelineCache dst_cache, const PipeManifestRec *recs, uint32_t n,
                                                    uint32_t *out_ok_mask, uint32_t *out_failed);
extern bool vk_exec_format_supports_pso(VkFormat fmt, bool is_depth, bool need_blend);
extern bool vk_pipeline_cache_save_checked(size_t *out_written);
extern const char *fs_aoc_image(void);
extern const char *g_romfs_link;

static uint32_t pc_read_rss_mb(void) {
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return 0;
    char line[128];
    uint32_t kb = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "VmRSS:", 6)) {
            kb = (uint32_t)strtoul(line + 6, NULL, 10);
            break;
        }
    }
    fclose(f);
    return kb / 1024u;
}

static uint32_t pc_mem_avail_mb(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return 4096u;
    char line[128];
    uint32_t kb = 4096u * 1024u;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "MemAvailable:", 13)) {
            kb = (uint32_t)strtoul(line + 13, NULL, 10);
            break;
        }
    }
    fclose(f);
    return kb / 1024u;
}

static uint32_t pc_mem_floor_mb(void) {
    const char *e = getenv("LARECOMP_WARM_MEM_MB");
    return (e && *e) ? (uint32_t)strtoul(e, NULL, 10) : 1280u;
}

static bool pc_effects_enabled(void) {
    const char *e = getenv("LARECOMP_PRECOMPILE_EFFECTS");
    return (!e || !*e) ? true : (atoi(e) != 0);
}

static bool pc_force_enabled(void) {
    const char *e = getenv("LARECOMP_PRECOMPILE_FORCE");
    return e && atoi(e) != 0;
}

static const char *pc_state_path(void) {
    const char *e = getenv("LARECOMP_PRECOMPILE_STATE_PATH");
    return (e && *e) ? e : PRECOMPILE_STATE_PATH;
}

/* The shader stage leaves this much of the storage free: with less it stops, and the shaders come while playing. */
static uint64_t pc_space_floor(void) {
    const char *e = getenv("LARECOMP_PRECOMPILE_SPACE_MB");
    return (uint64_t)((e && *e) ? strtoul(e, NULL, 10) : 512u) << 20;
}

static uint32_t pc_batch_size(void) {
    const char *e = getenv("LARECOMP_PRECOMPILE_BATCH");
    long v = (e && *e) ? strtol(e, NULL, 10) : 64;
    if (v < 16) v = 16;
    if (v > 128) v = 128;
    return (uint32_t)v;
}

bool vk_precompile_enabled(bool headless) {
    const char *e = getenv("LARECOMP_STARTUP_PRECOMPILE");
    if (e && *e) return atoi(e) != 0;
    if (pc_force_enabled()) return true;
    if (headless) return false;
    return vk_shader_pack_enabled();
}

/* ---- LayeredFS target resolver (never copies 16.5 GB RomFS!) ---- */
typedef struct {
    char path[128];
    uint64_t off;
    uint64_t size;
    bool from_aoc;
} RomTargetLoc;

typedef struct {
    RomTargetLoc bootup;
    bool has_bootup;
    RomTargetLoc bootup_main;
    bool has_bootup_main;
    RomTargetLoc titlebg;
    bool has_titlebg;
    RomTargetLoc *effects;
    uint32_t neffects, cap_effects;
    RomTargetLoc sample_fres[24];
    uint32_t nsample_fres;
    bool scan_aoc;
} RomScanList;

static void rom_target_cb(void *ud, const char *path, uint64_t off, uint64_t size) {
    RomScanList *l = (RomScanList *)ud;
    if (strcmp(path, "Pack/Bootup_Graphics.pack") == 0) {
        if (!l->has_bootup || l->scan_aoc) {
            snprintf(l->bootup.path, sizeof l->bootup.path, "%s", path);
            l->bootup.off = off; l->bootup.size = size; l->bootup.from_aoc = l->scan_aoc;
            l->has_bootup = true;
        }
        return;
    }
    if (strcmp(path, "Pack/Bootup.pack") == 0) {
        if (!l->has_bootup_main || l->scan_aoc) {
            snprintf(l->bootup_main.path, sizeof l->bootup_main.path, "%s", path);
            l->bootup_main.off = off; l->bootup_main.size = size; l->bootup_main.from_aoc = l->scan_aoc;
            l->has_bootup_main = true;
        }
        return;
    }
    if (strcmp(path, "Pack/TitleBG.pack") == 0) {
        if (!l->has_titlebg || l->scan_aoc) {
            snprintf(l->titlebg.path, sizeof l->titlebg.path, "%s", path);
            l->titlebg.off = off; l->titlebg.size = size; l->titlebg.from_aoc = l->scan_aoc;
            l->has_titlebg = true;
        }
        return;
    }
    if (!l->scan_aoc && l->nsample_fres < 24u && strncmp(path, "Model/", 6) == 0 &&
        has_suffix_ci(path, ".sbfres") && !strstr(path, ".Tex") && size < (2u << 20)) {
        RomTargetLoc *mf = &l->sample_fres[l->nsample_fres++];
        snprintf(mf->path, sizeof mf->path, "%s", path);
        mf->off = off; mf->size = size; mf->from_aoc = false;
        return;
    }
    if (strncmp(path, "Effect/", 7) == 0 && has_suffix_ci(path, ".sesetlist")) {
        /* If AOC overrides an existing entry, replace it in place. */
        if (l->scan_aoc) {
            for (uint32_t i = 0; i < l->neffects; i++) {
                if (strcmp(l->effects[i].path, path) == 0) {
                    l->effects[i].off = off; l->effects[i].size = size; l->effects[i].from_aoc = true;
                    return;
                }
            }
        }
        if (l->neffects >= l->cap_effects) {
            uint32_t nc = l->cap_effects ? l->cap_effects * 2u : 256u;
            RomTargetLoc *ne = (RomTargetLoc *)realloc(l->effects, (size_t)nc * sizeof *ne);
            if (!ne) return;
            l->effects = ne;
            l->cap_effects = nc;
        }
        RomTargetLoc *e = &l->effects[l->neffects++];
        snprintf(e->path, sizeof e->path, "%s", path);
        e->off = off; e->size = size; e->from_aoc = l->scan_aoc;
    }
}

static bool resolve_romfs_path(const char *root, char *out_path, size_t cap, bool *out_is_dir) {
    struct stat st;
    *out_is_dir = false;
    if (g_romfs_link && *g_romfs_link && stat(g_romfs_link, &st) == 0) {
        snprintf(out_path, cap, "%s", g_romfs_link);
        *out_is_dir = S_ISDIR(st.st_mode);
        return true;
    }
    char link_file[512], target[512] = "";
    snprintf(link_file, sizeof link_file, "%s/romfs.link", root ? root : "extracted");
    FILE *f = fopen(link_file, "rb");
    if (f) {
        size_t n = fread(target, 1, sizeof target - 1, f);
        fclose(f);
        target[n] = 0;
        while (n && (target[n - 1] == '\n' || target[n - 1] == '\r')) target[--n] = 0;
        if (n && stat(target, &st) == 0) {
            snprintf(out_path, cap, "%s", target);
            *out_is_dir = S_ISDIR(st.st_mode);
            return true;
        }
    }
    snprintf(out_path, cap, "%s/romfs.bin", root ? root : "extracted");
    if (stat(out_path, &st) == 0 && S_ISREG(st.st_mode)) return true;
    return false;
}

static uint8_t *pread_alloc_range(int fd, uint64_t off, uint64_t size) {
    if (fd < 0 || size == 0 || size > (256ull * 1024ull * 1024ull)) return NULL;
    uint8_t *buf = (uint8_t *)malloc((size_t)size);
    if (!buf) return NULL;
    uint64_t got = 0;
    while (got < size) {
        ssize_t r = pread(fd, buf + got, (size_t)(size - got), (off_t)(off + got));
        if (r < 0) {
            if (errno == EINTR) continue;
            free(buf);
            return NULL;
        }
        if (r == 0) { free(buf); return NULL; }
        got += (uint64_t)r;
    }
    return buf;
}

static uint8_t *read_host_file_alloc(const char *path, size_t *out_size) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > (256ll * 1024 * 1024)) {
        close(fd);
        return NULL;
    }
    uint8_t *buf = pread_alloc_range(fd, 0, (uint64_t)st.st_size);
    close(fd);
    if (buf && out_size) *out_size = (size_t)st.st_size;
    return buf;
}

/* LayeredFS override check: active mods (in player order) > coop/overlay/romfs. */
static uint8_t *read_layered_override(const char *rel_path, const ModInfo *mods, int nmods, size_t *out_size) {
    char p[512], base[384];
    for (int i = 0; i < nmods; i++) {
        if (!mods[i].on) continue;
        if (!mods_base(mods[i].name, base, sizeof base)) continue;
        snprintf(p, sizeof p, "%s/romfs/%s", base, rel_path);
        uint8_t *d = read_host_file_alloc(p, out_size);
        if (d) return d;
    }
    snprintf(p, sizeof p, "coop/overlay/romfs/%s", rel_path);
    return read_host_file_alloc(p, out_size);
}

/* Reads targeted shader members (tera_resource + embedded Effect sesetlist) from TitleBG.pack via SARC header pread. */
static void scan_titlebg_targeted(int rom_fd, uint64_t pack_off, uint64_t pack_size,
                                  const ModInfo *mods, int nmods, RomfsPairSet *out_set) {
    char p[512], base[384];
    int fd = rom_fd, own_fd = -1;
    uint64_t base_off = pack_off, base_sz = pack_size;
    for (int i = 0; i < nmods; i++) {
        if (!mods[i].on || !mods_base(mods[i].name, base, sizeof base)) continue;
        snprintf(p, sizeof p, "%s/romfs/Pack/TitleBG.pack", base);
        struct stat st;
        if (stat(p, &st) == 0 && S_ISREG(st.st_mode)) {
            own_fd = open(p, O_RDONLY);
            if (own_fd >= 0) { fd = own_fd; base_off = 0; base_sz = (uint64_t)st.st_size; break; }
        }
    }
    if (fd < 0 || base_sz < 64u) { if (own_fd >= 0) close(own_fd); return; }
    uint64_t hdr_sz = base_sz < 131072u ? base_sz : 131072u;
    uint8_t *hdr = pread_alloc_range(fd, base_off, hdr_sz);
    if (hdr && hdr_sz >= 0x20u && memcmp(hdr, "SARC", 4) == 0) {
        uint32_t data_off = rd_le32(hdr + 12);
        uint16_t cnt = rd_le16(hdr + 0x1Au);
        uint32_t names_base = 0x20u + (uint32_t)cnt * 16u + 8u;
        if (names_base < hdr_sz) {
            for (uint16_t i = 0; i < cnt; i++) {
                uint32_t fl = rd_le32(hdr + 0x20u + i * 16u + 4u);
                uint32_t s = rd_le32(hdr + 0x20u + i * 16u + 8u);
                uint32_t e = rd_le32(hdr + 0x20u + i * 16u + 12u);
                if (!((fl >> 24) & 1u)) continue;
                uint32_t no = names_base + (fl & 0xFFFFFFu) * 4u;
                if (no >= hdr_sz) continue;
                size_t max_len = hdr_sz - no;
                const char *nm = (const char *)(hdr + no);
                size_t nlen = strnlen(nm, max_len);
                if (nlen >= max_len || e <= s || (uint64_t)data_off + e > base_sz) continue;
                bool want = strstr(nm, "tera_resource") != NULL || has_suffix_ci(nm, ".sesetlist");
                if (!want) continue;
                uint8_t *mem = pread_alloc_range(fd, base_off + data_off + s, e - s);
                if (mem) {
                    uint8_t role = strstr(nm, "tera_resource") ? PSO_ROLE_TERRAIN : PSO_ROLE_EFFECT;
                    romfs_scan_blob_role(mem, e - s, 3, role, out_set);
                    free(mem);
                }
            }
        }
    }
    free(hdr);
    if (own_fd >= 0) close(own_fd);
}

/* Reads targeted resident shader members (Effect/GameResident.sesetlist + Layout/Common.sblarc) from Bootup.pack. */
static void scan_bootup_main_targeted(int rom_fd, uint64_t pack_off, uint64_t pack_size,
                                      const ModInfo *mods, int nmods, RomfsPairSet *out_set) {
    char p[512], base[384];
    int fd = rom_fd, own_fd = -1;
    uint64_t base_off = pack_off, base_sz = pack_size;
    for (int i = 0; i < nmods; i++) {
        if (!mods[i].on || !mods_base(mods[i].name, base, sizeof base)) continue;
        snprintf(p, sizeof p, "%s/romfs/Pack/Bootup.pack", base);
        struct stat st;
        if (stat(p, &st) == 0 && S_ISREG(st.st_mode)) {
            own_fd = open(p, O_RDONLY);
            if (own_fd >= 0) { fd = own_fd; base_off = 0; base_sz = (uint64_t)st.st_size; break; }
        }
    }
    if (fd < 0 || base_sz < 64u) { if (own_fd >= 0) close(own_fd); return; }
    uint64_t hdr_sz = base_sz < 65536u ? base_sz : 65536u;
    uint8_t *hdr = pread_alloc_range(fd, base_off, hdr_sz);
    if (hdr && hdr_sz >= 0x20u && memcmp(hdr, "SARC", 4) == 0) {
        uint32_t data_off = rd_le32(hdr + 12);
        uint16_t cnt = rd_le16(hdr + 0x1Au);
        uint32_t names_base = 0x20u + (uint32_t)cnt * 16u + 8u;
        if (names_base < hdr_sz) {
            for (uint16_t i = 0; i < cnt; i++) {
                uint32_t fl = rd_le32(hdr + 0x20u + i * 16u + 4u);
                uint32_t s = rd_le32(hdr + 0x20u + i * 16u + 8u);
                uint32_t e = rd_le32(hdr + 0x20u + i * 16u + 12u);
                if (!((fl >> 24) & 1u)) continue;
                uint32_t no = names_base + (fl & 0xFFFFFFu) * 4u;
                if (no >= hdr_sz) continue;
                size_t max_len = hdr_sz - no;
                const char *nm = (const char *)(hdr + no);
                size_t nlen = strnlen(nm, max_len);
                if (nlen >= max_len || e <= s || (uint64_t)data_off + e > base_sz) continue;
                bool is_res = strstr(nm, "GameResident.sesetlist") != NULL;
                bool is_ui  = strstr(nm, "Common.sblarc") != NULL;
                if (!is_res && !is_ui) continue;
                uint8_t *mem = pread_alloc_range(fd, base_off + data_off + s, e - s);
                if (mem) {
                    romfs_scan_blob_role(mem, e - s, 3, is_res ? PSO_ROLE_RESIDENT_VFX : PSO_ROLE_LAYOUT_UI, out_set);
                    free(mem);
                }
            }
        }
    }
    free(hdr);
    if (own_fd >= 0) close(own_fd);
}

static uint64_t compute_romfs_fingerprint(const char *root, const VkPrecompileEnv *env, bool effects_on) {
    uint64_t h1 = 0xcbf29ce484222325ull, h2 = 0x9E3779B97F4A7C15ull;
    char rom_path[512];
    bool is_dir = false;
    if (resolve_romfs_path(root, rom_path, sizeof rom_path, &is_dir)) {
        struct stat st;
        if (stat(rom_path, &st) == 0) {
            uint64_t meta[3] = {(uint64_t)st.st_size, (uint64_t)st.st_mtime, (uint64_t)is_dir};
            pc_hash128(meta, sizeof meta, 0x1111u, (uint32_t)env->game_version, &h1, &h2);
        }
    }
    const char *aoc = fs_aoc_image();
    if (aoc) {
        struct stat st;
        if (stat(aoc, &st) == 0) {
            uint64_t a[2] = {(uint64_t)st.st_size, (uint64_t)st.st_mtime};
            uint64_t t1, t2;
            pc_hash128(a, sizeof a, 0x2222u, 0, &t1, &t2);
            h1 ^= t1; h2 ^= t2;
        }
    }
    ModInfo mods[MODS_MAX];
    int nmods = mods_list(mods, MODS_MAX);
    for (int i = 0; i < nmods; i++) {
        if (!mods[i].on) continue;
        char base[384], rdir[448];
        struct stat st;
        uint64_t mtime = 0;
        if (mods_base(mods[i].name, base, sizeof base)) {
            snprintf(rdir, sizeof rdir, "%s/romfs", base);
            if (stat(rdir, &st) == 0) mtime = (uint64_t)st.st_mtime;
        }
        uint64_t t1, t2;
        pc_hash128(mods[i].name, strlen(mods[i].name), (uint32_t)i, (uint32_t)mtime, &t1, &t2);
        h1 = (h1 ^ t1) * 0x9E3779B97F4A7C15ull;
        h2 ^= t2;
    }
    uint32_t cfg[8] = {
        MW_META_VERSION, env->vs_tf, env->fs_tf, (uint32_t)env->trsw_perf,
        env->reserved_flags, effects_on ? 1u : 0u, (uint32_t)env->game_version, PSO_SYNTH_VERSION
    };
    uint64_t c1, c2;
    pc_hash128(cfg, sizeof cfg, 0x3333u, 0, &c1, &c2);
    h1 ^= c1; h2 ^= c2;
    if (env->meta_build_id) {
        uint64_t b1, b2;
        pc_hash128(env->meta_build_id, strlen(env->meta_build_id), 0x4444u, 0, &b1, &b2);
        h1 ^= b1; h2 ^= b2;
    }
    uint64_t p1, p2;
    pc_hash128(MW_PREPARE_ID, strlen(MW_PREPARE_ID), 0x5555u, 0, &p1, &p2);
    h1 ^= p1; h2 ^= p2;
    uint64_t fp = h1 ^ (h2 * 0xBF58476D1CE4E5B9ull);
    return fp ? fp : 1ull;
}

/* ---- Coordinator State ---- */
static struct {
    pthread_mutex_t lock;
    pthread_t coord_th;
    bool coord_running;
    char root[256];
    VkPrecompileEnv env;
    uint64_t romfs_fp;
    bool effects_on;
    bool force_run;
    bool manual_run;
    bool need_shaders;
    bool need_synth;
    bool need_pipes;
    bool reset_pcache_for_rebake;
    bool skipped_rebake_reset;
    bool shaders_current;  /* (or made current by this run: the state may say so) */
    uint8_t reason;
    char driver_label[96];
    char profile_label[48];
    _Atomic int low_space;
    _Atomic int stale;  /* the shader settings aren't env's any more */
    _Atomic int save_failed;
    _Atomic int aot_ready;
    _Atomic uint64_t start_ns;

    _Atomic int stage;
    _Atomic uint32_t shaders_done;
    _Atomic uint32_t shaders_total;
    _Atomic uint32_t shaders_cached;
    _Atomic uint32_t pipes_done;
    _Atomic uint32_t pipes_total;
    _Atomic uint32_t pipes_cached;
    _Atomic uint32_t pipes_failed;
    _Atomic uint32_t cache_mb_x10;
    _Atomic uint32_t eta_sec;
    _Atomic uint32_t peak_rss_mb;
    _Atomic int bg_mode;
    _Atomic int abort_flag;
    _Atomic int done_flag;

    pthread_mutex_t meta_lock;
    pthread_mutex_t fg_lock;
    pthread_cond_t fg_cond;
    int fg_merge_workers;

    pthread_mutex_t synth_lock;
    PsoShaderMeta *synth_metas;
    uint32_t synth_count;
    uint32_t synth_cap;
    PsoMaterialHints mat_hints;
} g_pc = {
    .lock = PTHREAD_MUTEX_INITIALIZER,
    .meta_lock = PTHREAD_MUTEX_INITIALIZER,
    .fg_lock = PTHREAD_MUTEX_INITIALIZER,
    .fg_cond = PTHREAD_COND_INITIALIZER,
    .synth_lock = PTHREAD_MUTEX_INITIALIZER,
};

static bool pc_synth_enabled(void) {
    const char *e = getenv("LARECOMP_AOT_PSO_SYNTH");
    if (e && *e) return atoi(e) != 0;
    return true;
}

static void pc_format_profile_label(const VkPrecompileEnv *env, char *out, size_t cap) {
    if (!out || !cap) return;
    bool p3 = (g_settings.color_gamut != 0);
    if (g_vk.hdr_active) {
        snprintf(out, cap, p3 ? "HDR10 · Display P3" : "HDR10");
    } else if (g_vk.wcg_sdr_active || (env && (env->target_profile == PSO_TARGET_WCG_RGB10A2 || env->fp16_scene))) {
        snprintf(out, cap, "10-bit SDR · Display P3");
    } else {
        snprintf(out, cap, "SDR");
    }
}

static void pc_clear_synth_metas(void) {
    pthread_mutex_lock(&g_pc.synth_lock);
    free(g_pc.synth_metas);
    g_pc.synth_metas = NULL;
    g_pc.synth_count = 0;
    g_pc.synth_cap = 0;
    memset(&g_pc.mat_hints, 0, sizeof g_pc.mat_hints);
    pthread_mutex_unlock(&g_pc.synth_lock);
}

static void pc_append_synth_meta(const PsoShaderMeta *m) {
    if (!m || !m->vs_spv_hash || !m->fs_spv_hash) return;
    pthread_mutex_lock(&g_pc.synth_lock);
    if (g_pc.synth_count < 32768u) {
        if (g_pc.synth_count >= g_pc.synth_cap) {
            uint32_t nc = g_pc.synth_cap ? g_pc.synth_cap * 2u : 4096u;
            if (nc > 32768u) nc = 32768u;
            PsoShaderMeta *nm = (PsoShaderMeta *)realloc(g_pc.synth_metas, (size_t)nc * sizeof *nm);
            if (nm) {
                g_pc.synth_metas = nm;
                g_pc.synth_cap = nc;
            }
        }
        if (g_pc.synth_count < g_pc.synth_cap)
            g_pc.synth_metas[g_pc.synth_count++] = *m;
    }
    pthread_mutex_unlock(&g_pc.synth_lock);
}

static void pc_update_rss(void) {
    uint32_t rss = pc_read_rss_mb();
    uint32_t cur = atomic_load_explicit(&g_pc.peak_rss_mb, memory_order_relaxed);
    while (rss > cur && !atomic_compare_exchange_weak_explicit(&g_pc.peak_rss_mb, &cur, rss,
                                                               memory_order_relaxed, memory_order_relaxed)) {}
}

static void pc_update_eta(uint64_t stage_t0_ns, uint32_t done, uint32_t total) {
    if (done >= 8u && total > done && stage_t0_ns) {
        uint64_t el_ns = pc_now_ns() - stage_t0_ns;
        double rate = (double)done / (el_ns > 1000000ull ? (double)el_ns / 1e9 : 0.001);
        if (rate > 0.1) {
            uint32_t rem = (uint32_t)(((double)(total - done) / rate) + 0.5);
            atomic_store_explicit(&g_pc.eta_sec, rem, memory_order_relaxed);
        }
    } else if (done >= total) {
        atomic_store_explicit(&g_pc.eta_sec, 0u, memory_order_relaxed);
    }
}

static void pc_bg_configure_thread(void) {
#if defined(__linux__) || defined(__ANDROID__)
    setpriority(PRIO_PROCESS, 0, 10);
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < 4; c++) CPU_SET(c, &set);
    sched_setaffinity(0, sizeof set, &set);
#endif
}

static void pc_bg_throttle_step(void) {
    if (!atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire)) return;
    struct timespec ts = {0, 2000000L}; /* 2 ms gentle yield between items */
    nanosleep(&ts, NULL);
    uint32_t floor_mb = pc_mem_floor_mb();
    while (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire) && pc_mem_avail_mb() < floor_mb) {
        struct timespec w = {0, 250000000L};
        nanosleep(&w, NULL);
    }
}

/* ---- Stage 1a/1b Worker Pool (Guardrail #1: per-worker shaderc + VSTRIM pair keys + ShaderKey parity) ---- */
typedef struct {
    const RomfsPairSet *set;
    uint64_t stage_t0_ns;
    _Atomic uint32_t next_idx;
    _Atomic uint32_t translated;
    _Atomic uint32_t cached;
    _Atomic uint32_t failed;
    uint32_t worker_id;
} ShaderWorkerCtx;

typedef struct {
    ShaderWorkerCtx *shared;
    uint32_t worker_id;
} ShaderWorkerArg;

static bool pc_low_space(ShaderPack *pk, uint32_t i) {
    if (pk && (i & 63u) == 0u && shader_pack_free_bytes(pk) < pc_space_floor() &&
        !atomic_exchange_explicit(&g_pc.low_space, 1, memory_order_acq_rel))
        PC_LOG("[precompile] storage nearly full: the shader stage stops here\n");
    return atomic_load_explicit(&g_pc.low_space, memory_order_acquire) != 0;
}

/* The game may run meanwhile (Run in background) with a setting changed since the start: its translations then set the
 * translator's switches (exec.c translate_program), and what is translated here no longer fits env's keys. */
static bool pc_stale(void) {
    if (!vk_exec_precompile_flags_current(g_pc.env.vs_tf, g_pc.env.fs_tf))
        atomic_store_explicit(&g_pc.stale, 1, memory_order_release);
    return atomic_load_explicit(&g_pc.stale, memory_order_acquire) != 0;
}

/* [translator-id begin] As exec.c translate_program (benchmark_commit.cmake hashes it too). */
static bool pc_store_smeta_pack(ShaderPack *pk, uint64_t h1, uint64_t h2, int stage,
                                const ShaderInfo *si, uint64_t spv_hash, bool vs_uses_vid, uint8_t fs_gather) {
    enum { MW_BUF_CAP = sizeof(MwMetaHdr) + 64 * sizeof(MwMetaTex) };
    uint8_t mbuf[MW_BUF_CAP];
    size_t msz = mw_meta_encode(h1, h2, stage, si, spv_hash, vs_uses_vid, fs_gather, mbuf, sizeof mbuf);
    if (!msz) return false;
    return shader_pack_store(pk, SHADER_PACK_KIND_SMETA_V6, (uint8_t)stage, h1, h2,
                             si->out_mask, spv_hash, mbuf, msz, false);
}

/* Translate or O(1)-harvest one (VS, FS) pair under exact ShaderKey parity with exec.c. */
static bool pc_process_pair_variant(void *sc_comp, void *sc_opts, ShaderPack *pk,
                                    const RomfsCodeBlob *vb, uint64_t vcmax, size_t vcb,
                                    const RomfsCodeBlob *fb, uint64_t fcmax, size_t fcb,
                                    const ShaderKey *vbase_in, const ShaderKey *fbase_in,
                                    uint8_t role, uint8_t fs_int_mask, bool vs_has_int_attr,
                                    bool record_meta, bool *out_was_cached) {
    if (out_was_cached) *out_was_cached = false;
    ShaderKey vbase = *vbase_in, fbase = *fbase_in;
    bool pair_key = ((vbase.perf & MW_PERF_VSTRIM) != 0) || fbase.emulate_linear_inputs;

    /* 1. Compute exact runtime VS meta key (matches exec.c prog_compute_vs_meta_key byte-for-byte). */
    ShaderKey vs_pre = vbase;
    if (pair_key) vs_pre.linear_output_mask = 0;
    uint64_t vs_h1 = 0, vs_h2 = 0, pair_h1 = 0, pair_h2 = 0;
    bool vkey_ok = mw_stage_key(vb->code, vcmax, vcb, STAGE_VERTEX, &vs_pre,
                                g_pc.env.vs_tf, g_pc.env.gmem_base, g_pc.env.gmem_size,
                                g_pc.env.meta_build_id, &vs_h1, &vs_h2);
    if (vkey_ok && pair_key) {
        uint64_t fp_h1 = 0, fp_h2 = 0;
        ShaderKey fpre = fbase;
        fpre.vs_out_mask = 0;
        vkey_ok = mw_stage_key(fb->code, fcmax, fcb, STAGE_FRAGMENT, &fpre,
                               g_pc.env.fs_tf, g_pc.env.gmem_base, g_pc.env.gmem_size,
                               g_pc.env.meta_build_id, &fp_h1, &fp_h2) &&
                  mw_vstrim_pair_key(vs_h1, vs_h2, fp_h1, fp_h2, &pair_h1, &pair_h2);
    } else {
        pair_h1 = vs_h1;
        pair_h2 = vs_h2;
    }

    /* 2. O(1) cache check in shader_cache.pack (harvest .smeta header when Tier-2 synthesis needs it). */
    if (pk && vkey_ok && !g_pc.force_run) {
        uint32_t cached_vs_mask = 0;
        uint64_t cached_vs_spv = 0, cached_fs_spv = 0;
        if (shader_pack_peek_smeta(pk, pair_h1, pair_h2, STAGE_VERTEX, &cached_vs_mask, &cached_vs_spv) &&
            vk_spirv_has_cached(cached_vs_spv)) {
            ShaderKey fcheck = fbase;
            fcheck.vs_out_mask = cached_vs_mask;
            uint64_t fh1 = 0, fh2 = 0;
            if (mw_stage_key(fb->code, fcmax, fcb, STAGE_FRAGMENT, &fcheck,
                             g_pc.env.fs_tf, g_pc.env.gmem_base, g_pc.env.gmem_size,
                             g_pc.env.meta_build_id, &fh1, &fh2) &&
                shader_pack_peek_smeta(pk, fh1, fh2, STAGE_FRAGMENT, NULL, &cached_fs_spv) &&
                vk_spirv_has_cached(cached_fs_spv)) {
                if (record_meta && g_pc.need_synth) {
                    size_t vsz = 0, fsz = 0;
                    uint8_t *vmb = shader_pack_load(pk, SHADER_PACK_KIND_SMETA_V6, pair_h1, pair_h2, &vsz, NULL, NULL);
                    uint8_t *fmb = shader_pack_load(pk, SHADER_PACK_KIND_SMETA_V6, fh1, fh2, &fsz, NULL, NULL);
                    if (vmb && vsz >= sizeof(MwMetaHdr) && fmb && fsz >= sizeof(MwMetaHdr)) {
                        MwMetaHdr vhdr, fhdr;
                        memcpy(&vhdr, vmb, sizeof vhdr);
                        memcpy(&fhdr, fmb, sizeof fhdr);
                        PsoShaderMeta sm = {0};
                        sm.vs_spv_hash = cached_vs_spv;
                        sm.fs_spv_hash = cached_fs_spv;
                        sm.fs_out_mask = fhdr.out_mask;
                        sm.vs_screen_uv = vhdr.screen_uv_mask;
                        sm.fs_int_out_mask = fs_int_mask;
                        sm.archive_role = role;
                        sm.fs_uses_discard = (fhdr.bool_flags & MW_BF_USES_DISCARD) != 0;
                        sm.fs_writes_depth = (fhdr.bool_flags & MW_BF_WRITES_DEPTH) != 0;
                        sm.vs_writes_point_size = (vhdr.bool_flags & MW_BF_WRITES_POINT_SIZE) != 0;
                        sm.fs_no_ds_write = false;
                        sm.vs_has_int_attr = vs_has_int_attr;
                        pc_append_synth_meta(&sm);
                        /* Also emit Tier-2 synth metadata for cached no_ds_write=1 variant if present. */
                        if ((g_pc.env.fs_tf & MW_TF_GMEM_MISS_LOG) != 0 && sm.fs_uses_discard) {
                            ShaderKey fnds = fcheck;
                            fnds.no_ds_write = true;
                            uint64_t nh1 = 0, nh2 = 0, cached_nds_spv = 0;
                            if (mw_stage_key(fb->code, fcmax, fcb, STAGE_FRAGMENT, &fnds,
                                             g_pc.env.fs_tf, g_pc.env.gmem_base, g_pc.env.gmem_size,
                                             g_pc.env.meta_build_id, &nh1, &nh2) &&
                                shader_pack_peek_smeta(pk, nh1, nh2, STAGE_FRAGMENT, NULL, &cached_nds_spv) &&
                                cached_nds_spv && cached_nds_spv != cached_fs_spv &&
                                vk_spirv_has_cached(cached_nds_spv)) {
                                PsoShaderMeta sm_nds = sm;
                                sm_nds.fs_spv_hash = cached_nds_spv;
                                sm_nds.fs_no_ds_write = true;
                                pc_append_synth_meta(&sm_nds);
                            }
                        }
                    }
                    free(vmb);
                    free(fmb);
                }
                if (out_was_cached) *out_was_cached = true;
                return true;
            }
        }
    }

    /* 3. Exact exec.c translation sequence: VS -> FS (with vs_out_mask) -> linear re-translate -> VSTRIM. */
    ShaderKey vk_cur = vbase, fk_cur = fbase;
    ShaderInfo *vi = maxwell_translate_bounded(vb->code, vcmax, vcb, STAGE_VERTEX, &vk_cur);
    ShaderInfo *fi = NULL;
    if (vi && vi->msl) {
        fk_cur.vs_out_mask = vi->out_mask;
        fi = maxwell_translate_bounded(fb->code, fcmax, fcb, STAGE_FRAGMENT, &fk_cur);
        if (fi && fi->msl && fi->linear_input_mask) {
            vk_cur.linear_output_mask = fi->linear_input_mask;
            maxwell_free(vi);
            vi = maxwell_translate_bounded(vb->code, vcmax, vcb, STAGE_VERTEX, &vk_cur);
        }
    }
    if (!vi || !vi->msl || !fi || !fi->msl) {
        maxwell_free(vi);
        maxwell_free(fi);
        return false;
    }
    if (vk_cur.perf & MW_PERF_VSTRIM) maxwell_trim_outputs(vi, fi->attr_mask);

    bool vs_uses_vid = strstr(vi->msl, "gl_VertexIndex") != NULL;
    const char *gather = strstr(fi->msl, "textureGather(t");
    int gslot = gather ? atoi(gather + 15) : -1;
    uint8_t fs_gather = (gslot >= 0 && gslot < fi->ntex && gslot < 64) ? (uint8_t)(2 + gslot) : 1u;

    /* 4. Per-worker shaderc GLSL -> SPIR-V (auto-deduplicated into shader_cache.pack). */
    size_t nv = 0, nf = 0;
    uint64_t vs_spv_h = 0, fs_spv_h = 0;
    uint32_t *sv = sc_comp ? vk_glsl_to_spirv_worker(sc_comp, sc_opts, vi->msl, STAGE_VERTEX, "vs", &nv, &vs_spv_h)
                           : vk_glsl_to_spirv_ex(vi->msl, STAGE_VERTEX, "vs", &nv, &vs_spv_h);
    uint32_t *sf = sv ? (sc_comp ? vk_glsl_to_spirv_worker(sc_comp, sc_opts, fi->msl, STAGE_FRAGMENT, "fs", &nf, &fs_spv_h)
                                 : vk_glsl_to_spirv_ex(fi->msl, STAGE_FRAGMENT, "fs", &nf, &fs_spv_h))
                      : NULL;

    const bool ds_keys = (g_pc.env.fs_tf & MW_TF_GMEM_MISS_LOG) != 0;
    ShaderInfo *fi_nds = NULL;
    uint64_t nds_spv_h = fs_spv_h;
    size_t nf_nds = nf;
    bool nds_ok = ds_keys && sf;
    if (nds_ok && fi->uses_discard && fi->uses_gmem_map) {
        ShaderKey k = fk_cur;
        k.no_ds_write = true;
        nf_nds = 0;
        nds_spv_h = 0;
        fi_nds = maxwell_translate_bounded(fb->code, fcmax, fcb, STAGE_FRAGMENT, &k);
        if (fi_nds && fi_nds->msl)
            free(sc_comp ? vk_glsl_to_spirv_worker(sc_comp, sc_opts, fi_nds->msl, STAGE_FRAGMENT, "fs", &nf_nds, &nds_spv_h)
                         : vk_glsl_to_spirv_ex(fi_nds->msl, STAGE_FRAGMENT, "fs", &nf_nds, &nds_spv_h));
        nds_ok = nf_nds && nds_spv_h;
    }

    if (pc_stale()) {
        free(sv);
        free(sf);
        maxwell_free(vi);
        maxwell_free(fi);
        maxwell_free(fi_nds);
        return false;
    }

    bool ok = false;
    if (sv && sf && pk && vs_spv_h && fs_spv_h) {
        /* Matches exec.c prog_compute_vs_meta_key(): normalized linear_output_mask=0 when pair-keyed. */
        ShaderKey vk_store = vk_cur;
        if (pair_key) vk_store.linear_output_mask = 0;
        uint64_t v1 = 0, v2 = 0;
        const bool vok = mw_stage_key(vb->code, vcmax, vcb, STAGE_VERTEX, &vk_store, g_pc.env.vs_tf, g_pc.env.gmem_base,
                                      g_pc.env.gmem_size, g_pc.env.meta_build_id, &v1, &v2);
        for (int nds = nds_ok ? 1 : 0; nds >= 0; nds--) {
            ShaderKey fpre = fbase, fkey = fk_cur;
            fpre.vs_out_mask = 0;
            fpre.no_ds_write = fkey.no_ds_write = nds != 0;
            uint64_t fp1 = 0, fp2 = 0, p1 = v1, p2 = v2, fh1 = 0, fh2 = 0;
            if (vok && (pair_key ? mw_stage_key(fb->code, fcmax, fcb, STAGE_FRAGMENT, &fpre, g_pc.env.fs_tf, g_pc.env.gmem_base,
                                                g_pc.env.gmem_size, g_pc.env.meta_build_id, &fp1, &fp2) &&
                                       mw_vstrim_pair_key(v1, v2, fp1, fp2, &p1, &p2)
                                 : !nds))
                pc_store_smeta_pack(pk, p1, p2, STAGE_VERTEX, vi, vs_spv_h, vs_uses_vid, 0);
            if (mw_stage_key(fb->code, fcmax, fcb, STAGE_FRAGMENT, &fkey, g_pc.env.fs_tf, g_pc.env.gmem_base,
                             g_pc.env.gmem_size, g_pc.env.meta_build_id, &fh1, &fh2))
                pc_store_smeta_pack(pk, fh1, fh2, STAGE_FRAGMENT, nds && fi_nds ? fi_nds : fi, nds ? nds_spv_h : fs_spv_h,
                                    false, fs_gather);
        }
        if (record_meta && g_pc.need_synth) {
            PsoShaderMeta sm = {0};
            sm.vs_spv_hash = vs_spv_h;
            sm.fs_spv_hash = fs_spv_h;
            sm.vs_nwords = (uint32_t)nv;
            sm.fs_nwords = (uint32_t)nf;
            sm.fs_out_mask = fi->out_mask;
            sm.vs_screen_uv = vi->screen_uv_mask;
            sm.fs_int_out_mask = fs_int_mask;
            sm.archive_role = role;
            sm.fs_uses_discard = fi->uses_discard;
            sm.fs_writes_depth = fi->writes_depth;
            sm.vs_writes_point_size = vi->writes_point_size;
            sm.fs_no_ds_write = false;
            sm.vs_has_int_attr = vs_has_int_attr;
            pc_append_synth_meta(&sm);
            if (nds_ok && fi_nds && nds_spv_h && nds_spv_h != fs_spv_h) {
                PsoShaderMeta sm_nds = sm;
                sm_nds.fs_spv_hash = nds_spv_h;
                sm_nds.fs_nwords = (uint32_t)nf_nds;
                sm_nds.fs_no_ds_write = true;
                pc_append_synth_meta(&sm_nds);
            }
        }
        ok = true;
    }

    free(sv);
    free(sf);
    maxwell_free(vi);
    maxwell_free(fi);
    maxwell_free(fi_nds);
    return ok;
}

static void *shader_worker_fn(void *arg_p) {
    ShaderWorkerArg *wa = (ShaderWorkerArg *)arg_p;
    ShaderWorkerCtx *ctx = wa->shared;
    uint32_t wid = wa->worker_id;
    free(wa);

    char tname[16];
    snprintf(tname, sizeof tname, "pc-sh-%u", wid);
    pthread_setname_np(pthread_self(), tname);

    bool bg_pinned = false;
    void *sc_opts = NULL;
    void *sc_comp = vk_shaderc_worker_create(&sc_opts);
    ShaderPack *pk = vk_shader_pack_global();

    ShaderKey vbase = {0}, fbase = {0};
    vbase.glsl = fbase.glsl = 1;
    vbase.perf = fbase.perf = g_pc.env.trsw_perf;
    /* BOTW sets nvnDeviceSetWindowOriginMode(UPPER_LEFT=1) -> flip_y=0, keeping depth_mode=0 -> depth_minus_one=1. */
    vbase.flip_y = fbase.flip_y = 0;
    vbase.depth_minus_one = 1;

    while (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
        if (atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire)) {
            if (wid > 0) break; /* Drop to single low-priority worker on Skip / Run in Background */
            if (!bg_pinned) { pc_bg_configure_thread(); bg_pinned = true; }
            pc_bg_throttle_step();
            if (atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) break;
        }

        uint32_t i = atomic_fetch_add_explicit(&ctx->next_idx, 1u, memory_order_relaxed);
        if (i >= ctx->set->npairs || pc_low_space(pk, i) || pc_stale()) break;

        const RomfsShaderPair *pr = &ctx->set->pairs[i];
        const RomfsCodeBlob *vb = &ctx->set->blobs[pr->vs_idx];
        const RomfsCodeBlob *fb = &ctx->set->blobs[pr->fs_idx];
        uint64_t vcmax = (vb->const_off > 0x80u && vb->const_off <= vb->size) ? vb->const_off : vb->size;
        uint64_t fcmax = (fb->const_off > 0x80u && fb->const_off <= fb->size) ? fb->const_off : fb->size;
        size_t vcb = (vb->const_off > 0x80u && vb->const_off + vb->const_sz <= vb->size) ? vb->const_sz : 0u;
        size_t fcb = (fb->const_off > 0x80u && fb->const_off + fb->const_sz <= fb->size) ? fb->const_sz : 0u;

        ShaderKey fcur = fbase;
        fcur.emulate_linear_inputs = (g_pc.env.mali_g1_emulate_linear &&
                                      maxwell_screen_linear_mask(fb->code, fcmax) != 0);
        uint8_t fs_int_mask = maxwell_infer_int_out_mask(fb->code, fcmax);

        bool was_cached = false;
        bool ok = pc_process_pair_variant(sc_comp, sc_opts, pk, vb, vcmax, vcb, fb, fcmax, fcb,
                                          &vbase, &fcur, pr->role, fs_int_mask, false, true, &was_cached);
        if (ok) {
            if (was_cached) {
                atomic_fetch_add_explicit(&ctx->cached, 1u, memory_order_relaxed);
                atomic_fetch_add_explicit(&g_pc.shaders_cached, 1u, memory_order_relaxed);
            } else {
                atomic_fetch_add_explicit(&ctx->translated, 1u, memory_order_relaxed);
            }
            /* Skinned actor VS variant parity (integer bone-index vertex attributes inferred from VS bytecode). */
            uint8_t inf_ak[32];
            if (!pc_stale() && !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire) &&
                maxwell_infer_attr_kind(vb->code, vcmax, inf_ak)) {
                ShaderKey vskin = vbase;
                memcpy(vskin.attr_kind, inf_ak, sizeof inf_ak);
                bool skin_cached = false;
                pc_process_pair_variant(sc_comp, sc_opts, pk, vb, vcmax, vcb, fb, fcmax, fcb,
                                        &vskin, &fcur, pr->role, fs_int_mask, true, true, &skin_cached);
                /* BOTW 8-bone uber-shaders infer both a6 (0x40) and a7 (0x80 -> 0xc0), while 4-bone meshes
                 * (including Link dissolve armor/weapons) bind only a6 as UINT (0x40) and a7 as UNORM float weights.
                 * Emit the a6-only (0x40) variant too when inf_ak has a6 plus additional attributes. */
                int n_inf = 0;
                for (int ai = 0; ai < 32; ai++) if (inf_ak[ai]) n_inf++;
                if (inf_ak[6] && n_inf > 1 && !pc_stale() &&
                    !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
                    ShaderKey vskin4 = vbase;
                    vskin4.attr_kind[6] = inf_ak[6];
                    bool skin4_cached = false;
                    pc_process_pair_variant(sc_comp, sc_opts, pk, vb, vcmax, vcb, fb, fcmax, fcb,
                                            &vskin4, &fcur, pr->role, fs_int_mask, true, true, &skin4_cached);
                }
            }
        } else {
            atomic_fetch_add_explicit(&ctx->failed, 1u, memory_order_relaxed);
        }

        uint32_t done = atomic_fetch_add_explicit(&g_pc.shaders_done, 1u, memory_order_relaxed) + 1u;
        if ((i & 63u) == 0u) {
            pc_update_rss();
            pc_update_eta(ctx->stage_t0_ns, done,
                          atomic_load_explicit(&g_pc.shaders_total, memory_order_relaxed));
        }
    }

    vk_shaderc_worker_destroy(sc_comp, sc_opts);
    return NULL;
}
/* [translator-id end] */

static void run_shader_stage(const RomfsPairSet *set, const char *label) {
    if (!set || set->npairs == 0 || atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire))
        return;
    uint64_t t0 = pc_now_ns();
    int ncpus = (int)sysconf(_SC_NPROCESSORS_ONLN);
    int nworkers = ncpus - 2;
    if (nworkers < 2) nworkers = 2;
    if (nworkers > 6) nworkers = 6;
    if (atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire)) nworkers = 1;
    if ((uint32_t)nworkers > set->npairs) nworkers = (int)set->npairs;

    ShaderWorkerCtx ctx = {0};
    ctx.set = set;
    ctx.stage_t0_ns = t0;
    pthread_t th[6];
    int spawned = 0;
    for (int i = 0; i < nworkers; i++) {
        ShaderWorkerArg *wa = (ShaderWorkerArg *)malloc(sizeof *wa);
        if (!wa) break;
        wa->shared = &ctx;
        wa->worker_id = (uint32_t)i;
        if (pthread_create(&th[spawned], NULL, shader_worker_fn, wa) == 0) spawned++;
        else free(wa);
    }
    for (int i = 0; i < spawned; i++) pthread_join(th[i], NULL);
    vk_shader_pack_flush();
    pc_update_rss();
    PC_LOG("[precompile] %s: %u pairs (%u translated, %u cached, %u skipped/failed) in %.2f s (workers=%d, rss=%u MiB)\n",
           label, set->npairs,
           atomic_load_explicit(&ctx.translated, memory_order_relaxed),
           atomic_load_explicit(&ctx.cached, memory_order_relaxed),
           atomic_load_explicit(&ctx.failed, memory_order_relaxed),
           (pc_now_ns() - t0) / 1e9, spawned,
           atomic_load_explicit(&g_pc.peak_rss_mb, memory_order_relaxed));
}

/* ---- Stage 2: Lock-Free Per-Worker VkPipelineCache + vkMergePipelineCaches + Flash-Friendly Checkpoints ---- */
typedef struct {
    PipeManifestRec *recs;
    uint32_t *indices;
    uint32_t total;
    uint32_t batch_sz;
    uint32_t merge_every;
    uint64_t stage_t0_ns;
    size_t pcache_soft_cap;
    _Atomic uint32_t next_off;
    _Atomic uint32_t compiled_since_save;
    _Atomic uint64_t last_save_ns;
    _Atomic uint32_t total_ok;
    _Atomic uint32_t total_merged;
    _Atomic uint32_t total_fail;
    _Atomic int budget_hit;
    pthread_mutex_t merge_lock;
} PipeWorkerCtx;

typedef struct {
    PipeWorkerCtx *shared;
    uint32_t worker_id;
} PipeWorkerArg;

static bool pc_merge_and_maybe_checkpoint(PipeWorkerCtx *ctx, VkPipelineCache *worker_pcache,
                                          bool recreate_after, uint32_t local_built,
                                          PipeManifest *pm, const uint32_t *pending_ok, uint32_t pending_n) {
    if (!worker_pcache || *worker_pcache == VK_NULL_HANDLE) return false;
    pthread_mutex_lock(&ctx->merge_lock);
    /* Re-check soft budget under merge_lock BEFORE merging so concurrent workers cannot overshoot pcache_save_limit(). */
    size_t pre_bytes = vk_pipeline_cache_current_bytes();
    bool over_budget = atomic_load_explicit(&ctx->budget_hit, memory_order_acquire) != 0 ||
                       (ctx->pcache_soft_cap > 0 && pre_bytes >= ctx->pcache_soft_cap);
    if (over_budget) {
        if (!atomic_exchange_explicit(&ctx->budget_hit, 1, memory_order_acq_rel)) {
            PC_LOG("[precompile] pipeline cache reached %.2f MiB (soft cap %.2f MiB): stopping Tier-2 cleanly\n",
                   pre_bytes / 1048576.0, ctx->pcache_soft_cap / 1048576.0);
        }
        vkDestroyPipelineCache(g_vk.dev, *worker_pcache, NULL);
        *worker_pcache = VK_NULL_HANDLE;
        pthread_mutex_unlock(&ctx->merge_lock);
        return false;
    }
    bool merged = vk_pipeline_cache_merge_from(*worker_pcache);
    vkDestroyPipelineCache(g_vk.dev, *worker_pcache, NULL);
    *worker_pcache = VK_NULL_HANDLE;

    if (!merged) {
        PC_LOG("[precompile] vkMergePipelineCaches failed\n");
    } else {
        atomic_fetch_add_explicit(&ctx->total_merged, local_built, memory_order_relaxed);
        if (pm && pending_ok && pending_n > 0)
            pipe_manifest_mark_compiled(pm, pending_ok, pending_n);
    }

    size_t cur_bytes = vk_pipeline_cache_current_bytes();
    uint32_t mb_x10 = (uint32_t)((cur_bytes * 10ull + (1ull << 19)) >> 20);
    atomic_store_explicit(&g_pc.cache_mb_x10, mb_x10, memory_order_relaxed);
    if (ctx->pcache_soft_cap > 0 && cur_bytes >= ctx->pcache_soft_cap) {
        if (!atomic_exchange_explicit(&ctx->budget_hit, 1, memory_order_acq_rel)) {
            PC_LOG("[precompile] pipeline cache reached %.2f MiB (soft cap %.2f MiB): stopping Tier-2 cleanly\n",
                   cur_bytes / 1048576.0, ctx->pcache_soft_cap / 1048576.0);
        }
    }

    /* Flash-friendly checkpoint: at most every >= 1,500 compiled PSOs AND >= 15 s elapsed. */
    uint32_t since = atomic_fetch_add_explicit(&ctx->compiled_since_save, local_built, memory_order_relaxed) + local_built;
    uint64_t now_ns = pc_now_ns();
    uint64_t last_ns = atomic_load_explicit(&ctx->last_save_ns, memory_order_relaxed);
    if (merged && since >= 1500u && (now_ns - last_ns) >= 15000000000ull) {
        atomic_store_explicit(&ctx->compiled_since_save, 0u, memory_order_relaxed);
        atomic_store_explicit(&ctx->last_save_ns, now_ns, memory_order_relaxed);
        size_t wrote = 0;
        uint64_t ts0 = pc_now_ns();
        if (vk_pipeline_cache_save_checked(&wrote)) {
            vk_pipe_manifest_flush();
            uint32_t wmb_x10 = (uint32_t)((wrote * 10ull + (1ull << 19)) >> 20);
            atomic_store_explicit(&g_pc.cache_mb_x10, wmb_x10, memory_order_relaxed);
            PC_LOG("[precompile] flash checkpoint saved: vk_pipelines=%.2f MiB in %.1f ms (pipes=%u/%u, rss=%u MiB)\n",
                   wrote / 1048576.0, (pc_now_ns() - ts0) / 1e6,
                   atomic_load_explicit(&g_pc.pipes_done, memory_order_relaxed), ctx->total,
                   pc_read_rss_mb());
        }
    }

    bool can_continue = recreate_after && !atomic_load_explicit(&ctx->budget_hit, memory_order_acquire) &&
                        !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire) &&
                        !atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire);
    if (can_continue) {
        VkPipelineCacheCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        if (vkCreatePipelineCache(g_vk.dev, &ci, NULL, worker_pcache) != VK_SUCCESS)
            *worker_pcache = VK_NULL_HANDLE;
    }
    pthread_mutex_unlock(&ctx->merge_lock);
    return merged;
}

static void pc_fg_worker_release(bool *has_fg_slot) {
    if (!has_fg_slot || !*has_fg_slot) return;
    *has_fg_slot = false;
    pthread_mutex_lock(&g_pc.fg_lock);
    if (g_pc.fg_merge_workers > 0) g_pc.fg_merge_workers--;
    if (g_pc.fg_merge_workers == 0) pthread_cond_broadcast(&g_pc.fg_cond);
    pthread_mutex_unlock(&g_pc.fg_lock);
}

static void *pipe_worker_fn(void *arg_p) {
    PipeWorkerArg *wa = (PipeWorkerArg *)arg_p;
    PipeWorkerCtx *ctx = wa->shared;
    uint32_t wid = wa->worker_id;
    free(wa);

    char tname[16];
    snprintf(tname, sizeof tname, "pc-pipe-%u", wid);
    pthread_setname_np(pthread_self(), tname);

    /* Foreground workers compile into private VkPipelineCaches (strictly zero gameplay concurrency on g_vk.pcache);
     * on detach to background, all foreground workers merge & release before gameplay starts, and wid==0 switches
     * to direct g_vk.pcache compilation (never calling vkMergePipelineCaches concurrently with live gameplay). */
    VkPipelineCache worker_pcache = VK_NULL_HANDLE;
    bool has_fg_slot = false;
    if (!atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire)) {
        VkPipelineCacheCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        if (vkCreatePipelineCache(g_vk.dev, &pci, NULL, &worker_pcache) == VK_SUCCESS &&
            worker_pcache != VK_NULL_HANDLE) {
            pthread_mutex_lock(&g_pc.fg_lock);
            g_pc.fg_merge_workers++;
            has_fg_slot = true;
            pthread_mutex_unlock(&g_pc.fg_lock);
        } else {
            return NULL; /* Do not mix direct g_vk.pcache writes while sibling workers merge */
        }
    }

    bool bg_pinned = false;
    PipeManifest *pm = vk_pipe_manifest_global();
    uint32_t pending_ok[640];
    uint32_t pending_n = 0;
    uint32_t local_since_merge = 0;

    while (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire) &&
           !atomic_load_explicit(&ctx->budget_hit, memory_order_acquire)) {
        uint32_t step = ctx->batch_sz;
        if (atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire)) {
            if (worker_pcache != VK_NULL_HANDLE) {
                pc_merge_and_maybe_checkpoint(ctx, &worker_pcache, false, local_since_merge, pm, pending_ok, pending_n);
                pending_n = 0;
                local_since_merge = 0;
                pc_fg_worker_release(&has_fg_slot);
            }
            if (wid > 0) break;
            if (!bg_pinned) { pc_bg_configure_thread(); bg_pinned = true; }
            pc_bg_throttle_step();
            if (atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) break;
            if (step > 8u) step = 8u;
        } else if (worker_pcache == VK_NULL_HANDLE) {
            break;
        }
        uint32_t start = atomic_fetch_add_explicit(&ctx->next_off, step, memory_order_relaxed);
        if (start >= ctx->total) break;
        uint32_t n = ctx->total - start;
        if (n > step) n = step;

        uint32_t ok_mask[4] = {0, 0, 0, 0};
        uint32_t failed = 0;
        VkPipelineCache target = worker_pcache ? worker_pcache : g_vk.pcache;
        uint32_t built = vk_exec_precompile_pipe_batch_cache(target, &ctx->recs[start], n, ok_mask, &failed);

        if (worker_pcache) {
            for (uint32_t j = 0; j < n; j++) {
                if ((ok_mask[j >> 5] & (1u << (j & 31u))) && pending_n < 640u)
                    pending_ok[pending_n++] = ctx->indices[start + j];
            }
        } else if (pm) {
            uint32_t ok_idx[128];
            uint32_t ok_cnt = 0;
            for (uint32_t j = 0; j < n; j++) {
                if (ok_mask[j >> 5] & (1u << (j & 31u))) ok_idx[ok_cnt++] = ctx->indices[start + j];
            }
            if (ok_cnt > 0) {
                pipe_manifest_mark_compiled(pm, ok_idx, ok_cnt);
                atomic_fetch_add_explicit(&ctx->total_merged, ok_cnt, memory_order_relaxed);
            }
        }

        atomic_fetch_add_explicit(&ctx->total_ok, built, memory_order_relaxed);
        atomic_fetch_add_explicit(&ctx->total_fail, failed, memory_order_relaxed);
        if (failed) atomic_fetch_add_explicit(&g_pc.pipes_failed, failed, memory_order_relaxed);
        uint32_t done = atomic_fetch_add_explicit(&g_pc.pipes_done, n, memory_order_relaxed) + n;
        pc_update_rss();
        pc_update_eta(ctx->stage_t0_ns, done, ctx->total);

        local_since_merge += built;
        if (worker_pcache && (local_since_merge >= ctx->merge_every || pending_n + ctx->batch_sz > 640u || pending_n >= 448u)) {
            pc_merge_and_maybe_checkpoint(ctx, &worker_pcache, true, local_since_merge, pm, pending_ok, pending_n);
            pending_n = 0;
            local_since_merge = 0;
        }
    }

    if (worker_pcache != VK_NULL_HANDLE) {
        pc_merge_and_maybe_checkpoint(ctx, &worker_pcache, false, local_since_merge, pm, pending_ok, pending_n);
        if (worker_pcache != VK_NULL_HANDLE) {
            vkDestroyPipelineCache(g_vk.dev, worker_pcache, NULL);
            worker_pcache = VK_NULL_HANDLE;
        }
    }
    pc_fg_worker_release(&has_fg_slot);
    return NULL;
}

/* Helper to emit [j_start..j_end) templates for metas matching role & optional priority filter,
 * bounded by both local quota (`role_cap`) and overall `remain`. */
static uint32_t pc_emit_wave_slice(PipeManifest *pm, const PsoShaderMeta *metas, uint32_t nmeta,
                                   const PsoSynthProfile *prof, const PsoMaterialHints *hints,
                                   uint8_t want_role, int prio_filter, uint32_t j_start, uint32_t j_end,
                                   uint32_t role_cap, uint32_t *io_added, uint32_t remain) {
    uint32_t wave_added = 0;
    PipeManifestRec batch[PSO_SYNTH_MAX_PER_PAIR];
    for (uint32_t i = 0; i < nmeta && *io_added < remain && wave_added < role_cap; i++) {
        if ((i & 63u) == 0u && atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) break;
        if (metas[i].archive_role != want_role) continue;
        bool is_prio = metas[i].fs_uses_discard || metas[i].vs_has_int_attr || metas[i].fs_out_mask == 0u;
        if (prio_filter > 0 && !is_prio) continue;
        if (prio_filter < 0 && is_prio) continue;
        uint32_t em = pso_synth_emit_for_pair(&metas[i], prof, hints, batch, PSO_SYNTH_MAX_PER_PAIR);
        uint32_t hi = (j_end < em) ? j_end : em;
        for (uint32_t j = j_start; j < hi && *io_added < remain && wave_added < role_cap; j++) {
            if (pipe_manifest_record_ex(pm, batch[j].vs_spv_hash, batch[j].fs_spv_hash,
                                        batch[j].vs_nwords, batch[j].fs_nwords,
                                        batch[j].baked, prof->baked_size, 0u, batch[j].flags)) {
                (*io_added)++;
                wave_added++;
            }
        }
    }
    return wave_added;
}

static uint32_t pc_populate_tier2_manifest(PipeManifest *pm) {
    if (!pm || !g_pc.need_synth || !pc_synth_enabled()) return 0;
    pthread_mutex_lock(&g_pc.synth_lock);
    uint32_t nmeta = g_pc.synth_count;
    PsoShaderMeta *metas = g_pc.synth_metas;
    PsoMaterialHints hints = g_pc.mat_hints;
    g_pc.synth_metas = NULL;
    g_pc.synth_count = 0;
    g_pc.synth_cap = 0;
    pthread_mutex_unlock(&g_pc.synth_lock);
    if (!metas || nmeta == 0) { free(metas); return 0; }

    PsoSynthProfile prof = {0};
    prof.fp16_scene = g_pc.env.fp16_scene;
    prof.target_profile = g_pc.env.target_profile;
    prof.classic_roaa = g_pc.env.classic_roaa;
    prof.dyn_vi = g_pc.env.dyn_vi;
    prof.eds = g_pc.env.eds;
    prof.eds2 = g_pc.env.eds2;
    prof.eds3_depth_clamp = g_pc.env.eds3_depth_clamp;
    prof.eds3_blend = g_pc.env.eds3_blend;
    prof.eds3_poly_a2c = g_pc.env.eds3_poly_a2c;
    prof.baked_size = g_pc.env.baked_size;
    prof.max_synth_psos = pso_synth_budget_from_pcache_limit(g_pc.env.pcache_save_limit);
    prof.format_ok = vk_exec_format_supports_pso;

    uint32_t existing = pipe_manifest_count(pm);
    uint32_t budget = prof.max_synth_psos;
    if (existing >= budget) { free(metas); return 0; }
    uint32_t remain = budget - existing;
    uint32_t added = 0;

    uint32_t role_in[8] = {0}, wA[8] = {0}, wB[8] = {0}, wC[8] = {0};
    for (uint32_t i = 0; i < nmeta; i++) if (metas[i].archive_role < 8u) role_in[metas[i].archive_role]++;

    /* Scale per-wave caps cleanly for low/mid/high/24k RAM so every role, Pass-1 (incl. UKING_MAT RG8 G-Buffer &
     * SA/1-SA forward dissolve), and Wave C (D16 shadow-casters, 8-RT, ROAA, wm=0, TERRAIN clipmaps) fit without starvation. */
    uint32_t mat_wa_prio = (remain >= 18000u) ? 8500u : (remain >= 12000u ? 5200u : (remain >= 6000u ? 2000u : (remain / 4u)));
    uint32_t mat_wa_rest = (remain >= 18000u) ? 2000u : (remain >= 12000u ? 2800u : (remain >= 6000u ? 1400u : (remain / 6u)));
    uint32_t agl_wa_cap  = (remain >= 18000u) ? 1600u : (remain >= 12000u ? 1800u : (remain >= 6000u ? 1000u : (remain / 6u)));
    uint32_t eff_wa_cap  = (remain >= 18000u) ? 1200u : (remain >= 12000u ? 1200u : (remain >= 6000u ? 700u  : (remain / 8u)));
    uint32_t agl_wb_cap  = (remain >= 18000u) ? 800u  : (remain >= 12000u ? 900u  : (remain >= 6000u ? 450u  : (remain / 10u)));
    uint32_t mat_wb_prio = (remain >= 18000u) ? 3000u : (remain >= 12000u ? 2800u : (remain >= 6000u ? 1100u : (remain / 6u)));
    uint32_t mat_wb_rest = (remain >= 18000u) ? 600u  : (remain >= 12000u ? 1600u : (remain >= 6000u ? 700u  : (remain / 10u)));
    uint32_t eff_wb_cap  = (remain >= 18000u) ? 400u  : (remain >= 12000u ? 600u  : (remain >= 6000u ? 350u  : (remain / 12u)));

    /* ---- Wave A: Core Pass-0 across ALL 7 roles (zero role starvation even on low/mid RAM!) ---- */
    wA[PSO_ROLE_LAYOUT_UI]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_LAYOUT_UI,    0, 0, 1, UINT32_MAX, &added, remain);
    wA[PSO_ROLE_FOLIAGE]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_FOLIAGE,      0, 0, 1, UINT32_MAX, &added, remain);
    wA[PSO_ROLE_TERRAIN]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_TERRAIN,      0, 0, 1, UINT32_MAX, &added, remain);
    wA[PSO_ROLE_RESIDENT_VFX] += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_RESIDENT_VFX, 0, 0, 1, UINT32_MAX, &added, remain);
    wA[PSO_ROLE_AGL_SYS]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_AGL_SYS,      0, 0, 1, agl_wa_cap, &added, remain);
    wA[PSO_ROLE_EFFECT]       += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_EFFECT,       0, 0, 1, eff_wa_cap, &added, remain);
    /* UKING_MAT priority 0a: discard/skinned/shadow-only pairs first (dissolve & skinned actors), then opaque. */
    wA[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,    1, 0, 1, mat_wa_prio, &added, remain);
    wA[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,   -1, 0, 1, mat_wa_rest, &added, remain);

    /* ---- Wave B: High-Value Pass-1 Variants (RG8 G-Buffer & SA/1-SA dissolve across mat/ter/fol, VFX, UI) ---- */
    wB[PSO_ROLE_LAYOUT_UI]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_LAYOUT_UI,    0, 1, 10, UINT32_MAX, &added, remain);
    wB[PSO_ROLE_FOLIAGE]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_FOLIAGE,      0, 1, 2, UINT32_MAX, &added, remain);
    wB[PSO_ROLE_TERRAIN]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_TERRAIN,      0, 1, 2, UINT32_MAX, &added, remain);
    wB[PSO_ROLE_RESIDENT_VFX] += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_RESIDENT_VFX, 0, 1, 2, UINT32_MAX, &added, remain);
    wB[PSO_ROLE_AGL_SYS]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_AGL_SYS,      0, 1, 4, agl_wb_cap, &added, remain);
    wB[PSO_ROLE_EFFECT]       += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_EFFECT,       0, 1, 2, eff_wb_cap, &added, remain);
    wB[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,    1, 1, 2, mat_wb_prio, &added, remain);
    wB[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,   -1, 1, 2, mat_wb_rest, &added, remain);

    /* ---- Wave C: Prioritized Long-Tail Fill (D16 shadow-casters & 8-RT first, then tiny roles + ROAA) ---- */
    wC[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,    1, 2, 3, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,    0, 0, 1, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_TERRAIN]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_TERRAIN,      0, 2, PSO_SYNTH_MAX_PER_PAIR, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_FOLIAGE]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_FOLIAGE,      0, 2, PSO_SYNTH_MAX_PER_PAIR, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_RESIDENT_VFX] += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_RESIDENT_VFX, 0, 2, PSO_SYNTH_MAX_PER_PAIR, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,    1, 3, 4, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,   -1, 2, 4, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_AGL_SYS]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_AGL_SYS,      0, 0, 1, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_AGL_SYS]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_AGL_SYS,      0, 4, 10, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_EFFECT]       += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_EFFECT,       0, 0, 1, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_UNKNOWN]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UNKNOWN,      0, 0, 2, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,    1, 4, 10, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_AGL_SYS]      += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_AGL_SYS,      0, 10, PSO_SYNTH_MAX_PER_PAIR, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_UKING_MAT]    += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_UKING_MAT,    0, 1, PSO_SYNTH_MAX_PER_PAIR, UINT32_MAX, &added, remain);
    wC[PSO_ROLE_EFFECT]       += pc_emit_wave_slice(pm, metas, nmeta, &prof, &hints, PSO_ROLE_EFFECT,       0, 1, PSO_SYNTH_MAX_PER_PAIR, UINT32_MAX, &added, remain);

    free(metas);
    PC_LOG("[precompile] Tier-2 PSO synth: %u pairs -> %u canonical records added (existing=%u budget=%u fp16=%d tp=%u roaa=%d eds3_dc=%d fres=%u)\n",
           nmeta, added, existing, budget, prof.fp16_scene ? 1 : 0, (unsigned)prof.target_profile, prof.classic_roaa ? 1 : 0,
           prof.eds3_depth_clamp ? 1 : 0, hints.fres_scanned);
    PC_LOG("[precompile] Tier-2 roles: in=[unk:%u mat:%u ter:%u fol:%u agl:%u rvfx:%u ui:%u eff:%u] wA=[%u,%u,%u,%u,%u,%u,%u,%u] wB=[%u,%u,%u,%u,%u,%u,%u,%u] wC=[%u,%u,%u,%u,%u,%u,%u,%u]\n",
           role_in[0], role_in[1], role_in[2], role_in[3], role_in[4], role_in[5], role_in[6], role_in[7],
           wA[0], wA[1], wA[2], wA[3], wA[4], wA[5], wA[6], wA[7],
           wB[0], wB[1], wB[2], wB[3], wB[4], wB[5], wB[6], wB[7],
           wC[0], wC[1], wC[2], wC[3], wC[4], wC[5], wC[6], wC[7]);
    return added;
}

static void run_pipeline_stage(void) {
    PipeManifest *pm = vk_pipe_manifest_global();
    if (!pm || !g_vk.pcache || atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) return;

    /* On a full schema/epoch/manual re-bake, reset stale VkPipelineCache in foreground before Stage 2
     * so dead legacy binaries cannot bloat vk_pipelines.bin and trigger premature soft-cap truncation. */
    bool did_reset_pcache = false;
    if (g_pc.reset_pcache_for_rebake && !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
        pthread_mutex_lock(&g_pc.fg_lock);
        if (!atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire)) {
            g_pc.fg_merge_workers++;
            pthread_mutex_unlock(&g_pc.fg_lock);
            size_t old_bytes = vk_pipeline_cache_current_bytes();
            did_reset_pcache = vk_pipeline_cache_reset_for_rebake();
            if (did_reset_pcache) {
                uint32_t cleared_t2 = pipe_manifest_clear_tier2(pm);
                pipe_manifest_reset_compiled_epochs(pm);
                atomic_store_explicit(&g_pc.cache_mb_x10, 0u, memory_order_relaxed);
                PC_LOG("[precompile] reset stale VkPipelineCache (%.2f MiB -> 0.00 MiB, cleared %u old Tier-2 records) for clean v%u re-bake\n",
                       old_bytes / 1048576.0, cleared_t2, PSO_SYNTH_VERSION);
            }
            pthread_mutex_lock(&g_pc.fg_lock);
            if (g_pc.fg_merge_workers > 0) g_pc.fg_merge_workers--;
            if (g_pc.fg_merge_workers == 0) pthread_cond_broadcast(&g_pc.fg_cond);
        } else {
            g_pc.skipped_rebake_reset = true;
        }
        pthread_mutex_unlock(&g_pc.fg_lock);
    }

    if (g_pc.need_synth) {
        if (!did_reset_pcache) (void)pipe_manifest_clear_tier2(pm);
        pc_populate_tier2_manifest(pm);
    }
    if (atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) return;

    bool all_recs = g_pc.env.pcache_empty || g_pc.force_run || did_reset_pcache;
    uint32_t need = pipe_manifest_count_uncompiled(pm, all_recs);
    if (need == 0) return;

    PipeManifestRec *recs = (PipeManifestRec *)malloc((size_t)need * sizeof *recs);
    uint32_t *indices = (uint32_t *)malloc((size_t)need * sizeof *indices);
    if (!recs || !indices) { free(recs); free(indices); return; }

    uint32_t got = pipe_manifest_snapshot_uncompiled(pm, all_recs, recs, indices, need);
    /* Prioritize Tier-1 live harvested records ahead of Tier-2 synthesized records. */
    if (got > 1u) {
        uint32_t w = 0;
        for (uint32_t i = 0; i < got; i++) {
            bool is_live = (recs[i].flags & PM_FLAG_TIER_MASK) != PM_FLAG_TIER_SYNTH;
            if (is_live) {
                if (w != i) {
                    PipeManifestRec tr = recs[w]; recs[w] = recs[i]; recs[i] = tr;
                    uint32_t ti = indices[w]; indices[w] = indices[i]; indices[i] = ti;
                }
                w++;
            }
        }
    }

    atomic_store_explicit(&g_pc.pipes_total, got, memory_order_release);
    atomic_store_explicit(&g_pc.stage, PRECOMPILE_STAGE_PIPELINES, memory_order_release);
    if (got == 0) { free(recs); free(indices); return; }

    uint64_t t0 = pc_now_ns();
    PipeWorkerCtx ctx = {0};
    ctx.recs = recs;
    ctx.indices = indices;
    ctx.total = got;
    ctx.batch_sz = pc_batch_size();
    ctx.stage_t0_ns = t0;
    ctx.pcache_soft_cap = g_pc.env.pcache_save_limit
                              ? (size_t)(((uint64_t)g_pc.env.pcache_save_limit * 90ull) / 100ull)
                              : 0;
    /* Scale merge cadence down for small LARECOMP_PCACHE_MAX_MB so 4 workers never overshoot pcache_save_limit(). */
    uint32_t lim_mb = (uint32_t)(g_pc.env.pcache_save_limit >> 20);
    ctx.merge_every = (lim_mb > 0 && lim_mb < 64u) ? 64u : (lim_mb < 128u ? 256u : 512u);
    atomic_store_explicit(&ctx.last_save_ns, t0, memory_order_relaxed);
    pthread_mutex_init(&ctx.merge_lock, NULL);

    /* Use up to 4 concurrent lock-free batch builders in foreground (1 in background). */
    int nworkers = atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire) ? 1 : 4;
    if ((uint32_t)nworkers * ctx.batch_sz > got) {
        nworkers = (int)((got + ctx.batch_sz - 1u) / ctx.batch_sz);
        if (nworkers < 1) nworkers = 1;
    }

    pthread_t th[4];
    int spawned = 0;
    for (int i = 0; i < nworkers; i++) {
        PipeWorkerArg *wa = (PipeWorkerArg *)malloc(sizeof *wa);
        if (!wa) break;
        wa->shared = &ctx;
        wa->worker_id = (uint32_t)i;
        if (pthread_create(&th[spawned], NULL, pipe_worker_fn, wa) == 0) spawned++;
        else free(wa);
    }
    for (int i = 0; i < spawned; i++) pthread_join(th[i], NULL);

    /* Honest truncation & failed-record cleanup:
     * - If soft cache budget cap stopped Stage 2 early at K < N, prune only uncompiled Tier-2 records
     *   (preserving unattempted Tier-1 records) and match pipes_done to merged_n.
     * - If Stage 2 ran to completion (!abort_flag && !hit_budget) and fail_n > 0 (e.g. legacy Tier-1
     *   records whose SPIR-V no longer exists in v2 shader_cache.pack), prune all remaining uncompiled
     *   records so next boot achieves <1 ms fast-skip, Ready badge, and Layer 2 Zero-Skip! */
    uint32_t ok_n = atomic_load_explicit(&ctx.total_ok, memory_order_relaxed);
    uint32_t merged_n = atomic_load_explicit(&ctx.total_merged, memory_order_relaxed);
    uint32_t fail_n = atomic_load_explicit(&ctx.total_fail, memory_order_relaxed);
    bool hit_budget = atomic_load_explicit(&ctx.budget_hit, memory_order_acquire) != 0;
    if (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire) && (hit_budget || fail_n > 0u)) {
        uint32_t pruned = hit_budget ? pipe_manifest_prune_uncompiled_tier2(pm)
                                     : pipe_manifest_prune_uncompiled_all(pm);
        if (hit_budget) {
            atomic_store_explicit(&g_pc.pipes_done, merged_n, memory_order_relaxed);
            atomic_store_explicit(&g_pc.pipes_total, merged_n + fail_n, memory_order_relaxed);
        }
        if (pruned > 0u) {
            PC_LOG("[precompile] pruned %u uncompiled %s records (budget_hit=%d merged=%u built=%u failed=%u)\n",
                   pruned, hit_budget ? "Tier-2" : "failed", hit_budget ? 1 : 0, merged_n, ok_n, fail_n);
        }
    }
    size_t wrote = 0;
    bool save_ok = true;
    if (ok_n > 0) {
        save_ok = vk_pipeline_cache_save_checked(&wrote);
        if (!save_ok) atomic_store_explicit(&g_pc.save_failed, 1, memory_order_release);
    }
    if (save_ok) {
        vk_pipe_manifest_flush();
        if (wrote > 0) {
            uint32_t wmb_x10 = (uint32_t)((wrote * 10ull + (1ull << 19)) >> 20);
            atomic_store_explicit(&g_pc.cache_mb_x10, wmb_x10, memory_order_relaxed);
        }
    }
    atomic_store_explicit(&g_pc.eta_sec, 0u, memory_order_relaxed);
    PC_LOG("[precompile] Stage 2 pipelines: %u/%u built (%u failed), vk_pipelines=%.2f MiB (save_ok=%d) in %.2f s (batch=%u, workers=%d, peak_rss=%u MiB)\n",
           ok_n, got, fail_n, wrote / 1048576.0, save_ok ? 1 : 0, (pc_now_ns() - t0) / 1e9,
           ctx.batch_sz, spawned, atomic_load_explicit(&g_pc.peak_rss_mb, memory_order_relaxed));
    pthread_mutex_destroy(&ctx.merge_lock);
    free(recs);
    free(indices);
}

/* The pack's housekeeping, after the player has gone on: at low priority, stopped by abort_flag, goes on next time. */
static void pc_maintain(void) {
    uint32_t tags[2];  /* this configuration and the one before (another driver): the rest of the pack goes */
    int nt = precompile_state_live_tags(pc_state_path(), g_pc.env.pack_tag, tags, 2);
    pc_bg_configure_thread();
    vk_shader_pack_maintain(tags, nt, &g_pc.abort_flag);
}

static void *maintain_fn(void *arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "pc-tidy");
    pc_maintain();
    return NULL;
}

static void *precompile_coord_fn(void *arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "pc-coord");
    vk_exec_prepare_maxwell_globals();
    pc_update_rss();

    /* [prepare-id begin] */
    if ((g_pc.need_shaders || g_pc.need_synth) && !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
        atomic_store_explicit(&g_pc.stage, PRECOMPILE_STAGE_SCANNING, memory_order_release);

        ModInfo mods[MODS_MAX];
        int nmods = mods_list(mods, MODS_MAX);
        char rom_path[512];
        bool is_dir = false;
        bool have_rom = resolve_romfs_path(g_pc.root, rom_path, sizeof rom_path, &is_dir);
        int rom_fd = (have_rom && !is_dir) ? open(rom_path, O_RDONLY) : -1;
        const char *aoc_path = fs_aoc_image();
        int aoc_fd = (aoc_path && *aoc_path) ? open(aoc_path, O_RDONLY) : -1;

        RomScanList list = {0};
        char why[128];
        if (rom_fd >= 0) {
            list.scan_aoc = false;
            romfs_image_files(rom_fd, rom_target_cb, &list, why, sizeof why);
        }
        if (aoc_fd >= 0) {
            list.scan_aoc = true;
            romfs_image_files(aoc_fd, rom_target_cb, &list, why, sizeof why);
        }

        /* Sample up to 24 small Model sbfres archives on-device for zero-IP material state hints. */
        if (g_pc.need_synth && rom_fd >= 0 && list.nsample_fres > 0) {
            PsoMaterialHints mh = {0};
            for (uint32_t fi = 0; fi < list.nsample_fres && !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire); fi++) {
                uint8_t *fb = pread_alloc_range(rom_fd, list.sample_fres[fi].off, list.sample_fres[fi].size);
                if (!fb) continue;
                size_t dsz = 0;
                uint8_t *dec = yaz0_decompress(fb, (size_t)list.sample_fres[fi].size, &dsz);
                if (dec) {
                    pso_synth_scan_fres_hints(dec, dsz, &mh);
                    free(dec);
                } else {
                    pso_synth_scan_fres_hints(fb, (size_t)list.sample_fres[fi].size, &mh);
                }
                free(fb);
            }
            pthread_mutex_lock(&g_pc.synth_lock);
            g_pc.mat_hints = mh;
            pthread_mutex_unlock(&g_pc.synth_lock);
        }

        /* ---- Stage 1a: Core world + resident Bootup.pack + TitleBG shaders ---- */
        RomfsPairSet core_set;
        romfs_pair_set_init(&core_set);
        if (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
            size_t bsz = 0;
            uint8_t *bg = read_layered_override("Pack/Bootup_Graphics.pack", mods, nmods, &bsz);
            if (!bg && is_dir) {
                char p[640];
                snprintf(p, sizeof p, "%s/Pack/Bootup_Graphics.pack", rom_path);
                bg = read_host_file_alloc(p, &bsz);
            }
            if (!bg && list.has_bootup) {
                int sfd = list.bootup.from_aoc ? aoc_fd : rom_fd;
                bg = pread_alloc_range(sfd, list.bootup.off, list.bootup.size);
                bsz = bg ? (size_t)list.bootup.size : 0;
            }
            if (bg) {
                romfs_scan_blob_role(bg, bsz, 3, PSO_ROLE_UNKNOWN, &core_set);
                free(bg);
            }
        }
        /* Bootup.pack: Effect/GameResident.sesetlist (Link warp/runes/combat VFX) + Layout/Common.sblarc (HUD/UI). */
        if (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
            if (is_dir) {
                char p[640];
                snprintf(p, sizeof p, "%s/Pack/Bootup.pack", rom_path);
                int bfd = open(p, O_RDONLY);
                struct stat st;
                if (bfd >= 0 && fstat(bfd, &st) == 0) {
                    scan_bootup_main_targeted(bfd, 0, (uint64_t)st.st_size, mods, nmods, &core_set);
                    close(bfd);
                } else if (bfd >= 0) close(bfd);
            } else if (list.has_bootup_main) {
                int sfd = list.bootup_main.from_aoc ? aoc_fd : rom_fd;
                scan_bootup_main_targeted(sfd, list.bootup_main.off, list.bootup_main.size, mods, nmods, &core_set);
            }
        }
        /* TitleBG.pack: tera_resource (terrain) + embedded Effect sesetlist. */
        if (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
            if (is_dir) {
                char p[640];
                snprintf(p, sizeof p, "%s/Pack/TitleBG.pack", rom_path);
                int tfd = open(p, O_RDONLY);
                struct stat st;
                if (tfd >= 0 && fstat(tfd, &st) == 0) {
                    scan_titlebg_targeted(tfd, 0, (uint64_t)st.st_size, mods, nmods, &core_set);
                    close(tfd);
                } else if (tfd >= 0) close(tfd);
            } else if (list.has_titlebg) {
                int sfd = list.titlebg.from_aoc ? aoc_fd : rom_fd;
                scan_titlebg_targeted(sfd, list.titlebg.off, list.titlebg.size, mods, nmods, &core_set);
            }
        }

        PC_LOG("[precompile] Stage 1a scan: %u unique (VS,FS) pairs, %u blobs (bnsh=%u bahs=%u filtered=%u dedup=%u)\n",
               core_set.npairs, core_set.nblobs, core_set.n_bnsh, core_set.n_bahs,
               core_set.n_filtered, core_set.n_dedup_skips);

        atomic_store_explicit(&g_pc.shaders_total, core_set.npairs, memory_order_release);
        atomic_store_explicit(&g_pc.stage, PRECOMPILE_STAGE_CORE_SHADERS, memory_order_release);
        run_shader_stage(&core_set, "Stage 1a (Core + Bootup + TitleBG shaders)");
        romfs_pair_set_free(&core_set);

        /* ---- Stage 1b: Effect sesetlist archives (strictly AFTER Stage 1a core packs) ---- */
        if (g_pc.effects_on && list.neffects > 0 && !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
            atomic_store_explicit(&g_pc.stage, PRECOMPILE_STAGE_EFFECT_SHADERS, memory_order_release);
            const uint32_t chunk = 96u;
            for (uint32_t base_i = 0; base_i < list.neffects && !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire); base_i += chunk) {
                RomfsPairSet eff_set;
                romfs_pair_set_init(&eff_set);
                uint32_t end_i = base_i + chunk;
                if (end_i > list.neffects) end_i = list.neffects;
                for (uint32_t ei = base_i; ei < end_i && !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire); ei++) {
                    size_t esz = 0;
                    uint8_t *eb = read_layered_override(list.effects[ei].path, mods, nmods, &esz);
                    if (!eb) {
                        int sfd = list.effects[ei].from_aoc ? aoc_fd : rom_fd;
                        eb = pread_alloc_range(sfd, list.effects[ei].off, list.effects[ei].size);
                        esz = eb ? (size_t)list.effects[ei].size : 0;
                    }
                    if (eb) {
                        romfs_scan_blob_role(eb, esz, 2, PSO_ROLE_EFFECT, &eff_set);
                        free(eb);
                    }
                }
                if (eff_set.npairs > 0) {
                    atomic_fetch_add_explicit(&g_pc.shaders_total, eff_set.npairs, memory_order_release);
                    run_shader_stage(&eff_set, "Stage 1b (Effect chunk)");
                }
                romfs_pair_set_free(&eff_set);
            }
        }

        free(list.effects);
        if (rom_fd >= 0) close(rom_fd);
        if (aoc_fd >= 0) close(aoc_fd);
    }
    /* [prepare-id end] */
    if (atomic_load_explicit(&g_pc.stale, memory_order_acquire)) {
        VkPrecompileEnv now;
        vk_exec_get_precompile_env(&now);
        shader_pack_set_tag(vk_shader_pack_global(), now.pack_tag);
        PC_LOG("[precompile] a graphics setting changed: the shaders for it are prepared at the next start\n");
    }

    /* ---- Stage 2: Tier-1 + Tier-2 Lock-Free Batched PipeKey Prewarm ---- */
    if ((g_pc.need_pipes || g_pc.need_synth) && !atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire)) {
        run_pipeline_stage();
    }
    pc_clear_synth_metas();

    if (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire) && g_pc.shaders_current &&
        !g_pc.skipped_rebake_reset &&
        !atomic_load_explicit(&g_pc.low_space, memory_order_acquire) &&
        !atomic_load_explicit(&g_pc.stale, memory_order_acquire) &&
        !atomic_load_explicit(&g_pc.save_failed, memory_order_acquire)) {
        PrecompileState st = {0};
        st.pack_tag = g_pc.env.pack_tag;
        st.pack_smeta = shader_pack_count_smeta_tag(vk_shader_pack_global(), st.pack_tag);
        st.romfs_fp = g_pc.romfs_fp;
        st.driver_epoch = g_pc.env.driver_epoch;
        st.shaders_done = atomic_load_explicit(&g_pc.shaders_done, memory_order_relaxed);
        st.pipelines_done = atomic_load_explicit(&g_pc.pipes_done, memory_order_relaxed);
        mkdir("cache", 0755);
        precompile_state_save(pc_state_path(), &st);
        PipeManifest *pm_done = vk_pipe_manifest_global();
        uint32_t pm_tot = pm_done ? pipe_manifest_count(pm_done) : 0u;
        uint32_t pm_unc = pm_done ? pipe_manifest_count_uncompiled(pm_done, false) : 0u;
        if (pm_tot >= 1000u && pm_unc == 0u && vk_pipeline_cache_current_bytes() >= 4096u)
            atomic_store_explicit(&g_pc.aot_ready, 1, memory_order_release);
        PC_LOG("[precompile] COMPLETE in %.2f s: shaders=%u/%u (cached=%u), pipes=%u/%u (failed=%u), cache=%.1f MiB, peak_rss=%u MiB\n",
               (pc_now_ns() - atomic_load_explicit(&g_pc.start_ns, memory_order_relaxed)) / 1e9,
               st.shaders_done, atomic_load_explicit(&g_pc.shaders_total, memory_order_relaxed),
               atomic_load_explicit(&g_pc.shaders_cached, memory_order_relaxed),
               st.pipelines_done, atomic_load_explicit(&g_pc.pipes_total, memory_order_relaxed),
               atomic_load_explicit(&g_pc.pipes_failed, memory_order_relaxed),
               atomic_load_explicit(&g_pc.cache_mb_x10, memory_order_relaxed) / 10.0,
               atomic_load_explicit(&g_pc.peak_rss_mb, memory_order_relaxed));
    }

    atomic_store_explicit(&g_pc.stage, PRECOMPILE_STAGE_DONE, memory_order_release);
    atomic_store_explicit(&g_pc.done_flag, 1, memory_order_release);
    if (!atomic_load_explicit(&g_pc.abort_flag, memory_order_acquire) && !atomic_load_explicit(&g_pc.stale, memory_order_acquire))
        pc_maintain();
    return NULL;
}

/* Nothing to prepare, but files of the older cache to move: the same thread slot, already done for the launcher. */
static void pc_start_maintenance_locked(const VkPrecompileEnv *env) {
    if (!vk_shader_pack_global()) return;
    g_pc.env = *env;
    atomic_store_explicit(&g_pc.abort_flag, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.done_flag, 1, memory_order_release);
    g_pc.coord_running = pthread_create(&g_pc.coord_th, NULL, maintain_fn, NULL) == 0;
}

static bool vk_precompile_begin_impl(const char *root, bool manual) {
    uint64_t t0 = pc_now_ns();
    pthread_mutex_lock(&g_pc.lock);
    if (g_pc.coord_running) {
        if (atomic_load_explicit(&g_pc.done_flag, memory_order_acquire)) {
            atomic_store_explicit(&g_pc.abort_flag, 1, memory_order_release);  /* (its housekeeping) */
            pthread_join(g_pc.coord_th, NULL);
            g_pc.coord_running = false;
        } else {
            if (manual) atomic_store_explicit(&g_pc.bg_mode, 0, memory_order_release);
            pthread_mutex_unlock(&g_pc.lock);
            return true;
        }
    }

    VkPrecompileEnv env = {0};
    vk_exec_get_precompile_env(&env);
    bool effects_on = pc_effects_enabled();
    bool force = pc_force_enabled();
    uint64_t romfs_fp = compute_romfs_fingerprint(root, &env, effects_on);

    PipeManifest *pm = vk_pipe_manifest_global();
    uint32_t total_pipes = pm ? pipe_manifest_count(pm) : 0;
    uint32_t uncompiled_pipes = pm ? pipe_manifest_count_uncompiled(pm, env.pcache_empty || force) : 0;

    int spv_n = 0, fp16_n = 0, smeta_n = 0;
    vk_shader_pack_counts(&spv_n, &fp16_n, &smeta_n);
    ShaderPack *pk = vk_shader_pack_global();
    shader_pack_set_tag(pk, env.pack_tag);

    PrecompileState states[PRECOMPILE_STATE_MAX], saved = {0};
    int nstates = precompile_state_load_all(pc_state_path(), states, PRECOMPILE_STATE_MAX), at = 0;
    while (at < nstates && states[at].romfs_fp != romfs_fp) at++;
    bool have_state = at < nstates;
    if (have_state) saved = states[at];
    uint32_t tagged = shader_pack_count_smeta_tag(pk, env.pack_tag);
    bool pack_populated = spv_n > 0 && tagged > 0 && tagged >= saved.pack_smeta;
    bool shaders_up_to_date = have_state && pack_populated;
    if (shaders_up_to_date && at > 0) precompile_state_save(pc_state_path(), &saved);

    bool need_shaders = force || !shaders_up_to_date;
    uint64_t avail = shader_pack_free_bytes(pk);
    if (need_shaders && !force && avail < pc_space_floor() + (256ull << 20)) {
        PC_LOG("[precompile] only %llu MiB of storage free: the shaders come while playing\n", (unsigned long long)(avail >> 20));
        need_shaders = false;
    }

    bool have_pcache = (g_vk.pcache != VK_NULL_HANDLE);
    bool synth_on = pc_synth_enabled() && have_pcache;
    bool need_synth = synth_on && (manual || force || !have_state || total_pipes == 0u ||
                                   uncompiled_pipes > 0u ||
                                   (env.pcache_empty && total_pipes < 1000u));
    bool need_pipes = have_pcache && ((uncompiled_pipes > 0u) || need_synth);
    bool reset_pcache = have_pcache && !env.pcache_empty && (manual || force || !have_state);

    uint8_t reason = PRECOMPILE_REASON_NONE;
    if (manual) reason = PRECOMPILE_REASON_MANUAL;
    else if (!have_state) reason = (nstates > 0 && !env.pcache_empty && spv_n > 0 && tagged > 0)
                                 ? PRECOMPILE_REASON_PROFILE_CHANGED : PRECOMPILE_REASON_FIRST_TIME;
    else if (saved.driver_epoch != env.driver_epoch) {
        reason = env.pcache_empty ? PRECOMPILE_REASON_DRIVER_CHANGED : PRECOMPILE_REASON_PROFILE_CHANGED;
    } else if (env.pcache_empty || total_pipes == 0u) {
        reason = PRECOMPILE_REASON_FIRST_TIME;
    }

    if (!manual && !force && !need_synth && have_state &&
        precompile_state_matches(&saved, romfs_fp, env.driver_epoch, env.pcache_empty, uncompiled_pipes) &&
        pack_populated) {
        double ms = (pc_now_ns() - t0) / 1e6;
        bool is_ready = (total_pipes >= 1000u && uncompiled_pipes == 0u && !env.pcache_empty);
        atomic_store_explicit(&g_pc.aot_ready, is_ready ? 1 : 0, memory_order_release);
        PC_LOG("[precompile] fast-skip in %.2f ms (fp=%016llx epoch=%08x spv=%d smeta=%d pipes=%u uncompiled_pipes=0)\n",
               ms, (unsigned long long)romfs_fp, env.driver_epoch, spv_n, smeta_n, total_pipes);
        pc_start_maintenance_locked(&env);
        pthread_mutex_unlock(&g_pc.lock);
        return false;
    }
    if (!manual && !need_shaders && !need_pipes) {
        if (shaders_up_to_date) {
            saved.driver_epoch = env.driver_epoch;
            precompile_state_save(pc_state_path(), &saved);
        }
        bool is_ready = (shaders_up_to_date && total_pipes >= 1000u && uncompiled_pipes == 0u && !env.pcache_empty);
        atomic_store_explicit(&g_pc.aot_ready, is_ready ? 1 : 0, memory_order_release);
        double ms = (pc_now_ns() - t0) / 1e6;
        PC_LOG("[precompile] fast-skip in %.2f ms (shaders %s, 0 pending pipes)\n", ms, shaders_up_to_date ? "current" : "not prepared");
        pc_start_maintenance_locked(&env);
        pthread_mutex_unlock(&g_pc.lock);
        return false;
    }

    pc_clear_synth_metas();
    snprintf(g_pc.root, sizeof g_pc.root, "%s", root ? root : "extracted");
    g_pc.env = env;
    g_pc.romfs_fp = romfs_fp;
    g_pc.effects_on = effects_on;
    g_pc.force_run = force || (manual && env.pcache_empty);
    g_pc.manual_run = manual;
    g_pc.need_shaders = need_shaders;
    g_pc.need_synth = need_synth;
    g_pc.need_pipes = need_pipes;
    g_pc.reset_pcache_for_rebake = reset_pcache;
    g_pc.skipped_rebake_reset = false;
    g_pc.shaders_current = need_shaders || shaders_up_to_date;
    atomic_store_explicit(&g_pc.aot_ready, 0, memory_order_release);
    char drv_lbl[96], prof_lbl[48];
    vk_driver_banner_str(drv_lbl, sizeof drv_lbl);
    pc_format_profile_label(&env, prof_lbl, sizeof prof_lbl);
    pthread_mutex_lock(&g_pc.meta_lock);
    g_pc.reason = reason;
    snprintf(g_pc.driver_label, sizeof g_pc.driver_label, "%s", drv_lbl);
    snprintf(g_pc.profile_label, sizeof g_pc.profile_label, "%s", prof_lbl);
    pthread_mutex_unlock(&g_pc.meta_lock);

    atomic_store_explicit(&g_pc.low_space, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.stale, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.save_failed, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.start_ns, t0, memory_order_release);

    size_t cur_bytes = vk_pipeline_cache_current_bytes();
    uint32_t mb_x10 = (uint32_t)((cur_bytes * 10ull + (1ull << 19)) >> 20);

    atomic_store_explicit(&g_pc.stage, PRECOMPILE_STAGE_SCANNING, memory_order_release);
    atomic_store_explicit(&g_pc.shaders_done, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.shaders_total, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.shaders_cached, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.pipes_done, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.pipes_total, uncompiled_pipes, memory_order_relaxed);
    atomic_store_explicit(&g_pc.pipes_cached, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.pipes_failed, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.cache_mb_x10, mb_x10, memory_order_relaxed);
    atomic_store_explicit(&g_pc.eta_sec, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.peak_rss_mb, pc_read_rss_mb(), memory_order_relaxed);
    atomic_store_explicit(&g_pc.bg_mode, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.abort_flag, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pc.done_flag, 0, memory_order_release);

    if (pthread_create(&g_pc.coord_th, NULL, precompile_coord_fn, NULL) != 0) {
        atomic_store_explicit(&g_pc.stage, PRECOMPILE_STAGE_IDLE, memory_order_release);
        atomic_store_explicit(&g_pc.done_flag, 1, memory_order_release);
        pthread_mutex_unlock(&g_pc.lock);
        return false;
    }
    g_pc.coord_running = true;
    pthread_mutex_unlock(&g_pc.lock);
    PC_LOG("[precompile] started (manual=%d need_shaders=%d need_synth=%d need_pipes=%u force=%d effects=%d reason=%u fp=%016llx epoch=%08x driver='%s' profile='%s')\n",
           manual ? 1 : 0, need_shaders ? 1 : 0, need_synth ? 1 : 0, uncompiled_pipes, force ? 1 : 0,
           effects_on ? 1 : 0, reason, (unsigned long long)romfs_fp, env.driver_epoch,
           drv_lbl, prof_lbl);
    return true;
}

bool vk_precompile_begin(const char *root) {
    return vk_precompile_begin_impl(root, false);
}

bool vk_precompile_begin_manual(const char *root) {
    return vk_precompile_begin_impl(root, true);
}

void vk_precompile_get_status(const char *root, PrecompileStatus *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    VkPrecompileEnv env = {0};
    vk_exec_get_precompile_env(&env);
    vk_driver_banner_str(out->driver_label, sizeof out->driver_label);
    pc_format_profile_label(&env, out->profile_label, sizeof out->profile_label);

    PipeManifest *pm = vk_pipe_manifest_global();
    uint32_t total_pipes = pm ? pipe_manifest_count(pm) : 0;
    uint32_t uncompiled = pm ? pipe_manifest_count_uncompiled(pm, env.pcache_empty) : 0;
    int spv_n = 0, fp16_n = 0, smeta_n = 0;
    vk_shader_pack_counts(&spv_n, &fp16_n, &smeta_n);
    size_t cbytes = vk_pipeline_cache_current_bytes();
    out->psos_cached = total_pipes > uncompiled ? (total_pipes - uncompiled) : 0u;
    out->shaders_cached = spv_n > 0 ? (uint32_t)spv_n : 0u;
    out->cache_mb_x10 = (uint32_t)((cbytes * 10ull + (1ull << 19)) >> 20);

    bool effects_on = pc_effects_enabled();
    uint64_t romfs_fp = compute_romfs_fingerprint(root, &env, effects_on);
    PrecompileState states[PRECOMPILE_STATE_MAX], saved = {0};
    int nstates = precompile_state_load_all(pc_state_path(), states, PRECOMPILE_STATE_MAX), at = 0;
    while (at < nstates && states[at].romfs_fp != romfs_fp) at++;
    bool have_state = at < nstates;
    if (have_state) saved = states[at];

    ShaderPack *pk = vk_shader_pack_global();
    uint32_t tagged = shader_pack_count_smeta_tag(pk, env.pack_tag);
    bool pack_ok = spv_n > 0 && tagged > 0 && tagged >= saved.pack_smeta;
    bool state_ok = have_state && pack_ok &&
                    precompile_state_matches(&saved, romfs_fp, env.driver_epoch, env.pcache_empty, uncompiled);

    bool active = !atomic_load_explicit(&g_pc.done_flag, memory_order_acquire) &&
                  atomic_load_explicit(&g_pc.stage, memory_order_acquire) != PRECOMPILE_STAGE_IDLE;
    if (state_ok && (total_pipes > 0u || !pc_synth_enabled())) {
        out->ready = true;
        out->update_needed = false;
        out->reason = PRECOMPILE_REASON_NONE;
    } else {
        out->ready = false;
        out->update_needed = true;
        if (!have_state) out->reason = PRECOMPILE_REASON_FIRST_TIME;
        else if (saved.driver_epoch != env.driver_epoch)
            out->reason = env.pcache_empty ? PRECOMPILE_REASON_DRIVER_CHANGED : PRECOMPILE_REASON_PROFILE_CHANGED;
        else out->reason = PRECOMPILE_REASON_FIRST_TIME;
    }
    atomic_store_explicit(&g_pc.aot_ready,
                          (!active && out->ready && out->psos_cached >= 1000u && !env.pcache_empty) ? 1 : 0,
                          memory_order_release);
}

void vk_precompile_refresh_ready(const char *root) {
    if (!g_vk.dev || !vk_pipe_manifest_global()) return;
    PrecompileStatus st;
    vk_precompile_get_status(root, &st);
}

bool vk_precompile_is_ready(void) {
    return atomic_load_explicit(&g_pc.aot_ready, memory_order_acquire) != 0;
}

void vk_precompile_clear_ready(void) {
    atomic_store_explicit(&g_pc.aot_ready, 0, memory_order_release);
}

void vk_precompile_get_progress(PrecompileProgress *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->stage = (PrecompileStage)atomic_load_explicit(&g_pc.stage, memory_order_acquire);
    out->shaders_done = atomic_load_explicit(&g_pc.shaders_done, memory_order_relaxed);
    out->shaders_total = atomic_load_explicit(&g_pc.shaders_total, memory_order_relaxed);
    out->shaders_cached = atomic_load_explicit(&g_pc.shaders_cached, memory_order_relaxed);
    out->pipes_done = atomic_load_explicit(&g_pc.pipes_done, memory_order_relaxed);
    out->pipes_total = atomic_load_explicit(&g_pc.pipes_total, memory_order_relaxed);
    out->pipes_cached = atomic_load_explicit(&g_pc.pipes_cached, memory_order_relaxed);
    out->pipes_failed = atomic_load_explicit(&g_pc.pipes_failed, memory_order_relaxed);
    out->cache_mb_x10 = atomic_load_explicit(&g_pc.cache_mb_x10, memory_order_relaxed);
    out->eta_sec = atomic_load_explicit(&g_pc.eta_sec, memory_order_relaxed);
    out->peak_rss_mb = atomic_load_explicit(&g_pc.peak_rss_mb, memory_order_relaxed);
    out->background = atomic_load_explicit(&g_pc.bg_mode, memory_order_acquire) != 0;
    out->done = atomic_load_explicit(&g_pc.done_flag, memory_order_acquire) != 0;
    out->active = !out->done && out->stage != PRECOMPILE_STAGE_IDLE;
    uint64_t sns = atomic_load_explicit(&g_pc.start_ns, memory_order_acquire);
    if (sns) out->elapsed_ms = (uint32_t)((pc_now_ns() - sns) / 1000000ull);
    pthread_mutex_lock(&g_pc.meta_lock);
    out->reason = g_pc.reason;
    snprintf(out->driver_label, sizeof out->driver_label, "%s", g_pc.driver_label);
    snprintf(out->profile_label, sizeof out->profile_label, "%s", g_pc.profile_label);
    pthread_mutex_unlock(&g_pc.meta_lock);
}

void vk_precompile_detach_to_background(void) {
    if (atomic_exchange_explicit(&g_pc.bg_mode, 1, memory_order_acq_rel) == 0) {
        /* Drain all foreground private-cache merges before returning to gameplay so
         * vkMergePipelineCaches() never races live vkCreateGraphicsPipelines() on g_vk.pcache. */
        pthread_mutex_lock(&g_pc.fg_lock);
        while (g_pc.fg_merge_workers > 0)
            pthread_cond_wait(&g_pc.fg_cond, &g_pc.fg_lock);
        pthread_mutex_unlock(&g_pc.fg_lock);

        uint64_t sns = atomic_load_explicit(&g_pc.start_ns, memory_order_acquire);
        PC_LOG("[precompile] detached to background (shaders=%u/%u pipes=%u/%u elapsed=%u ms)\n",
               atomic_load_explicit(&g_pc.shaders_done, memory_order_relaxed),
               atomic_load_explicit(&g_pc.shaders_total, memory_order_relaxed),
               atomic_load_explicit(&g_pc.pipes_done, memory_order_relaxed),
               atomic_load_explicit(&g_pc.pipes_total, memory_order_relaxed),
               sns ? (uint32_t)((pc_now_ns() - sns) / 1000000ull) : 0u);
        vk_shader_pack_flush();
        vk_pipe_manifest_flush();
    }
}

void vk_precompile_stop_and_drain(void) {
    pthread_mutex_lock(&g_pc.lock);
    if (g_pc.coord_running) {
        atomic_store_explicit(&g_pc.abort_flag, 1, memory_order_release);
        pthread_join(g_pc.coord_th, NULL);
        g_pc.coord_running = false;
        pthread_mutex_unlock(&g_pc.lock);
        vk_shader_pack_flush();
        vk_pipe_manifest_flush();
        return;
    }
    pthread_mutex_unlock(&g_pc.lock);
}

void vk_precompile_run_headless(const char *root) {
    if (!vk_precompile_enabled(true)) return;
    if (!vk_precompile_begin(root)) return;
    const char *skip_e = getenv("LARECOMP_PRECOMPILE_SKIP_MS");
    uint32_t skip_ms = (skip_e && *skip_e) ? (uint32_t)strtoul(skip_e, NULL, 10) : 0u;
    for (;;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) {
                vk_precompile_stop_and_drain();
                exit(0);
            }
        }
        PrecompileProgress pr;
        vk_precompile_get_progress(&pr);
        if (pr.done) break;
        if (skip_ms && pr.elapsed_ms >= skip_ms) {
            vk_precompile_detach_to_background();
            break;
        }
        SDL_Delay(16);
    }
}

#else

bool vk_precompile_enabled(bool headless) { (void)headless; return false; }
bool vk_precompile_begin(const char *root) { (void)root; return false; }
bool vk_precompile_begin_manual(const char *root) { (void)root; return false; }
void vk_precompile_get_status(const char *root, PrecompileStatus *out) { (void)root; if (out) memset(out, 0, sizeof *out); }
void vk_precompile_get_progress(PrecompileProgress *out) { if (out) memset(out, 0, sizeof *out); }
void vk_precompile_detach_to_background(void) {}
void vk_precompile_stop_and_drain(void) {}
void vk_precompile_run_headless(const char *root) { (void)root; }
bool vk_precompile_is_ready(void) { return false; }
void vk_precompile_clear_ready(void) {}
void vk_precompile_refresh_ready(const char *root) { (void)root; }

#endif
