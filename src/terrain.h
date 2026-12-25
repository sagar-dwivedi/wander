#ifndef TERRAIN_H
#define TERRAIN_H

#include "raylib.h"

// The land as it is drawn: square chunks built around the eye, with the props and grass on them.

#define CHUNK_SIZE 64    // quads per side, each 1 unit wide
#define VIEW_CHUNKS 15   // land is loaded this many chunks out
#define VIEW_DISTANCE (VIEW_CHUNKS * CHUNK_SIZE) // haze is thick enough here to hide the edge

#define HEIGHT_STEPS 64 // heights are stored in 1/64ths, so must stay within +-511

// Call after ShadingLoad. If given, progress is called now and then, from 0 to 1.
void TerrainLoad(Vector3 eye, void (*progress)(float done));
void TerrainUpdate(Vector3 eye); // call every frame; builds land as the eye moves
int TerrainDraw(Matrix mvp, Vector3 eye, bool shadow); // also queues the props in view. Returns chunks drawn.
void TerrainDrawGrass(Matrix mvp, Vector3 eye);
bool TerrainWaterInView(Matrix mvp, Vector3 eye);
void TerrainRipple(float x, float z, float strength); // starts a ring on the water; 1 is a splash
void TerrainUnload(void);

#endif
