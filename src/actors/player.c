#include "actors/player.h"
#include "raymath.h"
#include "world/land.h"
#include "world/props.h"
#include <math.h>

#define EYE_HEIGHT 1.8f
#define BODY_RADIUS 0.35f
// How far off the point looked at is, each way. Rounding shifts it by more the further from the start
// it is; were it near, looking straight down would lose the way the player faces.
#define LOOK_AHEAD 7000
#define WALK_SPEED 3.5f // units per second
#define RUN_SPEED 8.0f  // forwards only
#define SIDEWAYS 0.8f   // share of that speed
#define BACKWARDS 0.6f
#define ON_SAND 0.85f   // and on soft ground
#define ON_SNOW 0.75f
#define FLY_SPEED 40.0f
#define FLY_FAST_SPEED 160.0f
#define CEILING 400.0f // above the highest peaks; much higher and haze hides the land
#define JUMP_SPEED 9.0f // with this gravity, a jump is 1.8 units high
#define GRAVITY 22.0f
#define FLOAT_DEPTH 1.0f // how deep the player's feet sink before they float
#define WATER_SLOWDOWN 0.5f // share of speed lost when floating
#define GRIP 10.0f          // how quickly walking speed follows what is wanted, per second
#define BRAKE 12.0f         // and stopping
#define LOOSE 2.0f          // in the air or sliding
#define SLIDE_SLOPE 1.2f    // rise over run; steeper than this (50 degrees) can't be stood on
#define DROP 0.3f           // ground falling away further than this below a step means falling
#define CLIMB_SPEED 6.0f    // how fast the feet come up onto a rock or log
#define UPHILL_COST 0.6f
#define DOWNHILL_GAIN 0.25f
// Footsteps a second at a speed. The game moves faster than real legs could, so strides
// are long and the pace stays human.
#define CADENCE(speed) (1.6f + 0.17f * (speed))
#define UPHILL_STEPS 0.25f // how much quicker, and so shorter, steps get as a slope nears 45 degrees
#define BOB_HEIGHT 0.035f
#define BOB_SWAY 0.02f
#define GAZE 8.0f // units ahead; as the head bobs it tilts, to keep looking at a point this far away
// Landing: knees bend, then straighten
#define BEND 0.43f        // how fast the body sinks, for each unit a second it fell
#define HARDEST_FALL 30.0f // units per second; falling faster bends the knees no further
#define STRAIGHTEN 12.0f  // how quickly they straighten, per second
#define STAGGER 1.5f      // share of speed lost for each unit the body has sunk
// Getting out of breath, and getting it back, per second
#define TIRE 0.16f
#define REST 0.14f
#define RUN_WIDEN 6.0f // degrees the view opens at a full run, for a sense of speed

// Where feet come to rest: the ground, a rock, or partway into deep water
static float Footing(float x, float z) {
    return fmaxf(fmaxf(LandBed(x, z), PropsGround(x, z)), -FLOAT_DEPTH);
}

Player PlayerSpawn(void) {
    float x = 0;
    while (LandBed(x, 0) < 3) x += 10;
    float eye = Footing(x, 0) + EYE_HEIGHT;
    return (Player){
        .camera = {
            .position = {x, eye, 0},
            .target = {x + LOOK_AHEAD, eye, LOOK_AHEAD},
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

// work: how hard the player is trying, 0 to 1
static void Tire(Player *player, float work, float seconds) {
    player->effort += (work - player->effort) * (1 - expf(-(work > player->effort ? TIRE : REST) * seconds));
}

static void Fly(Player *player, PlayerInput input, float seconds) {
    Camera3D *camera = &player->camera;
    player->velocity = (Vector2){0};
    player->swing = player->dip = player->dipSpeed = 0;
    Tire(player, 0, seconds);
    float speed = input.fast ? FLY_FAST_SPEED : FLY_SPEED;
    Vector3 step = Vector3Scale(Vector3Normalize(input.move), speed * seconds); // diagonals are no faster
    UpdateCameraPro(camera, step, (Vector3){input.look.x, input.look.y, 0}, 0);

    float lowest = LandHeight(camera->position.x, camera->position.z) + EYE_HEIGHT;
    Raise(camera, Clamp(camera->position.y, lowest, CEILING) - camera->position.y);
    player->riseSpeed = 0;
    player->grounded = false;
}

// The way the camera faces, flattened onto the ground
static Vector2 Forward(const Camera3D *camera) {
    return Vector2Normalize((Vector2){camera->target.x - camera->position.x, camera->target.z - camera->position.z});
}

// Which way the land rises, and how steeply (rise over run). Flat on rocks, logs and water.
static Vector2 Slope(float x, float z) {
    float bed = LandBed(x, z);
    if (bed < 0 || PropsGround(x, z) > bed) return (Vector2){0};
    return (Vector2){LandBed(x + 0.5f, z) - LandBed(x - 0.5f, z), LandBed(x, z + 0.5f) - LandBed(x, z - 0.5f)};
}

static void Shift(Camera3D *camera, float x, float z) {
    camera->position.x += x, camera->target.x += x;
    camera->position.z += z, camera->target.z += z;
}

// The share of full speed the ground here allows
static float Firmness(float x, float z) {
    if (PropsGround(x, z) > LandBed(x, z)) return 1; // on a rock or log
    LandKind kind = LandKindAt(x, z);
    return kind == LAND_SNOW ? ON_SNOW : kind == LAND_SAND ? ON_SAND : 1;
}

// Knees bend and straighten without bouncing: a critically damped spring, solved exactly so that
// it is the same at any frame rate
static void Straighten(Player *player, float seconds) {
    float pull = player->dipSpeed + STRAIGHTEN * player->dip, fade = expf(-STRAIGHTEN * seconds);
    float dip = player->dip + pull * seconds;
    player->dip = dip * fade;
    player->dipSpeed = (pull - STRAIGHTEN * dip) * fade;
}

static void Walk(Player *player, PlayerInput input, float seconds) {
    Camera3D *camera = &player->camera;
    UpdateCameraPro(camera, (Vector3){0}, (Vector3){input.look.x, input.look.y, 0}, 0); // turn only

    float speed = input.fast && input.move.x > 0 ? RUN_SPEED : WALK_SPEED;
    float facing = Vector2Normalize((Vector2){input.move.x, input.move.y}).x; // 1 forwards, 0 sideways, -1 backwards
    speed *= Lerp(SIDEWAYS, facing > 0 ? 1 : BACKWARDS, fabsf(facing));
    speed *= Firmness(camera->position.x, camera->position.z) * (1 - STAGGER * fminf(player->dip, 0.5f));
    float feet = camera->position.y - EYE_HEIGHT;
    speed *= 1 - WATER_SLOWDOWN * Clamp(-feet / FLOAT_DEPTH, 0, 1);

    Vector2 ahead = Forward(camera), right = {-ahead.y, ahead.x};
    Vector2 wanted = Vector2Add(Vector2Scale(ahead, input.move.x), Vector2Scale(right, input.move.y));
    wanted = Vector2Scale(Vector2Normalize(wanted), speed); // diagonals are no faster

    Vector2 slope = player->grounded ? Slope(camera->position.x, camera->position.z) : (Vector2){0};
    float steepness = Vector2Length(slope);
    Vector2 uphill = Vector2Normalize(slope);
    bool sliding = steepness > SLIDE_SLOPE;
    float climb = 0; // rise per unit walked, when going up
    if (sliding) { // no climbing: drop the part of the wish that points up the slope
        wanted = Vector2Subtract(wanted, Vector2Scale(uphill, fmaxf(Vector2DotProduct(wanted, uphill), 0)));
    } else if (Vector2Length(wanted) > 0) { // rise per unit walked: slower up, a little faster down
        float rise = Vector2DotProduct(Vector2Normalize(wanted), slope);
        climb = fmaxf(rise, 0);
        wanted = Vector2Scale(wanted, rise > 0 ? 1 / (1 + UPHILL_COST * rise) : 1 + DOWNHILL_GAIN * fminf(-rise, 1));
    }

    Vector2 before = player->velocity;
    float rate = !player->grounded || sliding || input.jump ? LOOSE : Vector2Length(wanted) > 0 ? GRIP : BRAKE;
    player->velocity = Vector2Lerp(player->velocity, wanted, 1 - expf(-rate * seconds));
    if (sliding) { // the part of gravity that runs along the slope, seen from above
        float pull = GRAVITY * steepness / (1 + steepness * steepness);
        player->velocity = Vector2Subtract(player->velocity, Vector2Scale(uphill, pull * seconds));
    }

    Vector2 start = {camera->position.x, camera->position.z};
    Vector2 step = Vector2Scale(Vector2Add(before, player->velocity), seconds / 2); // by the average speed: as far at any frame rate
    Shift(camera, step.x, step.y);

    Vector2 push = PropsPush(camera->position.x, camera->position.z, BODY_RADIUS);
    Shift(camera, push.x, push.y);
    Vector2 out = Vector2Normalize(push); // keep only the speed along the trunk, so we slide round it
    player->velocity = Vector2Subtract(player->velocity, Vector2Scale(out, fminf(Vector2DotProduct(player->velocity, out), 0)));

    if (player->grounded && input.jump && !sliding) {
        player->riseSpeed = JUMP_SPEED + fmaxf(Vector2DotProduct(player->velocity, slope), 0); // on top of the climb, or a hill would swallow it
        player->grounded = false;
    }
    float footing = Footing(camera->position.x, camera->position.z);
    float moved = Vector2Distance(start, (Vector2){camera->position.x, camera->position.z});
    // Walking off a drop: further down than any slope you can stand on accounts for
    if (player->grounded && feet - footing > DROP + moved * SLIDE_SLOPE) player->grounded = false;
    if (!player->grounded) {
        feet += (player->riseSpeed - GRAVITY * seconds / 2) * seconds; // same arc at any frame rate
        player->riseSpeed -= GRAVITY * seconds;
        if (feet < footing) feet = footing; // a jump up a steep slope can brush the ground
        player->grounded = feet <= footing && player->riseSpeed <= 0;
        if (player->grounded) {
            player->impact = -player->riseSpeed;
            if (footing > -FLOAT_DEPTH) // deep water is soft
                player->dipSpeed = fminf(player->dipSpeed + BEND * player->impact, BEND * HARDEST_FALL);
        }
    }
    if (player->grounded) { // keeps feet on the ground downhill, and steps up onto things without a jolt
        feet = fminf(footing, feet + CLIMB_SPEED * seconds + moved * SLIDE_SLOPE);
        player->riseSpeed = 0;
    }
    Raise(camera, feet + EYE_HEIGHT - camera->position.y);

    Straighten(player, seconds);

    // Footsteps, counted from the ground actually covered
    float pace = seconds > 0 ? moved / seconds : 0;
    bool stepping = player->grounded && !sliding && pace > 0.5f;
    if (stepping) {
        player->stride += CADENCE(pace) * (1 + UPHILL_STEPS * fminf(climb, 1)) * seconds;
        if (player->stride >= 1) player->stride -= 1, player->steps++;
    } else if (player->swing < 0.01f) { // not before the bob has faded, or the view would jump
        player->stride = 0.6f; // so the first step comes soon after setting off
    }
    float swing = stepping ? fminf(pace / WALK_SPEED, 1.5f) : 0;
    player->swing += (swing - player->swing) * (1 - expf(-8 * seconds));

    float running = Clamp((pace - WALK_SPEED) / (RUN_SPEED - WALK_SPEED), 0, 1);
    Tire(player, fminf(running + climb * pace / WALK_SPEED, 1), seconds);
}

Camera3D PlayerView(const Player *player) {
    Camera3D view = player->camera;
    // velocity eases in and out, so the view does too
    view.fovy += RUN_WIDEN * Clamp((Vector2Length(player->velocity) - WALK_SPEED) / (RUN_SPEED - WALK_SPEED), 0, 1);
    // Lowest as each foot lands, and leaning a little to that side
    Vector2 ahead = Forward(&view);
    float side = sinf(PI * (player->stride + (player->steps & 1))) * BOB_SWAY * player->swing;
    float bob = -cosf(2 * PI * player->stride) * BOB_HEIGHT * player->swing;
    float far = Vector3Distance(view.position, view.target);
    Raise(&view, bob - player->dip);
    view.target.y -= bob * far / GAZE;
    Shift(&view, -ahead.y * side, ahead.x * side);
    return view;
}

void PlayerUpdate(Player *player, PlayerInput input, float seconds) {
    if (player->flying) Fly(player, input, seconds);
    else Walk(player, input, seconds);
}
