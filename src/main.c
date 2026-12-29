#include "actors/deer.h"
#include "actors/player.h"
#include "interface/minimap.h"
#include "interface/text.h"
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "sky/rain.h"
#include "sky/shading.h"
#include "system/profile.h"
#include "system/sound.h"
#include "world/land.h"
#include "world/spray.h"
#include "world/terrain.h"
#include "world/world.h"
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

// Every step or stroke in water splashes, jumping in splashes more the further the fall, and so does going under or coming up
static void Wade(const Player *player) {
    static unsigned int steps;
    static bool grounded = true;
    bool stepped = player->steps != steps, landed = player->grounded && !grounded;
    steps = player->steps, grounded = player->grounded;
    Vector3 at = player->camera.position;
    static bool under;
    bool crossed = (at.y < 0) != under;
    under = at.y < 0;
    if (crossed && !player->flying) SpraySplash(at, player->velocity, under ? 0.3f : 0.45f);
    if (under) return;
    if (player->flying || !(landed || (stepped && grounded)) || LandBed(at.x, at.z) >= 0) return;
    if (at.y > 1.75f) return; // standing on a rock or log above the water
    // Kicked up ahead of the player, where it can be seen; swimming, by each hand in turn
    Vector2 going = Vector2Normalize(player->velocity), carried = Vector2Scale(player->velocity, landed ? 1 : 1.5f);
    if (!landed) {
        float side = (steps & 1 ? -0.5f : 0.5f) * player->afloat, ahead = 0.6f + 0.5f * player->afloat;
        at.x += going.x * ahead - going.y * side, at.z += going.y * ahead + going.x * side;
    }
    float strength = landed ? Clamp(player->impact / 10, 0.3f, 1.5f) : 0.1f + 0.45f * player->swing * (1 - 0.4f * player->afloat);
    SpraySplash(at, carried, strength);
}

#define MAP_FADE 0.2f // seconds for the map to appear or go

#define DAY_MINUTES 24.0f    // a whole day and night, in real time: an hour a minute
#define SKIP_HOURS 2.0f      // game hours per second while T is held

// The opening: the title on a plain background, which clears to show the world, then the title goes too.
// Behind the plain background the first frames can be slow without it showing.
#define HOLD_SECONDS 0.6f
#define CLEAR_SECONDS 1.6f
#define TITLE_SECONDS 1.2f
#define OPENING_SECONDS (HOLD_SECONDS + CLEAR_SECONDS + TITLE_SECONDS)
#define SLOW_LOADING 0.5f // seconds; the progress bar shows only after this, as it would just flash by

// How far through a part of the opening it is, 0 to 1, starting and ending gently
static float Through(float opening, float start, float length) {
    float t = Clamp((opening - start) / length, 0, 1);
    return t * t * (3 - 2 * t);
}

static void DrawOpening(float opening) {
    int width = GetScreenWidth(), height = GetScreenHeight();
    float title = 1 - Through(opening, HOLD_SECONDS + CLEAR_SECONDS, TITLE_SECONDS);
    DrawRectangle(0, 0, width, height, Fade((Color){18, 28, 34, 255}, 1 - Through(opening, HOLD_SECONDS, CLEAR_SECONDS)));
    TextCentered("Wander", width / 2.0f, height / 2.0f, 110, Fade(RAYWHITE, title));
    TextShow();
}

#define MOST_SEED 999999999u // nine digits

// Asks which world to walk in, on the title screen. Returns false if the player quits instead.
static bool ChooseSeed(unsigned int *seed) {
    bool typing = false; // the first digit typed replaces the number offered
    while (!WindowShouldClose()) {
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) return true;
        if (IsKeyPressed(KEY_R)) *seed = (unsigned int)GetRandomValue(1, MOST_SEED), typing = false;
        if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) *seed /= 10, typing = true;
        for (int key; (key = GetCharPressed());) {
            if (key < '0' || key > '9') continue;
            unsigned int longer = (typing ? *seed * 10 : 0) + (unsigned int)(key - '0');
            if (!typing || *seed <= MOST_SEED / 10) *seed = longer;
            typing = true;
        }
        BeginDrawing();
        float middle = GetScreenWidth() / 2.0f, top = GetScreenHeight() / 2.0f + 90;
        TextCentered(TextFormat("World %u", *seed), middle, top, 40, RAYWHITE);
        TextCentered("Type a number for another world, or R for a random one. Enter to begin", middle, top + 45, 22, Fade(RAYWHITE, 0.7f));
        DrawOpening(0);
        EndDrawing();
    }
    return false;
}

static void ShowLoading(float done) {
    static double start;
    if (done == 0) start = GetTime();
    BeginDrawing();
    DrawOpening(0);
    if (GetTime() - start > SLOW_LOADING) {
        int left = GetScreenWidth() / 2 - 150, top = GetScreenHeight() / 2 + 70;
        DrawRectangle(left, top, 300, 4, Fade(RAYWHITE, 0.2f));
        DrawRectangle(left, top, (int)(300 * done), 4, RAYWHITE);
    }
    EndDrawing();
}

// Everything needed to come back to this very view
static const char *Describe(unsigned int seed, const Player *player, Camera3D view, double hours, Weather weather, int drawn) {
    Vector3 at = view.position, ahead = Vector3Subtract(view.target, at);
    return TextFormat("seed %u  x %.1f  y %.1f  z %.1f  heading %.0f  look %.0f  hours %.2f  rain %.2f  cloud %.2f  %s  %d chunks", seed, at.x, at.y, at.z,
                      atan2f(ahead.z, ahead.x) * RAD2DEG, atan2f(ahead.y, hypotf(ahead.x, ahead.z)) * RAD2DEG, hours, weather.rain, weather.cloud,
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
    if (!IsWindowReady()) return 1; // no OpenGL 3.3; raylib has said so
    DisableCursor(); // capture the mouse for looking around
    rlSetClipPlanes(NEAR_DISTANCE, VIEW_DISTANCE);

    TextLoad();
    unsigned int seed = 1; // the same number always gives the same world
    if (!ChooseSeed(&seed)) {
        TextUnload();
        CloseWindow();
        return 0;
    }
    LandSeed(seed);
    Player player = PlayerSpawn();
    WorldLoad(player.camera.position, ShowLoading);
    MinimapLoad(player.camera.position, seed);
    RainLoad();
    SprayLoad();
    SoundLoad();
    bool muted = false;

    bool showStats = false, headBob = true, mapOpen = false, showHelp = false;
    float mapShown = 0;
    float opening = 0; // seconds since the game appeared
    double played = 0; // game hours
    const double start = 8; // in the morning
    int held = -1;     // a weather kind chosen with V, or -1 to let it change by itself
    Weather weather = WeatherOf(WEATHER_CLEAR);

    if (count > 1) ProfileStart(arguments[1]);
    while (!WindowShouldClose()) { // Esc quits
        ProfileFrame();
        if (IsKeyPressed(KEY_F3)) showStats = !showStats;
        if (IsKeyPressed(KEY_B)) headBob = !headBob;
        if (IsKeyPressed(KEY_M)) muted = !muted;
        SetMasterVolume(muted ? 0 : Through(opening, HOLD_SECONDS, CLEAR_SECONDS)); // rises as the world appears
        if (IsKeyPressed(KEY_H)) showHelp = !showHelp;
        if (IsKeyPressed(KEY_TAB)) mapOpen = !mapOpen;
        if (IsKeyPressed(KEY_P)) MinimapMark(player.camera.position);
        if (IsKeyPressed(KEY_F)) player.flying = !player.flying;
        PlayerUpdate(&player, ReadInput(), fminf(GetFrameTime(), LONGEST_FRAME));
        Wade(&player);
        float seconds = fminf(GetFrameTime(), LONGEST_FRAME);
        float passed = seconds * (24 / (DAY_MINUTES * 60) + (IsKeyDown(KEY_T) ? SKIP_HOURS : 0));
        played += passed;
        float hour = (float)fmod(start + played, 24);
        if (IsKeyPressed(KEY_V)) held = held == WEATHER_KINDS - 1 ? -1 : held + 1;
        weather = WeatherToward(weather, WeatherOf(held < 0 ? WeatherAt(played) : (WeatherKind)held), seconds);
        Weather ground = weather;
        ground.wet *= 1 - SnowShare(player.camera.position.y); // snow doesn't soak it
        ShadingSetWeather(ground);
        DeerWind(ground.wind);
        ShadingSetHour(start + played);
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
        SprayDraw(eye);
        RainDraw(eye, weather, seconds);
        EndMode3D();
        ProfileStage(STAGE_TEXT);
        ProfileState(Describe(seed, &player, view, start + played, weather, drawn));
        const char *help = player.flying ? "Flying: WASD move, Shift faster, Space/Ctrl up/down, F walk, T time, V weather, Tab map, P mark, M mute, Esc quit"
                                         : "Walking: WASD move, Shift run, Space jump, Ctrl dive, F fly, T time, V weather, Tab map, P mark, B head bob, M mute, Esc quit";
        if (showHelp && !mapOpen) TextCentered(help, GetScreenWidth() / 2.0f, 125, 22, RAYWHITE);
        mapShown = Clamp(mapShown + (mapOpen ? seconds : -seconds) / MAP_FADE, 0, 1);
        MinimapDraw(&player.camera, mapShown);
        CompassDraw(&player.camera);
        if (held >= 0) {
            const char *note = TextFormat("Weather held: %s (V for next)", weatherNames[held]);
            TextDraw(note, 10, showStats ? 60 : 10, 22, RAYWHITE);
        }
        if (showStats) {
            const char *stats = TextFormat("%d fps  world %u\n%02d:%02d  x %.0f  z %.0f  %d chunks drawn", GetFPS(), seed, (int)hour, (int)(hour * 60) % 60, eye.x, eye.z, drawn);
            TextDraw(stats, 10, 10, 22, RAYWHITE);
        }
        if (ProfileReport(IsKeyPressed(KEY_R))) TextDraw("Report saved", 10, GetScreenHeight() - 32, 22, RAYWHITE);
        TextShow();
        if (opening < OPENING_SECONDS) DrawOpening(opening), opening += seconds;
        ProfileStage(STAGE_WAIT);
        EndDrawing();
    }

    ProfileStop();
    SoundUnload();
    RainUnload();
    SprayUnload();
    MinimapUnload();
    WorldUnload();
    TextUnload();
    CloseWindow();
    return 0;
}
