// Run with: make test
#undef NDEBUG
#include "raylib.h"
#include "../src/world/noise.c"
#include "../src/sky/shading.c"
#include <assert.h>
#include <stdio.h>

static float Brightness(Daylight d) { return d.lightColor.x + d.lightColor.y + d.lightColor.z; }

// Where ground near the eye falls in the shadow map, in its pixels
static Vector2 ShadowPixel(float hour, Vector3 eye, Vector3 ground) {
    Vector3 p = Vector3Transform(Vector3Subtract(ground, eye), SunMatrix(DaylightAt(hour).light, eye));
    return (Vector2){p.x * SHADOW_SIZE / 2, p.y * SHADOW_SIZE / 2};
}

static float OffWhole(float v) { return fabsf(v - roundf(v)); }

// Shadows move only by whole pixels, whether the sun turns or the eye moves, however far out
static void TestShadowsSteady(void) {
    for (float far = 0; far < 20000; far += 4999) {
        Vector3 eye = {far + 10, 20, far + 10}, ground = {far + 13, 18, far + 6}, moved = {far + 11.3f, 20.4f, far + 9.1f};
        for (float hour = 7; hour < 17; hour += 0.37f) {
            Vector2 now = ShadowPixel(hour, eye, ground);
            Vector2 later = ShadowPixel(hour + 1 / 3600.0f, eye, ground); // a 60th of a second
            assert(OffWhole(later.x - now.x) < 0.1f && OffWhole(later.y - now.y) < 0.1f);
            Vector2 after = ShadowPixel(hour, moved, ground);
            assert(OffWhole(after.x - now.x) < 0.05f && OffWhole(after.y - now.y) < 0.05f);
        }
    }
}

int main(void) {
    Daylight noon = DaylightAt(12), night = DaylightAt(0), dawn = DaylightAt(6.3f);
    assert(noon.sun.y > 0.8f && night.sun.y < -0.8f);
    assert(noon.night.x == 0 && night.night.x == 1);
    assert(Brightness(noon) > 3 * Brightness(night) && Brightness(night) > 0.5f); // moonlit, not black
    assert(dawn.lightColor.x > 2 * dawn.lightColor.z); // warm at sunrise

    // The first night has a full moon, opposite the sun. Four days on it is new, beside the sun, and two days on, half
    Daylight full = DaylightAt(24), half = DaylightAt(24 * 3), new = DaylightAt(24 * 5), again = DaylightAt(24 * (1 + MOON_DAYS));
    assert(full.night.z > 0.999f && Vector3Distance(full.moon, Vector3Negate(full.sun)) < 0.001f);
    assert(fabsf(half.night.z - 0.5f) < 0.001f && fabsf(Vector3DotProduct(half.moon, half.sun)) < 0.001f);
    assert(new.night.z < 0.001f && Vector3Distance(new.moon, new.sun) < 0.001f);
    assert(again.night.z > 0.999f && Vector3Distance(again.moon, full.moon) < 0.001f);
    assert(Brightness(full) > 2 && Brightness(new) == 0);
    // A waxing moon is up in the evening, and a waning one before dawn
    assert(DaylightAt(24 * 6 + 20).moon.y > 0.3f && DaylightAt(24 * 7 + 4).moon.y < 0);
    assert(DaylightAt(24 * 2 + 20).moon.y < 0 && DaylightAt(24 * 3 + 4).moon.y > 0.3f);

    // Nothing jumps, round the clock and through every phase, and shadows always come from above
    Daylight last = DaylightAt(0);
    for (int minute = 0; minute <= 24 * 60 * (MOON_DAYS + 1); minute++) {
        Daylight d = DaylightAt(minute / 60.0f);
        assert(d.light.y > 0.1f && fabsf(Vector3Length(d.light) - 1) < 0.001f);
        const Vector3 *now = (const Vector3 *)&d, *before = (const Vector3 *)&last;
        assert(Vector3Distance(d.moon, last.moon) < 0.01f);
        for (int i = 1; i < 9; i++) assert(Vector3Distance(now[i], before[i]) < 0.3f); // 0 is the direction
        // The direction may only swap from sun to moon while there is no light to show it
        if (Vector3Distance(d.light, last.light) > 0.1f) assert(Brightness(d) < 0.05f && Brightness(last) < 0.05f);
        last = d;
    }
    // A point over the water and its reflection are as far above it as below, whatever the eye's height
    Vector3 tree = Vector3Transform((Vector3){3, 9 - 2.5f, -7}, MirrorMatrix(2.5f)); // 9 above the water, seen from 2.5
    assert(Vector3Distance(tree, (Vector3){3, -9 - 2.5f, -7}) < 0.0001f);
    TestShadowsSteady();
    puts("daylight tests passed");
    return 0;
}
