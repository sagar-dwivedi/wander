// Run with: make test
#undef NDEBUG
#include "raylib.h"
#include "../src/world/noise.c"
#include "../src/sky/shading.c"
#include "../src/sky/weather.c"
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

    // No rain out of a clear sky, and the ground soaks fast and dries slowly
    Weather rain = WeatherOf(WEATHER_RAIN), clear = WeatherOf(WEATHER_CLEAR);
    assert(RainFalling(clear) == 0 && RainFalling(rain) == 1);
    assert(Weathered(DaylightAt(12), clear).night.y == 0 && Weathered(DaylightAt(12), rain).night.y == 1); // rings on the lakes
    Weather now2 = clear;
    for (int i = 0; i < 100; i++) {
        now2 = WeatherToward(now2, rain, 0.1f);
        if (now2.cloud < 0.5f) assert(RainFalling(now2) == 0 && now2.wet == 0);
    }
    for (int i = 0; i < 300; i++) now2 = WeatherToward(now2, rain, 0.1f);
    assert(now2.wet > 0.8f);
    for (int i = 0; i < 300; i++) now2 = WeatherToward(now2, clear, 0.1f);
    assert(RainFalling(now2) < 0.01f && now2.wet > 0.6f); // half a minute later, still wet
    for (int i = 0; i < 6000; i++) now2 = WeatherToward(now2, clear, 0.1f);
    assert(now2.wet < 0.01f);
    assert(SnowShare(20) == 0 && SnowShare(SNOW_LINE + 20) == 1);

    // Clouds stay over their places as you walk, repeat without a seam, and move with the drift
    double still[2] = {0, 0}, moved[2] = {0.25, 0};
    Vector3 here = CloudsAt((Vector3){100, 10, 200}, still), there = CloudsAt((Vector3){100 + CLOUD_SPAN, 10, 200 - CLOUD_SPAN}, still);
    assert(Vector3Distance(here, there) < 0.0001f);
    assert(fabsf(CloudsAt((Vector3){100 + CLOUD_SPAN / 4, 10, 200}, moved).x - here.x) < 0.0001f);
    assert(here.z == 10 && CloudsAt((Vector3){-5, 0, -5}, still).x > 0.99f);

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
