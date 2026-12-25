#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "nvn/vulkan/mali_vrs.h"

int main(void) {
    const char *why = NULL;

    // 1. Default parsing & env override precedence.
    assert(vk_mali_vrs_parse_mode(NULL) == MALI_VRS_OFF);
    assert(vk_mali_vrs_parse_mode("") == MALI_VRS_OFF);
    assert(vk_mali_vrs_parse_mode("0") == MALI_VRS_OFF);
    assert(vk_mali_vrs_parse_mode("1") == MALI_VRS_WHITELIST);
    assert(vk_mali_vrs_parse_mode("discover") == MALI_VRS_DISCOVER);
    assert(vk_mali_vrs_parse_mode("list:0x1234,abcd@1x2") == MALI_VRS_LIST);
    assert(vk_mali_vrs_resolve_mode(NULL, false) == MALI_VRS_OFF);
    assert(vk_mali_vrs_resolve_mode(NULL, true) == MALI_VRS_WHITELIST);
    assert(vk_mali_vrs_resolve_mode("0", true) == MALI_VRS_OFF);
    assert(vk_mali_vrs_resolve_mode("1", false) == MALI_VRS_WHITELIST);

    // 2. Capability gating (off, discover log-only, unsupported ext/feature/rate rejected, static pipeline enabled cleanly).
    assert(!vk_mali_vrs_can_enable(MALI_VRS_OFF, true, true, 2, 2, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_DISCOVER, true, true, 2, 2, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, false, true, 2, 2, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, false, 2, 2, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, true, 1, 1, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, true, 0, 2, &why));
    assert(vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, true, 2, 1, &why));
    assert(vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, true, 4, 4, &why));
    assert(vk_mali_vrs_can_enable(MALI_VRS_LIST, true, true, 1, 2, &why));

    // 3. Eligibility gate strictly rejects depth/stencil writers, discard (foliage), local-read (ROAA),
    //    presented UI/HUD, G-buffer (>2 RT), MSAA, no tex, and small (< 640x360) render targets.
    MaliVrsDrawInfo base = {.writes_depth = false, .stencil_write = false, .uses_discard = false,
                            .has_local_read = false, .presented = false, .ncolor = 1, .samples = 1,
                            .has_ntex = true, .pass_w = 1920, .pass_h = 1200};
    assert(vk_mali_vrs_eligible(&base));
    MaliVrsDrawInfo d;
    d = base; d.pass_w = 960; d.pass_h = 600; assert(vk_mali_vrs_eligible(&d));
    d = base; d.pass_w = 768; d.pass_h = 480; assert(vk_mali_vrs_eligible(&d));
    d = base; d.pass_w = 640; d.pass_h = 360; assert(vk_mali_vrs_eligible(&d));
    d = base; d.pass_w = 400; d.pass_h = 225; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.pass_w = 218; d.pass_h = 135; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.pass_w = 109; d.pass_h = 68;  assert(!vk_mali_vrs_eligible(&d));
    d = base; d.pass_w = 64;  d.pass_h = 64;  assert(!vk_mali_vrs_eligible(&d));
    d = base; d.writes_depth = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.stencil_write = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.uses_discard = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.has_local_read = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.presented = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.ncolor = 0; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.ncolor = 3; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.samples = 4; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.has_ntex = false; assert(!vk_mali_vrs_eligible(&d));

    // 4. 2-bit PipeKey static rate encode/decode round-trip (0=1x1, 1=1x2, 2=2x2, 3=2x1).
    uint32_t dw = 0, dh = 0;
    assert(vk_mali_vrs_encode_rate(1, 1) == MALI_VRS_RATE_1X1);
    assert(vk_mali_vrs_encode_rate(1, 2) == MALI_VRS_RATE_1X2);
    assert(vk_mali_vrs_encode_rate(2, 2) == MALI_VRS_RATE_2X2);
    assert(vk_mali_vrs_encode_rate(2, 1) == MALI_VRS_RATE_2X1);
    vk_mali_vrs_decode_rate(MALI_VRS_RATE_1X1, &dw, &dh); assert(dw == 1 && dh == 1);
    vk_mali_vrs_decode_rate(MALI_VRS_RATE_1X2, &dw, &dh); assert(dw == 1 && dh == 2);
    vk_mali_vrs_decode_rate(MALI_VRS_RATE_2X2, &dw, &dh); assert(dw == 2 && dh == 2);
    vk_mali_vrs_decode_rate(MALI_VRS_RATE_2X1, &dw, &dh); assert(dw == 2 && dh == 1);

    // 5. List parsing, bloom pre-filter, and hardware maxFragmentSize clamping.
    MaliVrsEntry ents[8];
    uint32_t n = vk_mali_vrs_parse_list("list:0x1122334455667788,deadbeefcafe@1x2,0@2x2", 2, 2, ents, 8);
    assert(n == 2);
    assert(ents[0].fs_hash == 0x1122334455667788ull && ents[0].rate_w == 2 && ents[0].rate_h == 2);
    assert(ents[1].fs_hash == 0xdeadbeefcafeull && ents[1].rate_w == 1 && ents[1].rate_h == 2);
    uint64_t lb = vk_mali_vrs_build_bloom(MALI_VRS_LIST, ents, n);
    assert((lb & vk_mali_vrs_hash_bit(0x1122334455667788ull)) != 0);
    assert((lb & vk_mali_vrs_hash_bit(0xdeadbeefcafeull)) != 0);

    uint8_t rw = 0, rh = 0;
    assert(vk_mali_vrs_lookup(0x1122334455667788ull, MALI_VRS_LIST, ents, n, 2, 2, &rw, &rh) && rw == 2 && rh == 2);
    assert(vk_mali_vrs_lookup(0x1122334455667788ull, MALI_VRS_LIST, ents, n, 1, 2, &rw, &rh) && rw == 1 && rh == 2);
    assert(!vk_mali_vrs_lookup(0x1122334455667788ull, MALI_VRS_LIST, ents, n, 1, 1, &rw, &rh) && rw == 1 && rh == 1);
    assert(!vk_mali_vrs_lookup(0x9999ull, MALI_VRS_LIST, ents, n, 2, 2, &rw, &rh));

    // 6. Curated 11-shader high-area Mali-G925 whitelist, bloom coverage, and exclusion of tiny/rejected shaders.
    assert(vk_mali_vrs_whitelist_count() == 11u);
    uint64_t wb = vk_mali_vrs_build_bloom(MALI_VRS_WHITELIST, NULL, 0);
    for (size_t i = 0; i < vk_mali_vrs_whitelist_count(); i++) {
        assert((wb & vk_mali_vrs_hash_bit(k_mali_vrs_whitelist[i].fs_hash)) != 0);
    }
    assert(vk_mali_vrs_lookup(0x966dae9aeabc743aull, MALI_VRS_WHITELIST, NULL, 0, 4, 4, &rw, &rh) && rw == 1 && rh == 2);
    assert(!vk_mali_vrs_lookup(0x966dae9aeabc743aull, MALI_VRS_WHITELIST, NULL, 0, 2, 1, &rw, &rh) && rw == 1 && rh == 1);
    assert(vk_mali_vrs_lookup(0x1517a78e1a777807ull, MALI_VRS_WHITELIST, NULL, 0, 4, 4, &rw, &rh) && rw == 2 && rh == 2);
    assert(vk_mali_vrs_lookup(0x134b2ad2880b2dc0ull, MALI_VRS_WHITELIST, NULL, 0, 4, 4, &rw, &rh) && rw == 2 && rh == 2);
    // Tiny 109x68 shader 0x0f2db3c5362debb1 removed from curated high-area whitelist to avoid frontend overhead.
    assert(!vk_mali_vrs_lookup(0x0f2db3c5362debb1ull, MALI_VRS_WHITELIST, NULL, 0, 4, 4, &rw, &rh));
    // Rejected opaque/foliage/silhouette shaders strictly excluded.
    assert(!vk_mali_vrs_lookup(0xf607b5ab4c2f0720ull, MALI_VRS_WHITELIST, NULL, 0, 4, 4, &rw, &rh));
    assert(!vk_mali_vrs_lookup(0x12830618e610fcbbull, MALI_VRS_WHITELIST, NULL, 0, 4, 4, &rw, &rh));
    assert(!vk_mali_vrs_lookup(0x3bced7d30eab6c0full, MALI_VRS_WHITELIST, NULL, 0, 4, 4, &rw, &rh));

    printf("PASS: test_mali_vrs (static pipeline VRS, >=640x360 area gate, 2-bit rate, bloom, 11-shader whitelist)\n");
    return 0;
}
