#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "terrain.h"

#define EYE_HEIGHT 2.0f // closest the camera gets to the ground

static void Fly(Camera3D *camera) {
    Vector3 move = { // forward, right, up
        IsKeyDown(KEY_W) - IsKeyDown(KEY_S),
        IsKeyDown(KEY_D) - IsKeyDown(KEY_A),
        IsKeyDown(KEY_SPACE) - IsKeyDown(KEY_LEFT_CONTROL),
    };
    float speed = IsKeyDown(KEY_LEFT_SHIFT) ? 160 : 40;
    move = Vector3Scale(Vector3Normalize(move), speed * GetFrameTime()); // diagonals are no faster
    Vector2 mouse = GetMouseDelta();
    UpdateCameraPro(camera, move, (Vector3){mouse.x * 0.1f, mouse.y * 0.1f, 0}, 0);

    // Stay above the ground
    float lift = TerrainHeight(camera->position.x, camera->position.z) + EYE_HEIGHT - camera->position.y;
    if (lift > 0) {
        camera->position.y += lift;
        camera->target.y += lift;
    }
}

int main(void) {
    // Adding FLAG_MSAA_4X_HINT smooths edges a little more, but costs 170 MB or more
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT | FLAG_WINDOW_HIGHDPI);
    InitWindow(1280, 720, "Wander");
    DisableCursor(); // capture the mouse for looking around
    rlSetClipPlanes(0.5, VIEW_DISTANCE); // haze hides everything further away

    TerrainSeed(1); // change this number for a different world
    float ground = TerrainHeight(0, 0);
    Camera3D camera = {
        .position = {0, ground + 30, 0},
        .target = {10, ground + 27, 10},
        .up = {0, 1, 0},
        .fovy = 60,
        .projection = CAMERA_PERSPECTIVE,
    };

    TerrainLoad(camera.position);

    while (!WindowShouldClose()) { // Esc quits
        Fly(&camera);
        TerrainUpdate(camera.position);

        BeginDrawing();
        ClearBackground(SKYBLUE);
        BeginMode3D(camera);
        int drawn = TerrainDraw(camera.position, SKYBLUE);
        EndMode3D();
        DrawText("WASD move, Shift faster, Space/Ctrl up/down, Esc quit", 10, 10, 20, BLACK);
        DrawText(TextFormat("x %.0f  z %.0f  %d chunks drawn", camera.position.x, camera.position.z, drawn), 10, 35, 20, BLACK);
        DrawFPS(10, 60);
        EndDrawing();
    }

    TerrainUnload();
    CloseWindow();
    return 0;
}
