#ifndef SPRAY_H
#define SPRAY_H

#include "raylib.h"

// Drops thrown up from the water, with the rings they leave on it.

void SprayLoad(void); // after TerrainLoad
void SpraySplash(Vector3 at, Vector2 carried, float strength); // carried: how fast the drops move on, in world x and z; 1 is a good jump in
void SprayDraw(Vector3 eye); // call inside BeginMode3D, after the world
void SprayUnload(void);

#endif
