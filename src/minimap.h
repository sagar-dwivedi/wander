#ifndef MINIMAP_H
#define MINIMAP_H

#include "raylib.h"

// A round map of the land nearby, north at the top, in the bottom right corner
// Needs an open window; call after TerrainSeed. Each seed keeps its own marks between games.
void MinimapLoad(Vector3 eye, unsigned int seed);
void MinimapDraw(const Camera3D *camera); // call every frame, outside BeginMode3D
void MinimapMark(Vector3 place); // marks a place, or removes the mark already there
void MinimapUnload(void);

#endif
