// Run with: make profile
// Plays the same scenes every time and reports where each frame's time went. "keep" as an argument
// saves the results, and later runs show what changed since.
#include "../src/actors/deer.c"
#include "../src/world/grass.c"
#include "../src/world/land.c"
#include "../src/interface/minimap.c"
#include "../src/world/noise.c"
#include "../src/actors/player.h"
#include "../src/system/profile.c"
#include "../src/world/props.c"
#include "../src/sky/shading.c"
#include "../src/interface/text.c"
#include "../src/world/terrain.c"
#include "../src/sky/weather.c"
#include "../src/world/world.c"
#include "../src/sky/rain.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEPT ".cache/profile.txt" // not in build, so "make clean" leaves it
#define ROUNDS 2
#define WARM_UP 30 // frames at the start of each scene that don't count

typedef struct {
    const char *name;
    float x, z, up;  // where it starts, and height above the ground
    float speed;     // units a second, straight ahead
    float turn, look; // degrees: heading at the start, and up or down
    float spin;      // degrees a second
    float hour;
    WeatherKind weather;
} Scene;

static const Scene scenes[] = {
    {"run through a field", 0, 0, 1.8f, 12, 45, 0, 0, 10, WEATHER_CLEAR},
    {"look down at grass", 0, 0, 1.8f, 0, 45, -45, 20, 10, WEATHER_CLEAR},
    {"turn by a river", 700, -300, 1.8f, 0, 30, 0, 90, 10, WEATHER_CLEAR},
    {"walk in a forest", -1500, 900, 1.8f, 5, 200, 0, 0, 10, WEATHER_CLEAR},
    {"rain in a meadow", 2200, 300, 1.8f, 5, 120, 0, 0, 14, WEATHER_RAIN},
    {"night", 700, -300, 1.8f, 0, 30, 0, 90, 1, WEATHER_CLEAR},
    {"fly high", 0, 0, 100, 40, 45, -20, 0, 10, WEATHER_CLEAR},
    {"fly fast", 0, 0, 40, 160, 45, -5, 0, 10, WEATHER_CLEAR},
};
#define SCENES ((int)(sizeof scenes / sizeof *scenes))

static void Play(const Scene *scene) {
    void (*finish)(void);
    *(void **)&finish = rlGetProcAddress("glFinish");
    const float seconds = 1 / 60.0f; // however long frames take, so every run sees the same
    float x = scene->x, z = scene->z, way = scene->turn, look = scene->look * DEG2RAD;
    BuildNearby((Vector3){x, 0, z}, INFINITY, BATCH);
    Weather weather = WeatherOf(scene->weather);
    ShadingSetWeather(weather);
    ShadingSetHour(scene->hour);
    ProfileStart(NULL);
    for (int i = 0; i < WARM_UP + HISTORY; i++) {
        ProfileFrame();
        float heading = way * DEG2RAD;
        x += cosf(heading) * scene->speed * seconds, z += sinf(heading) * scene->speed * seconds;
        way += scene->spin * seconds;
        Vector3 eye = {x, LandHeight(x, z) + scene->up, z};
        Vector3 ahead = {cosf(heading) * cosf(look), sinf(look), sinf(heading) * cosf(look)};
        Camera3D camera = {eye, Vector3Add(eye, ahead), {0, 1, 0}, 60, CAMERA_PERSPECTIVE};
        ProfileStage(STAGE_BUILD);
        TerrainUpdate(eye);
        ProfileStage(STAGE_ANIMALS);
        DeerUpdate(eye, seconds);
        BeginDrawing();
        ClearBackground(BLACK);
        BeginMode3D(camera);
        WorldDraw(eye);
        ProfileStage(STAGE_RAIN);
        RainDraw(eye, weather, seconds);
        EndMode3D();
        ProfileStage(STAGE_TEXT);
        MinimapDraw(&camera, 0);
        TextShow();
        ProfileStage(STAGE_WAIT);
        EndDrawing();
        finish(); // or the GPU would still be busy with this frame while the next is timed
    }
}

static char kept[4096]; // lines of "name|cpu|gpu"
static FILE *keeping;

// How a time compares with the saved one. Small changes are only noise.
static const char *Change(float now, float before) {
    float change = now - before;
    if (before < 0 || fabsf(change) < 0.05f || fabsf(change) < 0.07f * before) return "";
    return TextFormat("%+.2f", change);
}

static void Row(const char *name, float cpu, float gpu, float triangles) {
    float cpuBefore = -1, gpuBefore = -1;
    for (const char *line = kept; line && *line; line = strchr(line, '\n'), line += line != NULL) {
        size_t length = strlen(name);
        if (!strncmp(line, name, length) && line[length] == '|') sscanf(line + length, "|%f|%f", &cpuBefore, &gpuBefore);
    }
    printf("%-20s %6.2f %-6s", name, cpu, Change(cpu, cpuBefore));
    printf(" %6.2f %-6s %9.0fk\n", gpu, Change(gpu, gpuBefore), triangles);
    if (keeping) fprintf(keeping, "%s|%f|%f\n", name, cpu, gpu);
}

static void Heading(const char *title) { printf("\n%-20s %6s %-6s %6s %-6s %10s\n", title, "CPU", "", "GPU", "", "triangles"); }

int main(int argc, char **argv) {
    char *text = FileExists(KEPT) ? LoadFileText(KEPT) : NULL;
    if (text) snprintf(kept, sizeof kept, "%s", text), UnloadFileText(text);
    if (argc > 1 && !strcmp(argv[1], "keep")) {
        MakeDirectory(".cache");
        keeping = fopen(KEPT, "w");
        if (!keeping) return perror(KEPT), 1;
    }

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN | FLAG_WINDOW_HIGHDPI); // no waiting for the screen
    InitWindow(1280, 720, "Wander profile");
    rlSetClipPlanes(NEAR_DISTANCE, VIEW_DISTANCE);
    SetRandomSeed(1);
    LandSeed(1);
    TextLoad();
    WorldLoad((Vector3){0}, NULL);
    MinimapLoad((Vector3){0}, 1);
    RainLoad();

    printf("Milliseconds a frame, at %d x %d. %s\n", GetRenderWidth(), GetRenderHeight(),
           keeping ? "Saved, to compare later runs with." : *kept ? "Changes are since the saved run." : "Save a run to compare with: make profile-keep");
    Heading("Scene");
    static Frame best[SCENES]; // of a few rounds, as other programs and a tired battery only ever slow it down
    for (int round = 0; round < ROUNDS; round++) {
        for (int s = 0; s < SCENES; s++) {
            Play(&scenes[s]);
            Frame usual = Usual(newest - HISTORY + 1, newest - BEHIND);
            for (int i = 0; i < STAGES && round; i++)
                usual.cpu[i] = fminf(usual.cpu[i], best[s].cpu[i]), usual.gpu[i] = fminf(usual.gpu[i], best[s].gpu[i]);
            best[s] = usual;
        }
    }
    Frame mean = {0}; // over all scenes
    for (int s = 0; s < SCENES; s++) {
        Frame usual = best[s];
        for (int i = 0; i < STAGES; i++) {
            mean.cpu[i] += usual.cpu[i] / SCENES, mean.gpu[i] += usual.gpu[i] / SCENES;
            mean.triangles[i] += usual.triangles[i] / SCENES;
        }
        Row(scenes[s].name, Total(usual.cpu), Total(usual.gpu), Total(usual.triangles));
    }
    Heading("Stage, all scenes");
    for (int i = 0; i < STAGE_WAIT; i++) Row(stageNames[i], mean.cpu[i], mean.gpu[i], mean.triangles[i]);

    if (keeping) fclose(keeping);
    RainUnload();
    MinimapUnload();
    WorldUnload();
    TextUnload();
    CloseWindow();
    return 0;
}
