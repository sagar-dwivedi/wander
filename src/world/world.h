#ifndef WORLD_H
#define WORLD_H

#include "raylib.h"

// Everything outdoors, drawn in the right order: shadows, reflections, then the picture itself.

// Needs an open window; call after LandSeed. If given, progress is called now and then, from 0 to 1.
void WorldLoad(Vector3 eye, void (*progress)(float done));
int WorldDraw(Vector3 eye); // call inside BeginMode3D. Returns chunks of land drawn.
void WorldUnload(void);

#endif
