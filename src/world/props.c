#include "world/props.h"
#include "raymath.h"
#include "rlgl.h"
#include "sky/shading.h"
#include "world/land.h"
#include "world/noise.h"
#include <math.h>
#include <stddef.h>

#define LOG_RADIUS 0.065f // all shapes are for a size of 1
#define ROCK_SIDES 7
#define ROCK_SHOULDER 0.7f  // rocks slope gently inside this radius, steeply outside it
#define ROCK_SHOULDER_HEIGHT 0.5f
#define ROCK_HEIGHT 0.75f
#define ROCK_SUNK 0.15f
#define DETAIL_RANGE 120.0f // beyond this, simple shapes are drawn
#define SMALL_RANGE 320.0f  // bushes and logs are too small to see beyond this
#define NEAR_MAX 2048       // of each kind with full detail
#define FAR_MAX 24576       // of each kind with simple shapes
#define MESH_MAX 960    // vertices

// --- Placement --------------------------------------------------------------

static float Fraction(unsigned int bits) { return (bits & 1023) / 1024.0f; }

bool PropIsTree(PropKind kind) { return kind <= PROP_DEAD; }

static float TrunkRadius(PropKind kind) { return kind == PROP_PINE ? 0.045f : kind == PROP_BROADLEAF ? 0.05f : 0.038f; }

bool PropInCell(int cellX, int cellZ, Prop *prop) {
    unsigned int a = NoiseHash(cellX, cellZ, 1), b = NoiseHash(cellX, cellZ, 2);
    float x = (cellX + 0.15f + 0.7f * Fraction(a)) * PROP_CELL; // keeps neighbours apart
    float z = (cellZ + 0.15f + 0.7f * Fraction(a >> 10)) * PROP_CELL;
    float chance = Fraction(b), size = Fraction(b >> 10);

    float forest = SmoothStep(-0.05f, 0.3f, Noise(x / 140 + 500, z / 140 + 500));
    float treeChance = 0.02f + 0.83f * forest;
    if (chance > treeChance + 0.1f) return false; // most cells stop here, before the slower part

    float y = LandBed(x, z);
    if (y < 3) return false;
    float slopeX = LandBed(x + 1, z) - y, slopeZ = LandBed(x, z + 1) - y;
    bool steep = slopeX * slopeX + slopeZ * slopeZ > 0.5f; // about 35 degrees

    *prop = (Prop){.position = {x, y, z}, .turn = Fraction(a >> 20) * 2 * PI,
                   .width = 0.75f + 0.5f * Fraction(NoiseHash(cellX, cellZ, 5))};
    treeChance *= SmoothStep(TREE_LINE, TREE_LINE - 25, y); // forests thin out higher up
    if (!steep && y < TREE_LINE) {
        if (chance < treeChance) {
            unsigned int c = NoiseHash(cellX, cellZ, 4);
            float type = Fraction(c), age = Fraction(c >> 10);
            if (type < 0.05f) { // fallen
                prop->kind = PROP_LOG;
                prop->width = 1;
                prop->size = 3.5f + 3.5f * size;
                float dx = cosf(prop->turn) * prop->size / 2, dz = sinf(prop->turn) * prop->size / 2;
                // Lies from one end to the other, unless a hump or hollow would leave it buried or in the air
                float one = LandBed(x - dx, z - dz), other = LandBed(x + dx, z + dz), middle = (one + other) / 2;
                if (fminf(one, other) < 1 || fabsf(middle - y) > 0.6f) return false; // nor with an end in water
                prop->position.y = middle;
                prop->tilt = (other - one) / prop->size;
                return true;
            }
            // Broadleaf trees grow in the lowlands, in their own stands
            float broad = SmoothStep(32, 10, y) * SmoothStep(-0.15f, 0.2f, Noise(x / 90 + 200, z / 90 + 200));
            prop->kind = type < 0.09f ? PROP_DEAD : Fraction(c >> 20) < broad ? PROP_BROADLEAF : PROP_PINE;
            prop->size = age < 0.18f ? 3 + 3 * size : 7 + (TREE_MAX_HEIGHT - 7) * size; // some are young
            prop->position.y -= TrunkRadius(prop->kind) * prop->size * prop->width; // no gap under the trunk on a slope
            return true;
        }
        if (chance > treeChance + 0.1f) return false;
        if (chance > treeChance + 0.02f) { // on grass, more bushes than rocks
            prop->kind = PROP_BUSH;
            prop->size = 0.6f + 0.8f * size;
            prop->turn = atan2f(slopeZ, slopeX); // faces uphill and leans with the ground, so no side hangs in the air
            prop->tilt = hypotf(slopeX, slopeZ) * prop->width;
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

// --- Canopy -----------------------------------------------------------------

void PropsCanopy(int chunkX, int chunkZ, unsigned char *out) {
    enum { SIDE_POINTS = CHUNK_SIZE + 1, CELLS = CHUNK_SIZE / PROP_CELL };
    for (int i = 0; i < SIDE_POINTS * SIDE_POINTS; i++) out[i] = 0;
    // Neighbouring cells too, so shade carries across the chunk's edges
    for (int cz = -1; cz <= CELLS; cz++) {
        for (int cx = -1; cx <= CELLS; cx++) {
            Prop p;
            if (!PropInCell(chunkX * CELLS + cx, chunkZ * CELLS + cz, &p) || !PropIsTree(p.kind)) continue;
            float reach = p.size * p.width * (p.kind == PROP_BROADLEAF ? 0.55f : p.kind == PROP_PINE ? 0.45f : 0.12f);
            float darkest = p.kind == PROP_DEAD ? 90 : 255;
            float x = p.position.x - chunkX * CHUNK_SIZE, z = p.position.z - chunkZ * CHUNK_SIZE;
            for (int pz = (int)fmaxf(ceilf(z - reach), 0); pz <= (int)floorf(z + reach) && pz < SIDE_POINTS; pz++) {
                for (int px = (int)fmaxf(ceilf(x - reach), 0); px <= (int)floorf(x + reach) && px < SIDE_POINTS; px++) {
                    unsigned char shade = (unsigned char)(darkest * SmoothStep(reach, reach * 0.4f, hypotf(px - x, pz - z)));
                    if (shade > out[pz * SIDE_POINTS + px]) out[pz * SIDE_POINTS + px] = shade;
                }
            }
        }
    }
}

// --- Collision --------------------------------------------------------------

static int CellAt(float v) { return (int)floorf(v / PROP_CELL); }

// Props stay within reach of the cells touching the one we're in
float PropsTop(float x, float z, PropKind *kind) {
    float top = -INFINITY;
    for (int cz = CellAt(z) - 1; cz <= CellAt(z) + 1; cz++) {
        for (int cx = CellAt(x) - 1; cx <= CellAt(x) + 1; cx++) {
            Prop p;
            if (!PropInCell(cx, cz, &p)) continue;
            float dx = x - p.position.x, dz = z - p.position.z, here = -INFINITY;
            if (p.kind == PROP_LOG) {
                float along = dx * cosf(p.turn) + dz * sinf(p.turn), across = dz * cosf(p.turn) - dx * sinf(p.turn);
                float r = LOG_RADIUS * p.size;
                if (fabsf(along) < p.size / 2 && fabsf(across) < r)
                    here = p.position.y + along * p.tilt + r * 0.7f + sqrtf(r * r - across * across);
            } else if (p.kind == PROP_ROCK) {
                // Flat sides are nearer the middle than the corners are, so feet follow the sides rather than a circle
                float side = 2 * PI / ROCK_SIDES, off = remainderf(atan2f(dz, dx) - p.turn - side / 2, side);
                float d = hypotf(dx, dz) / (p.size * p.width) * cosf(off) / cosf(side / 2);
                if (d >= 1) continue;
                float h = d < ROCK_SHOULDER ? Lerp(ROCK_HEIGHT, ROCK_SHOULDER_HEIGHT, d / ROCK_SHOULDER)
                                            : Lerp(ROCK_SHOULDER_HEIGHT, 0, (d - ROCK_SHOULDER) / (1 - ROCK_SHOULDER));
                here = p.position.y + h * p.size;
            }
            if (here > top) top = here, *kind = p.kind;
        }
    }
    return top;
}

float PropsGround(float x, float z) {
    PropKind kind;
    return PropsTop(x, z, &kind);
}

Vector2 PropsPush(float x, float z, float radius) {
    Vector2 push = {0};
    for (int cz = CellAt(z) - 1; cz <= CellAt(z) + 1; cz++) {
        for (int cx = CellAt(x) - 1; cx <= CellAt(x) + 1; cx++) {
            Prop p;
            if (!PropInCell(cx, cz, &p) || !PropIsTree(p.kind)) continue;
            float dx = x + push.x - p.position.x, dz = z + push.y - p.position.z;
            float d = hypotf(dx, dz), reach = TrunkRadius(p.kind) * p.size * p.width + radius;
            if (d >= reach) continue;
            if (d < 0.001f) dx = d = 0.001f; // dead centre: any way out will do
            push.x += dx / d * (reach - d);
            push.y += dz / d * (reach - d);
        }
    }
    return push;
}

// --- Drawing ----------------------------------------------------------------

typedef enum { BARK, LEAF, STONE, BUSH, BROAD, DEADWOOD } Surface;

typedef struct { float x, y, z, surface; } MeshVertex;
typedef struct { Vector3 position; float size, turn, tilt, width; } Instance; // position is relative to the camera

typedef struct {
    unsigned int mesh;
    // One set for each pass. Refilling a buffer the graphics chip is still
    // reading makes the whole frame wait, so they can't share.
    unsigned int vao[PASSES], instances[PASSES];
    int vertexCount, count, capacity;
    Instance *queue;
} Batch;

static Batch batches[PROP_KINDS][2]; // full detail, then simple
static WorldShader propShader, propShadowShader;

static const char *propVertexShader =
    "#version 330\n"
    "layout(location = 0) in vec4 vertex;\n"
    "layout(location = 1) in vec4 place;\n"
    "layout(location = 2) in vec3 turnTiltWidth;\n"
    "uniform mat4 mvp;\n"
    "uniform float time;\n"
    "uniform float wind;\n"
    "out vec3 position;\n"
    "out vec3 shape;\n" // position on the prop itself, so its texture moves with it
    "flat out float surface;\n"
    "flat out float tint;\n"
    "void main() {\n"
    "    float turn = turnTiltWidth.x, s = sin(turn), c = cos(turn);\n"
    "    vec3 v = vec3(vertex.x * c - vertex.z * s, vertex.y, vertex.x * s + vertex.z * c);\n"
    "    v.xz *= turnTiltWidth.z;\n" // broader or slimmer
    "    shape = v * place.w;\n"
    "    position = place.xyz + shape;\n"
    "    if (vertex.w < 1.5 || (vertex.w > 3.5 && vertex.w < 4.5)) {\n" // wind bends trees, most at the top
    "        float bend = v.y * v.y * place.w * 0.018 * wind;\n"
    "        position.xz += bend * (vec2(0.82, 0.57) * (sin(time * 1.1 + turn) + 0.6)\n"
    "                              + vec2(-0.57, 0.82) * 0.4 * sin(time * 1.7 + turn * 3.0));\n" // and a little across the wind
    "    }\n"
    "    position.y += vertex.x * turnTiltWidth.y * place.w;\n" // a shear: a log lying along its x follows the slope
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
    "    vec3 normal = faceNormal(position);\n" // flat faces, so none are stored
    "    vec4 grain = texture(noise, (shape.xz + shape.y * vec2(0.7, 0.4)) / 3.0);\n"
    "    vec3 c = surface < 0.5 ? vec3(0.085, 0.055, 0.035)\n"
    "           : surface < 1.5 ? mix(vec3(0.022, 0.060, 0.022), vec3(0.060, 0.095, 0.028), tint)\n" // needles
    "           : surface < 2.5 ? mix(vec3(0.15, 0.14, 0.125), vec3(0.24, 0.22, 0.20), tint)\n" // stone
    "           : surface < 3.5 ? mix(vec3(0.040, 0.085, 0.022), vec3(0.100, 0.115, 0.035), tint) * (0.35 + 0.65 * smoothstep(0.0, 0.8, shape.y))\n"
    "           : surface < 4.5 ? mix(vec3(0.060, 0.120, 0.022), vec3(0.170, 0.160, 0.035), tint * tint)\n" // broad leaves, some turning
    "                           : vec3(0.20, 0.17, 0.135);\n" // dead wood
    "    c *= 0.45 + 1.1 * grain.g;\n"
    "    float inside = 1.0;\n"
    "    if (surface > 0.5 && surface < 1.5) {\n" // needles: rough, and dark towards the trunk
    "        normal = normalize(normal + (grain.rgb - 0.5) * 0.9);\n"
    "        inside = smoothstep(0.0, 1.6, length(shape.xz)) * 0.6 + 0.4;\n"
    "    }\n"
    "    if (surface > 2.5 && surface < 4.5) normal = normalize(normal + (grain.rgb - 0.5) * 1.4);\n" // leafy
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

// A tapering round beam from a to b
static int AddLimb(MeshVertex *v, int sides, Vector3 a, Vector3 b, float radiusA, float radiusB, Surface surface) {
    Vector3 axis = Vector3Normalize(Vector3Subtract(b, a));
    Vector3 helper = fabsf(axis.y) < 0.9f ? (Vector3){0, 1, 0} : (Vector3){1, 0, 0};
    Vector3 u = Vector3Normalize(Vector3CrossProduct(helper, axis)), w = Vector3CrossProduct(u, axis);
    int n = AddBand(v, sides, radiusA, 0, radiusB, Vector3Distance(a, b), surface);
    for (int i = 0; i < n; i++) { // turn the upright shape to point along the axis
        Vector3 at = Vector3Add(a, Vector3Add(Vector3Scale(u, v[i].x), Vector3Add(Vector3Scale(axis, v[i].y), Vector3Scale(w, v[i].z))));
        v[i].x = at.x, v[i].y = at.y, v[i].z = at.z;
    }
    return n;
}

// A rounded clump with an uneven outline
static int AddLump(MeshVertex *v, int sides, Vector3 centre, float r, float phase, Surface surface) {
    int n = AddBand(v, sides, r * 0.6f, -r * 0.8f, r, 0, surface);
    n += AddBand(v + n, sides, r, 0, r * 0.75f, r * 0.65f, surface);
    n += AddBand(v + n, sides, r * 0.75f, r * 0.65f, 0, r, surface);
    for (int k = 0; k < n; k++) {
        float bump = 1 + 0.16f * sinf(v[k].x / r * 6 + phase) * cosf(v[k].z / r * 7 + v[k].y / r * 4);
        v[k].x = v[k].x * bump + centre.x;
        v[k].y = v[k].y * bump + centre.y;
        v[k].z = v[k].z * bump + centre.z;
    }
    return n;
}

static int BuildBroadleaf(MeshVertex *v) {
    int n = AddLimb(v, 6, (Vector3){0, 0, 0}, (Vector3){0, 0.42f, 0}, 0.05f, 0.032f, BARK);
    static const float crown[5][4] = {{0, 0.74f, 0, 0.25f}, {0.2f, 0.60f, 0.06f, 0.18f}, {-0.18f, 0.62f, 0.13f, 0.19f},
                                      {-0.04f, 0.58f, -0.21f, 0.17f}, {0.05f, 0.88f, 0.05f, 0.14f}}; // x, y, z, radius
    for (int i = 1; i < 4; i++) n += AddLimb(v + n, 4, (Vector3){0, 0.34f, 0}, (Vector3){crown[i][0], crown[i][1], crown[i][2]}, 0.022f, 0.008f, BARK);
    for (int i = 0; i < 5; i++) n += AddLump(v + n, 7, (Vector3){crown[i][0], crown[i][1], crown[i][2]}, crown[i][3], (float)i, BROAD);
    return n;
}

static int BuildDead(MeshVertex *v) {
    int n = AddLimb(v, 5, (Vector3){0, 0, 0}, (Vector3){0.02f, 0.85f, 0}, 0.038f, 0.006f, DEADWOOD);
    static const float branch[5][4] = {{0.36f, 0.22f, 0.62f, 0.04f}, {0.48f, -0.18f, 0.66f, 0.10f}, {0.56f, 0.04f, 0.80f, -0.19f},
                                       {0.64f, -0.10f, 0.78f, -0.12f}, {0.30f, 0.10f, 0.40f, -0.14f}}; // from height; to x, y, z
    for (int i = 0; i < 5; i++)
        n += AddLimb(v + n, 4, (Vector3){0.01f, branch[i][0], 0}, (Vector3){branch[i][1], branch[i][2], branch[i][3]}, 0.014f, 0.003f, DEADWOOD);
    return n;
}

static int BuildLog(MeshVertex *v) { // lies along x; PropsGround uses the same outline
    Vector3 a = {-0.5f, LOG_RADIUS * 0.7f, 0}, b = {0.5f, LOG_RADIUS * 0.7f, 0};
    int n = AddLimb(v, 7, a, b, LOG_RADIUS, LOG_RADIUS, BARK);
    n += AddLimb(v + n, 7, b, (Vector3){0.501f, b.y, 0}, LOG_RADIUS, 0, DEADWOOD); // cut ends
    n += AddLimb(v + n, 7, a, (Vector3){-0.501f, a.y, 0}, LOG_RADIUS, 0, DEADWOOD);
    n += AddLimb(v + n, 4, (Vector3){0.1f, a.y, 0}, (Vector3){0.2f, a.y + 0.09f, 0.11f}, 0.02f, 0.008f, BARK); // a stub of branch
    return n;
}

// Far away, a tree is a few pixels wide and only its outline matters
static int BuildSimple(MeshVertex *v, PropKind kind) {
    switch (kind) {
        case PROP_PINE: return AddBand(v, 5, 0.25f, 0.16f, 0, 1, LEAF);
        case PROP_BROADLEAF: {
            int n = AddLimb(v, 3, (Vector3){0, 0, 0}, (Vector3){0, 0.5f, 0}, 0.04f, 0.03f, BARK);
            n += AddBand(v + n, 6, 0, 0.40f, 0.34f, 0.67f, BROAD);
            return n + AddBand(v + n, 6, 0.34f, 0.67f, 0, 0.98f, BROAD);
        }
        case PROP_DEAD: return AddLimb(v, 3, (Vector3){0, 0, 0}, (Vector3){0, 0.85f, 0}, 0.038f, 0.006f, DEADWOOD);
        case PROP_LOG: return AddLimb(v, 4, (Vector3){-0.5f, LOG_RADIUS, 0}, (Vector3){0.5f, LOG_RADIUS, 0}, LOG_RADIUS, LOG_RADIUS, BARK);
        case PROP_ROCK: {
            int n = AddBand(v, 5, 0.9f, -2, 1, 0, STONE);
            return n + AddBand(v + n, 5, 1, 0, 0, ROCK_HEIGHT, STONE);
        }
        default: {
            int n = AddBand(v, 5, 0.9f, 0, 0.9f, 0.45f, BUSH);
            return n + AddBand(v + n, 5, 0.9f, 0.45f, 0, 1.1f, BUSH);
        }
    }
}

static int BuildPine(MeshVertex *v) {
    int n = AddBand(v, 5, 0.045f, 0, 0.032f, 0.4f, BARK);
    for (int i = 0; i < 6; i++) { // six layers, narrower towards the top
        float up = i / 6.0f;
        n += AddBranches(v + n, 0.25f * (1 - up) + 0.03f, 0.24f + 0.66f * up, 0.24f + 0.66f * up + 0.24f - 0.10f * up);
    }
    return n;
}

// PropsGround uses this same outline
static int BuildRock(MeshVertex *v) {
    int n = AddBand(v, ROCK_SIDES, 0.9f, -2, 1, 0, STONE); // reaches down so slopes don't leave a gap
    n += AddBand(v + n, ROCK_SIDES, 1, 0, ROCK_SHOULDER, ROCK_SHOULDER_HEIGHT, STONE);
    n += AddBand(v + n, ROCK_SIDES, ROCK_SHOULDER, ROCK_SHOULDER_HEIGHT, 0, ROCK_HEIGHT, STONE);
    return n;
}

// A few overlapping rounded lumps with uneven outlines
static int BuildBush(MeshVertex *v) {
    static const float lumps[4][4] = {{0, 0.35f, 0, 0.65f}, {0.5f, 0.25f, 0.15f, 0.48f}, {-0.35f, 0.25f, 0.42f, 0.5f}, {-0.2f, 0.22f, -0.5f, 0.46f}};
    int n = 0;
    for (int i = 0; i < 4; i++) n += AddLump(v + n, 8, (Vector3){lumps[i][0], lumps[i][1], lumps[i][2]}, lumps[i][3], (float)i, BUSH);
    return n;
}

static int BuildShape(MeshVertex *v, PropKind kind, bool simple) {
    static int (*const build[PROP_KINDS])(MeshVertex *) = {BuildPine, BuildBroadleaf, BuildDead, BuildLog, BuildRock, BuildBush};
    return simple ? BuildSimple(v, kind) : build[kind](v);
}

void PropsLoad(void) {
    propShader = WorldShaderLoad("prop", propVertexShader, propFragmentShader);
    propShadowShader = WorldShaderLoad("prop shadow", propVertexShader, SHADOW_FRAGMENT);

    for (int i = 0; i < PROP_KINDS * 2; i++) {
        PropKind kind = i / 2;
        bool simple = i % 2;
        Batch *batch = &batches[kind][simple];
        MeshVertex vertices[MESH_MAX];
        batch->vertexCount = BuildShape(vertices, kind, simple);
        batch->count = 0;
        batch->capacity = simple ? FAR_MAX : NEAR_MAX;
        int bytes = batch->capacity * (int)sizeof(Instance);
        batch->queue = MemAlloc(bytes);
        batch->mesh = rlLoadVertexBuffer(vertices, batch->vertexCount * (int)sizeof(MeshVertex), false);
        for (int pass = 0; pass < PASSES; pass++) {
            batch->vao[pass] = rlLoadVertexArray();
            rlEnableVertexArray(batch->vao[pass]);
            rlEnableVertexBuffer(batch->mesh);
            rlSetVertexAttribute(0, 4, RL_FLOAT, false, sizeof(MeshVertex), 0);
            rlEnableVertexAttribute(0);
            batch->instances[pass] = rlLoadVertexBuffer(NULL, bytes, true);
            rlSetVertexAttribute(1, 4, RL_FLOAT, false, sizeof(Instance), offsetof(Instance, position)); // and size
            rlSetVertexAttribute(2, 3, RL_FLOAT, false, sizeof(Instance), offsetof(Instance, turn)); // tilt and width
            for (int a = 1; a <= 2; a++) {
                rlEnableVertexAttribute(a);
                rlSetVertexAttributeDivisor(a, 1); // one per prop, not per vertex
            }
        }
        rlDisableVertexArray();
    }
}

void PropsQueue(const Prop *props, int count, Vector3 eye) {
    for (int i = 0; i < count; i++) {
        Vector3 at = Vector3Subtract(props[i].position, eye);
        float distance = at.x * at.x + at.z * at.z; // squared
        PropKind kind = props[i].kind;
        if ((kind == PROP_BUSH || kind == PROP_LOG) && distance > SMALL_RANGE * SMALL_RANGE) continue;
        Batch *batch = &batches[kind][distance > DETAIL_RANGE * DETAIL_RANGE];
        if (batch->count < batch->capacity) batch->queue[batch->count++] = (Instance){at, props[i].size, props[i].turn, props[i].tilt, props[i].width};
    }
}

void PropsDraw(Matrix mvp, Pass pass) {
    WorldShaderUse(pass == PASS_SHADOW ? &propShadowShader : &propShader, mvp);
    for (int i = 0; i < PROP_KINDS * 2; i++) {
        Batch *batch = &batches[i / 2][i % 2];
        if (batch->count == 0) continue;
        rlUpdateVertexBuffer(batch->instances[pass], batch->queue, batch->count * (int)sizeof(Instance), 0);
        rlEnableVertexArray(batch->vao[pass]);
        rlDrawVertexArrayInstanced(0, batch->vertexCount, batch->count);
        batch->count = 0;
    }
}

void PropsUnload(void) {
    for (int i = 0; i < PROP_KINDS * 2; i++) {
        Batch *batch = &batches[i / 2][i % 2];
        for (int pass = 0; pass < PASSES; pass++) {
            rlUnloadVertexArray(batch->vao[pass]);
            rlUnloadVertexBuffer(batch->instances[pass]);
        }
        rlUnloadVertexBuffer(batch->mesh);
        MemFree(batch->queue);
    }
    UnloadShader(propShader.shader);
    UnloadShader(propShadowShader.shader);
}
