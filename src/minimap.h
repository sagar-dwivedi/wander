#ifndef MINIMAP_H
#define MINIMAP_H

#include "raylib.h"

// A round map of the land nearby, north at the top, in the bottom right corner
void MinimapLoad(Vector3 eye); // needs an open window; call after TerrainSeed
void MinimapDraw(const Camera3D *camera); // call every frame, outside BeginMode3D
void MinimapMark(Vector3 place); // marks a place, or removes the mark already there
void MinimapUnload(void);

#endif
