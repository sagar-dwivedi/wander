// Run with: make test
#undef NDEBUG
#include "../src/world/land.c"
#include "../src/world/noise.c"
#include "../src/world/props.c"
#include "../src/sky/shading.c"
#include "../src/actors/player.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static float Feet(const Player *p) { return p->camera.position.y - EYE_HEIGHT; }

// How high a jump gets, from flat ground so that only the jump counts
static float JumpHeight(float seconds) {
    Player p = PlayerSpawn();
    float start = Feet(&p), best = start;
    PlayerUpdate(&p, (PlayerInput){.jump = true}, seconds);
    assert(!p.grounded);
    for (float t = 0; t < 2; t += seconds) {
        best = fmaxf(best, Feet(&p));
        PlayerUpdate(&p, (PlayerInput){0}, seconds);
    }
    assert(p.grounded && fabsf(Feet(&p) - start) < 0.001f); // back where it started
    return best - start;
}

// Somewhere dry with the given steepness all around and nothing to bump into
static Player StandWhere(float least, float most) {
    for (int i = 0; i < 4000000; i++) {
        float x = (i % 2000) * 3.0f - 3000, z = (float)(i / 2000) * 3.0f - 3000;
        float s = Vector2Length(Slope(x, z));
        if (LandBed(x, z) < 6 || s < least || s > most || Firmness(x, z) < 1) continue;
        bool clear = true;
        for (int dz = -12; dz <= 12 && clear; dz += 2)
            for (int dx = -12; dx <= 12 && clear; dx += 2) {
                Vector2 push = PropsPush(x + dx, z + dz, 1.5f);
                float there = Vector2Length(Slope(x + dx / 4.0f, z + dz / 4.0f));
                clear = push.x == 0 && push.y == 0 && PropsGround(x + dx, z + dz) == -INFINITY && there >= least * 0.8f && there <= most * 1.2f;
            }
        if (!clear) continue;
        float eye = Footing(x, z) + EYE_HEIGHT;
        return (Player){.camera = {.position = {x, eye, z}, .target = {x + 1, eye, z}, .up = {0, 1, 0}, .fovy = 60}, .grounded = true};
    }
    assert(!"no such ground");
    return (Player){0};
}

static void Face(Player *p, Vector2 way) {
    p->camera.target = (Vector3){p->camera.position.x + way.x, p->camera.position.y, p->camera.position.z + way.y};
}

static void Hold(Player *p, PlayerInput input, float time) {
    for (float t = 0; t < time - 0.001f; t += 1 / 120.0f) PlayerUpdate(p, input, 1 / 120.0f);
}

static void WalkingFeel(void) {
    PlayerInput go = {.move = {1, 0, 0}};

    // Speed builds up and dies away, rather than starting and stopping at once
    Player p = StandWhere(0, 0.04f);
    PlayerUpdate(&p, go, 1 / 120.0f);
    assert(Vector2Length(p.velocity) < WALK_SPEED * 0.2f);
    Hold(&p, go, 0.6f);
    assert(fabsf(Vector2Length(p.velocity) - WALK_SPEED) < 0.6f);
    PlayerUpdate(&p, (PlayerInput){0}, 1 / 120.0f);
    assert(Vector2Length(p.velocity) > WALK_SPEED * 0.8f);
    Hold(&p, (PlayerInput){0}, 0.6f);
    assert(Vector2Length(p.velocity) < 0.1f);

    // The head bobs only while walking, and by no more than a little
    p = StandWhere(0, 0.04f);
    float low = 0, high = 0;
    for (int i = 0; i < 360; i++) {
        PlayerUpdate(&p, go, 1 / 120.0f);
        float bob = PlayerView(&p).position.y - p.camera.position.y;
        low = fminf(low, bob), high = fmaxf(high, bob);
    }
    assert(high > 0.02f && low < -0.02f && high <= 0.08f && low >= -0.08f);
    assert(p.steps >= 6 && p.steps <= 9); // about 2.4 a second for 3 seconds
    Hold(&p, (PlayerInput){0}, 1.5f);
    assert(fabsf(PlayerView(&p).position.y - p.camera.position.y) < 0.001f);

    // Slower uphill than downhill
    float speed[2];
    for (int down = 0; down < 2; down++) {
        p = StandWhere(0.35f, 0.6f);
        Vector2 way = Vector2Normalize(Slope(p.camera.position.x, p.camera.position.z));
        Face(&p, down ? Vector2Negate(way) : way);
        Hold(&p, go, 0.5f);
        speed[down] = Vector2Length(p.velocity);
    }
    assert(speed[0] < WALK_SPEED * 0.9f && speed[1] > WALK_SPEED * 1.02f);

    // Too steep to stand on: slides downhill, and can't be walked or jumped up
    p = StandWhere(1.5f, 3);
    Vector2 way = Vector2Normalize(Slope(p.camera.position.x, p.camera.position.z));
    float height = Feet(&p);
    Face(&p, way);
    Hold(&p, (PlayerInput){.move = {1, 0, 0}, .fast = true, .jump = true}, 0.5f);
    p.velocity = (Vector2){WALK_SPEED, 0};
    assert(PlayerView(&p).fovy == p.camera.fovy);
    p.velocity = (Vector2){0, RUN_SPEED * 2}; // however fast, no wider than a full run
    assert(PlayerView(&p).fovy == p.camera.fovy + RUN_WIDEN);
    assert(Feet(&p) < height - 0.5f);
}

// How far the head is from where it would be if it didn't bob
static Vector3 Bob(const Player *p) { return Vector3Subtract(PlayerView(p).position, p->camera.position); }

// Stopping or jumping partway through a step lets the bob fade, rather than snapping it somewhere else
static void TestBobNeverJumps(void) {
    float worst = 0;
    Player flat = StandWhere(0, 0.04f);
    for (int way = 0; way < 4; way++)
        for (int k = 0; k < 40; k++) { // at many points in the step
            Player p = flat;
            PlayerInput go = {.move = {1, 0, 0}, .fast = way & 1};
            Hold(&p, go, 1 + k / 60.0f);
            PlayerInput then = way & 2 ? go : (PlayerInput){0};
            then.jump = way & 2;
            for (int i = 0; i < 40; i++) { // still in the air at the end
                Vector3 before = Bob(&p);
                PlayerUpdate(&p, then, 1 / 60.0f);
                worst = fmaxf(worst, Vector3Distance(before, Bob(&p)));
            }
        }
    printf("stopping and jumping: the bob moves %.3f in one frame at most\n", worst);
    assert(worst < 0.04f);
}

// The furthest the knees bend after falling from a height
static float DipAfter(Player p, float height, float seconds) {
    float deepest = 0;
    Raise(&p.camera, height);
    p.grounded = false;
    for (float t = 0; t < 5; t += seconds) PlayerUpdate(&p, (PlayerInput){0}, seconds), deepest = fmaxf(deepest, p.dip);
    assert(p.grounded && p.dip < 0.001f); // and straighten again
    return deepest;
}

static float SpeedOf(Player p, PlayerInput input) {
    Hold(&p, input, 1);
    return Vector2Length(p.velocity);
}

static void TestBody(void) {
    Player flat = StandWhere(0, 0.04f);
    float step = DipAfter(flat, 0.4f, 1 / 120.0f), jump = DipAfter(flat, 1.84f, 1 / 120.0f), cliff = DipAfter(flat, 60, 1 / 120.0f);
    printf("knees bend %.2f off a step, %.2f from a jump, %.2f off a cliff\n", step, jump, cliff);
    assert(step < jump && jump > 0.08f && jump < 0.16f && jump < cliff && cliff < 0.45f);
    assert(fabsf(DipAfter(flat, 1.84f, 1 / 30.0f) - DipAfter(flat, 1.84f, 1 / 240.0f)) < 0.02f);

    // Forwards is fastest, and only forwards can be run
    float ahead = SpeedOf(flat, (PlayerInput){.move = {1, 0, 0}}), side = SpeedOf(flat, (PlayerInput){.move = {0, 1, 0}});
    float back = SpeedOf(flat, (PlayerInput){.move = {-1, 0, 0}});
    assert(back < side * 0.9f && side < ahead * 0.9f);
    assert(fabsf(SpeedOf(flat, (PlayerInput){.move = {-1, 0, 0}, .fast = true}) - back) < 0.01f);
    assert(SpeedOf(flat, (PlayerInput){.move = {1, 0, 0}, .fast = true}) > ahead * 2);

    // Soft ground is slower
    int soft[2] = {0};
    for (int i = 0; i < 40000; i++) {
        float x = (i % 200) * 61.0f - 6000, z = (float)(i / 200) * 61.0f - 6000;
        LandKind kind = LandKindAt(x, z);
        if ((kind != LAND_SNOW && kind != LAND_SAND) || PropsGround(x, z) > LandBed(x, z)) continue;
        assert(Firmness(x, z) < 1);
        soft[kind == LAND_SNOW]++;
    }
    assert(soft[0] > 0 && soft[1] > 0 && Firmness(flat.camera.position.x, flat.camera.position.z) == 1);

    // A sprint leaves the player out of breath, a stroll doesn't, and rest brings it back
    Player p = flat;
    for (int i = 0; i < 120 * 12; i++) Tire(&p, 1, 1 / 120.0f);
    assert(p.effort > 0.8f);
    Hold(&p, (PlayerInput){0}, 15);
    assert(p.effort < 0.2f);
    p = flat;
    Hold(&p, (PlayerInput){.move = {1, 0, 0}, .fast = true}, 1);
    assert(p.effort > 0.05f);
    p = flat;
    Hold(&p, (PlayerInput){.move = {1, 0, 0}}, 1);
    assert(p.effort < 0.02f);
}

// How far a running jump goes when the keys are let go at take-off
static float JumpLength(Player p, float seconds) {
    float x = p.camera.position.x;
    p.velocity = (Vector2){RUN_SPEED, 0};
    PlayerUpdate(&p, (PlayerInput){.jump = true}, seconds);
    while (!p.grounded) PlayerUpdate(&p, (PlayerInput){0}, seconds);
    return p.camera.position.x - x;
}

static void TestJumps(void) {
    // As far at any frame rate
    Player flat = StandWhere(0, 0.04f);
    assert(fabsf(JumpLength(flat, 1 / 30.0f) - JumpLength(flat, 1 / 240.0f)) < 0.1f);

    // Setting off covers the same ground too
    float walked[2];
    for (int fast = 0; fast < 2; fast++) {
        Player p = flat;
        int frames = fast ? 120 : 15;
        for (int i = 0; i < frames; i++) PlayerUpdate(&p, (PlayerInput){.move = {1, 0, 0}, .fast = true}, 0.5f / frames);
        walked[fast] = Vector2Distance((Vector2){p.camera.position.x, p.camera.position.z}, (Vector2){flat.camera.position.x, flat.camera.position.z});
    }
    assert(fabsf(walked[0] - walked[1]) < 0.05f);

    // Running up a hill, a jump still gets well clear of it
    Player p = StandWhere(0.5f, 0.8f);
    Face(&p, Vector2Normalize(Slope(p.camera.position.x, p.camera.position.z)));
    PlayerInput run = {.move = {1, 0, 0}, .fast = true};
    Hold(&p, run, 0.3f);
    run.jump = true;
    float clear = 0;
    PlayerUpdate(&p, run, 1 / 120.0f);
    run.jump = false;
    for (; !p.grounded; PlayerUpdate(&p, run, 1 / 120.0f)) clear = fmaxf(clear, Feet(&p) - Footing(p.camera.position.x, p.camera.position.z));
    printf("jumping uphill clears the ground by %.2f\n", clear);
    assert(clear > 1);
}

// Sprinting in straight lines across the world, the view never jolts
static void NoJolts(void) {
    srand(3);
    int falls = 0;
    float worst = 0;
    for (int run = 0; run < 100; run++) {
        float x = rand() % 8000 - 4000, z = rand() % 8000 - 4000, a = (rand() % 628) / 100.0f;
        if (LandBed(x, z) < 3) { run--; continue; }
        float eye = Footing(x, z) + EYE_HEIGHT;
        Player p = {.camera = {.position = {x, eye, z}, .target = {x + cosf(a) * 10, eye, z + sinf(a) * 10}, .up = {0, 1, 0}, .fovy = 60}, .grounded = true};
        for (int i = 0; i < 600; i++) {
            float y = p.camera.position.y;
            bool was = p.grounded;
            PlayerUpdate(&p, (PlayerInput){.move = {1, 0, 0}, .fast = true}, 1 / 60.0f);
            if (was) worst = fmaxf(worst, fabsf(p.camera.position.y - y));
            falls += was && !p.grounded;
        }
        for (int i = 0; i < 300; i++) PlayerUpdate(&p, (PlayerInput){0}, 1 / 60.0f);
        assert(p.grounded || Slope(p.camera.position.x, p.camera.position.z).x != 0); // every fall ends
    }
    printf("sprinting: %d falls, largest step in one frame %.2f\n", falls, worst);
    assert(falls > 0 && worst < 0.75f); // some runs went over a drop; the view never jolts
}

// The nearest part of the view stays inside the body, even swaying at a run, so it can't cut into a trunk
static void TestViewInsideBody(void) {
    for (int i = 0; i < 20000; i++) {
        float yaw = i * 0.7f, pitch = sinf(i * 0.13f) * 1.5f, distance = NEAR_DISTANCE;
        Player p = {.camera = {.target = {cosf(yaw) * cosf(pitch), sinf(pitch), sinf(yaw) * cosf(pitch)}, .up = {0, 1, 0}, .fovy = 60},
                    .velocity = {i % 2 ? RUN_SPEED : 0, 0}, .swing = i % 2 ? 1.5f : 0, .dip = i % 5 * 0.1f, .stride = i % 7 / 7.0f, .steps = i % 3};
        Camera3D view = PlayerView(&p);
        Vector3 ahead = Vector3Normalize(Vector3Subtract(view.target, view.position));
        Vector3 right = Vector3Normalize(Vector3CrossProduct(ahead, view.up)), up = Vector3CrossProduct(right, ahead);
        float high = distance * tanf(view.fovy * DEG2RAD / 2), wide = high * 16 / 9;
        for (int corner = 0; corner < 4; corner++) {
            Vector3 at = Vector3Add(view.position, Vector3Scale(ahead, distance));
            at = Vector3Add(at, Vector3Add(Vector3Scale(right, corner & 1 ? wide : -wide), Vector3Scale(up, corner & 2 ? high : -high)));
            assert(hypotf(at.x, at.z) < BODY_RADIUS);
        }
    }
}

// Afloat in the middle of a river, facing across it
static Player FloatIn(bool river) {
    for (int i = 0; i < 4000000; i++) {
        float x = (i % 2000) * 4.0f - 4000, z = (float)(i / 2000) * 4.0f - 4000, pace = Vector2Length(LandFlow(x, z));
        if (LandBed(x, z) > -3 || (river ? pace < 0.95f : pace > 0.001f)) continue;
        bool open = true; // deep all around
        for (int k = 0; k < 8; k++) open &= LandBed(x + 7 * cosf(k * PI / 4), z + 7 * sinf(k * PI / 4)) < (river ? -1.5f : -3);
        if (!open) continue;
        Player p = {.camera = {.position = {x, EYE_HEIGHT - FLOAT_DEPTH, z}, .up = {0, 1, 0}, .fovy = 60}, .grounded = true};
        Vector2 flow = LandFlow(x, z);
        Face(&p, river ? (Vector2){-flow.y, flow.x} : (Vector2){1, 0});
        return p;
    }
    assert(!"no such water");
    return (Player){0};
}

static void TestWater(void) {
    // A river carries a floating player along it, without a stroke; a lake leaves them where they are
    Player p = FloatIn(true);
    Vector3 from = p.camera.position;
    Vector2 flow = LandFlow(from.x, from.z);
    Hold(&p, (PlayerInput){0}, 3);
    Vector2 drift = {p.camera.position.x - from.x, p.camera.position.z - from.z};
    printf("a river carries you %.1f in 3 seconds\n", Vector2Length(drift));
    assert(Vector2DotProduct(drift, flow) > 2.5f && Vector2Length(drift) < 3 * CURRENT_SPEED + 0.1f && p.steps == 0);
    p = FloatIn(false);
    from = p.camera.position;
    Hold(&p, (PlayerInput){0}, 3);
    assert(Vector3Distance(from, p.camera.position) < 0.05f);

    // Strokes are slower than steps, and swimmers glide on after the last
    Hold(&p, (PlayerInput){.move = {1, 0, 0}}, 2);
    unsigned int strokes = p.steps;
    assert(strokes >= 1 && strokes <= 3);
    float speed = Vector2Length(p.velocity);
    Hold(&p, (PlayerInput){0}, 0.4f);
    assert(Vector2Length(p.velocity) > speed * 0.35f);

    // Afloat, the eyes stay above water however long they swim; looking down on the way dives
    p = FloatIn(false);
    PlayerInput swim = {.move = {1, 0, 0}};
    for (int i = 0; i < 120 * 2; i++) PlayerUpdate(&p, swim, 1 / 120.0f), assert(PlayerView(&p).position.y > NEAR_DISTANCE);
    p = FloatIn(false);
    p.camera.target.y -= 1; // 45 degrees
    Hold(&p, swim, 1.5f);
    assert(p.camera.position.y < -0.3f);
    Hold(&p, (PlayerInput){0}, 8); // and doing nothing floats back up
    assert(p.sunk == 0 && PlayerView(&p).position.y > NEAR_DISTANCE);

    // Diving straight down stops short of the bottom, at any frame rate, and Space comes back up
    for (int rate = 30; rate <= 240; rate *= 8) {
        p = FloatIn(false);
        for (int i = 0; i < rate * 12; i++) {
            PlayerUpdate(&p, (PlayerInput){.move = {0, 0, -1}}, 1.0f / rate);
            assert(p.camera.position.y >= LandBed(p.camera.position.x, p.camera.position.z) + OFF_BED - 0.01f);
        }
        assert(p.camera.position.y < -1.5f && p.effort > 0.3f);
        for (int i = 0; i < rate * 12; i++) PlayerUpdate(&p, (PlayerInput){.move = {0, 0, 1}, .jump = true}, 1.0f / rate);
        assert(p.sunk == 0 && p.grounded);
    }

    // Plunging in goes under, further from higher up, and comes back
    float depths[2];
    for (int high = 0; high < 2; high++) {
        p = FloatIn(false);
        p.camera.position.y += high ? 60 : 2, p.camera.target.y += high ? 60 : 2, p.grounded = false;
        depths[high] = 9;
        for (int i = 0; i < 120 * 12; i++) {
            PlayerUpdate(&p, (PlayerInput){0}, 1 / 120.0f);
            depths[high] = fminf(depths[high], PlayerView(&p).position.y);
        }
        assert(p.grounded && p.sunk == 0);
    }
    printf("plunging in takes the eyes to %.2f from 2 up, %.2f from 60\n", depths[0], depths[1]);
    assert(depths[0] < -0.2f && depths[1] < depths[0]);

    // Swimming ashore along the bottom, from many places: never into the ground, never a jolt, and standing in the end
    int ashore = 0;
    float worst = 0;
    for (int i = 0; i < 40; i++) {
        p = FloatIn(false);
        Face(&p, (Vector2){cosf(i * PI / 20), sinf(i * PI / 20)});
        for (int k = 0; k < 120 * 90; k++) {
            float y = p.camera.position.y;
            PlayerUpdate(&p, (PlayerInput){.move = {1, 0, p.camera.position.y > -1.5f && p.afloat > 0.5f ? -1 : 0}, .fast = true}, 1 / 120.0f);
            assert(p.camera.position.y > LandBed(p.camera.position.x, p.camera.position.z) + 0.3f);
            if (p.grounded && p.afloat > 0.01f) worst = fmaxf(worst, fabsf(p.camera.position.y - y) * 120);
            if (LandBed(p.camera.position.x, p.camera.position.z) > 1) { ashore++; assert(p.sunk == 0); break; }
        }
    }
    printf("%d of 40 divers came ashore, moving up or down at most %.1f a second\n", ashore, worst);
    assert(ashore >= 5 && worst < 7); // the lake is too wide to cross most ways
}

int main(void) {
    TestViewInsideBody();
    for (int seed = 0; seed < 20; seed++) {
        LandSeed(seed);
        Player p = PlayerSpawn();
        assert(Feet(&p) >= 2.99f && p.grounded && !p.flying);
    }
    LandSeed(1);

    // Jumps are the same height at any frame rate
    float expected = JUMP_SPEED * JUMP_SPEED / (2 * GRAVITY);
    assert(fabsf(JumpHeight(1 / 240.0f) - expected) < 0.02f);
    assert(fabsf(JumpHeight(1 / 30.0f) - expected) < 0.05f);

    WalkingFeel();
    TestBobNeverJumps();
    TestBody();
    TestJumps();
    TestWater();
    NoJolts();

    // A long run: feet stay on the ground, or float in deep water, up and down every hill
    Player p = PlayerSpawn();
    int floating = 0, dry = 0, bumped = 0;
    for (int i = 0; i < 40000; i++) {
        Vector3 before = p.camera.position;
        PlayerUpdate(&p, (PlayerInput){.move = {1, 1, 1}, .fast = true}, 1 / 60.0f);
        Vector3 now = p.camera.position;
        float bed = LandBed(now.x, now.z);
        // On the ground, or a step below what's being climbed onto; otherwise falling towards it
        float footing = Footing(now.x, now.z);
        if (p.grounded) assert(Feet(&p) <= footing + 0.001f && footing - Feet(&p) < EYE_HEIGHT + p.sunk);
        else assert(Feet(&p) + p.sunk >= footing - 0.001f);
        assert(p.sunk > 0 || PlayerView(&p).position.y > NEAR_DISTANCE); // eyes above water, but for a plunge
        float speed = Vector2Distance((Vector2){before.x, before.z}, (Vector2){now.x, now.z}) * 60;
        Vector2 trunk = PropsPush(now.x, now.z, BODY_RADIUS - 0.01f);
        assert(trunk.x == 0 && trunk.y == 0); // never inside a tree
        trunk = PropsPush(now.x, now.z, 1);
        if (trunk.x != 0 || trunk.y != 0) bumped++;
        assert(speed < 40); // sliding never runs away
        if (bed > 1) dry++;
        if (bed < -5) floating++, assert(speed < RUN_SPEED * (1 - WATER_SLOWDOWN) + 5); // slows on entering
    }
    assert(floating > 500 && dry > 500 && bumped > 50); // all were really tested

    // Jumps while running up steep hills aren't cut short by the slope
    p = PlayerSpawn(); // there are hills near the start
    int uphill = 0;
    for (int i = 0; i < 60000; i++) {
        Player before = p;
        PlayerInput run = {.move = {1, 1, 0}, .fast = true};
        PlayerUpdate(&p, run, 1 / 60.0f);
        if (!p.grounded) continue;
        Vector2 slope = Slope(p.camera.position.x, p.camera.position.z); // where the jump starts
        if (Feet(&before) < 1 || Feet(&p) - Feet(&before) < 0.05f || Vector2Length(slope) > SLIDE_SLOPE) continue; // only steep, dry climbs
        uphill++;
        Player jumper = p;
        run.jump = true;
        PlayerUpdate(&jumper, run, 1 / 60.0f);
        assert(!jumper.grounded && jumper.riseSpeed > 0);
        assert(Feet(&jumper) >= Footing(jumper.camera.position.x, jumper.camera.position.z) - 0.001f);
    }
    assert(uphill > 20);

    // Flying never goes underground; switching to walking falls, then lands
    p.flying = true;
    for (int i = 0; i < 200; i++) PlayerUpdate(&p, (PlayerInput){.move = {1, 0, -1}, .fast = true}, 0.1f);
    assert(Feet(&p) >= LandHeight(p.camera.position.x, p.camera.position.z) - 0.001f);
    for (int i = 0; i < 20; i++) PlayerUpdate(&p, (PlayerInput){.move = {0, 0, 1}}, 0.1f);
    for (int i = 0; i < 100; i++) PlayerUpdate(&p, (PlayerInput){.move = {0, 0, 1}, .fast = true}, 0.1f);
    assert(fabsf(p.camera.position.y - CEILING) < 0.01f); // nor out of sight of the land
    for (int i = 0; i < 100 && Feet(&p) > 60; i++) PlayerUpdate(&p, (PlayerInput){.move = {0, 0, -1}}, 0.1f);
    p.flying = false;
    PlayerUpdate(&p, (PlayerInput){0}, 0.1f);
    assert(!p.grounded && p.riseSpeed < 0);
    for (int i = 0; i < 100; i++) PlayerUpdate(&p, (PlayerInput){0}, 0.1f);
    assert(p.grounded && fabsf(Feet(&p) - Footing(p.camera.position.x, p.camera.position.z)) < 0.001f);

    // Looking straight down and up again keeps the way the player faces, even far from the start
    for (int i = 0; i < 40; i++) {
        p = PlayerSpawn();
        p.flying = true;
        p.camera.position.x += 65536 + i * 3.37f, p.camera.target.x += 65536 + i * 3.37f;
        PlayerUpdate(&p, (PlayerInput){.look = {i * 9, 0}}, 1 / 60.0f);
        Vector2 before = Forward(&p.camera);
        for (int k = 0; k < 120; k++) PlayerUpdate(&p, (PlayerInput){.look = {0, k < 80 ? 3 : -3}}, 1 / 60.0f);
        assert(Vector2Distance(before, Forward(&p.camera)) < 0.005f); // a quarter of a degree
    }

    puts("player tests passed");
    return 0;
}
