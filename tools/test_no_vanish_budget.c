// Standalone unit tests for cumulative per-frame No-Vanish synchronous rescue budget (no_vanish_budget.h).
#include <assert.h>
#include <stdio.h>

#include "../runtime/nvn/vulkan/no_vanish_budget.h"

int main(void) {
    printf("test_no_vanish_budget: running...\n");

    /* 1. Default 2.0 ms cumulative ceiling across multiple misses in one frame */
    VkNoVanishBudget b = {.frame = ~0ull, .limit_ns = vk_no_vanish_budget_ns(NULL)};
    assert(b.limit_ns == 2000000ull);

    /* Frame 10: first miss has full 2.0 ms remaining */
    assert(vk_no_vanish_remaining_ns(&b, 10) == 2000000ull);
    vk_no_vanish_account(&b, 10, 750000ull);
    assert(vk_no_vanish_remaining_ns(&b, 10) == 1250000ull);

    /* Second miss in same frame: only 1.25 ms left (NOT another 2.0 ms!) */
    vk_no_vanish_account(&b, 10, 1250000ull);
    assert(vk_no_vanish_remaining_ns(&b, 10) == 0ull);

    /* Third miss in same frame: budget exhausted -> 0 ns remaining */
    assert(vk_no_vanish_remaining_ns(&b, 10) == 0ull);

    /* Frame 11: resets cleanly to 2.0 ms */
    assert(vk_no_vanish_remaining_ns(&b, 11) == 2000000ull);

    /* Reset helper clears frame & spent_ns */
    vk_no_vanish_account(&b, 11, 500000ull);
    vk_no_vanish_reset(&b);
    assert(vk_no_vanish_remaining_ns(&b, 11) == 2000000ull);

    /* 2. Rollback: LARECOMP_NO_VANISH_MS=0 disables wait completely */
    VkNoVanishBudget off = {.frame = ~0ull, .limit_ns = vk_no_vanish_budget_ns("0")};
    assert(off.limit_ns == 0ull);
    assert(vk_no_vanish_remaining_ns(&off, 1) == 0ull);

    /* 3. Upper clamp: huge values clamp to 8.0 ms */
    assert(vk_no_vanish_budget_ns("50.0") == 8000000ull);
    assert(vk_no_vanish_budget_ns("bad") == 2000000ull);
    assert(vk_no_vanish_budget_ns("1.5") == 1500000ull);

    /* 4. Stage S16.2 Zero-Skip budget: 300 ms default, 0 rollback, 1000 ms clamp, cumulative per frame */
    VkZeroSkipBudget zs = {.frame = ~0ull, .limit_ns = vk_zero_skip_budget_ns(NULL)};
    assert(zs.limit_ns == 300000000ull);
    assert(vk_zero_skip_remaining_ns(&zs, 50) == 300000000ull);
    vk_zero_skip_account(&zs, 50, 180000000ull);
    assert(vk_zero_skip_remaining_ns(&zs, 50) == 120000000ull);
    vk_zero_skip_account(&zs, 50, 120000000ull);
    assert(vk_zero_skip_remaining_ns(&zs, 50) == 0ull);
    assert(vk_zero_skip_remaining_ns(&zs, 51) == 300000000ull);
    vk_zero_skip_reset(&zs);
    assert(zs.frame == ~0ull && zs.spent_ns == 0ull);
    assert(vk_zero_skip_budget_ns("0") == 0ull);
    assert(vk_zero_skip_budget_ns("-10") == 0ull);
    assert(vk_zero_skip_budget_ns("2500") == 1000000000ull);
    assert(vk_zero_skip_budget_ns("bad") == 300000000ull);
    assert(vk_zero_skip_budget_ns("150.5") == 150500000ull);
    assert(vk_zero_skip_budget_ns("1e-310") == 0ull);
    assert(vk_no_vanish_budget_ns("1e-310") == 0ull);

    printf("test_no_vanish_budget: ALL PASSED\n");
    return 0;
}
