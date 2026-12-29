#include "sky/weather.h"
#include "world/noise.h"
#include <math.h>

#define SPELL_HOURS 3.0 // game hours, so three minutes of play
#define TURN_SECONDS 8.0f // most of a change happens in about twice this
#define SOAK_SECONDS 10.0f // the ground gets wet fast
#define DRY_SECONDS 90.0f  // and dries slowly

const char *const weatherNames[WEATHER_KINDS] = {"clear", "cloudy", "overcast", "rain", "fog"};

WeatherKind WeatherAt(double hours) {
    int spell = (int)(hours / SPELL_HOURS);
    if (spell == 0) return WEATHER_CLEAR; // start on a fine morning
    unsigned int roll = (NoiseHash(spell, 0, 0x57EA) >> 8) % 20;
    return roll < 7 ? WEATHER_CLEAR : roll < 12 ? WEATHER_CLOUDY : roll < 15 ? WEATHER_OVERCAST
         : roll < 18 ? WEATHER_RAIN : WEATHER_FOG;
}

Weather WeatherOf(WeatherKind kind) {
    static const Weather kinds[WEATHER_KINDS] = {
        {0, 0, 1, 0, 0}, {0.5f, 0, 1.3f, 0, 0}, {1, 0, 1.6f, 0, 0}, {1, 0.25f, 1.8f, 1, 0}, {0.6f, 1, 0.3f, 0, 0}};
    return kinds[kind];
}

Weather WeatherToward(Weather now, Weather target, float seconds) {
    float t = 1 - expf(-seconds / TURN_SECONDS);
    float soaked = RainFalling(now) > 0.1f;
    float soak = 1 - expf(-seconds / (soaked ? SOAK_SECONDS : DRY_SECONDS));
    return (Weather){now.cloud + (target.cloud - now.cloud) * t, now.fog + (target.fog - now.fog) * t,
                     now.wind + (target.wind - now.wind) * t, now.rain + (target.rain - now.rain) * t,
                     now.wet + (soaked - now.wet) * soak};
}
