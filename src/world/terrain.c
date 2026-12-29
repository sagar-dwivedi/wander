#include "world/terrain.h"
#include "raymath.h"
#include "rlgl.h"
#include "sky/shading.h"
#include "system/platform.h"
#include "world/grass.h"
#include "world/land.h"
#include "world/noise.h"
#include "world/props.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>

#define SIDE (CHUNK_SIZE + 1) // vertices per side
#define GRID 32 // slots per side; must be a power of two
#define BLOCKS (CHUNK_SIZE / BLOCK) // per side of a chunk; must be a power of two
#define BUILD_SECONDS 0.001 // most time spent building land per frame
#define LOAD_SECONDS 0.025 // of building between updates of the loading screen
#define INDEX_ROOM (2 * CHUNK_SIZE * CHUNK_SIZE * 6) // the coarser levels together need less than the finest
#define DEEPEST 1000 // units; no water is as deep
#define GL_SHORT 0x1402 // rlgl has no name for this one

// 8 bytes. The vertex shaders work out x and z from the vertex number.
typedef struct {
    short height;                   // below 0 is under water
    unsigned char normalX, normalZ; // -1..1 stored as 0..255
    unsigned char canopy;           // tree cover above, 0..255
    unsigned char flowX, flowZ;     // the river's current, -1..1 stored as 0..255
    unsigned char unused;           // keeps each vertex 8 bytes; odd sizes draw slowly
} Vertex;

// Far land is drawn with fewer triangles: one vertex in every "step", no nearer than "from".
// Grass and shadows end before the first of these, so they always lie on the full shape.
static struct { int step; float from; int first, count; } details[] = {
    {.step = 1, .from = 0}, {.step = 2, .from = 130}, {.step = 4, .from = 280}, {.step = 8, .from = 560}};
#define DETAILS ((int)(sizeof details / sizeof *details))
#define MOST_STRAY 0.002f // rough land keeps its detail until it moves less than this share of its distance: 2.5 pixels of 1440

typedef struct {
    unsigned int vao, vbo; // 0 until the slot is first used
    int x, z;              // which chunk is in this slot, counted in chunks
    float low, high;
    float detailFrom[DETAILS]; // how far away each level of detail will do
    float lowest[BLOCKS][BLOCKS], highest[BLOCKS][BLOCKS]; // ground in each block, below 0 under water
    Prop props[PROPS_PER_CHUNK];
    int propCount;
} Chunk;

// The grid wraps around: chunk (x, z) always lives in slot (x % GRID, z % GRID).
// Moving on overwrites the land furthest behind, so memory use never grows.
static Chunk chunks[GRID][GRID];
_Static_assert((GRID & (GRID - 1)) == 0 && 2 * VIEW_CHUNKS + 1 <= GRID, "GRID must be a power of two and wider than the view");

typedef struct { int x, z; } Offset;
static Offset nearby[GRID * GRID]; // every chunk in view, nearest first
static int nearbyCount;
static unsigned int grassVao; // reads land vertices as whole clumps of plants
static unsigned int sharedIndices; // every chunk has the same triangles
static WorldShader landShader, landShadowShader;
static int landOrigin, landShadowOrigin, landLowest, landShadowLowest, landRipples;

#define RIPPLES 12
#define RIPPLE_SECONDS 4
static struct { float x, z, strength; double start; } ripples[RIPPLES]; // rings spreading on the water, reused in turn
static int nextRipple;

// --- Shaders ----------------------------------------------------------------

static const char *vertexShader =
    "#version 330\n"
    "layout(location = 0) in float steps;\n"
    "layout(location = 1) in vec2 slope;\n"
    "layout(location = 2) in float canopy;\n"
    "layout(location = 3) in vec2 flow;\n"
    "uniform mat4 mvp;\n"
    "uniform vec3 origin;\n" // chunk corner relative to the camera
    "uniform float lowest;\n" // 0 lays water over land lower than that
    "out vec3 position;\n"   // relative to the camera
    "out float land;\n"
    "out vec2 normalXZ;\n"
    "out float cover;\n"
    "out vec2 current;\n"
    POINT_GLSL
    "void main() {\n"
    "    ivec2 place = pointPlace(gl_VertexID);\n"
    "    float height = steps / " TO_STRING(HEIGHT_STEPS) ".0;\n"
    "    land = height;\n"
    "    position = origin + vec3(place.x, max(height, lowest), place.y);\n"
    "    normalXZ = slope * 2.0 - 1.0;\n"
    "    cover = canopy;\n"
    "    current = flow * 2.0 - 1.0;\n"
    "    gl_Position = mvp * vec4(position, 1.0);\n"
    "}\n";

static const char *fragmentShader =
    "#version 330\n"
    "in vec3 position;\n"
    "in float land;\n"
    "in vec2 normalXZ;\n"
    "in float cover;\n"
    "in vec2 current;\n"
    "out vec4 color;\n"
    GROUND_GLSL
    SHADE_GLSL
    "uniform float wind, lowest;\n"
    "uniform mat4 mvp;\n"
    "uniform sampler2D mirror;\n" // the world upside down, as seen from here
    "vec3 reflection(vec3 bounce) {\n" // what lies that way; exact on still water, close enough on ripples
    "    vec4 at = mvp * vec4(bounce.x, -bounce.y, bounce.z, 0.0);\n"
    "    return unfinish(textureLod(mirror, at.xy / at.w * 0.5 + 0.5, 0.0).rgb);\n"
    "}\n"
    "float hash(vec3 p) {\n"
    "    p = fract(p * 0.1031);\n"
    "    p += dot(p, p.zyx + 31.32);\n"
    "    return fract((p.x + p.y) * p.z);\n"
    "}\n"
    "vec2 rainRings(vec2 world) {\n" // slopes of rings spreading from drops, one at a time in each half-unit square
    "    float near = 1.0 - smoothstep(12.0, 40.0, length(position));\n" // farther off they are too small to see
    "    vec2 slope = vec2(0.0);\n"
    "    if (daylight[8].y * near <= 0.0) return slope;\n"
    "    for (int layer = 0; layer < 3; layer++) {\n"
    "        vec2 p = world * 2.0 + float(layer) * vec2(0.37, 0.61), within = fract(p);\n"
    "        vec2 cell = mod(floor(p), " TO_STRING(EYE_WRAP) ".0 * 2.0);\n" // as for the stones in lakeBed
    "        float clock = time * 1.4 + hash(vec3(cell, layer)) * 8.0, age = fract(clock);\n"
    "        vec3 drop = vec3(cell, floor(clock) + float(layer) * 57.0);\n"
    "        if (hash(drop) > daylight[8].y) continue;\n"
    "        vec2 from = within - 0.35 - 0.3 * vec2(hash(drop + 7.3), hash(drop + 19.1));\n"
    "        float d = length(from), wave = d - age * 0.33;\n"
    "        slope += from / max(d, 0.01) * sin(wave * 70.0) * smoothstep(0.09, 0.0, abs(wave)) * (1.0 - age);\n"
    "    }\n"
    "    return slope * near * 0.5;\n"
    "}\n"
    "uniform vec4 ripples[" TO_STRING(RIPPLES) "];\n" // x and z from the camera, age, strength
    "vec2 wadingRings() {\n"
    "    vec2 slope = vec2(0.0);\n"
    "    for (int i = 0; i < " TO_STRING(RIPPLES) "; i++) {\n"
    "        float age = ripples[i].z;\n"
    "        vec2 from = position.xz - ripples[i].xy;\n"
    "        float d = length(from), wave = d - age * 1.3;\n"
    "        if (ripples[i].w <= 0.0 || abs(wave) > 0.9) continue;\n"
    "        float fade = 1.0 - age / " TO_STRING(RIPPLE_SECONDS) ".0;\n"
    "        slope += from / max(d, 0.05) * sin(wave * 9.0) * smoothstep(0.9, 0.0, abs(wave)) * fade * ripples[i].w;\n"
    "    }\n"
    "    return slope * 0.4;\n"
    "}\n"
    "float churned(float pattern) {\n" // white water where something has just plunged in
    "    float white = 0.0;\n"
    "    for (int i = 0; i < " TO_STRING(RIPPLES) "; i++) {\n"
    "        float age = ripples[i].z, wide = 0.6 + 0.9 * sqrt(age);\n"
    "        float d = length(position.xz - ripples[i].xy) + (pattern - 0.5) * 1.6;\n"
    "        white = max(white, smoothstep(0.45, 1.0, ripples[i].w) * smoothstep(wide, 0.0, d) * smoothstep(2.6, 0.0, age));\n"
    "    }\n"
    "    return smoothstep(0.75, 1.05, pattern + 0.6 * white) * min(white * 2.0, 1.0);\n"
    "}\n"
    "vec3 lakeBed(vec2 at, float depth, float sun) {\n" // sand and stones, lit through the moving surface
    "    vec4 fine = texture(noise, at / 4.0), mid = texture(noise, at / 32.0);\n"
    "    vec3 c = vec3(0.20, 0.158, 0.095) * (0.55 + 0.9 * fine.g) * mix(1.15, 0.6, smoothstep(0.45, 0.75, mid.g) * smoothstep(0.1, 0.8, depth));\n" // silt lies in patches
    "    vec2 cell = floor(at * 2.0), within = at * 2.0 - cell - 0.5;\n"
    "    cell = mod(cell, " TO_STRING(EYE_WRAP) ".0 * 2.0);\n" // the same stones on both sides of where the eye's position wraps
    "    float pick = hash(vec3(cell, 5.0)), size = 0.14 + 0.24 * hash(vec3(cell, 9.0));\n"
    "    vec2 off = (vec2(hash(vec3(cell, 13.0)), hash(vec3(cell, 17.0))) - 0.5) * (1.0 - 2.0 * size);\n"
    "    float r = length((within - off) * vec2(1.0, 1.25)) / size + (fine.r - 0.5) * 0.5;\n"
    "    float stone = step(0.72, pick) * smoothstep(1.0, 0.85, r) * smoothstep(45.0, 20.0, length(position));\n"
    "    c = mix(c, mix(vec3(0.055, 0.052, 0.045), vec3(0.17, 0.155, 0.13), fract(pick * 37.0)) * (1.25 - 0.6 * r), stone);\n"
    // Waves gather sunlight into a net of bright lines, sharpest a little way down
    "    float a = texture(noise, at / 4.0 + time * vec2(0.034, 0.021)).r, b = texture(noise, at / 4.0 + 0.37 - time * vec2(0.026, 0.035)).r;\n"
    "    float net = pow(1.0 - min(abs(a - b) * 3.0, 1.0), 5.0) * smoothstep(0.05, 0.5, depth) * smoothstep(5.0, 1.0, depth);\n"
    "    return c * (skyLight(vec3(0.0, 1.0, 0.0)) + SUNLIGHT * sun * max(SUN.y, 0.0) * (1.0 + (net * 1.7 - 0.3) * smoothstep(0.05, 0.5, depth) * (1.0 - daylight[9].x)));\n"
    "}\n"
    "vec3 water(vec2 waves, vec2 rings, vec4 ripple, float sun) {\n"
    "    vec3 normal = normalize(vec3(waves.x + rings.x, 1.0, waves.y + rings.y));\n"
    "    vec3 view = normalize(position), bounce = reflect(view, normal);\n"
    "    bounce.y = abs(bounce.y);\n"
    "    vec3 light = fullLight(vec3(0.0, 1.0, 0.0), sun);\n"
    "    vec3 down = refract(view, normal, 0.75);\n" // bends at the surface, so the bottom seems to sway
    "    vec3 clear = exp(land * 1.5 / -down.y * vec3(0.58, 0.34, 0.42));\n" // a lake lets green through deepest
    "    vec2 below = position.xz + eye - down.xz / down.y * min(-land, 8.0);\n"
    "    vec3 body = mix(vec3(0.014, 0.030, 0.027) * light, lakeBed(below, -land, sun), clear);\n"
    "    float shine = 0.02 + 0.98 * pow(1.0 - max(dot(-view, normal), 0.0), 5.0);\n"
    "    vec3 c = mix(body, reflection(bounce), shine) * (1.0 + clamp(dot(rings, vec2(0.8, 0.6)) * 2.0, -0.4, 0.8));\n" // rings catch the light on one side
    // Glitter, unless cloud hides the sun. Under the sun or moon itself: SUN never gets as low as they do
    "    c += SUNLIGHT * sun * pow(max(dot(bounce, daylight[7].y > 0.0 ? daylight[7] : daylight[10]), 0.0), 300.0) * 5.0 * (1.0 - daylight[9].x);\n"
    "    float lap = 0.05 + 0.03 * sin(time * 1.2 + ripple.r * 9.0);\n" // wavelets come and go at the edge
    "    float foam = smoothstep(lap * wind, 0.0, -land) * smoothstep(0.40, 0.62, ripple.g);\n"
    "    return mix(c, vec3(0.75) * light, foam * min(0.35 * wind, 0.6));\n"
    "}\n"
    // From below: the whole sky squeezed into a bright circle overhead, and around it the deep, mirrored
    "vec3 surfaceFromBelow(vec2 slope, float sun) {\n"
    "    vec3 view = normalize(position), normal = normalize(vec3(slope.x, -1.0, slope.y));\n"
    "    vec3 out_ = refract(view, normal, 1.333), deep = sea(reflect(view, normal));\n"
    "    if (out_.y <= 0.0) return deep;\n"
    "    vec3 above = skyColor(out_) + SUNLIGHT * sun * (6.0 * pow(max(dot(out_, SUN), 0.0), 150.0) + 0.5 * pow(max(dot(out_, SUN), 0.0), 12.0)) * (1.0 - daylight[9].x);\n"
    "    return mix(above, deep, 0.02 + 0.98 * pow(1.0 - out_.y, 5.0));\n"
    "}\n"
    "void main() {\n"
    "    if (land < 0.0 && lowest < 0.0) {\n" // the bottom, seen by a diver
    "        vec3 up = normalize(vec3(normalXZ.x, sqrt(max(1.0 - dot(normalXZ, normalXZ), 0.0)), normalXZ.y));\n"
    "        color = finish(haze(lakeBed(position.xz + eye, -land, sunShare(position, up)) * mix(0.5, 1.0, up.y) * exp(land * vec3(0.10, 0.05, 0.04)), position));\n"
    "        return;\n"
    "    }\n"
    "    vec2 world = position.xz + eye;\n"
    "    vec4 fine = texture(noise, world / 4.0), mid = texture(noise, world / 32.0), wide = texture(noise, world / 256.0);\n"
    "    vec4 waveA = texture(noise, world / 32.0 - time * vec2(0.014, 0.010)), waveB = texture(noise, world / 8.0 - time * vec2(0.030, 0.017));\n"
    "    vec3 normal = normalize(vec3(normalXZ.x, sqrt(max(1.0 - dot(normalXZ, normalXZ), 0.0)), normalXZ.y));\n"
    "    float sun = sunShare(position, normal);\n"
    "    if (land < 0.0) {\n"
    "        vec4 waveC = texture(noise, world / 4.0 - time * vec2(0.055, 0.050));\n"
    "        float gust = texture(noise, world / 256.0 - time * vec2(0.0125, 0.0088)).g;\n" // darker patches cross the lake
    "        vec2 waves = (waveA.ba + waveB.ba - 1.0) * 0.17 * wind + (waveC.ba - 0.5) * 0.16 * max(wind - 0.6, 0.0);\n"
    "        waves = waves * mix(0.45, 1.5, smoothstep(0.3, 0.7, gust));\n"
    // Ripples carried by the river. Two copies take turns: each drifts for a while, then starts again while unseen
    "        float beat = time / 2.4, first = fract(beat), second = fract(beat + 0.5), pace = length(current);\n"
    "        pace = smoothstep(0.03, 0.9, pace);\n" // still water is stored as almost, not exactly, 0
    "        vec4 carried = mix(texture(noise, world / 8.0 - current * first * 0.7 + floor(beat) * 0.37),\n"
    "                           texture(noise, world / 8.0 - current * second * 0.7 + floor(beat + 0.5) * 0.37 + 0.5), abs(first * 2.0 - 1.0));\n"
    "        waves = waves * (1.0 - 0.5 * pace) + (carried.ba - 0.5) * 0.5 * pace;\n"
    "        if (EYE_UNDER > 0.0) {\n"
    "            color = finish(haze(surfaceFromBelow(waves * 1.6 + rainRings(world) + wadingRings(), sun), position));\n"
    "            return;\n"
    "        }\n"
    "        vec3 c = water(waves, rainRings(world) + wadingRings(), waveB, sun);\n"
    "        c = mix(c, vec3(0.6) * fullLight(vec3(0.0, 1.0, 0.0), sun), smoothstep(0.70, 0.82, carried.g) * pace * 0.22);\n" // flecks of foam show the current
    "        c = mix(c, vec3(0.7) * fullLight(vec3(0.0, 1.0, 0.0), sun), churned(texture(noise, world / 1.5).g * 0.6 + waveC.g * 0.4) * 0.5);\n"
    "        color = finish(haze(c, position));\n"
    "        return;\n"
    "    }\n"
    "    float h = raggedHeight(land, mid, wide), rocky = rockiness(normal.y, h, mid);\n"
    "    float snowy = smoothstep(" TO_STRING(SNOW_LINE) ".0 - 8.0, " TO_STRING(SNOW_LINE) ".0 + 8.0, h) * smoothstep(0.60, 0.75, normal.y);\n"
    "    vec3 c = mix(vec3(0.44, 0.35, 0.21), grassColor(mid, wide), smoothstep(1.0, 3.0, h + (fine.r - 0.5) * 1.5));\n"
    "    c = mix(c, mix(vec3(0.13, 0.115, 0.10), vec3(0.23, 0.21, 0.185), mid.r), rocky);\n"
    "    float shaded = cover * (1.0 - rocky) * smoothstep(1.0, 3.0, h);\n"
    "    vec3 litter = mix(vec3(0.050, 0.032, 0.016), vec3(0.160, 0.100, 0.040), smoothstep(0.35, 0.70, fine.r * 0.6 + mid.g * 0.4));\n"
    "    c = mix(c, litter, shaded * 0.9);\n" // fallen leaves and needles under trees
    "    c *= (0.55 + 0.9 * fine.g) * (1.0 - 0.2 * shaded);\n"
    "    c *= mix(0.45, 1.0, smoothstep(0.0, 0.7, land));\n" // wet sand is darker
    "    c = mix(c, vec3(0.80, 0.84, 0.90), snowy);\n"
    "    normal = normalize(normal + vec3(fine.b - 0.5, 0.0, fine.a - 0.5) * mix(mix(0.5, 1.1, rocky), 0.25, snowy));\n"
    "    color = finish(haze(c * lightOn(normal, sun), position));\n"
    "}\n";

// --- Visibility -------------------------------------------------------------

typedef struct { Vector4 planes[6]; } Frustum;

// The six sides of the camera's view. A point is inside when, for every plane,
// x*px + y*py + z*pz + w >= 0.
static Frustum FrustumFromMatrix(Matrix m) {
    return (Frustum){{
        {m.m3 + m.m0, m.m7 + m.m4, m.m11 + m.m8, m.m15 + m.m12},  // left
        {m.m3 - m.m0, m.m7 - m.m4, m.m11 - m.m8, m.m15 - m.m12},  // right
        {m.m3 + m.m1, m.m7 + m.m5, m.m11 + m.m9, m.m15 + m.m13},  // bottom
        {m.m3 - m.m1, m.m7 - m.m5, m.m11 - m.m9, m.m15 - m.m13},  // top
        {m.m3 + m.m2, m.m7 + m.m6, m.m11 + m.m10, m.m15 + m.m14}, // near
        {m.m3 - m.m2, m.m7 - m.m6, m.m11 - m.m10, m.m15 - m.m14}, // far
    }};
}

static bool FrustumSeesBox(const Frustum *f, BoundingBox box) {
    for (int i = 0; i < 6; i++) {
        Vector4 p = f->planes[i];
        // If even the corner furthest along the plane is outside, the whole box is
        float x = p.x > 0 ? box.max.x : box.min.x;
        float y = p.y > 0 ? box.max.y : box.min.y;
        float z = p.z > 0 ? box.max.z : box.min.z;
        if (p.x * x + p.y * y + p.z * z + p.w < 0) return false;
    }
    return true;
}

// --- Chunks -----------------------------------------------------------------

static unsigned char PackNormal(float v) { return (unsigned char)((v * 0.5f + 0.5f) * 255 + 0.5f); }
static short PackHeight(float v) { return (short)lroundf(Clamp(v, -511, 511) * HEIGHT_STEPS); }

// Points the current VAO at a chunk's vertices. divisor 0 reads a new one for each
// corner of a triangle, 1 for each instance.
static void SetVertexLayout(unsigned int vbo, int first, int divisor) {
    int start = first * (int)sizeof(Vertex);
    rlEnableVertexBuffer(vbo);
    rlSetVertexAttribute(0, 1, GL_SHORT, false, sizeof(Vertex), start + (int)offsetof(Vertex, height));
    rlSetVertexAttribute(1, 2, RL_UNSIGNED_BYTE, true, sizeof(Vertex), start + (int)offsetof(Vertex, normalX));
    rlSetVertexAttribute(2, 1, RL_UNSIGNED_BYTE, true, sizeof(Vertex), start + (int)offsetof(Vertex, canopy));
    rlSetVertexAttribute(3, 2, RL_UNSIGNED_BYTE, true, sizeof(Vertex), start + (int)offsetof(Vertex, flowX));
    for (int i = 0; i < 4; i++) {
        rlEnableVertexAttribute(i);
        rlSetVertexAttributeDivisor(i, divisor);
    }
}

// The furthest the land moves when only one vertex in every "step" is used
static float Stray(const Vertex *vertices, int step) {
    // Water hides what lies deeper than this, but the shoreline must not move
#define HEIGHT(x, z) fmaxf(vertices[(z) * SIDE + (x)].height / (float)HEIGHT_STEPS, -1)
    float most = 0;
    for (int z = 0; z < CHUNK_SIZE; z += step) {
        for (int x = 0; x < CHUNK_SIZE; x += step) {
            float a = HEIGHT(x, z), b = HEIGHT(x + step, z), c = HEIGHT(x, z + step), d = HEIGHT(x + step, z + step);
            for (int dz = 0; dz <= step; dz++) {
                for (int dx = 0; dx <= step; dx++) {
                    float u = (float)dx / step, v = (float)dz / step;
                    float drawn = u + v <= 1 ? a + (b - a) * u + (c - a) * v : d + (c - d) * (1 - u) + (b - d) * (1 - v);
                    most = fmaxf(most, fabsf(HEIGHT(x + dx, z + dz) - drawn));
                }
            }
        }
    }
#undef HEIGHT
    return most;
}

// Works out everything about a chunk. Runs on any thread: it reads only what is fixed once
// loading starts (the seed, the noise pattern and the levels of detail), and writes only to its own chunk.
static void ShapeChunk(Chunk *chunk, int chunkX, int chunkZ, Vertex vertices[SIDE * SIDE]) {
    int originX = chunkX * CHUNK_SIZE, originZ = chunkZ * CHUNK_SIZE;

    // One extra height on every side, so slopes match across chunk edges
    float h[SIDE + 2][SIDE + 2];
    River rivers[SIDE + 2][SIDE + 2];
    for (int z = 0; z < SIDE + 2; z++)
        for (int x = 0; x < SIDE + 2; x++)
            h[z][x] = LandShape(originX + x - 1, originZ + z - 1, &rivers[z][x]);

    unsigned char canopy[SIDE * SIDE];
    PropsCanopy(chunkX, chunkZ, canopy);

    float low = INFINITY, high = 0;
    for (int z = 0; z < SIDE; z++) {
        for (int x = 0; x < SIDE; x++) {
            float y = h[z + 1][x + 1];
            Vector3 normal = Vector3Normalize((Vector3){
                h[z + 1][x] - h[z + 1][x + 2], 2, h[z][x + 1] - h[z + 2][x + 1]});
            Vector2 flow = LandCurrent(rivers[z + 1][x].across, rivers[z + 1][x + 2].across, rivers[z][x + 1].across, rivers[z + 2][x + 1].across, rivers[z + 1][x + 1].pace);
            vertices[z * SIDE + x] = (Vertex){PackHeight(y), PackNormal(normal.x), PackNormal(normal.z), canopy[z * SIDE + x], PackNormal(flow.x), PackNormal(flow.y), 0};
            low = fminf(low, fmaxf(y, 0));
            high = fmaxf(high, y);
        }
    }

    chunk->x = chunkX;
    chunk->z = chunkZ;
    chunk->low = low;
    chunk->high = high;
    for (int i = 0; i < DETAILS; i++) chunk->detailFrom[i] = fmaxf(details[i].from, Stray(vertices, details[i].step) / MOST_STRAY);
    for (int i = 0; i < BLOCKS * BLOCKS; i++) {
        float lowest = INFINITY, highest = -INFINITY;
        for (int k = 0; k < (BLOCK + 1) * (BLOCK + 1); k++) { // with the vertices shared with the next block
            float y = h[i / BLOCKS * BLOCK + k / (BLOCK + 1) + 1][i % BLOCKS * BLOCK + k % (BLOCK + 1) + 1];
            lowest = fminf(lowest, y);
            highest = fmaxf(highest, y);
        }
        chunk->lowest[i / BLOCKS][i % BLOCKS] = lowest;
        chunk->highest[i / BLOCKS][i % BLOCKS] = highest;
    }
    chunk->propCount = 0;
    int cells = CHUNK_SIZE / PROP_CELL;
    for (int z = 0; z < cells; z++)
        for (int x = 0; x < cells; x++)
            if (PropInCell(chunkX * cells + x, chunkZ * cells + z, &chunk->props[chunk->propCount])) chunk->propCount++;
}

// Where the graphics chip keeps a point of a chunk. POINT_GLSL is the way back.
static int PointNumber(int x, int z) {
    if (x == CHUNK_SIZE && z < CHUNK_SIZE) return CHUNK_SIZE * CHUNK_SIZE + z;
    if (z == CHUNK_SIZE) return CHUNK_SIZE * CHUNK_SIZE + CHUNK_SIZE + x;
    return (z / BLOCK * BLOCKS + x / BLOCK) * BLOCK * BLOCK + z % BLOCK * BLOCK + x % BLOCK;
}

// Hands a shaped chunk to the graphics chip, which only the main thread may do
static void UploadChunk(Chunk *chunk, const Vertex rows[SIDE * SIDE]) {
    Vertex vertices[SIDE * SIDE];
    const int bytes = sizeof vertices;
    for (int i = 0; i < SIDE * SIDE; i++) vertices[PointNumber(i % SIDE, i / SIDE)] = rows[i];
    if (chunk->vao) {
        rlUpdateVertexBuffer(chunk->vbo, vertices, bytes, 0);
        return;
    }
    chunk->vbo = rlLoadVertexBuffer(vertices, bytes, true);
    chunk->vao = rlLoadVertexArray();
    rlEnableVertexArray(chunk->vao);
    SetVertexLayout(chunk->vbo, 0, 0);
    rlEnableVertexBufferElement(sharedIndices);
    rlDisableVertexArray();
}

static unsigned short *AddTriangle(unsigned short *out, int a, int b, int c) {
    *out++ = (unsigned short)a, *out++ = (unsigned short)b, *out++ = (unsigned short)c;
    return out;
}

// The vertex "along" one side of a chunk and "in" from it
static int RimVertex(int side, int along, int in) {
    int x = side < 2 ? along : side == 2 ? in : CHUNK_SIZE - in;
    int z = side >= 2 ? along : side == 0 ? in : CHUNK_SIZE - in;
    return z * SIDE + x;
}

// The nearest coarse vertex to a fine one, off the edge of the chunk
static int Coarse(int along, int step) {
    int nearest = (along + step / 2) / step * step;
    return nearest < step ? step : nearest > CHUNK_SIZE - step ? CHUNK_SIZE - step : nearest;
}

// Triangles for every level of detail, one after another. All levels keep every vertex along
// the edge of the chunk, so neighbours at different levels meet without a gap.
static int BuildIndices(unsigned short *indices) {
    unsigned short *out = indices;
    for (int i = 0; i < DETAILS; i++) {
        int step = details[i].step, rim = step > 1 ? step : 0;
        details[i].first = (int)(out - indices);
        for (int z = rim; z < CHUNK_SIZE - rim; z += step) {
            for (int x = rim; x < CHUNK_SIZE - rim; x += step) {
                int a = z * SIDE + x, b = a + step * SIDE; // a is this row, b the next
                out = AddTriangle(out, a, b, a + step);
                out = AddTriangle(out, a + step, b, b + step);
            }
        }
        for (int side = 0; rim && side < 4; side++) { // from the fine edge to the coarse middle
            bool flip = side == 0 || side == 3; // so that all face up
            for (int along = 0; along < CHUNK_SIZE; along++) {
                int from = RimVertex(side, along + flip, 0), to = RimVertex(side, along + !flip, 0);
                int inFrom = RimVertex(side, Coarse(along + flip, step), step), inTo = RimVertex(side, Coarse(along + !flip, step), step);
                out = AddTriangle(out, from, to, inFrom);
                if (inFrom != inTo) out = AddTriangle(out, to, inTo, inFrom);
            }
        }
        details[i].count = (int)(out - indices) - details[i].first;
    }
    return (int)(out - indices);
}

static unsigned int LoadIndices(void) {
    unsigned short indices[INDEX_ROOM];
    int count = BuildIndices(indices);
    for (int i = 0; i < count; i++) indices[i] = (unsigned short)PointNumber(indices[i] % SIDE, indices[i] / SIDE);
    // Loaded as a plain buffer because an index buffer can't be bound without a VAO
    return rlLoadVertexBuffer(indices, count * (int)sizeof *indices, false);
}

static int CompareOffsets(const void *a, const void *b) {
    const Offset *p = a, *q = b;
    return (p->x * p->x + p->z * p->z) - (q->x * q->x + q->z * q->z);
}

#define BATCH 64 // most chunks shaped at once while loading
static struct { Chunk *chunk; int x, z; } jobs[BATCH];
static Vertex shaped[BATCH][SIDE * SIDE];

static void ShapeJob(void *unused, size_t i) {
    (void)unused;
    ShapeChunk(jobs[i].chunk, jobs[i].x, jobs[i].z, shaped[i]);
}

// Builds missing land around the eye, nearest first, until time runs out. Shapes up to "together"
// chunks at once, on as many cores. Returns how many of the nearby chunks are ready, counting from the nearest.
static int BuildNearby(Vector3 eye, double seconds, int together) {
    double start = GetTime();
    int eyeX = (int)floorf(eye.x / CHUNK_SIZE), eyeZ = (int)floorf(eye.z / CHUNK_SIZE), count = 0;
    for (int i = 0; i < nearbyCount; i++) {
        int x = eyeX + nearby[i].x, z = eyeZ + nearby[i].z;
        Chunk *chunk = &chunks[z & (GRID - 1)][x & (GRID - 1)];
        if (!chunk->vao || chunk->x != x || chunk->z != z) {
            jobs[count].chunk = chunk, jobs[count].x = x, jobs[count].z = z;
            count++;
        }
        if (count == 0 || (count < together && i < nearbyCount - 1)) continue;
        DoTogether(count, ShapeJob); // waits for them all
        for (int k = 0; k < count; k++) UploadChunk(jobs[k].chunk, shaped[k]);
        count = 0;
        if (GetTime() - start > seconds) return i + 1;
    }
    return nearbyCount;
}

void TerrainLoad(Vector3 eye, void (*progress)(float done)) {
    double start = GetTime();
    grassVao = rlLoadVertexArray();
    landShader = WorldShaderLoad("land", vertexShader, fragmentShader);
    landShadowShader = WorldShaderLoad("land shadow", vertexShader, SHADOW_FRAGMENT);
    landOrigin = GetShaderLocation(landShader.shader, "origin");
    landLowest = GetShaderLocation(landShader.shader, "lowest");
    landRipples = GetShaderLocation(landShader.shader, "ripples");
    landShadowOrigin = GetShaderLocation(landShadowShader.shader, "origin");
    landShadowLowest = GetShaderLocation(landShadowShader.shader, "lowest");
    sharedIndices = LoadIndices();

    nearbyCount = 0;
    for (int z = -VIEW_CHUNKS; z <= VIEW_CHUNKS; z++)
        for (int x = -VIEW_CHUNKS; x <= VIEW_CHUNKS; x++)
            if (x * x + z * z <= VIEW_CHUNKS * VIEW_CHUNKS) nearby[nearbyCount++] = (Offset){x, z};
    qsort(nearby, nearbyCount, sizeof *nearby, CompareOffsets);

    int ready;
    do {
        ready = BuildNearby(eye, progress ? LOAD_SECONDS : INFINITY, BATCH);
        if (progress) progress((float)ready / nearbyCount);
    } while (ready < nearbyCount);
    TraceLog(LOG_INFO, "TERRAIN: %d chunks built in %.0f ms", nearbyCount, (GetTime() - start) * 1000);
}

// ponytail: one chunk at a time, about 0.6 ms each. Raise "together" if chunks get much slower.
void TerrainUpdate(Vector3 eye) { BuildNearby(eye, BUILD_SECONDS, 1); }

static void SendRipples(Vector3 eye) {
    Vector4 rings[RIPPLES];
    for (int i = 0; i < RIPPLES; i++) {
        float age = (float)(GetTime() - ripples[i].start);
        rings[i] = (Vector4){ripples[i].x - eye.x, ripples[i].z - eye.z, age, age < RIPPLE_SECONDS ? ripples[i].strength : 0};
    }
    rlEnableShader(landShader.shader.id);
    rlSetUniform(landRipples, rings, RL_SHADER_UNIFORM_VEC4, RIPPLES);
}

// Distance from 0 to the nearest part of [start, start + length]
static float Gap(float start, float length) { return fmaxf(fmaxf(start, -start - length), 0); }

// Uses rlgl rather than DrawMesh, which re-sends the shader, material and
// matrices for every mesh. Here they are set once, then each chunk only needs its origin.
int TerrainDraw(Matrix mvp, Vector3 eye, bool shadow) {
    if (!shadow) SendRipples(eye);
    Frustum view = FrustumFromMatrix(mvp);
    WorldShaderUse(shadow ? &landShadowShader : &landShader, mvp);
    int originLoc = shadow ? landShadowOrigin : landOrigin, lowestLoc = shadow ? landShadowLowest : landLowest;
    // Under water the bottom is drawn, then the surface over it
    const float surface = 0, bottom = -DEEPEST;
    bool under = eye.y < 0;
    rlSetUniform(lowestLoc, under ? &bottom : &surface, RL_SHADER_UNIFORM_FLOAT, 1);

    int drawn = 0;
    for (int i = 0; i < GRID * GRID; i++) {
        const Chunk *chunk = &chunks[i / GRID][i % GRID];
        if (!chunk->vao) continue;
        Vector3 origin = {(float)(chunk->x * CHUNK_SIZE) - eye.x, -eye.y, (float)(chunk->z * CHUNK_SIZE) - eye.z};
        BoundingBox box = {{origin.x, origin.y + (under && chunk->low <= 0 ? bottom : chunk->low), origin.z},
                           {origin.x + CHUNK_SIZE, origin.y + chunk->high, origin.z + CHUNK_SIZE}};
        // Branches and rocks can reach past the land's own box
        BoundingBox propBox = {Vector3SubtractValue(box.min, PROP_CELL), Vector3AddValue(box.max, PROP_CELL)};
        propBox.max.y = box.max.y + TREE_MAX_HEIGHT;
        if (!FrustumSeesBox(&view, propBox)) continue;
        PropsQueue(chunk->props, chunk->propCount, eye);
        if (!FrustumSeesBox(&view, box)) continue;
        rlSetUniform(originLoc, &origin, RL_SHADER_UNIFORM_VEC3, 1);
        rlEnableVertexArray(chunk->vao);
        float distance = Vector3Length((Vector3){Gap(box.min.x, CHUNK_SIZE), Gap(box.min.y, chunk->high - chunk->low), Gap(box.min.z, CHUNK_SIZE)});
        int level = DETAILS - 1;
        while (distance < chunk->detailFrom[level]) level--;
        rlDrawVertexArrayElements(details[level].first, details[level].count, 0);
        drawn++;
        if (!under || shadow || chunk->low > 0) continue;
        rlSetUniform(lowestLoc, &surface, RL_SHADER_UNIFORM_FLOAT, 1);
        rlDisableBackfaceCulling();
        rlDrawVertexArrayElements(details[level].first, details[level].count, 0);
        rlEnableBackfaceCulling();
        rlSetUniform(lowestLoc, &bottom, RL_SHADER_UNIFORM_FLOAT, 1);
    }
    return drawn;
}

// Each block of points grows only as many plants as can be seen from its distance
void TerrainDrawGrass(Matrix mvp, Vector3 eye) {
    Frustum view = FrustumFromMatrix(mvp);
    GrassBegin(mvp);
    rlEnableVertexArray(grassVao);
    int eyeX = (int)floorf(eye.x / CHUNK_SIZE), eyeZ = (int)floorf(eye.z / CHUNK_SIZE);
    int reach = GRASS_RANGE / CHUNK_SIZE + 1;
    for (int z = eyeZ - reach; z <= eyeZ + reach; z++) {
        for (int x = eyeX - reach; x <= eyeX + reach; x++) {
            const Chunk *chunk = &chunks[z & (GRID - 1)][x & (GRID - 1)];
            if (!chunk->vao || chunk->x != x || chunk->z != z) continue;
            Vector3 origin = {(float)(x * CHUNK_SIZE) - eye.x, -eye.y, (float)(z * CHUNK_SIZE) - eye.z};
            GrassChunk(origin, NoiseHash(x, z, 3));
            for (int i = 0; i < BLOCKS * BLOCKS; i++) {
                int across = i % BLOCKS, down = i / BLOCKS;
                float low = chunk->lowest[down][across], high = chunk->highest[down][across];
                Vector3 corner = Vector3Add(origin, (Vector3){(float)(across * BLOCK), low, (float)(down * BLOCK)});
                int plants = GrassStanding(Vector3Length((Vector3){Gap(corner.x, BLOCK), Gap(corner.y - 1, high - low + 2), Gap(corner.z, BLOCK)}));
                BoundingBox box = {Vector3SubtractValue(corner, 1), Vector3Add(corner, (Vector3){BLOCK + 1, high - low + 1, BLOCK + 1})};
                if (!plants || high <= 0 || !FrustumSeesBox(&view, box)) continue;
                int first = i * BLOCK * BLOCK;
                SetVertexLayout(chunk->vbo, first, 1);
                GrassDraw(first, BLOCK * BLOCK, plants);
            }
        }
    }
    GrassEnd();
}

void TerrainRipple(float x, float z, float strength) {
    ripples[nextRipple].x = x, ripples[nextRipple].z = z;
    ripples[nextRipple].strength = strength;
    ripples[nextRipple].start = GetTime();
    nextRipple = (nextRipple + 1) % RIPPLES;
}

// Lowest ground in the block at (x, z), or -INFINITY where no land is loaded
static float LowestAt(float x, float z) {
    int blockX = (int)floorf(x / BLOCK), blockZ = (int)floorf(z / BLOCK);
    int chunkX = (int)floorf(x / CHUNK_SIZE), chunkZ = (int)floorf(z / CHUNK_SIZE);
    const Chunk *chunk = &chunks[chunkZ & (GRID - 1)][chunkX & (GRID - 1)];
    if (!chunk->vao || chunk->x != chunkX || chunk->z != chunkZ) return -INFINITY;
    return chunk->lowest[blockZ & (BLOCKS - 1)][blockX & (BLOCKS - 1)];
}

// Whether land rises above the straight line from the eye to water at (x, z). Never says so
// wrongly: it counts only the lowest ground in each block, less what simpler shapes far off may lose.
static bool Hidden(float x, float z, Vector3 eye) {
    float dx = x - eye.x, dz = z - eye.z, distance = hypotf(dx, dz);
    float corner = distance + BLOCK * 0.71f; // the far corner of the water's block, the last part to be hidden
    for (float at = BLOCK; at < distance; at += BLOCK) {
        float lowest = LowestAt(eye.x + dx * at / distance, eye.z + dz * at / distance);
        if (lowest - MOST_STRAY * at > eye.y * (1 - at / corner)) return true;
    }
    return false;
}

static bool WaterShows(const Chunk *chunk, Vector3 eye) {
    float half = BLOCK / 2.0f;
    for (int z = 0; z < BLOCKS; z++) {
        for (int x = 0; x < BLOCKS; x++) {
            int cornerX = chunk->x * CHUNK_SIZE + x * BLOCK, cornerZ = chunk->z * CHUNK_SIZE + z * BLOCK;
            if (chunk->lowest[z][x] < 0 && !Hidden(cornerX + half, cornerZ + half, eye)) return true;
        }
    }
    return false;
}

bool TerrainWaterInView(Matrix mvp, Vector3 eye) {
    Frustum view = FrustumFromMatrix(mvp);
    for (int i = 0; i < GRID * GRID; i++) {
        const Chunk *chunk = &chunks[i / GRID][i % GRID];
        if (!chunk->vao || chunk->low > 0) continue;
        Vector3 corner = {(float)(chunk->x * CHUNK_SIZE) - eye.x, -eye.y, (float)(chunk->z * CHUNK_SIZE) - eye.z};
        if (FrustumSeesBox(&view, (BoundingBox){corner, {corner.x + CHUNK_SIZE, corner.y, corner.z + CHUNK_SIZE}}) && WaterShows(chunk, eye)) return true;
    }
    return false;
}

void TerrainUnload(void) {
    for (int i = 0; i < GRID * GRID; i++) {
        Chunk *chunk = &chunks[i / GRID][i % GRID];
        if (!chunk->vao) continue;
        rlUnloadVertexArray(chunk->vao);
        rlUnloadVertexBuffer(chunk->vbo);
        *chunk = (Chunk){0};
    }
    rlUnloadVertexBuffer(sharedIndices);
    UnloadShader(landShader.shader);
    UnloadShader(landShadowShader.shader);
    rlUnloadVertexArray(grassVao);
}
