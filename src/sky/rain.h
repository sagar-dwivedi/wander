#ifndef RAIN_H
#define RAIN_H

#include "raylib.h"
#include "sky/weather.h"

// Rain around the camera, or snow high up in the mountains.

void RainLoad(void); // after TerrainLoad
void RainDraw(Vector3 eye, Weather weather, float seconds); // call inside BeginMode3D, after the world
void RainUnload(void);

#endif
