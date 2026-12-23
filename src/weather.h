#ifndef WEATHER_H
#define WEATHER_H

// What the sky is doing: clear, cloudy, overcast or foggy, changing by itself.

typedef enum { WEATHER_CLEAR, WEATHER_CLOUDY, WEATHER_OVERCAST, WEATHER_FOG, WEATHER_KINDS } WeatherKind;

typedef struct {
    float cloud; // how much of the sky is covered, 0 to 1
    float fog;   // 0 to 1
    float wind;  // 1 is the breeze of a clear day
} Weather;

extern const char *const weatherNames[WEATHER_KINDS];

WeatherKind WeatherAt(double hours);  // game hours since the start
Weather WeatherOf(WeatherKind kind);
Weather WeatherToward(Weather now, Weather target, float seconds); // changes gradually

#endif
