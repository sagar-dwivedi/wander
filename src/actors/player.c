#include "actors/player.h"
#include "raymath.h"
#include "world/land.h"
#include "world/noise.h"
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
#define FLOAT_DEPTH 1.3f // how deep the player's feet sink before they float
#define WATER_SLOWDOWN 0.5f // share of speed lost wading that deep
#define SWIM_SPEED 1.3f     // units per second; swimming is slow next to walking
#define SWIM_FAST 2.4f
#define SURGE 0.35f         // share of that speed gained and lost again with each stroke
#define AFLOAT 4.0f        // how quickly the water takes the player's weight, or gives it back, per second
#define GLIDE 1.8f         // GRIP and BRAKE when afloat: strokes build up speed slowly, and it lasts
#define CURRENT_SPEED 1.6f // units per second, in the middle of a river
#define STROKES(speed) (0.5f + 0.2f * (speed)) // a second; each counts as a step
#define SWIM_WORK 0.4f     // how tiring it is, next to sprinting
#define WAVE_HEIGHT 0.035f // the waves lift and drop a floating player this far
#define SWIM_BOB 4.0f      // the head lifts this much more with a stroke than with a step
// Diving
#define DIVE_GAZE 0.35f    // looking down more than this (20 degrees) while swimming forwards dives
#define DIVE_SPEED 1.4f    // straight up or down, with the keys
#define BUOYANT 0.35f      // how fast a player who does nothing rises, and that near the surface
#define BUOYANT_NEAR 1.2f
#define PLUNGE 0.5f        // share of the speed of a fall that is left once under
#define DEEPEST_PLUNGE 8.0f
#define SINK_GRIP 2.5f     // how quickly the speed up or down changes, per second
#define OFF_BED 0.5f       // eyes stay this far above the bottom
#define SURFACING 3.0f     // units per second; how fast ever shallower water lifts a diver
#define HOLDING_BREATH 0.6f // how tiring being under is, next to sprinting
#define UNDER_NARROW 5.0f  // degrees the view closes under water, where things look nearer
#define WATERLINE 0.12f    // nearer the surface than this, the view would cut through it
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
    player->swing = player->dip = player->dipSpeed = player->afloat = player->sunk = player->sinkSpeed = 0;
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

// Up and down in the water. At the surface the player floats, and "sunk" is how far below that they are.
static void Dive(Player *player, PlayerInput input, float speed, bool deep, float seconds) {
    Camera3D *camera = &player->camera; // where they would float
    float x = camera->position.x, z = camera->position.z, bed = LandBed(x, z), surface = camera->position.y;
    float most = 0;
    if (deep) most = fmaxf(surface - fmaxf(bed, PropsGround(x, z)) - OFF_BED, 0) * SmoothStep(FLOAT_DEPTH, FLOAT_DEPTH + 2, -bed);

    float down = -Vector3Normalize(Vector3Subtract(camera->target, camera->position)).y * input.move.x;
    bool under = player->sunk > surface;
    float wanted = -input.move.z * DIVE_SPEED;
    if (under || down > DIVE_GAZE) wanted += down * speed;
    // Swimming holds the depth, but never right under the surface
    float buoyant = Lerp(BUOYANT_NEAR, input.move.x != 0 || input.move.y != 0 ? 0 : BUOYANT, Clamp(player->sunk / 1.5f, 0, 1));
    if (wanted <= 0) wanted -= buoyant;

    float before = player->sinkSpeed;
    player->sinkSpeed += (wanted - before) * (1 - expf(-SINK_GRIP * seconds));
    player->sunk += (before + player->sinkSpeed) / 2 * seconds;
    if (player->sunk > most) {
        player->sunk = fmaxf(most, player->sunk - SURFACING * seconds - fmaxf(player->sinkSpeed, 0) * seconds);
        player->sunk = fminf(player->sunk, fmaxf(surface - bed - OFF_BED, 0)); // never into the ground
        player->sinkSpeed = fminf(player->sinkSpeed, 0);
    }
    if (player->sunk <= 0) player->sunk = 0, player->sinkSpeed = fmaxf(player->sinkSpeed, 0);
}

static void Walk(Player *player, PlayerInput input, float seconds) {
    Camera3D *camera = &player->camera;
    Raise(camera, player->sunk); // what follows happens at the surface; Dive takes the player down from there
    UpdateCameraPro(camera, (Vector3){0}, (Vector3){input.look.x, input.look.y, 0}, 0); // turn only

    float speed = input.fast && input.move.x > 0 ? RUN_SPEED : WALK_SPEED;
    float facing = Vector2Normalize((Vector2){input.move.x, input.move.y}).x; // 1 forwards, 0 sideways, -1 backwards
    speed *= Lerp(SIDEWAYS, facing > 0 ? 1 : BACKWARDS, fabsf(facing));
    speed *= Firmness(camera->position.x, camera->position.z) * (1 - STAGGER * fminf(player->dip, 0.5f));
    float feet = camera->position.y - EYE_HEIGHT;
    speed *= 1 - WATER_SLOWDOWN * Clamp(-feet / FLOAT_DEPTH, 0, 1);
    float swim = (input.fast && input.move.x > 0 ? SWIM_FAST : SWIM_SPEED) * Lerp(SIDEWAYS, facing > 0 ? 1 : BACKWARDS, fabsf(facing));
    speed = Lerp(speed, swim, player->afloat);

    Vector2 ahead = Forward(camera), right = {-ahead.y, ahead.x};
    Vector2 wanted = Vector2Add(Vector2Scale(ahead, input.move.x), Vector2Scale(right, input.move.y));
    wanted = Vector2Scale(Vector2Normalize(wanted), speed); // diagonals are no faster
    if (player->sunk > camera->position.y) { // under water, forwards is where the player looks: the more that is down, the less it is along
        Vector3 gaze = Vector3Normalize(Vector3Subtract(camera->target, camera->position));
        wanted = Vector2Scale(wanted, Lerp(1, hypotf(gaze.x, gaze.z), fabsf(facing)));
    }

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

    bool deep = player->grounded && Footing(camera->position.x, camera->position.z) <= -FLOAT_DEPTH;
    player->afloat += (deep - player->afloat) * (1 - expf(-AFLOAT * seconds));
    player->rock = fmodf(player->rock + seconds, 2 * PI * 10); // both waves in PlayerView repeat after this

    bool jump = input.jump && !deep; // there is nothing to push off from in deep water
    Vector2 before = player->velocity;
    float rate = !player->grounded || sliding || jump ? LOOSE : Lerp(Vector2Length(wanted) > 0 ? GRIP : BRAKE, GLIDE, player->afloat);
    player->velocity = Vector2Lerp(player->velocity, wanted, 1 - expf(-rate * seconds));
    if (sliding) { // the part of gravity that runs along the slope, seen from above
        float pull = GRAVITY * steepness / (1 + steepness * steepness);
        player->velocity = Vector2Subtract(player->velocity, Vector2Scale(uphill, pull * seconds));
    }

    Vector2 start = {camera->position.x, camera->position.z};
    Vector2 step = Vector2Scale(Vector2Add(before, player->velocity), seconds / 2); // by the average speed: as far at any frame rate
    step = Vector2Scale(step, 1 + SURGE * player->afloat * sinf(2 * PI * player->stride)); // pull, then glide
    Shift(camera, step.x, step.y);
    Vector2 drift = {0};
    if (player->afloat > 0.01f) drift = Vector2Scale(LandFlow(start.x, start.y), CURRENT_SPEED * player->afloat * seconds);
    Shift(camera, drift.x, drift.y);

    Vector2 push = PropsPush(camera->position.x, camera->position.z, BODY_RADIUS);
    Shift(camera, push.x, push.y);
    Vector2 out = Vector2Normalize(push); // keep only the speed along the trunk, so we slide round it
    player->velocity = Vector2Subtract(player->velocity, Vector2Scale(out, fminf(Vector2DotProduct(player->velocity, out), 0)));

    if (player->grounded && jump && !sliding) {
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
            deep = footing <= -FLOAT_DEPTH;
            if (deep) player->sinkSpeed = fminf(PLUNGE * player->impact, DEEPEST_PLUNGE); // straight on down
            else player->dipSpeed = fminf(player->dipSpeed + BEND * player->impact, BEND * HARDEST_FALL);
        }
    }
    if (player->grounded) { // keeps feet on the ground downhill, and steps up onto things without a jolt
        feet = fminf(footing, feet + CLIMB_SPEED * seconds + moved * SLIDE_SLOPE);
        player->riseSpeed = 0;
    }
    Raise(camera, feet + EYE_HEIGHT - camera->position.y);

    Straighten(player, seconds);

    // Footsteps, counted from the ground actually covered
    Vector2 own = {camera->position.x - start.x - drift.x, camera->position.z - start.y - drift.y}; // drifting takes no steps
    float pace = seconds > 0 ? Vector2Length(own) / seconds : 0;
    bool stepping = player->grounded && !sliding && pace > 0.5f - 0.3f * player->afloat;
    if (stepping) {
        player->stride += Lerp(CADENCE(pace) * (1 + UPHILL_STEPS * fminf(climb, 1)), STROKES(pace), player->afloat) * seconds;
        if (player->stride >= 1) player->stride -= 1, player->steps++;
    } else if (player->swing < 0.01f) { // not before the bob has faded, or the view would jump
        player->stride = 0.6f; // so the first step comes soon after setting off
    }
    float swing = stepping ? fminf(pace / WALK_SPEED, 1.5f) : 0;
    player->swing += (swing - player->swing) * (1 - expf(-8 * seconds));

    float running = Clamp((pace - WALK_SPEED) / (RUN_SPEED - WALK_SPEED), 0, 1);
    float swimming = SWIM_WORK * player->afloat * fminf(player->swing, 1);
    bool under = player->sunk > camera->position.y;
    Tire(player, fminf(running + climb * pace / WALK_SPEED + swimming + (under ? HOLDING_BREATH : 0), 1), seconds);

    Dive(player, input, swim, deep && player->grounded, seconds);
    Raise(camera, -player->sunk);
}

Camera3D PlayerView(const Player *player) {
    Camera3D view = player->camera;
    // velocity eases in and out, so the view does too
    view.fovy += RUN_WIDEN * Clamp((Vector2Length(player->velocity) - WALK_SPEED) / (RUN_SPEED - WALK_SPEED), 0, 1);
    // Lowest as each foot lands, and leaning a little to that side
    Vector2 ahead = Forward(&view);
    float side = sinf(PI * (player->stride + (player->steps & 1))) * BOB_SWAY * player->swing;
    float bob = -cosf(2 * PI * player->stride) * BOB_HEIGHT * player->swing * Lerp(1, SWIM_BOB, player->afloat);
    float far = Vector3Distance(view.position, view.target);
    float rock = (0.7f * sinf(player->rock * 1.7f) + 0.3f * sinf(player->rock * 2.9f)) * WAVE_HEIGHT * player->afloat / (1 + player->sunk); // stillest deep down
    Raise(&view, bob + rock - player->dip);
    view.target.y -= bob * far / GAZE;
    Shift(&view, -ahead.y * side, ahead.x * side);
    if (fabsf(view.position.y) < WATERLINE) Raise(&view, copysignf(WATERLINE, view.position.y) - view.position.y);
    view.fovy -= UNDER_NARROW * Clamp(-2 * view.position.y, 0, 1);
    return view;
}

void PlayerUpdate(Player *player, PlayerInput input, float seconds) {
    if (player->flying) Fly(player, input, seconds);
    else Walk(player, input, seconds);
}
