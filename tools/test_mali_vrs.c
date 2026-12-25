#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "nvn/vulkan/mali_vrs.h"

int main(void) {
    const char *why = NULL;

    // 1. Default OFF unless explicitly enabled or calibrated list provided.
    assert(vk_mali_vrs_parse_mode(NULL) == MALI_VRS_OFF);
    assert(vk_mali_vrs_parse_mode("") == MALI_VRS_OFF);
    assert(vk_mali_vrs_parse_mode("0") == MALI_VRS_OFF);
    assert(vk_mali_vrs_parse_mode("1") == MALI_VRS_WHITELIST);
    assert(vk_mali_vrs_parse_mode("discover") == MALI_VRS_DISCOVER);
    assert(vk_mali_vrs_parse_mode("list:0x1234,abcd@1x2") == MALI_VRS_LIST);

    // 2. Capability gating (B1 off, discover log-only, unsupported ext/feature/rate rejected, list/1 enabled cleanly).
    assert(!vk_mali_vrs_can_enable(MALI_VRS_OFF, true, true, 2, 2, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_DISCOVER, true, true, 2, 2, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, false, true, 2, 2, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, false, 2, 2, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, true, 1, 1, &why));
    assert(!vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, true, 0, 2, &why));
    assert(vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, true, 2, 1, &why));
    assert(vk_mali_vrs_can_enable(MALI_VRS_WHITELIST, true, true, 2, 2, &why));
    assert(vk_mali_vrs_can_enable(MALI_VRS_LIST, true, true, 1, 2, &why));

    // 3. Eligibility gate strictly rejects depth/stencil writers, discard, local-read, presented UI, G-buffer (>2 RT), MSAA, no tex.
    MaliVrsDrawInfo base = {.writes_depth = false, .stencil_write = false, .uses_discard = false,
                            .has_local_read = false, .presented = false, .ncolor = 1, .samples = 1, .has_ntex = true};
    assert(vk_mali_vrs_eligible(&base));
    MaliVrsDrawInfo d;
    d = base; d.writes_depth = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.stencil_write = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.uses_discard = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.has_local_read = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.presented = true; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.ncolor = 0; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.ncolor = 3; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.samples = 4; assert(!vk_mali_vrs_eligible(&d));
    d = base; d.has_ntex = false; assert(!vk_mali_vrs_eligible(&d));

    // 4. List parsing and clamping against hardware maxFragmentSize.
    MaliVrsEntry ents[8];
    uint32_t n = vk_mali_vrs_parse_list("list:0x1122334455667788,deadbeefcafe@1x2,0@2x2", 2, 2, ents, 8);
    assert(n == 2);
    assert(ents[0].fs_hash == 0x1122334455667788ull && ents[0].rate_w == 2 && ents[0].rate_h == 2);
    assert(ents[1].fs_hash == 0xdeadbeefcafeull && ents[1].rate_w == 1 && ents[1].rate_h == 2);

    uint8_t rw = 0, rh = 0;
    assert(vk_mali_vrs_lookup(0x1122334455667788ull, MALI_VRS_LIST, ents, n, 2, 2, &rw, &rh) && rw == 2 && rh == 2);
    assert(vk_mali_vrs_lookup(0x1122334455667788ull, MALI_VRS_LIST, ents, n, 1, 2, &rw, &rh) && rw == 1 && rh == 2);
    assert(!vk_mali_vrs_lookup(0x1122334455667788ull, MALI_VRS_LIST, ents, n, 1, 1, &rw, &rh) && rw == 1 && rh == 1);
    assert(!vk_mali_vrs_lookup(0x9999ull, MALI_VRS_LIST, ents, n, 2, 2, &rw, &rh));

    // 5. Verified built-in Mali-G925 whitelist lookup, rate clamping, and exclusion of rejected terrain/edge shaders.
    assert(vk_mali_vrs_whitelist_count() == 20u);
    assert(vk_mali_vrs_lookup(0x966dae9aeabc743aull, MALI_VRS_WHITELIST, NULL, 0, 2, 2, &rw, &rh) && rw == 1 && rh == 2);
    assert(!vk_mali_vrs_lookup(0x966dae9aeabc743aull, MALI_VRS_WHITELIST, NULL, 0, 2, 1, &rw, &rh) && rw == 1 && rh == 1);
    assert(vk_mali_vrs_lookup(0x0f2db3c5362debb1ull, MALI_VRS_WHITELIST, NULL, 0, 2, 2, &rw, &rh) && rw == 2 && rh == 2);
    assert(vk_mali_vrs_lookup(0x0f2db3c5362debb1ull, MALI_VRS_WHITELIST, NULL, 0, 2, 1, &rw, &rh) && rw == 2 && rh == 1);
    assert(!vk_mali_vrs_lookup(0xf607b5ab4c2f0720ull, MALI_VRS_WHITELIST, NULL, 0, 2, 2, &rw, &rh));
    assert(!vk_mali_vrs_lookup(0x12830618e610fcbbull, MALI_VRS_WHITELIST, NULL, 0, 2, 2, &rw, &rh));
    assert(!vk_mali_vrs_lookup(0x3bced7d30eab6c0full, MALI_VRS_WHITELIST, NULL, 0, 2, 2, &rw, &rh));

    printf("PASS: test_mali_vrs (gating, 2x1 cap, eligibility filter, list parsing, 20-shader whitelist, clamping)\n");
    return 0;
}
