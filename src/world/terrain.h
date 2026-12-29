#ifndef TERRAIN_H
#define TERRAIN_H

#include "raylib.h"

// The land as it is drawn: square chunks built around the eye, with the props and grass on them.

#define CHUNK_SIZE 64    // quads per side, each 1 unit wide
#define VIEW_CHUNKS 15   // land is loaded this many chunks out
#define VIEW_DISTANCE (VIEW_CHUNKS * CHUNK_SIZE) // haze is thick enough here to hide the edge

#define HEIGHT_STEPS 64 // heights are stored in 1/64ths, so must stay within +-511

// The graphics chip gets a chunk's points one block after another, so a block of grass is a single
// draw. The far edges, shared with the next chunks, come last. PointNumber in terrain.c must match.
#define BLOCK 8 // units per side; CHUNK_SIZE must be a multiple
#define POINT_GLSL \
    "ivec2 pointPlace(int n) {\n" \
    "    const int B = " TO_STRING(BLOCK) ", C = " TO_STRING(CHUNK_SIZE) ", ACROSS = C / B;\n" \
    "    if (n >= C * C) return n < C * C + C ? ivec2(C, n - C * C) : ivec2(n - C * C - C, C);\n" \
    "    int block = n / (B * B), i = n % (B * B);\n" \
    "    return ivec2(block % ACROSS, block / ACROSS) * B + ivec2(i % B, i / B);\n" \
    "}\n"

// Call after ShadingLoad. If given, progress is called now and then, from 0 to 1.
void TerrainLoad(Vector3 eye, void (*progress)(float done));
void TerrainUpdate(Vector3 eye); // call every frame; builds land as the eye moves
int TerrainDraw(Matrix mvp, Vector3 eye, bool shadow); // also queues the props in view. Returns chunks drawn.
void TerrainDrawGrass(Matrix mvp, Vector3 eye);
bool TerrainWaterInView(Matrix mvp, Vector3 eye);
void TerrainRipple(float x, float z, float strength); // starts a ring on the water; 1 is a splash
void TerrainUnload(void);

#endif
