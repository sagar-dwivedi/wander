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
#define BATCH_MAX 32768 // of each kind on screen; solid forest in view needs about 20000
#define MESH_MAX 600    // vertices

// --- Placement --------------------------------------------------------------

static float Fraction(unsigned int bits) { return (bits & 1023) / 1024.0f; }

bool PropInCell(int cellX, int cellZ, Prop *prop) {
    unsigned int a = NoiseHash(cellX, cellZ, 1), b = NoiseHash(cellX, cellZ, 2);
    float x = (cellX + 0.15f + 0.7f * Fraction(a)) * PROP_CELL; // keeps neighbours apart
    float z = (cellZ + 0.15f + 0.7f * Fraction(a >> 10)) * PROP_CELL;
    float chance = Fraction(b), size = Fraction(b >> 10);

    float forest = SmoothStep(-0.05f, 0.3f, Noise(x / 140 + 500, z / 140 + 500));
    float treeChance = 0.02f + 0.83f * forest;
    if (chance > treeChance + 0.1f) return false; // most cells stop here, before the slower part

    float y = TerrainBed(x, z);
    if (y < 3) return false;
    float slopeX = TerrainBed(x + 1, z) - y, slopeZ = TerrainBed(x, z + 1) - y;
    bool steep = slopeX * slopeX + slopeZ * slopeZ > 0.5f; // about 35 degrees

    *prop = (Prop){.position = {x, y, z}, .turn = Fraction(a >> 20) * 2 * PI};
    treeChance *= SmoothStep(TREE_LINE, TREE_LINE - 25, y); // forests thin out higher up
    if (!steep && y < TREE_LINE) {
        if (chance < treeChance) {
            prop->kind = PROP_TREE;
            prop->size = 7 + (TREE_MAX_HEIGHT - 7) * size;
            prop->position.y -= TRUNK_RADIUS * prop->size; // no gap under the trunk on a slope
            return true;
        }
        if (chance > treeChance + 0.1f) return false;
        if (chance > treeChance + 0.02f) { // on grass, more bushes than rocks
            prop->kind = PROP_BUSH;
            prop->size = 0.6f + 0.8f * size;
            return true;
        }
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

typedef enum { BARK, LEAF, STONE, BUSH } Surface;

typedef struct { float x, y, z, surface; } MeshVertex;
typedef struct { Vector3 position; float size, turn; } Instance; // position is relative to the camera

typedef struct {
    unsigned int mesh;
    // One set for the picture and one for shadows. Refilling a buffer the graphics
    // chip is still reading makes the whole frame wait, so they can't share.
    unsigned int vao[2], instances[2];
    int vertexCount, count;
    Instance queue[BATCH_MAX];
} Batch;

static Batch batches[PROP_KINDS];
static WorldShader propShader, propShadowShader;

static const char *propVertexShader =
    "#version 330\n"
    "layout(location = 0) in vec4 vertex;\n"
    "layout(location = 1) in vec4 place;\n"
    "layout(location = 2) in float turn;\n"
    "uniform mat4 mvp;\n"
    "uniform float time;\n"
    "out vec3 position;\n"
    "out vec3 shape;\n" // position on the prop itself, so its texture moves with it
    "flat out float surface;\n"
    "flat out float tint;\n"
    "void main() {\n"
    "    float s = sin(turn), c = cos(turn);\n"
    "    vec3 v = vec3(vertex.x * c - vertex.z * s, vertex.y, vertex.x * s + vertex.z * c);\n"
    "    shape = v * place.w;\n"
    "    position = place.xyz + shape;\n"
    "    if (vertex.w < 1.5) {\n" // wind bends trees, most at the top
    "        float bend = v.y * v.y * place.w * 0.018;\n"
    "        position.xz += bend * vec2(sin(time * 1.1 + turn) + 0.6, 0.6 * sin(time * 1.7 + turn * 3.0));\n"
    "    }\n"
    "    surface = vertex.w;\n"
    "    tint = fract(turn * 7.3);\n" // no two quite the same shade
    "    gl_Position = mvp * vec4(position, 1.0);\n"
    "}\n";

static const char *propFragmentShader =
    "#version 330\n"
    "in vec3 position;\n"
    "in vec3 shape;\n"
    "flat in float surface;\n"
    "flat in float tint;\n"
    "out vec4 color;\n"
    SHADE_GLSL
    "void main() {\n"
    "    vec3 normal = normalize(cross(dFdx(position), dFdy(position)));\n" // flat faces, so none are stored
    "    vec4 grain = texture(noise, (shape.xz + shape.y * vec2(0.7, 0.4)) / 3.0);\n"
    "    vec3 c = surface < 0.5 ? vec3(0.085, 0.055, 0.035)\n"
    "           : surface > 2.5 ? mix(vec3(0.040, 0.085, 0.022), vec3(0.100, 0.115, 0.035), tint) * (0.35 + 0.65 * smoothstep(0.0, 0.8, shape.y))\n" // dark underneath
    "           : surface < 1.5 ? mix(vec3(0.022, 0.060, 0.022), vec3(0.060, 0.095, 0.028), tint)\n"
    "                           : mix(vec3(0.15, 0.14, 0.125), vec3(0.24, 0.22, 0.20), tint);\n"
    "    c *= 0.45 + 1.1 * grain.g;\n"
    "    float inside = 1.0;\n"
    "    if (surface > 0.5 && surface < 1.5) {\n" // needles: rough, and dark towards the trunk
    "        normal = normalize(normal + (grain.rgb - 0.5) * 0.9);\n"
    "        inside = smoothstep(0.0, 1.6, length(shape.xz)) * 0.6 + 0.4;\n"
    "    }\n"
    "    if (surface > 2.5) normal = normalize(normal + (grain.rgb - 0.5) * 1.4);\n"
    "    color = finish(haze(c * lightOn(normal, sunShare(position, normal)) * inside, position));\n"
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

// A star shape instead of a circle, so the edge of each layer looks like branches
static int AddBranches(MeshVertex *v, float radius, float bottom, float top) {
    int n = AddBand(v, 14, 0, bottom + 0.05f, radius, bottom, LEAF); // underside
    n += AddBand(v + n, 14, radius, bottom, 0, top, LEAF);
    for (int i = 0; i < n; i++) {
        int point = (int)roundf(atan2f(v[i].z, v[i].x) * 7 / PI);
        if (point & 1) v[i].x *= 0.62f, v[i].z *= 0.62f, v[i].y += 0.02f * (v[i].y == bottom);
    }
    return n;
}

static int BuildTree(MeshVertex *v) {
    int n = AddBand(v, 5, TRUNK_RADIUS, 0, TRUNK_RADIUS * 0.7f, 0.4f, BARK);
    for (int i = 0; i < 6; i++) { // six layers, narrower towards the top
        float up = i / 6.0f;
        n += AddBranches(v + n, 0.25f * (1 - up) + 0.03f, 0.24f + 0.66f * up, 0.24f + 0.66f * up + 0.24f - 0.10f * up);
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

// A few overlapping rounded lumps with uneven outlines
static int BuildBush(MeshVertex *v) {
    static const float lumps[4][4] = {{0, 0.35f, 0, 0.65f}, {0.5f, 0.25f, 0.15f, 0.48f}, {-0.35f, 0.25f, 0.42f, 0.5f}, {-0.2f, 0.22f, -0.5f, 0.46f}};
    int n = 0;
    for (int i = 0; i < 4; i++) { // x, y, z, radius
        float r = lumps[i][3];
        int first = n;
        n += AddBand(v + n, 8, r * 0.6f, -r * 0.8f, r, 0, BUSH);
        n += AddBand(v + n, 8, r, 0, r * 0.75f, r * 0.65f, BUSH);
        n += AddBand(v + n, 8, r * 0.75f, r * 0.65f, 0, r, BUSH);
        for (int k = first; k < n; k++) {
            float bump = 1 + 0.16f * sinf(v[k].x * 9 + i) * cosf(v[k].z * 11 + v[k].y * 7);
            v[k].x = v[k].x * bump + lumps[i][0];
            v[k].y = v[k].y * bump + lumps[i][1];
            v[k].z = v[k].z * bump + lumps[i][2];
        }
    }
    return n;
}

void PropsLoad(void) {
    propShader = WorldShaderLoad("prop", propVertexShader, propFragmentShader);
    propShadowShader = WorldShaderLoad("prop shadow", propVertexShader, SHADOW_FRAGMENT);

    for (int kind = 0; kind < PROP_KINDS; kind++) {
        Batch *batch = &batches[kind];
        MeshVertex vertices[MESH_MAX];
        batch->vertexCount = kind == PROP_TREE   ? BuildTree(vertices)
                             : kind == PROP_ROCK ? BuildRock(vertices)
                                                 : BuildBush(vertices);
        batch->count = 0;
        batch->mesh = rlLoadVertexBuffer(vertices, batch->vertexCount * (int)sizeof(MeshVertex), false);
        for (int pass = 0; pass < 2; pass++) {
            batch->vao[pass] = rlLoadVertexArray();
            rlEnableVertexArray(batch->vao[pass]);
            rlEnableVertexBuffer(batch->mesh);
            rlSetVertexAttribute(0, 4, RL_FLOAT, false, sizeof(MeshVertex), 0);
            rlEnableVertexAttribute(0);
            batch->instances[pass] = rlLoadVertexBuffer(NULL, sizeof batch->queue, true);
            rlSetVertexAttribute(1, 4, RL_FLOAT, false, sizeof(Instance), offsetof(Instance, position)); // and size
            rlSetVertexAttribute(2, 1, RL_FLOAT, false, sizeof(Instance), offsetof(Instance, turn));
            for (int i = 1; i <= 2; i++) {
                rlEnableVertexAttribute(i);
                rlSetVertexAttributeDivisor(i, 1); // one per prop, not per vertex
            }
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

void PropsDraw(Matrix mvp, bool shadow) {
    WorldShaderUse(shadow ? &propShadowShader : &propShader, mvp);
    for (int kind = 0; kind < PROP_KINDS; kind++) {
        Batch *batch = &batches[kind];
        if (batch->count == 0) continue;
        rlUpdateVertexBuffer(batch->instances[shadow], batch->queue, batch->count * (int)sizeof(Instance), 0);
        rlEnableVertexArray(batch->vao[shadow]);
        rlDrawVertexArrayInstanced(0, batch->vertexCount, batch->count);
        batch->count = 0;
    }
}

void PropsUnload(void) {
    for (int kind = 0; kind < PROP_KINDS; kind++) {
        for (int pass = 0; pass < 2; pass++) {
            rlUnloadVertexArray(batches[kind].vao[pass]);
            rlUnloadVertexBuffer(batches[kind].instances[pass]);
        }
        rlUnloadVertexBuffer(batches[kind].mesh);
    }
    UnloadShader(propShader.shader);
    UnloadShader(propShadowShader.shader);
}
