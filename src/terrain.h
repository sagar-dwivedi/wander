#ifndef TERRAIN_H
#define TERRAIN_H

#include "raylib.h"

#define CHUNK_SIZE 64    // quads per side, each 1 unit wide
#define WORLD_CHUNKS 16  // chunks per side; the world is centred on the origin

typedef struct { Vector4 planes[6]; } Frustum;

void TerrainSeed(unsigned int seed);
float TerrainHeight(float x, float z); // ground or water surface

void TerrainLoad(void); // needs an open window; call after TerrainSeed
// Call inside BeginMode3D. Distant ground fades into the sky colour. Returns chunks drawn.
int TerrainDraw(Vector3 eye, Color sky);
void TerrainUnload(void);

Frustum FrustumFromMatrix(Matrix viewProjection);
bool FrustumSeesBox(const Frustum *f, BoundingBox box);

#endif
