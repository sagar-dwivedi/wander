#include "terrain.h"
#include "deer.h"
#include "grass.h"
#include "noise.h"
#include "props.h"
#include "raymath.h"
#include "rlgl.h"
#include "shading.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>

#define SIDE (CHUNK_SIZE + 1) // vertices per side
#define GRID 32 // slots per side; must be a power of two
#define BUILD_SECONDS 0.001 // most time spent building land per frame
#define LOAD_SECONDS 0.025 // of building between updates of the loading screen
#define INDEX_COUNT (CHUNK_SIZE * CHUNK_SIZE * 6)
#define GL_SHORT 0x1402 // rlgl has no name for this one

// 8 bytes. The vertex shader works out x and z from the vertex number.
typedef struct {
    short height;                   // below 0 is under water
    unsigned char normalX, normalZ; // -1..1 stored as 0..255
    unsigned char canopy;           // tree cover above, 0..255
    unsigned char flowX, flowZ;     // the river's current, -1..1 stored as 0..255
    unsigned char unused;           // keeps each vertex 8 bytes; odd sizes draw slowly
} Vertex;

typedef struct {
    unsigned int vao, vbo; // 0 until the slot is first used
    int x, z;              // which chunk is in this slot, counted in chunks
    float low, high;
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
static int landOrigin, landShadowOrigin, landRipples;

#define RIPPLES 12
#define RIPPLE_SECONDS 4
static struct { float x, z, strength; double start; } ripples[RIPPLES]; // rings spreading on the water, reused in turn
static int nextRipple;

// --- Heights ----------------------------------------------------------------

void TerrainSeed(unsigned int seed) { NoiseSeed(seed); }

// Height of the land, including lake beds below 0. The offsets added to each
// Noise call only make sure that no two of them line up.
// river: also gives how far across the nearest river this is (negative on one bank), and how fast it runs, 0 to 1
typedef struct { float across, pace; } River;
static float LandShape(float x, float z, River *river) {
    // Bend the map, so nothing runs in straight or even waves
    float bentX = x + 90 * Noise(x / 400 + 11.3f, z / 400 + 47.1f);
    float bentZ = z + 90 * Noise(x / 400 + 83.7f, z / 400 + 29.9f);

    // Large regions: lakes where this is low, mountains where it's high, plains between
    float region = Noise(bentX / 1700 + 5.2f, bentZ / 1700 + 71.8f) + 0.35f * Noise(bentX / 700 + 61.4f, bentZ / 700 + 3.6f);
    float mountains = SmoothStep(0.06f, 0.42f, region), lakes = SmoothStep(-0.16f, -0.36f, region);

    float rough = 0.25f + 0.75f * SmoothStep(-0.3f, 0.3f, Noise(x / 900 + 19.1f, z / 900 + 88.2f)); // flat to rolling
    float hills = 0, amplitude = 26, frequency = 1 / 260.0f;
    for (int octave = 0; octave < 5; octave++) { // big hills first, then finer detail
        hills += amplitude * Noise(x * frequency + octave * 37.7f, z * frequency + octave * 91.3f);
        amplitude *= 0.42f;
        frequency *= 2.03f;
    }
    float height = 11 + hills * rough * (1 - 0.6f * lakes) - 32 * lakes;

    if (mountains > 0) {
        float ridges = 0, weight = 1;
        amplitude = 1;
        frequency = 1 / 620.0f;
        for (int octave = 0; octave < 5; octave++) { // crests where the noise crosses zero
            float n = 1 - 1.7f * fabsf(Noise(bentX * frequency + octave * 17.3f, bentZ * frequency + octave * 53.9f));
            n *= n;
            ridges += amplitude * n * weight;
            weight = Clamp(n * 1.6f, 0, 1); // crests are rugged, valleys stay smooth
            amplitude *= 0.45f;
            frequency *= 2.07f;
        }
        height += mountains * (25 + 115 * ridges);
    }

    // Rivers wind along the line where another noise crosses zero, and end at the mountains
    float across = 1100 * Noise(bentX / 1100 + 33.3f, bentZ / 1100 + 9.4f), distance = fabsf(across); // roughly, in units
    float valley = 0.9f * SmoothStep(130, 14, distance) * SmoothStep(0.35f, 0, mountains);
    float channel = SmoothStep(26, 5, distance) * SmoothStep(0.2f, 0, mountains);
    height = Lerp(height, fminf(height, 2.5f), valley);
    *river = (River){across, SmoothStep(26, 3, distance) * SmoothStep(0.2f, 0, mountains) * (1 - lakes)}; // lakes are still
    return Lerp(height, fminf(height, -4), channel);
}

static float LandHeight(float x, float z) {
    River river;
    return LandShape(x, z, &river);
}

// The current, from how far across the river the points 1 unit to each side are. It runs
// at right angles to that slope, so always along the river and never against itself.
static Vector2 Current(float west, float east, float north, float south, float pace) {
    return Vector2Scale(Vector2Normalize((Vector2){south - north, west - east}), pace);
}

// Height on the triangle that is drawn at (x, z), so feet and ground agree exactly.
// Points lower than the floor are raised to it first, as the vertex shader does for water.
static float TriangleHeight(float x, float z, float floor) {
    float fx = floorf(x), fz = floorf(z), u = x - fx, v = z - fz;
    float b = fmaxf(LandHeight(fx + 1, fz), floor), c = fmaxf(LandHeight(fx, fz + 1), floor);
    if (u + v <= 1) {
        float a = fmaxf(LandHeight(fx, fz), floor);
        return a + (b - a) * u + (c - a) * v;
    }
    float d = fmaxf(LandHeight(fx + 1, fz + 1), floor);
    return d + (c - d) * (1 - u) + (b - d) * (1 - v);
}

float TerrainHeight(float x, float z) { return TriangleHeight(x, z, 0); }
float TerrainBed(float x, float z) { return TriangleHeight(x, z, -INFINITY); }

// --- Shaders ----------------------------------------------------------------

static const char *vertexShader =
    "#version 330\n"
    "const int SIDE = " TO_STRING(CHUNK_SIZE) " + 1;\n"
    "layout(location = 0) in float steps;\n"
    "layout(location = 1) in vec2 slope;\n"
    "layout(location = 2) in float canopy;\n"
    "layout(location = 3) in vec2 flow;\n"
    "uniform mat4 mvp;\n"
    "uniform vec3 origin;\n" // chunk corner relative to the camera
    "out vec3 position;\n"   // relative to the camera
    "out float land;\n"
    "out vec2 normalXZ;\n"
    "out float cover;\n"
    "out vec2 current;\n"
    "void main() {\n"
    "    float height = steps / " TO_STRING(HEIGHT_STEPS) ".0;\n"
    "    land = height;\n"
    "    position = origin + vec3(gl_VertexID % SIDE, max(height, 0.0), gl_VertexID / SIDE);\n"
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
    "uniform float wind;\n"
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
    "        vec2 p = world * 2.0 + float(layer) * vec2(0.37, 0.61), cell = floor(p);\n"
    "        float clock = time * 1.4 + hash(vec3(cell, layer)) * 8.0, age = fract(clock);\n"
    "        vec3 drop = vec3(cell, floor(clock) + float(layer) * 57.0);\n"
    "        if (hash(drop) > daylight[8].y) continue;\n"
    "        vec2 from = p - cell - 0.35 - 0.3 * vec2(hash(drop + 7.3), hash(drop + 19.1));\n"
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
    "vec3 lakeBed(vec2 at, float depth, float sun) {\n" // sand and stones, lit through the moving surface
    "    vec4 fine = texture(noise, at / 4.0), mid = texture(noise, at / 32.0);\n"
    "    vec3 c = vec3(0.20, 0.158, 0.095) * (0.55 + 0.9 * fine.g) * mix(1.15, 0.6, smoothstep(0.45, 0.75, mid.g) * smoothstep(0.1, 0.8, depth));\n" // silt lies in patches
    "    vec2 cell = floor(at * 2.0), within = at * 2.0 - cell - 0.5;\n"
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
    "    c += SUNLIGHT * sun * pow(max(dot(bounce, SUN), 0.0), 300.0) * 5.0 * (1.0 - daylight[9].x);\n" // glitter, unless cloud hides the sun
    "    float lap = 0.05 + 0.03 * sin(time * 1.2 + ripple.r * 9.0);\n" // wavelets come and go at the edge
    "    float foam = smoothstep(lap * wind, 0.0, -land) * smoothstep(0.40, 0.62, ripple.g);\n"
    "    return mix(c, vec3(0.75) * light, foam * min(0.35 * wind, 0.6));\n"
    "}\n"
    "void main() {\n"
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
    "        vec3 c = water(waves, rainRings(world) + wadingRings(), waveB, sun);\n"
    "        c = mix(c, vec3(0.6) * fullLight(vec3(0.0, 1.0, 0.0), sun), smoothstep(0.70, 0.82, carried.g) * pace * 0.22);\n" // flecks of foam show the current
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

static void BuildChunk(Chunk *chunk, int chunkX, int chunkZ) {
    int originX = chunkX * CHUNK_SIZE, originZ = chunkZ * CHUNK_SIZE;

    // One extra height on every side, so slopes match across chunk edges
    float h[SIDE + 2][SIDE + 2];
    River rivers[SIDE + 2][SIDE + 2];
    for (int z = 0; z < SIDE + 2; z++)
        for (int x = 0; x < SIDE + 2; x++)
            h[z][x] = LandShape(originX + x - 1, originZ + z - 1, &rivers[z][x]);

    unsigned char canopy[SIDE * SIDE];
    PropsCanopy(chunkX, chunkZ, canopy);

    Vertex vertices[SIDE * SIDE];
    float low = INFINITY, high = 0;
    for (int z = 0; z < SIDE; z++) {
        for (int x = 0; x < SIDE; x++) {
            float y = h[z + 1][x + 1];
            Vector3 normal = Vector3Normalize((Vector3){
                h[z + 1][x] - h[z + 1][x + 2], 2, h[z][x + 1] - h[z + 2][x + 1]});
            Vector2 flow = Current(rivers[z + 1][x].across, rivers[z + 1][x + 2].across, rivers[z][x + 1].across, rivers[z + 2][x + 1].across, rivers[z + 1][x + 1].pace);
            vertices[z * SIDE + x] = (Vertex){PackHeight(y), PackNormal(normal.x), PackNormal(normal.z), canopy[z * SIDE + x], PackNormal(flow.x), PackNormal(flow.y), 0};
            low = fminf(low, fmaxf(y, 0));
            high = fmaxf(high, y);
        }
    }

    chunk->x = chunkX;
    chunk->z = chunkZ;
    chunk->low = low;
    chunk->high = high;
    chunk->propCount = 0;
    int cells = CHUNK_SIZE / PROP_CELL;
    for (int z = 0; z < cells; z++)
        for (int x = 0; x < cells; x++)
            if (PropInCell(chunkX * cells + x, chunkZ * cells + z, &chunk->props[chunk->propCount])) chunk->propCount++;
    if (chunk->vao) {
        rlUpdateVertexBuffer(chunk->vbo, vertices, sizeof vertices, 0);
        return;
    }
    chunk->vbo = rlLoadVertexBuffer(vertices, sizeof vertices, true);
    chunk->vao = rlLoadVertexArray();
    rlEnableVertexArray(chunk->vao);
    SetVertexLayout(chunk->vbo, 0, 0);
    rlEnableVertexBufferElement(sharedIndices);
    rlDisableVertexArray();
}

static unsigned int LoadIndices(void) {
    unsigned short indices[INDEX_COUNT], *index = indices;
    for (int z = 0; z < CHUNK_SIZE; z++) {
        for (int x = 0; x < CHUNK_SIZE; x++) {
            int a = z * SIDE + x, b = a + SIDE; // a is this row, b the next
            *index++ = a;     *index++ = b; *index++ = a + 1;
            *index++ = a + 1; *index++ = b; *index++ = b + 1;
        }
    }
    // Loaded as a plain buffer because an index buffer can't be bound without a VAO
    return rlLoadVertexBuffer(indices, sizeof indices, false);
}

static int CompareOffsets(const void *a, const void *b) {
    const Offset *p = a, *q = b;
    return (p->x * p->x + p->z * p->z) - (q->x * q->x + q->z * q->z);
}

// Builds missing land around the eye, nearest first, until time runs out.
// Returns how many of the nearby chunks are ready, counting from the nearest.
static int BuildNearby(Vector3 eye, double seconds) {
    double start = GetTime();
    int eyeX = (int)floorf(eye.x / CHUNK_SIZE), eyeZ = (int)floorf(eye.z / CHUNK_SIZE);
    for (int i = 0; i < nearbyCount; i++) {
        int x = eyeX + nearby[i].x, z = eyeZ + nearby[i].z;
        Chunk *chunk = &chunks[z & (GRID - 1)][x & (GRID - 1)];
        if (chunk->vao && chunk->x == x && chunk->z == z) continue;
        BuildChunk(chunk, x, z);
        if (GetTime() - start > seconds) return i + 1;
    }
    return nearbyCount;
}

void TerrainLoad(Vector3 eye, void (*progress)(float done)) {
    double start = GetTime();
    if (progress) progress(0);
    ShadingLoad();
    GrassLoad();
    grassVao = rlLoadVertexArray();
    landShader = WorldShaderLoad("land", vertexShader, fragmentShader);
    landShadowShader = WorldShaderLoad("land shadow", vertexShader, SHADOW_FRAGMENT);
    landOrigin = GetShaderLocation(landShader.shader, "origin");
    landRipples = GetShaderLocation(landShader.shader, "ripples");
    landShadowOrigin = GetShaderLocation(landShadowShader.shader, "origin");
    sharedIndices = LoadIndices();
    PropsLoad();
    DeerLoad();

    nearbyCount = 0;
    for (int z = -VIEW_CHUNKS; z <= VIEW_CHUNKS; z++)
        for (int x = -VIEW_CHUNKS; x <= VIEW_CHUNKS; x++)
            if (x * x + z * z <= VIEW_CHUNKS * VIEW_CHUNKS) nearby[nearbyCount++] = (Offset){x, z};
    qsort(nearby, nearbyCount, sizeof *nearby, CompareOffsets);

    int ready;
    do {
        ready = BuildNearby(eye, progress ? LOAD_SECONDS : INFINITY);
        if (progress) progress((float)ready / nearbyCount);
    } while (ready < nearbyCount);
    TraceLog(LOG_INFO, "TERRAIN: %d chunks built in %.0f ms", nearbyCount, (GetTime() - start) * 1000);
}

// ponytail: builds on the main thread, at about 0.5 ms a chunk. Move to threads if chunks get much slower.
void TerrainUpdate(Vector3 eye) { BuildNearby(eye, BUILD_SECONDS); }

// Draws the chunks, trees and rocks that a view can see. Returns the number of chunks.
// Uses rlgl rather than DrawMesh, which re-sends the shader, material and
// matrices for every mesh. Here they are set once, then each chunk only needs its origin.
static int DrawVisible(Matrix mvp, Vector3 eye, Pass pass) {
    bool shadow = pass == PASS_SHADOW;
    Frustum view = FrustumFromMatrix(mvp);
    WorldShaderUse(shadow ? &landShadowShader : &landShader, mvp);
    int originLoc = shadow ? landShadowOrigin : landOrigin;

    int drawn = 0;
    for (int i = 0; i < GRID * GRID; i++) {
        const Chunk *chunk = &chunks[i / GRID][i % GRID];
        if (!chunk->vao) continue;
        Vector3 origin = {(float)(chunk->x * CHUNK_SIZE) - eye.x, -eye.y, (float)(chunk->z * CHUNK_SIZE) - eye.z};
        BoundingBox box = {{origin.x, origin.y + chunk->low, origin.z},
                           {origin.x + CHUNK_SIZE, origin.y + chunk->high, origin.z + CHUNK_SIZE}};
        // Branches and rocks can reach past the land's own box
        BoundingBox propBox = {Vector3SubtractValue(box.min, PROP_CELL), Vector3AddValue(box.max, PROP_CELL)};
        propBox.max.y = box.max.y + TREE_MAX_HEIGHT;
        if (!FrustumSeesBox(&view, propBox)) continue;
        PropsQueue(chunk->props, chunk->propCount, eye);
        if (!FrustumSeesBox(&view, box)) continue;
        rlSetUniform(originLoc, &origin, RL_SHADER_UNIFORM_VEC3, 1);
        rlEnableVertexArray(chunk->vao);
        rlDrawVertexArrayElements(0, INDEX_COUNT, 0);
        drawn++;
    }
    PropsDraw(mvp, pass);
    DeerDraw(mvp, shadow);
    return drawn;
}

// Distance from 0 to the nearest part of [start, start + length]
static float Gap(float start, float length) { return fmaxf(fmaxf(start, -start - length), 0); }

static void DrawGrass(Matrix mvp, Vector3 eye) {
    Frustum view = FrustumFromMatrix(mvp);
    GrassBegin(mvp);
    rlEnableVertexArray(grassVao);
    float dense = GrassReach(GRASS_SPARSE);
    int eyeX = (int)floorf(eye.x / CHUNK_SIZE), eyeZ = (int)floorf(eye.z / CHUNK_SIZE);
    int reach = GRASS_RANGE / CHUNK_SIZE + 1;
    for (int z = eyeZ - reach; z <= eyeZ + reach; z++) {
        for (int x = eyeX - reach; x <= eyeX + reach; x++) {
            const Chunk *chunk = &chunks[z & (GRID - 1)][x & (GRID - 1)];
            if (!chunk->vao || chunk->x != x || chunk->z != z || chunk->high <= 0) continue;
            Vector3 origin = {(float)(x * CHUNK_SIZE) - eye.x, -eye.y, (float)(z * CHUNK_SIZE) - eye.z};
            float distance = hypotf(Gap(origin.x, CHUNK_SIZE), Gap(origin.z, CHUNK_SIZE));
            BoundingBox box = {{origin.x - 1, origin.y + chunk->low - 1, origin.z - 1},
                               {origin.x + CHUNK_SIZE + 1, origin.y + chunk->high + 1, origin.z + CHUNK_SIZE + 1}};
            if (distance >= GRASS_RANGE || !FrustumSeesBox(&view, box)) continue;

            // A few plants all over the chunk
            GrassChunk(origin, NoiseHash(x, z, 3));
            SetVertexLayout(chunk->vbo, 0, 1);
            int standing = GrassStanding(distance);
            GrassDraw(0, SIDE * SIDE, 0, standing < GRASS_SPARSE ? standing : GRASS_SPARSE);

            // Many more in a circle around the camera, one row of points at a time
            if (distance >= dense) continue;
            for (int row = 0; row < CHUNK_SIZE; row++) {
                float dz = Gap(origin.z + row, 1);
                if (dz >= dense) continue;
                float half = sqrtf(dense * dense - dz * dz);
                int from = (int)Clamp(floorf(-half - origin.x), 0, CHUNK_SIZE), to = (int)Clamp(ceilf(half - origin.x), 0, CHUNK_SIZE);
                box.min.x = origin.x + from - 1;
                box.max.x = origin.x + to + 1;
                box.min.z = origin.z + row - 1;
                box.max.z = origin.z + row + 2;
                if (from >= to || !FrustumSeesBox(&view, box)) continue;
                int first = row * SIDE + from;
                SetVertexLayout(chunk->vbo, first, 1);
                GrassDraw(first, to - from, GRASS_SPARSE, GrassStanding(dz) - GRASS_SPARSE);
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

static void SendRipples(Vector3 eye) {
    Vector4 rings[RIPPLES];
    for (int i = 0; i < RIPPLES; i++) {
        float age = (float)(GetTime() - ripples[i].start);
        rings[i] = (Vector4){ripples[i].x - eye.x, ripples[i].z - eye.z, age, age < RIPPLE_SECONDS ? ripples[i].strength : 0};
    }
    rlEnableShader(landShader.shader.id);
    rlSetUniform(landRipples, rings, RL_SHADER_UNIFORM_VEC4, RIPPLES);
}

static bool WaterInView(Matrix mvp, Vector3 eye) {
    Frustum view = FrustumFromMatrix(mvp);
    for (int i = 0; i < GRID * GRID; i++) {
        const Chunk *chunk = &chunks[i / GRID][i % GRID];
        if (!chunk->vao || chunk->low > 0) continue;
        Vector3 corner = {(float)(chunk->x * CHUNK_SIZE) - eye.x, -eye.y, (float)(chunk->z * CHUNK_SIZE) - eye.z};
        if (FrustumSeesBox(&view, (BoundingBox){corner, {corner.x + CHUNK_SIZE, corner.y, corner.z + CHUNK_SIZE}})) return true;
    }
    return false;
}

int TerrainDraw(Vector3 eye) {
    // Draw relative to the camera: far from the origin, large coordinates would make the land shake
    Matrix look = rlGetMatrixModelview();
    look.m12 = look.m13 = look.m14 = 0;
    Matrix mvp = MatrixMultiply(look, rlGetMatrixProjection());

    rlDrawRenderBatchActive(); // anything raylib has queued goes first
    ShadingFrame(eye);
    DeerBuild(eye);
    DrawVisible(ShadowBegin(), eye, PASS_SHADOW);
    ShadowEnd();
    if (WaterInView(mvp, eye)) {
        DrawVisible(MirrorBegin(mvp, eye.y), eye, PASS_MIRROR);
        MirrorEnd();
        SendRipples(eye);
    }
    int drawn = DrawVisible(mvp, eye, PASS_PICTURE);
    DrawGrass(mvp, eye);
    SkyDraw(mvp); // last, so it only fills what nothing else covered
    rlDisableVertexArray();
    rlDisableShader();
    return drawn;
}

void TerrainUnload(void) {
    for (int i = 0; i < GRID * GRID; i++) {
        Chunk *chunk = &chunks[i / GRID][i % GRID];
        if (!chunk->vao) continue;
        rlUnloadVertexArray(chunk->vao);
        rlUnloadVertexBuffer(chunk->vbo);
        *chunk = (Chunk){0};
    }
    PropsUnload();
    DeerUnload();
    rlUnloadVertexBuffer(sharedIndices);
    UnloadShader(landShader.shader);
    UnloadShader(landShadowShader.shader);
    GrassUnload();
    rlUnloadVertexArray(grassVao);
    ShadingUnload();
}
