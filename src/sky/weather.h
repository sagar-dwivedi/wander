#ifndef WEATHER_H
#define WEATHER_H

#include "world/land.h"

// What the sky is doing: clear, cloudy, overcast, raining or foggy, changing by itself.

typedef enum { WEATHER_CLEAR, WEATHER_CLOUDY, WEATHER_OVERCAST, WEATHER_RAIN, WEATHER_FOG, WEATHER_KINDS } WeatherKind;

typedef struct {
    float cloud; // how much of the sky is covered, 0 to 1
    float fog;   // 0 to 1
    float wind;  // 1 is the breeze of a clear day
    float rain;  // 0 to 1, once the cloud has gathered
    float wet;   // how wet the ground is, 0 to 1
} Weather;

extern const char *const weatherNames[WEATHER_KINDS];

WeatherKind WeatherAt(double hours);  // game hours since the start
Weather WeatherOf(WeatherKind kind);
Weather WeatherToward(Weather now, Weather target, float seconds); // changes gradually

// How hard it is coming down: nothing until the sky has filled
static inline float RainFalling(Weather w) {
    float thick = (w.cloud - 0.5f) / 0.4f;
    return w.rain * (thick < 0 ? 0 : thick > 1 ? 1 : thick);
}

// How much of it falls as snow at this height: none low down, all of it above the snow line
static inline float SnowShare(float height) {
    float share = (height - SNOW_LINE + 8) / 16;
    return share < 0 ? 0 : share > 1 ? 1 : share;
}

#endif
