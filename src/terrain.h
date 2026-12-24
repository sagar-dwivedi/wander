#ifndef TERRAIN_H
#define TERRAIN_H

#include "raylib.h"

#define CHUNK_SIZE 64    // quads per side, each 1 unit wide
#define VIEW_CHUNKS 15   // land is loaded this many chunks out
#define VIEW_DISTANCE (VIEW_CHUNKS * CHUNK_SIZE) // haze is thick enough here to hide the edge

#define HEIGHT_STEPS 64 // heights are stored in 1/64ths, so must stay within +-511
#define TREE_LINE 62     // heights where trees give way to rock, and rock to snow
#define SNOW_LINE 115

void TerrainSeed(unsigned int seed);
float TerrainHeight(float x, float z); // drawn surface: ground, or water at 0
float TerrainBed(float x, float z);    // same, but the lake bed under water

// Needs an open window; call after TerrainSeed. If given, progress is called now and then, from 0 to 1.
void TerrainLoad(Vector3 eye, void (*progress)(float done));
void TerrainUpdate(Vector3 eye); // call every frame; builds land as the eye moves
// Call inside BeginMode3D. Draws the land, everything on it and the sky. Returns chunks drawn.
int TerrainDraw(Vector3 eye);
void TerrainRipple(float x, float z, float strength); // starts a ring on the water; 1 is a splash
void TerrainUnload(void);

#endif
