#include "terrain.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>

#define SIDE (CHUNK_SIZE + 1) // vertices per side
#define GRID 32 // slots per side; must be a power of two
#define BUILD_SECONDS 0.001 // most time spent building land per frame
#define INDEX_COUNT (CHUNK_SIZE * CHUNK_SIZE * 6)
#define HEIGHT_STEPS 64 // heights are stored in 1/64ths, so must stay within +-511
#define GL_SHORT 0x1402 // rlgl has no name for this one

// 4 bytes. The vertex shader works out x and z from the vertex number.
typedef struct {
    short height;                   // below 0 is under water
    unsigned char normalX, normalZ; // -1..1 stored as 0..255
} Vertex;

typedef struct {
    unsigned int vao, vbo; // 0 until the slot is first used
    int x, z;              // which chunk is in this slot, counted in chunks
    float low, high;
} Chunk;

// The grid wraps around: chunk (x, z) always lives in slot (x % GRID, z % GRID).
// Moving on overwrites the land furthest behind, so memory use never grows.
static Chunk chunks[GRID][GRID];
_Static_assert((GRID & (GRID - 1)) == 0 && 2 * VIEW_CHUNKS + 1 <= GRID, "GRID must be a power of two and wider than the view");

typedef struct { int x, z; } Offset;
static Offset nearby[GRID * GRID]; // every chunk in view, nearest first
static int nearbyCount;
static unsigned int sharedIndices; // every chunk has the same triangles
static Shader shader;
static int mvpLoc, originLoc, skyLoc;
static unsigned int worldSeed = 1;

// --- Noise ------------------------------------------------------------------

// Dot product of (dx, dz) with a pseudo-random direction fixed to a grid corner
static float Corner(int ix, int iz, float dx, float dz) {
    static const float dirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
        {0.7071f, 0.7071f}, {-0.7071f, 0.7071f}, {0.7071f, -0.7071f}, {-0.7071f, -0.7071f},
    };
    unsigned int h = worldSeed ^ ((unsigned int)ix * 374761393u) ^ ((unsigned int)iz * 668265263u);
    h = (h ^ (h >> 16)) * 0x85ebca6bu; // mix well, or similar seeds give related worlds
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    h ^= h >> 16;
    return dirs[h & 7][0] * dx + dirs[h & 7][1] * dz;
}

static float Smooth(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }

// Smooth 2D gradient noise, roughly -0.7 to 0.7
static float Noise(float x, float z) {
    float fx = floorf(x), fz = floorf(z);
    int ix = (int)fx, iz = (int)fz;
    float dx = x - fx, dz = z - fz, u = Smooth(dx);
    float near = Lerp(Corner(ix, iz, dx, dz), Corner(ix + 1, iz, dx - 1, dz), u);
    float far = Lerp(Corner(ix, iz + 1, dx, dz - 1), Corner(ix + 1, iz + 1, dx - 1, dz - 1), u);
    return Lerp(near, far, Smooth(dz));
}

void TerrainSeed(unsigned int seed) { worldSeed = seed; }

// Height of the land, including lake beds below 0
static float LandHeight(float x, float z) {
    float height = 6, amplitude = 75, frequency = 1 / 220.0f;
    for (int octave = 0; octave < 6; octave++) { // big hills first, then finer detail
        height += amplitude * Noise(x * frequency + octave * 37.7f, z * frequency + octave * 91.3f);
        amplitude *= 0.45f;
        frequency *= 2;
    }
    return height;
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

#define STRING(x) #x
#define TO_STRING(x) STRING(x)

static const char *vertexShader =
    "#version 330\n"
    "const int SIDE = " TO_STRING(CHUNK_SIZE) " + 1;\n"
    "layout(location = 0) in float steps;\n"
    "layout(location = 1) in vec2 slope;\n"
    "uniform mat4 mvp;\n"
    "uniform vec3 origin;\n" // chunk corner relative to the camera
    "out vec3 position;\n"   // relative to the camera
    "out float land;\n"
    "out vec2 normalXZ;\n"
    "void main() {\n"
    "    float height = steps / " TO_STRING(HEIGHT_STEPS) ".0;\n"
    "    land = height;\n"
    "    position = origin + vec3(gl_VertexID % SIDE, max(height, 0.0), gl_VertexID / SIDE);\n"
    "    normalXZ = slope * 2.0 - 1.0;\n"
    "    gl_Position = mvp * vec4(position, 1.0);\n"
    "}\n";

static const char *fragmentShader =
    "#version 330\n"
    "in vec3 position;\n"
    "in float land;\n"
    "in vec2 normalXZ;\n"
    "uniform vec3 sky;\n"
    "out vec4 color;\n"
    "void main() {\n"
    "    float h = land;\n"
    "    vec3 normal = normalize(vec3(normalXZ.x, sqrt(max(1.0 - dot(normalXZ, normalXZ), 0.0)), normalXZ.y));\n"
    "    vec3 rock = vec3(0.47, 0.44, 0.40);\n"
    "    vec3 c = mix(vec3(0.84, 0.77, 0.55), vec3(0.35, 0.57, 0.26), smoothstep(1.0, 3.0, h));\n" // sand to grass
    "    c = mix(c, rock, smoothstep(17.0, 23.0, h));\n"
    "    c = mix(c, vec3(0.94, 0.96, 0.97), smoothstep(30.0, 34.0, h));\n" // snow
    "    c = mix(rock, c, smoothstep(0.70, 0.82, normal.y));\n"            // steep ground is bare rock
    "    if (h < 0.0) {\n"
    "        c = mix(vec3(0.25, 0.58, 0.72), vec3(0.10, 0.30, 0.52), smoothstep(0.0, 14.0, -h));\n" // deeper is darker
    "        normal = vec3(0.0, 1.0, 0.0);\n"
    "    }\n"
    "    float light = 0.4 + 0.6 * max(dot(normal, vec3(0.48, 0.72, 0.50)), 0.0);\n"
    "    float d = length(position) * 2.3 / float" TO_STRING(VIEW_DISTANCE) ";\n" // 0.5% of the land shows through at VIEW_DISTANCE
    "    color = vec4(mix(sky, c * light, exp(-d * d)), 1.0);\n"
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

static void BuildChunk(Chunk *chunk, int chunkX, int chunkZ) {
    int originX = chunkX * CHUNK_SIZE, originZ = chunkZ * CHUNK_SIZE;

    // One extra height on every side, so slopes match across chunk edges
    float h[SIDE + 2][SIDE + 2];
    for (int z = 0; z < SIDE + 2; z++)
        for (int x = 0; x < SIDE + 2; x++)
            h[z][x] = LandHeight(originX + x - 1, originZ + z - 1);

    Vertex vertices[SIDE * SIDE];
    float low = INFINITY, high = 0;
    for (int z = 0; z < SIDE; z++) {
        for (int x = 0; x < SIDE; x++) {
            float y = h[z + 1][x + 1];
            Vector3 normal = Vector3Normalize((Vector3){
                h[z + 1][x] - h[z + 1][x + 2], 2, h[z][x + 1] - h[z + 2][x + 1]});
            vertices[z * SIDE + x] = (Vertex){PackHeight(y), PackNormal(normal.x), PackNormal(normal.z)};
            low = fminf(low, fmaxf(y, 0));
            high = fmaxf(high, y);
        }
    }

    chunk->x = chunkX;
    chunk->z = chunkZ;
    chunk->low = low;
    chunk->high = high;
    if (chunk->vao) {
        rlUpdateVertexBuffer(chunk->vbo, vertices, sizeof vertices, 0);
        return;
    }
    chunk->vao = rlLoadVertexArray();
    rlEnableVertexArray(chunk->vao);
    chunk->vbo = rlLoadVertexBuffer(vertices, sizeof vertices, true);
    rlSetVertexAttribute(0, 1, GL_SHORT, false, sizeof(Vertex), offsetof(Vertex, height));
    rlEnableVertexAttribute(0);
    rlSetVertexAttribute(1, 2, RL_UNSIGNED_BYTE, true, sizeof(Vertex), offsetof(Vertex, normalX));
    rlEnableVertexAttribute(1);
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

// Builds missing land around the eye, nearest first, until time runs out
static void BuildNearby(Vector3 eye, double seconds) {
    double start = GetTime();
    int eyeX = (int)floorf(eye.x / CHUNK_SIZE), eyeZ = (int)floorf(eye.z / CHUNK_SIZE);
    for (int i = 0; i < nearbyCount; i++) {
        int x = eyeX + nearby[i].x, z = eyeZ + nearby[i].z;
        Chunk *chunk = &chunks[z & (GRID - 1)][x & (GRID - 1)];
        if (chunk->vao && chunk->x == x && chunk->z == z) continue;
        BuildChunk(chunk, x, z);
        if (GetTime() - start > seconds) return;
    }
}

void TerrainLoad(Vector3 eye) {
    double start = GetTime();
    shader = LoadShaderFromMemory(vertexShader, fragmentShader);
    mvpLoc = GetShaderLocation(shader, "mvp");
    originLoc = GetShaderLocation(shader, "origin");
    skyLoc = GetShaderLocation(shader, "sky");
    // If either shader has an error, raylib swaps in its own, which lacks these
    if (mvpLoc < 0 || originLoc < 0 || skyLoc < 0)
        TraceLog(LOG_FATAL, "TERRAIN: a shader did not compile, see the warnings above"); // exits
    sharedIndices = LoadIndices();

    nearbyCount = 0;
    for (int z = -VIEW_CHUNKS; z <= VIEW_CHUNKS; z++)
        for (int x = -VIEW_CHUNKS; x <= VIEW_CHUNKS; x++)
            if (x * x + z * z <= VIEW_CHUNKS * VIEW_CHUNKS) nearby[nearbyCount++] = (Offset){x, z};
    qsort(nearby, nearbyCount, sizeof *nearby, CompareOffsets);

    BuildNearby(eye, INFINITY);
    TraceLog(LOG_INFO, "TERRAIN: %d chunks built in %.0f ms", nearbyCount, (GetTime() - start) * 1000);
}

// ponytail: builds on the main thread, at 0.14 ms a chunk. Move to threads if chunks get much slower.
void TerrainUpdate(Vector3 eye) { BuildNearby(eye, BUILD_SECONDS); }

// Uses rlgl rather than DrawMesh, which re-sends the shader, material and
// matrices for every mesh. Here they are set once, then each chunk only needs its origin.
int TerrainDraw(Vector3 eye, Color sky) {
    // Draw relative to the camera: far from the origin, large coordinates would make the land shake
    Matrix look = rlGetMatrixModelview();
    look.m12 = look.m13 = look.m14 = 0;
    Matrix mvp = MatrixMultiply(look, rlGetMatrixProjection());
    Frustum view = FrustumFromMatrix(mvp);
    Vector3 skyColor = {sky.r / 255.0f, sky.g / 255.0f, sky.b / 255.0f};

    rlDrawRenderBatchActive(); // anything raylib has queued goes first
    rlEnableShader(shader.id);
    rlSetUniformMatrix(mvpLoc, mvp);
    rlSetUniform(skyLoc, &skyColor, RL_SHADER_UNIFORM_VEC3, 1);

    int drawn = 0;
    for (int i = 0; i < GRID * GRID; i++) {
        const Chunk *chunk = &chunks[i / GRID][i % GRID];
        if (!chunk->vao) continue;
        Vector3 origin = {(float)(chunk->x * CHUNK_SIZE) - eye.x, -eye.y, (float)(chunk->z * CHUNK_SIZE) - eye.z};
        BoundingBox box = {{origin.x, origin.y + chunk->low, origin.z},
                           {origin.x + CHUNK_SIZE, origin.y + chunk->high, origin.z + CHUNK_SIZE}};
        if (!FrustumSeesBox(&view, box)) continue;
        rlSetUniform(originLoc, &origin, RL_SHADER_UNIFORM_VEC3, 1);
        rlEnableVertexArray(chunk->vao);
        rlDrawVertexArrayElements(0, INDEX_COUNT, 0);
        drawn++;
    }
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
    rlUnloadVertexBuffer(sharedIndices);
    UnloadShader(shader);
}
