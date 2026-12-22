#ifndef PLAYER_H
#define PLAYER_H

#include "raylib.h"

typedef struct {
    Camera3D camera;
    float riseSpeed; // units per second; negative when falling
    bool flying;
    bool grounded;   // standing, or floating in water
} Player;

typedef struct {
    Vector3 move; // forward, right, up: each -1 to 1. Up only matters when flying.
    Vector2 look; // degrees to turn right and down
    bool fast, jump;
} PlayerInput;

Player PlayerSpawn(void); // on dry land near the origin; call after TerrainSeed
void PlayerUpdate(Player *player, PlayerInput input, float seconds);

#endif
