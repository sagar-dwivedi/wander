// Run with: make test
#undef NDEBUG
#include "raylib.h"
#include "../src/noise.c"
#include "../src/shading.c"
#include "../src/weather.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static float Bright(Vector3 c) { return 0.2f * c.x + 0.6f * c.y + 0.2f * c.z; }

int main(void) {
    int seen[WEATHER_KINDS] = {0};
    for (int spell = 1; spell < 1000; spell++) seen[WeatherAt(spell * 3.0 + 1)]++;
    for (int k = 0; k < WEATHER_KINDS; k++) assert(seen[k] > 50); // every kind comes round
    assert(WeatherAt(0) == WEATHER_CLEAR);

    // Changes are gradual and arrive
    Weather now = WeatherOf(WEATHER_CLEAR), fog = WeatherOf(WEATHER_FOG);
    for (int frame = 0; frame < 3600; frame++) {
        Weather next = WeatherToward(now, fog, 1 / 60.0f);
        assert(fabsf(next.cloud - now.cloud) < 0.01f && fabsf(next.fog - now.fog) < 0.01f);
        now = next;
    }
    assert(fabsf(now.fog - 1) < 0.01f && fabsf(now.wind - fog.wind) < 0.01f);

    for (float hour = 0; hour < 24; hour += 0.25f) {
        Daylight fine = DaylightAt(hour), same = Weathered(fine, WeatherOf(WEATHER_CLEAR));
        assert(memcmp(&fine, &same, sizeof fine) == 0); // a clear day looks as before
        Daylight grey = Weathered(fine, WeatherOf(WEATHER_OVERCAST));
        assert(Bright(grey.lightColor) <= 0.11f * Bright(fine.lightColor) + 0.001f); // hardly any shadows
        float open = Bright(fine.lightColor) * 0.7f + Bright(fine.skyAmbient), dull = Bright(grey.lightColor) * 0.7f + Bright(grey.skyAmbient);
        if (fine.sun.y > 0.4f) assert(dull < 0.75f * open && dull > 0.25f * open); // dimmer, not dark
        assert(Bright(grey.zenith) >= 0 && Bright(grey.horizon) <= 1);
        Daylight thick = Weathered(fine, WeatherOf(WEATHER_FOG));
        assert(Vector3Distance(thick.zenith, thick.horizon) < 0.01f); // fog hides the sky
    }
    puts("weather tests passed");
    return 0;
}
