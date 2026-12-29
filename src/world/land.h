#ifndef LAND_H
#define LAND_H

#include "raylib.h"

// The shape of the land, worked out from the seed alone: nothing is stored or drawn here.

#define TREE_LINE 62     // heights where trees give way to rock, and rock to snow
#define SNOW_LINE 115

void LandSeed(unsigned int seed);
float LandHeight(float x, float z); // drawn surface: ground, or water at 0
float LandBed(float x, float z);    // same, but the lake bed under water

// What the ground looks like at a point: whichever the land's shader shows most of there
typedef enum { LAND_WATER, LAND_SAND, LAND_GRASS, LAND_ROCK, LAND_SNOW } LandKind;
LandKind LandKindAt(float x, float z);

// For building the land: how far across the nearest river a point is (negative on one bank), and how fast it runs, 0 to 1
typedef struct { float across, pace; } River;
float LandShape(float x, float z, River *river); // height at one point, not on the drawn triangles between points
Vector2 LandCurrent(float west, float east, float north, float south, float pace);

Vector2 LandFlow(float x, float z); // the river's current there, in world x and z: length 0 to 1, and 0 in lakes and on dry land

#endif
