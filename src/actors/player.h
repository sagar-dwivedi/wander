#ifndef PLAYER_H
#define PLAYER_H

#include "raylib.h"

// Nothing nearer than this is drawn. The corners of the view reach nearly twice as far, and
// must stay within the player's body, or they'd cut holes in trunks and steep hillsides.
#define NEAR_DISTANCE 0.18

typedef struct {
    Camera3D camera;
    float riseSpeed; // units per second; negative when falling
    bool flying;
    bool grounded;   // standing, or floating in water
    Vector2 velocity;     // on foot, in world x and z
    float stride, swing;  // how far through this step, 0 to 1; how much the head bobs, 0 to 1
    unsigned int steps;   // footsteps taken; the right foot lands on even ones
    float impact;         // how fast the player was falling when they last landed
    float dip, dipSpeed;  // how far bent knees have lowered the head since, and how fast
    float sunk, sinkSpeed; // how far a diving player is below where they would float, and how fast they go down
    float afloat, rock;   // how much the water bears the player's weight, 0 to 1; seconds, for the waves that lift them
    float effort;         // how out of breath, 0 to 1
} Player;

typedef struct {
    Vector3 move; // forward, right, up: each -1 to 1. Up only matters when flying or swimming.
    Vector2 look; // degrees to turn right and down
    bool fast, jump;
} PlayerInput;

Player PlayerSpawn(void); // on dry land near the origin; call after LandSeed
void PlayerUpdate(Player *player, PlayerInput input, float seconds);
Camera3D PlayerView(const Player *player); // the camera with the head bob and running view, for drawing

#endif
