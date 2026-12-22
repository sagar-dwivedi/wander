#ifndef PROPS_H
#define PROPS_H

#include "raylib.h"
#include "terrain.h"

// Trees, rocks and bushes. The land is split into square cells, each holding at most one.
#define PROP_CELL 8 // units per side
#define PROPS_PER_CHUNK ((CHUNK_SIZE / PROP_CELL) * (CHUNK_SIZE / PROP_CELL))
#define TREE_MAX_HEIGHT 13.0f

typedef enum { PROP_TREE, PROP_ROCK, PROP_BUSH, PROP_KINDS } PropKind;

typedef struct {
    Vector3 position;
    float size; // a tree's height, or the radius of a rock or bush
    float turn; // radians
    PropKind kind;
} Prop;

bool PropInCell(int cellX, int cellZ, Prop *prop); // false if the cell is empty; same answer every time

float PropsGround(float x, float z);                     // top of a rock here, or -INFINITY
Vector2 PropsPush(float x, float z, float radius);       // moves a circle out of any tree trunk

void PropsLoad(void); // needs an open window
void PropsQueue(const Prop *props, int count, Vector3 eye);
void PropsDraw(Matrix mvp, bool shadow); // draws everything queued, then empties the queue
void PropsUnload(void);

#endif
