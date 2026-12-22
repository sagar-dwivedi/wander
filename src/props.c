#include "props.h"
#include "noise.h"
#include "raymath.h"
#include "rlgl.h"
#include "shading.h"
#include <math.h>
#include <stddef.h>

#define TRUNK_RADIUS 0.045f // all shapes are for a size of 1
#define ROCK_SHOULDER 0.7f  // rocks slope gently inside this radius, steeply outside it
#define ROCK_SHOULDER_HEIGHT 0.5f
#define ROCK_HEIGHT 0.75f
#define ROCK_SUNK 0.15f
#define BATCH_MAX 16384 // of each kind on screen
#define MESH_MAX 256    // vertices

// --- Placement --------------------------------------------------------------

static float Fraction(unsigned int bits) { return (bits & 1023) / 1024.0f; }

static float SmoothStep(float from, float to, float v) {
    float t = Clamp((v - from) / (to - from), 0, 1);
    return t * t * (3 - 2 * t);
}

bool PropInCell(int cellX, int cellZ, Prop *prop) {
    unsigned int a = NoiseHash(cellX, cellZ, 1), b = NoiseHash(cellX, cellZ, 2);
    float x = (cellX + 0.15f + 0.7f * Fraction(a)) * PROP_CELL; // keeps neighbours apart
    float z = (cellZ + 0.15f + 0.7f * Fraction(a >> 10)) * PROP_CELL;
    float chance = Fraction(b), size = Fraction(b >> 10);

    float forest = SmoothStep(-0.05f, 0.3f, Noise(x / 140 + 500, z / 140 + 500));
    float treeChance = 0.02f + 0.83f * forest;
    if (chance > fmaxf(treeChance, 0.1f)) return false; // most cells stop here, before the slower part

    float y = TerrainBed(x, z);
    if (y < 3) return false;
    float slopeX = TerrainBed(x + 1, z) - y, slopeZ = TerrainBed(x, z + 1) - y;
    bool steep = slopeX * slopeX + slopeZ * slopeZ > 0.5f; // about 35 degrees

    *prop = (Prop){.position = {x, y, z}, .turn = Fraction(a >> 20) * 2 * PI};
    if (!steep && y < 20) {
        if (chance < treeChance) {
            prop->kind = PROP_TREE;
            prop->size = 7 + (TREE_MAX_HEIGHT - 7) * size;
            prop->position.y -= TRUNK_RADIUS * prop->size; // no gap under the trunk on a slope
            return true;
        }
        if (chance > treeChance + 0.02f) return false; // few rocks on grass
    } else if (chance > 0.1f) {
        return false;
    }
    prop->kind = PROP_ROCK;
    prop->size = 0.5f + 2 * size * size; // mostly small
    prop->position.y -= ROCK_SUNK * prop->size;
    return true;
}

// --- Collision --------------------------------------------------------------

static int CellAt(float v) { return (int)floorf(v / PROP_CELL); }

// Props stay within reach of the cells touching the one we're in
float PropsGround(float x, float z) {
    float top = -INFINITY;
    for (int cz = CellAt(z) - 1; cz <= CellAt(z) + 1; cz++) {
        for (int cx = CellAt(x) - 1; cx <= CellAt(x) + 1; cx++) {
            Prop p;
            if (!PropInCell(cx, cz, &p) || p.kind != PROP_ROCK) continue;
            float d = hypotf(x - p.position.x, z - p.position.z) / p.size;
            if (d >= 1) continue;
            float h = d < ROCK_SHOULDER ? Lerp(ROCK_HEIGHT, ROCK_SHOULDER_HEIGHT, d / ROCK_SHOULDER)
                                        : Lerp(ROCK_SHOULDER_HEIGHT, 0, (d - ROCK_SHOULDER) / (1 - ROCK_SHOULDER));
            top = fmaxf(top, p.position.y + h * p.size);
        }
    }
    return top;
}

Vector2 PropsPush(float x, float z, float radius) {
    Vector2 push = {0};
    for (int cz = CellAt(z) - 1; cz <= CellAt(z) + 1; cz++) {
        for (int cx = CellAt(x) - 1; cx <= CellAt(x) + 1; cx++) {
            Prop p;
            if (!PropInCell(cx, cz, &p) || p.kind != PROP_TREE) continue;
            float dx = x + push.x - p.position.x, dz = z + push.y - p.position.z;
            float d = hypotf(dx, dz), reach = TRUNK_RADIUS * p.size + radius;
            if (d >= reach) continue;
            if (d < 0.001f) dx = d = 0.001f; // dead centre: any way out will do
            push.x += dx / d * (reach - d);
            push.y += dz / d * (reach - d);
        }
    }
    return push;
}

// --- Drawing ----------------------------------------------------------------

typedef enum { BARK, LEAF, STONE } Surface;

typedef struct { float x, y, z, surface; } MeshVertex;
typedef struct { Vector3 position; float size, turn; } Instance; // position is relative to the camera

typedef struct {
    unsigned int vao, mesh, instances;
    int vertexCount, count;
    Instance queue[BATCH_MAX];
} Batch;

static Batch batches[PROP_KINDS];
static Shader propShader;
static int propMvpLoc, propSkyLoc;

static const char *propVertexShader =
    "#version 330\n"
    "layout(location = 0) in vec4 vertex;\n"
    "layout(location = 1) in vec4 place;\n"
    "layout(location = 2) in float turn;\n"
    "uniform mat4 mvp;\n"
    "out vec3 position;\n"
    "flat out vec3 paint;\n"
    "void main() {\n"
    "    float s = sin(turn), c = cos(turn);\n"
    "    vec3 v = vec3(vertex.x * c - vertex.z * s, vertex.y, vertex.x * s + vertex.z * c);\n"
    "    position = place.xyz + v * place.w;\n"
    "    paint = vertex.w < 0.5 ? vec3(0.36, 0.26, 0.18) : vertex.w < 1.5 ? vec3(0.20, 0.42, 0.22) : vec3(0.50, 0.48, 0.45);\n"
    "    paint *= 0.85 + 0.3 * fract(turn * 7.3);\n" // no two quite the same shade
    "    gl_Position = mvp * vec4(position, 1.0);\n"
    "}\n";

static const char *propFragmentShader =
    "#version 330\n"
    "in vec3 position;\n"
    "flat in vec3 paint;\n"
    "out vec4 color;\n"
    SHADE_GLSL
    "void main() {\n"
    "    vec3 normal = normalize(cross(dFdx(position), dFdy(position)));\n" // flat faces, so none are stored
    "    color = vec4(shade(paint, normal, position), 1.0);\n"
    "}\n";

// Adds a band of the shape made by spinning a line around the y axis. The outside is on
// the right when going from (radius0, y0) to (radius1, y1) with y upwards.
static int AddBand(MeshVertex *out, int sides, float radius0, float y0, float radius1, float y1, Surface surface) {
    int n = 0;
    for (int i = 0; i < sides; i++) {
        float a = i * 2 * PI / sides, b = (i + 1) * 2 * PI / sides;
        MeshVertex a0 = {radius0 * cosf(a), y0, radius0 * sinf(a), surface}, a1 = {radius1 * cosf(a), y1, radius1 * sinf(a), surface};
        MeshVertex b0 = {radius0 * cosf(b), y0, radius0 * sinf(b), surface}, b1 = {radius1 * cosf(b), y1, radius1 * sinf(b), surface};
        if (radius0 > 0) { out[n++] = b0; out[n++] = a0; out[n++] = a1; }
        if (radius1 > 0) { out[n++] = b0; out[n++] = a1; out[n++] = b1; }
    }
    return n;
}

static int BuildTree(MeshVertex *v) {
    int n = AddBand(v, 5, TRUNK_RADIUS, 0, TRUNK_RADIUS * 0.7f, 0.4f, BARK);
    static const float cones[3][3] = {{0.24f, 0.27f, 0.62f}, {0.19f, 0.47f, 0.82f}, {0.13f, 0.68f, 1}}; // radius, bottom, top
    for (int i = 0; i < 3; i++) {
        n += AddBand(v + n, 7, 0, cones[i][1] + 0.03f, cones[i][0], cones[i][1], LEAF); // underside
        n += AddBand(v + n, 7, cones[i][0], cones[i][1], 0, cones[i][2], LEAF);
    }
    return n;
}

// PropsGround uses this same outline
static int BuildRock(MeshVertex *v) {
    int n = AddBand(v, 7, 0.9f, -1, 1, 0, STONE); // reaches down so slopes don't leave a gap
    n += AddBand(v + n, 7, 1, 0, ROCK_SHOULDER, ROCK_SHOULDER_HEIGHT, STONE);
    n += AddBand(v + n, 7, ROCK_SHOULDER, ROCK_SHOULDER_HEIGHT, 0, ROCK_HEIGHT, STONE);
    return n;
}

void PropsLoad(void) {
    propShader = LoadShaderFromMemory(propVertexShader, propFragmentShader);
    propMvpLoc = GetShaderLocation(propShader, "mvp");
    propSkyLoc = GetShaderLocation(propShader, "sky");
    if (propMvpLoc < 0 || propSkyLoc < 0 || GetShaderLocationAttrib(propShader, "turn") < 0)
        TraceLog(LOG_FATAL, "PROPS: a shader did not compile, see the warnings above"); // exits

    for (int kind = 0; kind < PROP_KINDS; kind++) {
        Batch *batch = &batches[kind];
        MeshVertex vertices[MESH_MAX];
        batch->vertexCount = kind == PROP_TREE ? BuildTree(vertices) : BuildRock(vertices);
        batch->count = 0;
        batch->vao = rlLoadVertexArray();
        rlEnableVertexArray(batch->vao);
        batch->mesh = rlLoadVertexBuffer(vertices, batch->vertexCount * (int)sizeof(MeshVertex), false);
        rlSetVertexAttribute(0, 4, RL_FLOAT, false, sizeof(MeshVertex), 0);
        rlEnableVertexAttribute(0);
        batch->instances = rlLoadVertexBuffer(NULL, sizeof batch->queue, true);
        rlSetVertexAttribute(1, 4, RL_FLOAT, false, sizeof(Instance), offsetof(Instance, position)); // and size
        rlSetVertexAttribute(2, 1, RL_FLOAT, false, sizeof(Instance), offsetof(Instance, turn));
        for (int i = 1; i <= 2; i++) {
            rlEnableVertexAttribute(i);
            rlSetVertexAttributeDivisor(i, 1); // one per prop, not per vertex
        }
        rlDisableVertexArray();
    }
}

void PropsQueue(const Prop *props, int count, Vector3 eye) {
    for (int i = 0; i < count; i++) {
        Batch *batch = &batches[props[i].kind];
        if (batch->count == BATCH_MAX) continue;
        batch->queue[batch->count++] = (Instance){Vector3Subtract(props[i].position, eye), props[i].size, props[i].turn};
    }
}

void PropsDraw(Matrix viewProjection, Vector3 sky) {
    rlEnableShader(propShader.id);
    rlSetUniformMatrix(propMvpLoc, viewProjection);
    rlSetUniform(propSkyLoc, &sky, RL_SHADER_UNIFORM_VEC3, 1);
    for (int kind = 0; kind < PROP_KINDS; kind++) {
        Batch *batch = &batches[kind];
        if (batch->count == 0) continue;
        rlUpdateVertexBuffer(batch->instances, batch->queue, batch->count * (int)sizeof(Instance), 0);
        rlEnableVertexArray(batch->vao);
        rlDrawVertexArrayInstanced(0, batch->vertexCount, batch->count);
        batch->count = 0;
    }
}

void PropsUnload(void) {
    for (int kind = 0; kind < PROP_KINDS; kind++) {
        rlUnloadVertexArray(batches[kind].vao);
        rlUnloadVertexBuffer(batches[kind].mesh);
        rlUnloadVertexBuffer(batches[kind].instances);
    }
    UnloadShader(propShader);
}
