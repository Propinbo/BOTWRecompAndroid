// Exercise the port's scene and output scales on a 3120x1440 display without a Vulkan device.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/settings.h"
#include "../runtime/nvn/output_scale.h"
#include "../runtime/framepace.h"

Settings g_settings;
bool framepace_on(void) { return true; }
int framepace_target(void) { return 120; }
int fps_mode_now(void) { return 5; }
int framepace_env_target_fps(void) { return 0; }
uint64_t vk_scene_frame(void) { return 0; }
uint64_t renderer_present_count(void) { return 0; }
bool vk_low_ram(void) { return false; }

static void check_dim(double dw, double dh, int mode, int output, bool wide, int sw, int sh, int ow, int oh) {
    OutScale o;
    g_settings.res_mode = mode;
    g_settings.out_lines = output;
    output_scale(dw, dh, wide, 0.0, 0.0, &o);
    assert(lround(o.scene_sx * 1600) == sw && lround(o.scene_sy * 900) == sh);
    assert(lround(o.sx * 1920) == ow && lround(o.sy * 1080) == oh);
}

static void check(int mode, int output, bool wide, int sw, int sh, int ow, int oh) {
    check_dim(3120, 1440, mode, output, wide, sw, sh, ow, oh);
}

int main(void) {
    unsetenv("LARECOMP_SCALE");
    unsetenv("LARECOMP_RENDER_SCALE");
    unsetenv("LARECOMP_WIDE_TEST");
    unsetenv("LARECOMP_OUT_LINES");
    check(1, OUT_AUTO, true, 1950, 900, 2340, 1080);
    check(RES_MATCH, 1080, true, 2340, 1080, 2340, 1080);
    check(2, 0, true, 3900, 1800, 3120, 1440);
    check(2, 1080, true, 3900, 1800, 2340, 1080);
    check(2, 0, false, 3200, 1800, 2560, 1440);
    // Stage S18: exact 4/5 80% preset (16px-snapped): 2048x1280 on Tab S11 2560x1600, 2224x1024 on PLG110 2772x1272, 1536x864 on 1080p.
    check_dim(2560, 1600, RES_Q80, OUT_AUTO, true, 2048, 1280, 2560, 1600);
    check_dim(2772, 1272, RES_Q80, OUT_AUTO, true, 2224, 1024, 2354, 1080);
    check_dim(1920, 1080, RES_Q80, OUT_AUTO, true, 1536, 864, 1920, 1080);
    puts("output scale PASS");
    return 0;
}
