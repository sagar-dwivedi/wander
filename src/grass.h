#ifndef GRASS_H
#define GRASS_H

#include "raylib.h"

// Grass blades, flowers and pebbles near the camera. Nothing about them is stored:
// each point of the land grows a clump, worked out in the vertex shader.
#define GRASS_RANGE 80 // units; the last plants shrink to nothing by here
#define GRASS_PLANTS 96 // most plants per point of land, which is one square unit
#define GRASS_SPARSE 24 // the first of them are seen far away, the rest only close by

void GrassLoad(void); // needs an open window; call after ShadingLoad
void GrassUnload(void);

float GrassReach(int plant);     // how far away a point's nth plant can be seen; later ones less far
int GrassStanding(float distance); // how many of a point's plants can be seen from this far

void GrassBegin(Matrix mvp);
void GrassChunk(Vector3 origin, unsigned int seed); // origin is relative to the camera
// Draws some of the plants on a run of points. The bound VAO must supply one land vertex per instance.
void GrassDraw(int firstPoint, int points, int firstPlant, int plants);
void GrassEnd(void);

#endif
