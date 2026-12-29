#ifndef DEER_H
#define DEER_H

#include "raylib.h"

// Deer in small herds that graze, look around and walk. Which herds live where comes
// from the map, like the trees; only those near the camera are simulated.

void DeerUpdate(Vector3 eye, float seconds); // call every frame
void DeerWind(float strength);               // it carries the player's smell; none until this is called

// What can be heard of them from where the player stands. Directions are in world x and z.
typedef struct {
    unsigned int alarms; // goes up each time a deer stamps and snorts
    Vector2 alarm;       // towards the latest one
    float alarmLoud;     // 0 to 1
    Vector2 hooves;      // towards the running deer
    float hoofLoud;      // 0 when none are running
} DeerNoise;

DeerNoise DeerListen(void);

void DeerLoad(void); // needs an open window; call after ShadingLoad
void DeerBuild(Vector3 eye);               // shapes every deer for this frame
void DeerDraw(Matrix mvp, bool shadow);    // draws what DeerBuild made
void DeerUnload(void);

#endif
