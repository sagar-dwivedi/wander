// Run with: make test
#undef NDEBUG
#include "../src/actors/deer.c"
#include "../src/world/terrain.c" // the .c file, so chunk loading can be checked from inside
#include "../src/world/grass.c"
#include "../src/world/land.c"
#include "../src/world/noise.c"
#include "../src/system/profile.c"
#include "../src/world/props.c"
#include "../src/sky/shading.c"
#include "../src/world/world.c"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static float Random(int limit) { return (float)GetRandomValue(-limit, limit); }

static void TestHeights(void) {
    float low = INFINITY, high = -INFINITY;
    int plains = 0, peaks = 0;
    LandSeed(1);
    for (float x = -6000; x < 6000; x += 47.3f) {
        for (float z = -6000; z < 6000; z += 47.3f) {
            float h = PointHeight(x, z);
            assert(h == PointHeight(x, z));
            assert(fabsf(h - PointHeight(x + 0.01f, z)) < 0.1f); // no sheer drops
            low = fminf(low, h);
            high = fmaxf(high, h);
            plains += h > 3 && h < 25;
            peaks += h > SNOW_LINE;
        }
    }
    printf("heights %.0f to %.0f\n", low, high);
    assert(low < -15 && high > 150 && high < 400); // lakes and mountains, within what a vertex can store
    assert(plains > 10000 && peaks > 500);

    // Heights follow the drawn triangles: corners, then the middle of the edge they share
    for (int i = 0; i < 2000; i++) {
        float x = Random(5000), z = Random(5000);
        assert(LandBed(x, z) == PointHeight(x, z));
        assert(fabsf(LandBed(x + 0.5f, z + 0.5f) - (PointHeight(x + 1, z) + PointHeight(x, z + 1)) / 2) < 0.001f);
        assert(LandHeight(x, z) == fmaxf(PointHeight(x, z), 0));
    }

    // Still smooth a very long way from the start
    for (float x = 1000000; x < 1000500; x += 0.25f)
        assert(fabsf(LandHeight(x, -x) - LandHeight(x + 0.25f, -x)) < 0.6f);
}

// Snow lies only where it isn't too steep, and well away from the uneven edges each kind is where it should be
static void TestKinds(void) {
    int seen[LAND_SNOW + 1] = {0};
    for (int i = 0; i < 100000; i++) {
        float x = Random(8000), z = Random(8000), h = LandBed(x, z);
        LandKind kind = LandKindAt(x, z);
        assert((kind == LAND_WATER) == (h < 0));
        float up = 1 / sqrtf(1 + Vector2LengthSqr((Vector2){(LandBed(x + 1, z) - LandBed(x - 1, z)) / 2, (LandBed(x, z + 1) - LandBed(x, z - 1)) / 2}));
        if (up < 0.55f && h > 8) assert(kind == LAND_ROCK), seen[kind]++;
        if (up < 0.95f) continue;
        if (h > SNOW_LINE + 23) assert(kind == LAND_SNOW), seen[kind]++;
        if (h > 8 && h < TREE_LINE - 23) assert(kind == LAND_GRASS), seen[kind]++;
        if (h > 0 && h < 1) assert(kind == LAND_SAND), seen[kind]++;
    }
    for (int k = LAND_SAND; k <= LAND_SNOW; k++) assert(seen[k] > 100);
}

static Vector2 CurrentAt(float x, float z) {
    River here, west, east, north, south;
    LandShape(x, z, &here), LandShape(x - 1, z, &west), LandShape(x + 1, z, &east), LandShape(x, z - 1, &north), LandShape(x, z + 1, &south);
    return LandCurrent(west.across, east.across, north.across, south.across, here.pace);
}

// Something floating down any river stays in the water and is never turned back, until it
// reaches a lake or the river's end; lakes and dry land have no current
static void TestRivers(void) {
    LandSeed(1);
    int rivers = 0;
    float longest = 0;
    for (int i = 0; i < 20000; i++) {
        float x = Random(5000), z = Random(5000), travelled = 0;
        Vector2 flow = CurrentAt(x, z), last = flow;
        if (PointHeight(x, z) > 2.6f || PointHeight(x, z) < -14) assert(Vector2Length(flow) < 0.5f);
        if (Vector2Length(flow) < 0.95f) continue;
        for (; travelled < 2000; travelled += 2) {
            flow = CurrentAt(x, z);
            if (Vector2Length(flow) < 0.8f) break; // the end is near
            assert(PointHeight(x, z) < 0);
            assert(Vector2DotProduct(Vector2Normalize(flow), Vector2Normalize(last)) > 0.5f);
            Vector2 way = Vector2Normalize(flow);
            x += way.x * 2, z += way.y * 2, last = flow;
        }
        rivers++, longest = fmaxf(longest, travelled);
    }
    printf("floated down %d stretches of river, up to %.0f units\n", rivers, longest);
    assert(rivers > 20 && longest > 500);
}

// Different seeds must give unrelated worlds
static void TestSeeds(void) {
    enum { SEEDS = 12, SAMPLES = 50 };
    static float h[SEEDS][SAMPLES * SAMPLES];
    for (int s = 0; s < SEEDS; s++) {
        float mean = 0, square = 0;
        LandSeed(s);
        for (int i = 0; i < SAMPLES * SAMPLES; i++) {
            int across = i % SAMPLES, down = i / SAMPLES;
            h[s][i] = PointHeight(across * 1600 - 40000, down * 1600 - 40000);
            mean += h[s][i] / (SAMPLES * SAMPLES);
        }
        for (int i = 0; i < SAMPLES * SAMPLES; i++) square += (h[s][i] - mean) * (h[s][i] - mean);
        for (int i = 0; i < SAMPLES * SAMPLES; i++) h[s][i] = (h[s][i] - mean) / sqrtf(square);
    }
    for (int a = 0; a < SEEDS; a++) {
        for (int b = a + 1; b < SEEDS; b++) {
            float correlation = 0;
            for (int i = 0; i < SAMPLES * SAMPLES; i++) correlation += h[a][i] * h[b][i];
            assert(fabsf(correlation) < 0.2f);
        }
    }
}

// A box containing any on-screen point must never be hidden
static void TestVisibility(void) {
    Matrix projection = MatrixPerspective(60 * DEG2RAD, 16 / 9.0, 0.5, VIEW_DISTANCE);
    int onScreen = 0, hidden = 0;
    for (int i = 0; i < 200000; i++) {
        Vector3 eye = {Random(300), Random(100), Random(300)};
        Vector3 target = {Random(300), Random(100) + 0.5f, Random(300)};
        Matrix m = MatrixMultiply(MatrixLookAt(eye, target, (Vector3){0, 1, 0}), projection);
        Vector3 p = {Random(500), Random(60), Random(500)};
        BoundingBox box = {{p.x - 32, p.y - 5, p.z - 32}, {p.x + 32, p.y + 5, p.z + 32}};
        Frustum f = FrustumFromMatrix(m);
        Quaternion c = QuaternionTransform((Quaternion){p.x, p.y, p.z, 1}, m);
        bool visible = fabsf(c.x) < c.w && fabsf(c.y) < c.w && fabsf(c.z) < c.w;
        bool seen = FrustumSeesBox(&f, box);
        assert(!visible || seen);
        onScreen += visible;
        hidden += !seen;
    }
    assert(onScreen > 1000 && hidden > 1000); // both cases were really tested
}

// At every level of detail the triangles face up, cover the chunk exactly once, and use every
// vertex along its edge, so there are no holes or gaps between neighbours
static void TestDetails(void) {
    static unsigned short indices[INDEX_ROOM];
    int total = BuildIndices(indices);
    assert(total <= INDEX_ROOM);
    for (int level = 0; level < DETAILS; level++) {
        int covered = 0, edges = 0;
        for (int i = details[level].first; i < details[level].first + details[level].count; i += 3) {
            int x[3], z[3];
            for (int k = 0; k < 3; k++) x[k] = indices[i + k] % SIDE, z[k] = indices[i + k] / SIDE;
            int area = (z[1] - z[0]) * (x[2] - x[0]) - (x[1] - x[0]) * (z[2] - z[0]); // twice the triangle's
            assert(area > 0);
            covered += area;
            for (int k = 0; k < 3; k++) {
                int n = (k + 1) % 3;
                bool onEdge = (x[k] == x[n] && x[k] % CHUNK_SIZE == 0) || (z[k] == z[n] && z[k] % CHUNK_SIZE == 0);
                if (onEdge) assert(abs(x[k] - x[n]) + abs(z[k] - z[n]) == 1), edges++;
            }
        }
        assert(covered == 2 * CHUNK_SIZE * CHUNK_SIZE && edges == 4 * CHUNK_SIZE);
        assert(level == 0 || details[level].count < details[level - 1].count / 2 + 1);
    }
}

// Every point of a chunk gets a number of its own, and each block's points follow one another
static void TestPoints(void) {
    static bool used[SIDE * SIDE];
    for (int z = 0; z < SIDE; z++) {
        for (int x = 0; x < SIDE; x++) {
            int n = PointNumber(x, z);
            assert(n >= 0 && n < SIDE * SIDE && !used[n]);
            used[n] = true;
            if (x < CHUNK_SIZE && z < CHUNK_SIZE) assert(n / (BLOCK * BLOCK) == z / BLOCK * BLOCKS + x / BLOCK);
            else assert(n >= CHUNK_SIZE * CHUNK_SIZE);
        }
    }
}

// Rough land strays when simplified, even slopes and the bottom of lakes don't
static void TestStray(void) {
    static Vertex v[SIDE * SIDE];
    for (int i = 0; i < SIDE * SIDE; i++) v[i].height = (short)(i % SIDE * 64 + i / SIDE * 32); // rises 1 and 0.5 per unit
    for (int i = 0; i < DETAILS; i++) assert(Stray(v, details[i].step) < 0.001f);
    v[6 * SIDE + 5].height += 3 * HEIGHT_STEPS; // a bump that every coarser level misses
    assert(Stray(v, 1) == 0);
    for (int i = 1; i < DETAILS; i++) assert(fabsf(Stray(v, details[i].step) - 3) < 0.001f);
    for (int i = 0; i < SIDE * SIDE; i++) v[i].height = (short)(-5 * HEIGHT_STEPS - i % 7 * 64);
    assert(Stray(v, 8) == 0);
}

// Counts missing chunks around the eye, and checks that loaded ones hold the right land
static int CountMissing(Vector3 eye, bool nearestFirst) {
    int missing = 0, closestMissing = INT_MAX, furthestLoaded = 0;
    int eyeX = (int)floorf(eye.x / CHUNK_SIZE), eyeZ = (int)floorf(eye.z / CHUNK_SIZE);
    for (int z = -VIEW_CHUNKS; z <= VIEW_CHUNKS; z++) {
        for (int x = -VIEW_CHUNKS; x <= VIEW_CHUNKS; x++) {
            int distance = x * x + z * z; // squared
            if (distance > VIEW_CHUNKS * VIEW_CHUNKS) continue;
            const Chunk *c = &chunks[(eyeZ + z) & (GRID - 1)][(eyeX + x) & (GRID - 1)];
            if (!c->vao || c->x != eyeX + x || c->z != eyeZ + z) {
                missing++;
                if (distance < closestMissing) closestMissing = distance;
                continue;
            }
            if (distance > furthestLoaded) furthestLoaded = distance;
            float h = LandHeight(c->x * CHUNK_SIZE + 20, c->z * CHUNK_SIZE + 40);
            assert(h >= c->low && h <= c->high);
        }
    }
    if (nearestFirst) assert(furthestLoaded <= closestMissing);
    return missing;
}

// Each update must build at least one chunk
static void UpdateUntilLoaded(Vector3 eye, bool nearestFirst) {
    int missing = CountMissing(eye, nearestFirst);
    assert(missing > 0);
    while (missing > 0) {
        TerrainUpdate(eye);
        int now = CountMissing(eye, nearestFirst);
        assert(now < missing);
        missing = now;
    }
}

// Water that can be seen is always found, and views without any are mostly passed over
static void TestWaterInView(void) {
    int shown = 0, passed = 0;
    for (int view = 0; view < 60; view++) {
        int place = view / 6;
        float x = place * 1800.0f, z = place * -1000.0f, angle = view % 6 * PI / 3;
        if (view % 6 == 0) BuildNearby((Vector3){x, 0, z}, INFINITY, BATCH);
        Vector3 eye = {x, LandHeight(x, z) + (view % 12 < 6 ? 1.8f : 40), z}, target = {x + cosf(angle), eye.y, z + sinf(angle)};
        Matrix look = MatrixLookAt(eye, target, (Vector3){0, 1, 0});
        look.m12 = look.m13 = look.m14 = 0;
        Matrix mvp = MatrixMultiply(look, MatrixPerspective(60 * DEG2RAD, 16 / 9.0, 0.3, VIEW_DISTANCE));
        bool found = TerrainWaterInView(mvp, eye), seen = false;
        for (int i = 0; i < 400 && !seen; i++) { // look along lines to random points ahead
            float way = angle + Random(45) * DEG2RAD, far = 5 + fabsf(Random(900));
            Vector3 to = {x + cosf(way) * far, 0, z + sinf(way) * far};
            Quaternion c = QuaternionTransform((Quaternion){to.x - eye.x, -eye.y, to.z - eye.z, 1}, mvp);
            seen = PointHeight(to.x, to.z) < 0 && fabsf(c.x) < c.w && fabsf(c.y) < c.w && fabsf(c.z) < c.w;
            for (float at = 1; at < far && seen; at += 1) {
                float share = at / far;
                seen = PointHeight(Lerp(x, to.x, share), Lerp(z, to.z, share)) < eye.y * (1 - share);
            }
        }
        assert(found || !seen);
        shown += seen, passed += !found;
    }
    printf("water seen in %d of 60 views, no reflection needed in %d\n", shown, passed);
    assert(shown > 5 && passed > 5);
}

// Shaping many chunks at once gives the same as one at a time
static void TestTogether(void) {
    static Vertex alone[SIDE * SIDE];
    static Chunk chunk;
    for (int i = 0; i < BATCH; i++) {
        jobs[i].chunk = &chunks[i / GRID][i % GRID];
        jobs[i].x = jobs[i].chunk->x, jobs[i].z = jobs[i].chunk->z;
    }
    DoTogether(BATCH, ShapeJob);
    for (int i = 0; i < BATCH; i++) {
        const Chunk *c = jobs[i].chunk;
        ShapeChunk(&chunk, c->x, c->z, alone);
        assert(!memcmp(alone, shaped[i], sizeof alone));
        assert(chunk.low == c->low && chunk.high == c->high && chunk.propCount == c->propCount);
        assert(!memcmp(chunk.lowest, c->lowest, sizeof chunk.lowest) && !memcmp(chunk.highest, c->highest, sizeof chunk.highest) && !memcmp(chunk.detailFrom, c->detailFrom, sizeof chunk.detailFrom));
        for (int k = 0; k < c->propCount; k++) assert(chunk.props[k].kind == c->props[k].kind && Vector3Equals(chunk.props[k].position, c->props[k].position));
    }
}

static float loaded = -1;
static void Progress(float done) {
    assert(done >= loaded && done <= 1);
    loaded = done;
}

// Average brightness of what's drawn in part of the window's height and the middle of its width, leaving out what's still black
static float Brightness(const unsigned char *pixels, float from, float to, float across) {
    int width = GetRenderWidth(), height = GetRenderHeight(), count = 0;
    float sum = 0;
    for (int i = (int)(from * height) * width; i < (int)(to * height) * width; i++) {
        const unsigned char *p = pixels + 4 * i;
        if (p[0] + p[1] + p[2] == 0 || fabsf(i % width - width / 2.0f) > across * width / 2) continue;
        sum += p[0] + p[1] + p[2];
        count++;
    }
    assert(count > 20);
    return sum / count;
}

// Draws only the grass or only the land and water, with nothing casting shadows
static unsigned char *DrawAlone(Vector3 eye, Vector3 direction, float fovy, bool grass) {
    Camera3D camera = {.target = direction, .up = {0, 1, 0}, .fovy = fovy};
    BeginMode3D(camera);
    Matrix mvp = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    ShadingFrame(eye);
    ShadowBegin();
    ShadowEnd();
    MirrorBegin(mvp, eye.y);
    MirrorEnd();
    rlClearColor(0, 0, 0, 255);
    rlClearScreenBuffers();
    if (grass) TerrainDrawGrass(mvp, eye);
    else TerrainDraw(mvp, eye, false);
    rlDisableVertexArray();
    rlDisableShader();
    EndMode3D();
    return rlReadScreenPixels(GetRenderWidth(), GetRenderHeight());
}

static void TestLight(void) {
    ShadingSetWeather((Weather){0}); // no wind, so the water is flat
    // Pebbles on a beach, by the morning sun in the east: we see their dark sides looking east, and their bright sides looking west
    Vector3 beach = {-2000, LandHeight(-2000, -2660) + 1, -2660};
    UpdateUntilLoaded(beach, true);
    ShadingSetHour(8);
    unsigned char *east = DrawAlone(beach, (Vector3){1, -0.6f, 0.4f}, 30, true), *west = DrawAlone(beach, (Vector3){-1, -0.6f, -0.4f}, 30, true);
    assert(Brightness(west, 0, 1, 1) > 1.5f * Brightness(east, 0, 1, 1));
    MemFree(east);
    MemFree(west);

    // The low sun's glitter on still water is straight below it, as far down as the sun is up. Not 5 degrees lower
    Vector3 lake = {1760, 2, -2600};
    UpdateUntilLoaded(lake, true);
    ShadingSetHour(6.13f);
    Vector3 sun = DaylightAt(6.13f).sun;
    float below = 0, lower = 0;
    for (int i = 0; i < 12; i++) { // over a few seconds, as the waves of one moment can hide it
        unsigned char *water = DrawAlone(lake, (Vector3){sun.x, -sun.y, sun.z}, 16, false);
        below += Brightness(water, 0.5f, 0.6f, 0.1f), lower += Brightness(water, 0.9f, 1, 0.1f);
        MemFree(water);
        WaitTime(0.25);
    }
    printf("glitter under the sun is %.2f times as bright as lower down\n", below / lower);
    assert(below > 1.25f * lower);
}

static void TestLoading(void) {
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(320, 180, "terrain test");
    rlSetClipPlanes(0.5, VIEW_DISTANCE);
    LandSeed(1);

    Vector3 eye = {-30, 60, 10};
    WorldLoad(eye, Progress);
    assert(loaded == 1);
    assert(CountMissing(eye, false) == 0);
    TestTogether();
    TestWaterInView();
    BuildNearby(eye, INFINITY, BATCH);

    // Fly across the origin, one chunk at a time
    for (int step = 0; step < 2 * GRID; step++) {
        eye.x += CHUNK_SIZE;
        eye.z -= CHUNK_SIZE * 0.6f;
        UpdateUntilLoaded(eye, false);
    }

    // Jump somewhere new, where all the land is missing
    eye.x += 10000;
    UpdateUntilLoaded(eye, true);

    Camera3D camera = {.position = eye, .target = {eye.x + 10, 57, eye.z}, .up = {0, 1, 0}, .fovy = 60};
    BeginDrawing();
    BeginMode3D(camera);
    int drawn = WorldDraw(eye);
    EndMode3D();
    EndDrawing();
    assert(drawn > 50 && drawn < nearbyCount / 2); // what's ahead, not what's behind

    // The profiler sees the frame's time and triangles where they were spent
    ProfileStart(NULL);
    for (int i = 0; i < 4 * GPU_EVERY; i++) {
        ProfileFrame();
        BeginDrawing();
        BeginMode3D(camera);
        WorldDraw(eye);
        ProfileStage(STAGE_TEXT);
        EndMode3D();
        if (i % GPU_EVERY == 1) WaitTime(0.002);
        ProfileStage(STAGE_WAIT);
        EndDrawing();
    }
    Frame usual = Usual(0, newest - BEHIND);
    assert(usual.cpu[STAGE_LAND] > 0 && usual.cpu[STAGE_SOUND] == 0 && usual.cpu[STAGE_TEXT] < 2 && usual.length > 2);
    assert(usual.triangles[STAGE_LAND] > 10 && usual.triangles[STAGE_LAND] < 1000 && usual.triangles[STAGE_SOUND] == 0);
    ProfileStop();
    TestLight();

    WorldUnload();
    CloseWindow();
}

int main(void) {
    TestHeights();
    TestKinds();
    TestRivers();
    TestSeeds();
    TestVisibility();
    TestDetails();
    TestPoints();
    TestStray();
    TestLoading();
    puts("terrain tests passed");
    return 0;
}
