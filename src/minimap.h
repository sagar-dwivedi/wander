#ifndef MINIMAP_H
#define MINIMAP_H

#include "raylib.h"

// A round map of the land nearby, north at the top: a small one in the bottom right corner,
// or a large one in the middle of the screen that reaches four times as far.
// Needs an open window; call after LandSeed and TextLoad. Each seed keeps its own marks between games.
void MinimapLoad(Vector3 eye, unsigned int seed);
void MinimapDraw(const Camera3D *camera, bool open); // open: the large one. Call every frame, outside BeginMode3D
void CompassDraw(const Camera3D *camera); // the way the player faces, and to each mark, along the top of the screen
void MinimapMark(Vector3 place); // marks a place, or removes the mark already there
void MinimapUnload(void);

#endif
