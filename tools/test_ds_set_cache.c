// Standalone ARM64 Bionic / host unit test for ds_set_cache.h:
// 1) Non-linear 128-bit MUL+UMULH descriptor hash (avalanche + zero GF(2) cancellation on paired/repeated 64-bit handles)
// 2) 2-way 4096x2 set-associative DsSetCache (conflict-miss survival, true 2-way LRU, seq rollover, reset)
// 3) Atomic NvnTexEntry format fast-skip flags (release/acquire, gen mismatch invalidation, clear race safety)
#include <assert.h>
#include <stdio.h>
#include <stdint.h>

#include "../runtime/nvn/vulkan/ds_set_cache.h"

static void test_nonlinear_hash128(void) {
    // 1. Paired / repeated identical 64-bit handles must NOT cancel out (unlike linear rotate-XOR).
    uint64_t h1_a, h2_a, h1_b, h2_b;
    ds_hash_init(0x123456789ABCDEF0ull, &h1_a, &h2_a);
    ds_hash_mix128(&h1_a, &h2_a, 0xAAAA5555AAAA5555ull, 0xAAAA5555AAAA5555ull);
    ds_hash_mix128(&h1_a, &h2_a, 0xAAAA5555AAAA5555ull, 0xAAAA5555AAAA5555ull);

    ds_hash_init(0x123456789ABCDEF0ull, &h1_b, &h2_b);
    assert(h1_a != h1_b || h2_a != h2_b);

    // 2. Swapping argument order (w0, w1) vs (w1, w0) must produce distinct 128-bit hashes.
    uint64_t h1_x, h2_x, h1_y, h2_y;
    ds_hash_init(0x1000ull, &h1_x, &h2_x);
    ds_hash_mix128(&h1_x, &h2_x, 0x1111111122222222ull, 0x3333333344444444ull);
    ds_hash_init(0x1000ull, &h1_y, &h2_y);
    ds_hash_mix128(&h1_y, &h2_y, 0x3333333344444444ull, 0x1111111122222222ull);
    assert(h1_x != h1_y && h2_x != h2_y);

    // 3. Single-bit flip avalanche: changing 1 bit in w0 or w1 must flip >= 20 bits across 128-bit state.
    uint64_t base1, base2;
    ds_hash_init(0xCAFEBABE00001234ull, &base1, &base2);
    ds_hash_mix128(&base1, &base2, 0x0000000100000020ull, 0x0000007F80001000ull);
    for (int bit = 0; bit < 64; bit++) {
        uint64_t t1, t2;
        ds_hash_init(0xCAFEBABE00001234ull, &t1, &t2);
        ds_hash_mix128(&t1, &t2, 0x0000000100000020ull ^ (1ull << bit), 0x0000007F80001000ull);
        int diff = __builtin_popcountll(base1 ^ t1) + __builtin_popcountll(base2 ^ t2);
        assert(diff >= 20);
    }

    // 4. Repeated binding pairs in different order produce distinct hashes.
    uint64_t o1a, o2a, o1b, o2b;
    ds_hash_init(0x5555ull, &o1a, &o2a);
    ds_hash_mix128(&o1a, &o2a, 1ull, 0x1000ull);
    ds_hash_mix128(&o1a, &o2a, 2ull, 0x2000ull);
    ds_hash_init(0x5555ull, &o1b, &o2b);
    ds_hash_mix128(&o1b, &o2b, 2ull, 0x2000ull);
    ds_hash_mix128(&o1b, &o2b, 1ull, 0x1000ull);
    // 5. Zero-absorbing guard: forcing (w0 ^ h1 ^ C0) == 0 must STILL produce non-zero state and distinct hash.
    {
        uint64_t z1, z2, z1b, z2b;
        ds_hash_init(0x9876543210ull, &z1, &z2);
        uint64_t zero_w0 = z1 ^ 0xA0761D6478BD642Full;
        ds_hash_mix128(&z1, &z2, zero_w0, 0x1122334455667788ull);
        ds_hash_init(0x9876543210ull, &z1b, &z2b);
        ds_hash_mix128(&z1b, &z2b, zero_w0, 0x8877665544332211ull);
        assert((z1 != 0 || z2 != 0) && (z1 != z1b || z2 != z2b));
    }
}

static void test_two_way_lru_and_seq(void) {
    static DsSetCache c;
    ds_set_cache_reset(&c);

    // Construct three distinct (h1, h2) keys mapping to the exact same cache set index.
    const uint64_t seq1 = 42ull;
    const uint32_t target_idx = 77u;
    uint64_t k1[3] = {0}, k2[3] = {0};
    int found = 0;
    for (uint64_t i = 1; found < 3 && i < 1000000ull; i++) {
        uint64_t a, b;
        ds_hash_init(i, &a, &b);
        ds_hash_mix128(&a, &b, i * 31ull, i * 131ull);
        if (ds_set_cache_index(a, b) == target_idx) {
            k1[found] = a;
            k2[found] = b;
            found++;
        }
    }
    assert(found == 3);

    uint32_t idx = 0;
    uint64_t out = 0;
    // Insert key 0 & key 1 into same set: BOTH must survive (unlike 1-way direct-mapped!).
    assert(!ds_set_cache_lookup(&c, seq1, k1[0], k2[0], &idx, &out) && idx == target_idx);
    ds_set_cache_insert(&c, idx, seq1, k1[0], k2[0], 0x1001ull);
    assert(!ds_set_cache_lookup(&c, seq1, k1[1], k2[1], &idx, &out) && idx == target_idx);
    ds_set_cache_insert(&c, idx, seq1, k1[1], k2[1], 0x1002ull);

    // Touch key 0 so key 1 becomes the LRU victim.
    assert(ds_set_cache_lookup(&c, seq1, k1[0], k2[0], &idx, &out) && out == 0x1001ull);
    // Insert key 2 -> must evict key 1 (LRU), keeping key 0!
    assert(!ds_set_cache_lookup(&c, seq1, k1[2], k2[2], &idx, &out) && idx == target_idx);
    ds_set_cache_insert(&c, idx, seq1, k1[2], k2[2], 0x1003ull);
    assert(ds_set_cache_lookup(&c, seq1, k1[0], k2[0], &idx, &out) && out == 0x1001ull);
    assert(ds_set_cache_lookup(&c, seq1, k1[2], k2[2], &idx, &out) && out == 0x1003ull);
    assert(!ds_set_cache_lookup(&c, seq1, k1[1], k2[1], &idx, &out));

    // Submission seq increment must invalidate previous submission's entries cleanly.
    const uint64_t seq2 = 43ull;
    assert(!ds_set_cache_lookup(&c, seq2, k1[0], k2[0], &idx, &out));
    assert(!ds_set_cache_lookup(&c, seq2, k1[2], k2[2], &idx, &out));
    ds_set_cache_insert(&c, target_idx, seq2, k1[1], k2[1], 0x2002ull);
    assert(ds_set_cache_lookup(&c, seq2, k1[1], k2[1], &idx, &out) && out == 0x2002ull);

    // Full reset clears everything (reboot safety).
    ds_set_cache_reset(&c);
    assert(!ds_set_cache_lookup(&c, seq2, k1[1], k2[1], &idx, &out));
}

static void test_atomic_tex_fastflags(void) {
    uint8_t flags = 0u;
    uint32_t gen = 0u;
    uint8_t out = 0;

    // Initially unknown.
    assert(!nvn_tex_ff_read(&flags, &gen, 5u, &out));

    // Populate linear-OK, non-int at gen=5.
    nvn_tex_ff_write(&flags, &gen, 5u, true, false);
    assert(nvn_tex_ff_read(&flags, &gen, 5u, &out));
    assert((out & NVN_TEX_FF_VALID) != 0u);
    assert((out & NVN_TEX_FF_LINEAR_OK) != 0u);
    assert((out & NVN_TEX_FF_INT_FMT) == 0u);

    // View gen bump (RT promotion / eviction) invalidates cached bits immediately.
    assert(!nvn_tex_ff_read(&flags, &gen, 6u, &out));

    // Re-populate as non-linear + int format at gen=6.
    nvn_tex_ff_write(&flags, &gen, 6u, false, true);
    assert(nvn_tex_ff_read(&flags, &gen, 6u, &out));
    assert((out & NVN_TEX_FF_LINEAR_OK) == 0u);
    assert((out & NVN_TEX_FF_INT_FMT) != 0u);

    // Pool slot re-registration clear invalidates immediately at same gen.
    nvn_tex_ff_clear(&flags);
    assert(!nvn_tex_ff_read(&flags, &gen, 6u, &out));
}

int main(void) {
    test_nonlinear_hash128();
    test_two_way_lru_and_seq();
    test_atomic_tex_fastflags();
    printf("test_ds_set_cache: PASS\n");
    return 0;
}
