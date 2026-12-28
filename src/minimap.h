#ifndef MINIMAP_H
#define MINIMAP_H

#include "raylib.h"

// A round map of the land around, north at the top, in the middle of the screen while it is open.
// There is none otherwise, so that players watch the land.
// Needs an open window; call after LandSeed and TextLoad. Each seed keeps its own marks between games.
void MinimapLoad(Vector3 eye, unsigned int seed);
void MinimapDraw(const Camera3D *camera, float shown); // 0 closed to 1 open. Call every frame, outside BeginMode3D
void CompassDraw(const Camera3D *camera); // the way the player faces, and to each mark, along the top of the screen
void MinimapMark(Vector3 place); // marks a place, or removes the mark already there
void MinimapUnload(void);

#endif
