#include "raylib.h"

int main(void) {
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(1280, 720, "Wander");
    DisableCursor(); // capture the mouse for looking around

    Camera3D camera = {
        .position = {10, 6, 10},
        .target = {0, 0, 0},
        .up = {0, 1, 0},
        .fovy = 60,
        .projection = CAMERA_PERSPECTIVE,
    };

    while (!WindowShouldClose()) { // Esc quits
        UpdateCamera(&camera, CAMERA_FREE);

        BeginDrawing();
        ClearBackground(SKYBLUE);
        BeginMode3D(camera);
        DrawPlane((Vector3){0, 0, 0}, (Vector2){100, 100}, DARKGREEN);
        DrawGrid(100, 1);
        DrawCube((Vector3){0, 1, 0}, 2, 2, 2, ORANGE);
        EndMode3D();
        DrawText("WASD move, mouse look, Space/Ctrl up/down, Esc quit", 10, 10, 20, BLACK);
        DrawFPS(10, 40);
        EndDrawing();
    }

    CloseWindow();
    return 0;
}
