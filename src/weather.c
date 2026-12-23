#include "weather.h"
#include "noise.h"
#include <math.h>

#define SPELL_HOURS 3.0 // game hours, so three minutes of play
#define TURN_SECONDS 8.0f // most of a change happens in about twice this

const char *const weatherNames[WEATHER_KINDS] = {"clear", "cloudy", "overcast", "fog"};

WeatherKind WeatherAt(double hours) {
    int spell = (int)(hours / SPELL_HOURS);
    if (spell == 0) return WEATHER_CLEAR; // start on a fine morning
    unsigned int roll = (NoiseHash(spell, 0, 0x57EA) >> 8) % 10;
    return roll < 4 ? WEATHER_CLEAR : roll < 7 ? WEATHER_CLOUDY : roll < 9 ? WEATHER_OVERCAST : WEATHER_FOG;
}

Weather WeatherOf(WeatherKind kind) {
    static const Weather kinds[WEATHER_KINDS] = {{0, 0, 1}, {0.5f, 0, 1.3f}, {1, 0, 1.6f}, {0.6f, 1, 0.3f}};
    return kinds[kind];
}

Weather WeatherToward(Weather now, Weather target, float seconds) {
    float t = 1 - expf(-seconds / TURN_SECONDS);
    return (Weather){now.cloud + (target.cloud - now.cloud) * t, now.fog + (target.fog - now.fog) * t,
                     now.wind + (target.wind - now.wind) * t};
}
