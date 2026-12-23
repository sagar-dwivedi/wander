#ifndef DEER_H
#define DEER_H

#include "raylib.h"

// Deer in small herds that graze, look around and walk. Which herds live where comes
// from the map, like the trees; only those near the camera are simulated.

void DeerUpdate(Vector3 eye, float seconds); // call every frame

void DeerLoad(void); // needs an open window; call after ShadingLoad
void DeerBuild(Vector3 eye);               // shapes every deer for this frame
void DeerDraw(Matrix mvp, bool shadow);    // draws what DeerBuild made
void DeerUnload(void);

#endif
