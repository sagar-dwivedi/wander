#include "player.h"
#include "props.h"
#include "raymath.h"
#include "terrain.h"
#include <math.h>

#define EYE_HEIGHT 1.8f
#define BODY_RADIUS 0.35f
#define WALK_SPEED 7.0f // units per second
#define RUN_SPEED 16.0f
#define FLY_SPEED 40.0f
#define FLY_FAST_SPEED 160.0f
#define JUMP_SPEED 9.0f // with this gravity, a jump is 1.8 units high
#define GRAVITY 22.0f
#define FLOAT_DEPTH 1.0f // how deep the player's feet sink before they float
#define WATER_SLOWDOWN 0.5f // share of speed lost when floating

// Where feet come to rest: the ground, a rock, or partway into deep water
static float Footing(float x, float z) {
    return fmaxf(fmaxf(TerrainBed(x, z), PropsGround(x, z)), -FLOAT_DEPTH);
}

Player PlayerSpawn(void) {
    float x = 0;
    while (TerrainBed(x, 0) < 3) x += 10;
    float eye = Footing(x, 0) + EYE_HEIGHT;
    return (Player){
        .camera = {
            .position = {x, eye, 0},
            .target = {x + 10, eye, 10},
            .up = {0, 1, 0},
            .fovy = 60,
            .projection = CAMERA_PERSPECTIVE,
        },
        .grounded = true,
    };
}

static void Raise(Camera3D *camera, float amount) {
    camera->position.y += amount;
    camera->target.y += amount;
}

static void Fly(Player *player, PlayerInput input, float seconds) {
    Camera3D *camera = &player->camera;
    float speed = input.fast ? FLY_FAST_SPEED : FLY_SPEED;
    Vector3 step = Vector3Scale(Vector3Normalize(input.move), speed * seconds); // diagonals are no faster
    UpdateCameraPro(camera, step, (Vector3){input.look.x, input.look.y, 0}, 0);

    float lowest = TerrainHeight(camera->position.x, camera->position.z) + EYE_HEIGHT;
    if (camera->position.y < lowest) Raise(camera, lowest - camera->position.y);
    player->riseSpeed = 0;
    player->grounded = false;
}

static void Walk(Player *player, PlayerInput input, float seconds) {
    Camera3D *camera = &player->camera;
    float speed = input.fast ? RUN_SPEED : WALK_SPEED;
    float feet = camera->position.y - EYE_HEIGHT;
    speed *= 1 - WATER_SLOWDOWN * Clamp(-feet / FLOAT_DEPTH, 0, 1);
    input.move.z = 0;
    Vector3 step = Vector3Scale(Vector3Normalize(input.move), speed * seconds);
    UpdateCameraPro(camera, step, (Vector3){input.look.x, input.look.y, 0}, 0);

    Vector2 push = PropsPush(camera->position.x, camera->position.z, BODY_RADIUS);
    camera->position = Vector3Add(camera->position, (Vector3){push.x, 0, push.y});
    camera->target = Vector3Add(camera->target, (Vector3){push.x, 0, push.y});

    if (player->grounded && input.jump) {
        player->riseSpeed = JUMP_SPEED;
        player->grounded = false;
    }
    float footing = Footing(camera->position.x, camera->position.z);
    if (!player->grounded) {
        feet += (player->riseSpeed - GRAVITY * seconds / 2) * seconds; // same arc at any frame rate
        player->riseSpeed -= GRAVITY * seconds;
        if (feet < footing) feet = footing; // a jump up a steep slope can brush the ground
        player->grounded = feet <= footing && player->riseSpeed <= 0;
    }
    if (player->grounded) { // also keeps feet on the ground when walking downhill
        feet = footing;
        player->riseSpeed = 0;
    }
    Raise(camera, feet + EYE_HEIGHT - camera->position.y);
}

void PlayerUpdate(Player *player, PlayerInput input, float seconds) {
    if (player->flying) Fly(player, input, seconds);
    else Walk(player, input, seconds);
}
