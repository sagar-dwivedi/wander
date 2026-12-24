// Run with: make test
#undef NDEBUG
#include "raylib.h"
#include "../src/noise.c"
#include "../src/shading.c"
#include <assert.h>
#include <stdio.h>

static float Brightness(Daylight d) { return d.lightColor.x + d.lightColor.y + d.lightColor.z; }

int main(void) {
    Daylight noon = DaylightAt(12), night = DaylightAt(0), dawn = DaylightAt(6.3f);
    assert(noon.sun.y > 0.8f && night.sun.y < -0.8f);
    assert(noon.night.x == 0 && night.night.x == 1);
    assert(Brightness(noon) > 3 * Brightness(night) && Brightness(night) > 0.5f); // moonlit, not black
    assert(dawn.lightColor.x > 2 * dawn.lightColor.z); // warm at sunrise

    // Nothing jumps, round the clock and across midnight, and shadows always come from above
    Daylight last = DaylightAt(24);
    for (int minute = 0; minute <= 24 * 60; minute++) {
        Daylight d = DaylightAt(minute / 60.0f);
        assert(d.light.y > 0.1f && fabsf(Vector3Length(d.light) - 1) < 0.001f);
        const Vector3 *now = (const Vector3 *)&d, *before = (const Vector3 *)&last;
        for (int i = 1; i < 9; i++) assert(Vector3Distance(now[i], before[i]) < 0.3f); // 0 is the direction
        // The direction may only swap from sun to moon while there is no light to show it
        if (Vector3Distance(d.light, last.light) > 0.1f) assert(Brightness(d) < 0.05f && Brightness(last) < 0.05f);
        last = d;
    }
    // A point over the water and its reflection are as far above it as below, whatever the eye's height
    Vector3 tree = Vector3Transform((Vector3){3, 9 - 2.5f, -7}, MirrorMatrix(2.5f)); // 9 above the water, seen from 2.5
    assert(Vector3Distance(tree, (Vector3){3, -9 - 2.5f, -7}) < 0.0001f);
    puts("daylight tests passed");
    return 0;
}
