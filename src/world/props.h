#ifndef PROPS_H
#define PROPS_H

#include "raylib.h"
#include "sky/shading.h"
#include "world/terrain.h"

// Trees, fallen logs, rocks and bushes. The land is split into square cells, each holding at most one.
#define PROP_CELL 8 // units per side
#define PROPS_PER_CHUNK ((CHUNK_SIZE / PROP_CELL) * (CHUNK_SIZE / PROP_CELL))
#define TREE_MAX_HEIGHT 13.0f

// The standing trees come first: see PropIsTree
typedef enum { PROP_PINE, PROP_BROADLEAF, PROP_DEAD, PROP_LOG, PROP_ROCK, PROP_BUSH, PROP_KINDS } PropKind;

typedef struct {
    Vector3 position;
    float size; // a tree's height, a log's length, or the radius of a rock or bush
    float turn; // radians
    float tilt; // a log's or bush's rise per unit along it, to lie on a slope; 0 for the rest
    float width; // how broad for its size, so no two trees or rocks match; 1 for a log
    PropKind kind;
} Prop;

bool PropInCell(int cellX, int cellZ, Prop *prop); // false if the cell is empty; same answer every time
bool PropIsTree(PropKind kind);
// How much tree canopy is above each land point of a chunk: 0 open sky, 255 deep forest.
// out has (CHUNK_SIZE + 1) squared entries, rows along x.
void PropsCanopy(int chunkX, int chunkZ, unsigned char *out);

float PropsGround(float x, float z);                     // top of a rock or log here, or -INFINITY
float PropsTop(float x, float z, PropKind *kind);        // same, and which it is; kind is untouched if neither
Vector2 PropsPush(float x, float z, float radius);       // moves a circle out of any tree trunk

void PropsLoad(void); // needs an open window
void PropsQueue(const Prop *props, int count, Vector3 eye);
void PropsDraw(Matrix mvp, Pass pass); // draws everything queued, then empties the queue
void PropsUnload(void);

#endif
