#ifndef TERRAIN_H
#define TERRAIN_H

#include "raylib.h"

#define CHUNK_SIZE 64    // quads per side, each 1 unit wide
#define VIEW_CHUNKS 15   // land is loaded this many chunks out
#define VIEW_DISTANCE (VIEW_CHUNKS * CHUNK_SIZE) // haze is thick enough here to hide the edge

void TerrainSeed(unsigned int seed);
float TerrainHeight(float x, float z); // drawn surface: ground, or water at 0
float TerrainBed(float x, float z);    // same, but the lake bed under water

void TerrainLoad(Vector3 eye);   // needs an open window; call after TerrainSeed
void TerrainUpdate(Vector3 eye); // call every frame; builds land as the eye moves
// Call inside BeginMode3D. Distant ground fades into the sky colour. Returns chunks drawn.
int TerrainDraw(Vector3 eye, Color sky);
void TerrainUnload(void);

#endif
