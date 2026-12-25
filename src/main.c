#include "deer.h"
#include "land.h"
#include "minimap.h"
#include "player.h"
#include "profile.h"
#include "rain.h"
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "shading.h"
#include "sound.h"
#include "terrain.h"
#include "world.h"
#include <math.h>

#define MOUSE_SENSITIVITY 0.1f // degrees per pixel
#define LONGEST_FRAME 0.1f // seconds; after a stall, don't move further than this allows

static PlayerInput ReadInput(void) {
    Vector2 mouse = GetMouseDelta();
    return (PlayerInput){
        .move = {
            IsKeyDown(KEY_W) - IsKeyDown(KEY_S),
            IsKeyDown(KEY_D) - IsKeyDown(KEY_A),
            IsKeyDown(KEY_SPACE) - IsKeyDown(KEY_LEFT_CONTROL),
        },
        .look = {mouse.x * MOUSE_SENSITIVITY, mouse.y * MOUSE_SENSITIVITY},
        .fast = IsKeyDown(KEY_LEFT_SHIFT),
        .jump = IsKeyDown(KEY_SPACE),
    };
}

// Each step in water leaves a ring, and jumping in a bigger one
static void Wade(const Player *player) {
    static unsigned int steps;
    static bool grounded = true;
    bool stepped = player->steps != steps, landed = player->grounded && !grounded;
    steps = player->steps, grounded = player->grounded;
    Vector3 at = player->camera.position;
    if (player->flying || !(landed || (stepped && grounded)) || LandBed(at.x, at.z) >= 0) return;
    if (at.y > 1.75f) return; // standing on a rock or log above the water
    TerrainRipple(at.x, at.z, landed ? 1 : 0.5f);
}

#define DAY_MINUTES 24.0f    // a whole day and night, in real time: an hour a minute
#define SKIP_HOURS 2.0f      // game hours per second while T is held

#define FADE_SECONDS 1.0f    // from the loading screen into the world

static void DrawLoading(float done, float opacity) {
    int width = GetScreenWidth(), height = GetScreenHeight(), middle = height / 2;
    DrawRectangle(0, 0, width, height, Fade((Color){18, 28, 34, 255}, opacity));
    DrawText("Wander", (width - MeasureText("Wander", 80)) / 2, middle - 80, 80, Fade(RAYWHITE, opacity));
    DrawRectangle(width / 2 - 150, middle + 30, 300, 4, Fade(RAYWHITE, opacity * 0.2f));
    DrawRectangle(width / 2 - 150, middle + 30, (int)(300 * done), 4, Fade(RAYWHITE, opacity));
}

static void ShowLoading(float done) {
    BeginDrawing();
    ClearBackground(BLACK);
    DrawLoading(done, 1);
    EndDrawing();
}

// Everything needed to come back to this very view
static const char *Describe(const Player *player, Camera3D view, float hour, Weather weather, int drawn) {
    Vector3 at = view.position, ahead = Vector3Subtract(view.target, at);
    return TextFormat("x %.1f  y %.1f  z %.1f  heading %.0f  look %.0f  hour %.2f  rain %.2f  cloud %.2f  %s  %d chunks", at.x, at.y, at.z,
                      atan2f(ahead.z, ahead.x) * RAD2DEG, atan2f(ahead.y, hypotf(ahead.x, ahead.z)) * RAD2DEG, hour, weather.rain, weather.cloud,
                      player->flying ? "flying" : player->grounded ? "walking" : "falling", drawn);
}

// Given a folder, writes down there what happens during the game: see profile.h
int main(int count, char **arguments) {
#ifdef NDEBUG
    SetTraceLogLevel(LOG_WARNING); // the released game only reports problems
#endif
    // Adding FLAG_MSAA_4X_HINT smooths edges a little more, but costs 170 MB or more
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT | FLAG_WINDOW_HIGHDPI);
    InitWindow(1280, 720, "Wander");
    DisableCursor(); // capture the mouse for looking around
    rlSetClipPlanes(0.3, VIEW_DISTANCE); // near enough not to cut into steep hillsides

    const unsigned int seed = 1; // change this number for a different world
    LandSeed(seed);
    Player player = PlayerSpawn();
    WorldLoad(player.camera.position, ShowLoading);
    MinimapLoad(player.camera.position, seed);
    RainLoad();
    SoundLoad();
    bool muted = false;

    bool showStats = false, headBob = true, mapOpen = false;
    float hour = 8; // morning
    float fade = 1; // how much of the loading screen still shows
    double played = 0; // game hours
    int held = -1;     // a weather kind chosen with V, or -1 to let it change by itself
    Weather weather = WeatherOf(WEATHER_CLEAR);

    if (count > 1) ProfileStart(arguments[1]);
    while (!WindowShouldClose()) { // Esc quits
        ProfileFrame();
        if (IsKeyPressed(KEY_F3)) showStats = !showStats;
        if (IsKeyPressed(KEY_B)) headBob = !headBob;
        if (IsKeyPressed(KEY_M)) SetMasterVolume((muted = !muted) ? 0 : 1);
        if (IsKeyPressed(KEY_TAB)) mapOpen = !mapOpen;
        if (IsKeyPressed(KEY_P)) MinimapMark(player.camera.position);
        if (IsKeyPressed(KEY_F)) player.flying = !player.flying;
        PlayerUpdate(&player, ReadInput(), fminf(GetFrameTime(), LONGEST_FRAME));
        Wade(&player);
        float seconds = fminf(GetFrameTime(), LONGEST_FRAME);
        float passed = seconds * (24 / (DAY_MINUTES * 60) + (IsKeyDown(KEY_T) ? SKIP_HOURS : 0));
        hour = fmodf(hour + passed, 24);
        played += passed;
        if (IsKeyPressed(KEY_V)) held = held == WEATHER_KINDS - 1 ? -1 : held + 1;
        weather = WeatherToward(weather, WeatherOf(held < 0 ? WeatherAt(played) : (WeatherKind)held), seconds);
        Weather ground = weather;
        ground.wet *= 1 - SnowShare(player.camera.position.y); // snow doesn't soak it
        ShadingSetWeather(ground);
        ShadingSetHour(hour);
        ProfileStage(STAGE_SOUND);
        SoundUpdate(&player, GetFrameTime(), DaylightAt(hour).sun.y, weather);
        Camera3D view = headBob ? PlayerView(&player) : player.camera;
        Vector3 eye = view.position;
        ProfileStage(STAGE_BUILD);
        TerrainUpdate(eye);
        ProfileStage(STAGE_ANIMALS);
        DeerUpdate(eye, seconds);
        ProfileStage(STAGE_SOUND);
        SoundAnimals(DeerListen(), &view);

        BeginDrawing();
        ClearBackground(BLACK);
        BeginMode3D(view);
        int drawn = WorldDraw(eye);
        ProfileStage(STAGE_RAIN);
        RainDraw(eye, weather, seconds);
        EndMode3D();
        ProfileStage(STAGE_TEXT);
        ProfileState(Describe(&player, view, hour, weather, drawn));
        const char *help = player.flying ? "Flying: WASD move, Shift faster, Space/Ctrl up/down, F walk, T time, V weather, Tab map, P mark, M mute, Esc quit"
                                         : "Walking: WASD move, Shift run, Space jump, F fly, T time, V weather, Tab map, P mark, B head bob, M mute, Esc quit";
        DrawText(help, 11, 11, 20, BLACK); // dark edge, readable by day and by night
        DrawText(help, 10, 10, 20, RAYWHITE);
        MinimapDraw(&player.camera, mapOpen);
        if (held >= 0) {
            const char *note = TextFormat("Weather held: %s (V for next)", weatherNames[held]);
            DrawText(note, 11, showStats ? 86 : 36, 20, BLACK);
            DrawText(note, 10, showStats ? 85 : 35, 20, RAYWHITE);
        }
        if (showStats) {
            const char *stats = TextFormat("%02d:%02d  x %.0f  z %.0f  %d chunks drawn", (int)hour, (int)(hour * 60) % 60, eye.x, eye.z, drawn);
            DrawText(stats, 11, 36, 20, BLACK);
            DrawText(stats, 10, 35, 20, RAYWHITE);
            DrawFPS(10, 60);
        }
        if (fade > 0) DrawLoading(1, fade), fade -= seconds / FADE_SECONDS;
        if (ProfileReport(IsKeyPressed(KEY_R))) DrawText("Report saved", 10, GetScreenHeight() - 30, 20, RAYWHITE);
        ProfileStage(STAGE_WAIT);
        EndDrawing();
    }

    ProfileStop();
    SoundUnload();
    RainUnload();
    MinimapUnload();
    WorldUnload();
    CloseWindow();
    return 0;
}
