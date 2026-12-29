#include "actors/deer.h"
#include "raymath.h"
#include "rlgl.h"
#include "sky/shading.h"
#include "world/land.h"
#include "world/noise.h"
#include "world/props.h"
#include <math.h>
#include <stddef.h>

#define HERD_CELL 80         // units; each square of the map holds at most one herd
#define HERD_CHANCE 0.6f
#define HERD_MOST 5
#define HERDS 32             // most herds alive at once
#define WAKE_RANGE 200.0f    // herds nearer than this come alive
#define SLEEP_RANGE 250.0f   // and are forgotten beyond this
#define ROAM 25.0f           // how far a deer strays from the herd's home
#define WALK 1.2f            // units per second
#define STRIDE 0.7f          // how far a hoof travels under the body while planted
#define STANCE 0.75f         // share of a step cycle each hoof is on the ground
#define DEER_VERTICES 900    // room for one deer's shape
#define MOST_DEER 96         // most shaped at once
#define FLEE 18.0f           // faster than the player can run
#define APART 1.6f           // how close herd mates stand
// How far off a deer notices someone: farther if it can see them, and if they make noise
#define SEES 30.0f
#define HEARS 10.0f          // the blind spot behind: 60 degrees
#define PER_SPEED 7.0f       // extra distance for each unit a second the player moves
#define SMELLS 12.0f         // extra straight downwind of them, in a clear day's breeze
#define NECK 1.3f            // furthest the head turns, in radians: 75 degrees
#define EYES 1.3f            // how high a grown deer's are
#define BOLT 0.6f            // runs when they come this share of that distance

typedef enum { GRAZE, LOOK, STROLL, WATCH, FLEEING } Mood;

typedef struct {
    float x, z, heading;  // heading in radians from +x towards +z
    float size;           // 1 is grown
    float phase;          // through the step cycle, 0 to 1
    float gait;           // 0 standing to 1 walking, so legs settle when it stops
    float head;           // 0 up to 1 down at the grass
    float left;           // seconds before doing something else
    float run;            // 0 to 1, how far into a bounding run
    float tail;           // 0 down to 1 up, showing white
    float delay;          // seconds before a startled deer gets going
    float turning;        // radians per second while walking
    float look;           // how far the head is turned from the body, positive to its right
    float alert;          // 0 to 1, how far the ears are pricked
    float clock;          // seconds, for the ears
    unsigned int random;
    Mood mood;
    bool antlers;
} Deer;

typedef struct {
    int cellX, cellZ, count; // count is 0 for a free slot
    float homeX, homeZ;
    float quiet; // seconds before the herd gives another alarm
    Deer deer[HERD_MOST];
} Herd;

static Herd herds[HERDS];

static float Roll(unsigned int *state) { // xorshift, 0 to 1
    *state ^= *state << 13, *state ^= *state >> 17, *state ^= *state << 5;
    return (*state & 0xffffff) / (float)0x1000000;
}

// The player, as the deer sense them
static struct { float x, y, z, height, speed; } threat;
static Vector2 breeze; // the way it blows; longer when stronger
static DeerNoise audible;

DeerNoise DeerListen(void) { return audible; }

void DeerWind(float strength) { breeze = Vector2Scale((Vector2){0.82f, 0.57f}, fminf(strength, 1.5f)); } // as the grass leans

// The way from the player to a deer, shorter the more it is below or above them, and how far that is
static float Bearing(const Deer *d, Vector2 *towards) {
    float dx = d->x - threat.x, dz = d->z - threat.z;
    float far = hypotf(hypotf(dx, dz), threat.y - LandBed(d->x, d->z) - EYES * d->size);
    *towards = far > 0 ? (Vector2){dx / far, dz / far} : (Vector2){0};
    return far;
}

// A stamp and a snort, fainter from farther away
static void Alarm(Herd *herd, const Deer *d) {
    audible.alarms++;
    audible.alarmLoud = 1 / (1 + Bearing(d, &audible.alarm) / 40);
    herd->quiet = 5 + 4 * Roll(&herd->deer[0].random);
}

// Whether a deer may stand here: dry, not too steep, and clear of trunks, rocks and logs
static bool Open(float x, float z) {
    float y = LandBed(x, z);
    if (y < 1 || y > TREE_LINE) return false;
    if (fabsf(LandBed(x + 1, z) - y) > 0.8f || fabsf(LandBed(x, z + 1) - y) > 0.8f) return false;
    Vector2 push = PropsPush(x, z, 0.8f);
    return push.x == 0 && push.y == 0 && PropsGround(x, z) <= y;
}

// --- Which herds are alive --------------------------------------------------

static bool Wake(Herd *herd, int cellX, int cellZ) {
    unsigned int random = NoiseHash(cellX, cellZ, 20) | 1;
    if (Roll(&random) > HERD_CHANCE) return false;
    float x = 0, z = 0;
    bool found = false;
    for (int try = 0; try < 8 && !found; try++) {
        x = (cellX + Roll(&random)) * HERD_CELL, z = (cellZ + Roll(&random)) * HERD_CELL;
        found = Open(x, z);
    }
    if (!found) return false;

    bool male = Roll(&random) < 0.2f; // males are mostly on their own
    int wanted = male ? 1 : 2 + (int)(Roll(&random) * (HERD_MOST - 1));
    *herd = (Herd){.cellX = cellX, .cellZ = cellZ, .homeX = x, .homeZ = z};
    for (int try = 0; try < 40 && herd->count < wanted; try++) {
        float dx = x + (Roll(&random) - 0.5f) * 12, dz = z + (Roll(&random) - 0.5f) * 12;
        if (try > 0 && !Open(dx, dz)) continue;
        if (try == 0) dx = x, dz = z;
        Deer *d = &herd->deer[herd->count++];
        *d = (Deer){.x = dx, .z = dz, .heading = Roll(&random) * 2 * PI, .antlers = male,
                    .size = male ? 1.1f : 0.82f + 0.2f * Roll(&random), .phase = Roll(&random),
                    .left = Roll(&random) * 8, .mood = GRAZE, .head = 1};
        d->random = random ^ 0x5bd1e995u * herd->count;
    }
    return true;
}

static float HerdDistance(float x, float z, Vector3 eye) { return hypotf(x - eye.x, z - eye.z); }

static float NearestDeer(const Herd *h, Vector3 eye) {
    float near = INFINITY;
    for (int k = 0; k < h->count; k++) near = fminf(near, HerdDistance(h->deer[k].x, h->deer[k].z, eye));
    return near;
}

static void WakeAndSleep(Vector3 eye) {
    // Forgotten only once both the deer and the square they came from are far off: a herd that
    // fled stays itself, rather than a new one appearing where it started
    for (int i = 0; i < HERDS; i++) {
        Herd *h = &herds[i];
        if (h->count && NearestDeer(h, eye) > SLEEP_RANGE &&
            HerdDistance((h->cellX + 0.5f) * HERD_CELL, (h->cellZ + 0.5f) * HERD_CELL, eye) > SLEEP_RANGE) h->count = 0;
    }

    int reach = (int)(WAKE_RANGE / HERD_CELL) + 1;
    int eyeX = (int)floorf(eye.x / HERD_CELL), eyeZ = (int)floorf(eye.z / HERD_CELL);
    for (int cz = eyeZ - reach; cz <= eyeZ + reach; cz++) {
        for (int cx = eyeX - reach; cx <= eyeX + reach; cx++) {
            if (HerdDistance((cx + 0.5f) * HERD_CELL, (cz + 0.5f) * HERD_CELL, eye) > WAKE_RANGE) continue;
            Herd *slot = NULL;
            bool alive = false;
            for (int i = 0; i < HERDS; i++) {
                if (!herds[i].count) slot = slot ? slot : &herds[i];
                else if (herds[i].cellX == cx && herds[i].cellZ == cz) alive = true;
            }
            if (!alive && slot) Wake(slot, cx, cz);
        }
    }
}

// --- Behaviour --------------------------------------------------------------

static void Decide(Deer *d) {
    float pick = Roll(&d->random);
    if (d->mood != STROLL && pick < 0.45f) {
        d->mood = STROLL;
        d->left = 3 + 6 * Roll(&d->random);
        d->turning = (Roll(&d->random) - 0.5f) * 0.7f;
    } else if (d->mood != LOOK && pick < 0.65f) {
        d->mood = LOOK;
        d->left = 1.5f + 3 * Roll(&d->random);
    } else {
        d->mood = GRAZE;
        d->left = 4 + 9 * Roll(&d->random);
    }
}

static float Ease(float from, float to, float rate, float seconds) { return from + (to - from) * (1 - expf(-rate * seconds)); }

// Whether the land rises above the line from this deer's eyes to the player's
static bool BehindHill(const Deer *d, float flat) {
    float from = LandBed(d->x, d->z) + EYES * d->size;
    int steps = (int)(flat / 2);
    for (int i = 1; i < steps; i++) {
        float t = (float)i / steps;
        if (LandBed(Lerp(d->x, threat.x, t), Lerp(d->z, threat.z, t)) > Lerp(from, threat.y, t)) return true;
    }
    return false;
}

// How near the player is, and how near they may come before this deer notices
static float Sense(const Deer *d, float *notice) {
    float dx = threat.x - d->x, dz = threat.z - d->z, flat = hypotf(dx, dz);
    bool seen = cosf(d->heading) * dx + sinf(d->heading) * dz > -0.866f * flat; // a dot product: all but 60 degrees behind
    float downwind = flat > 0 ? -(breeze.x * dx + breeze.y * dz) / flat : 0; // how much of the wind blows from them to here
    float extra = PER_SPEED * fminf(threat.speed, 8) + SMELLS * fmaxf(downwind, 0), distance = hypotf(flat, threat.height);
    // Looking for hills is the slow part, so only when seeing them would matter: 20 more is still "not safe yet"
    if (seen && distance < SEES + extra + 20) seen = !BehindHill(d, flat);
    *notice = (seen ? SEES : HEARS) + extra;
    return distance;
}

// One bolts, and the rest of the herd follows a moment later
static void Startle(Herd *herd, const Deer *first) {
    bool running = false;
    for (int k = 0; k < herd->count; k++) running |= herd->deer[k].mood == FLEEING;
    if (!running) Alarm(herd, first);
    for (int k = 0; k < herd->count; k++) {
        Deer *d = &herd->deer[k];
        if (d->mood == FLEEING) continue;
        d->mood = FLEEING;
        d->left = 4 + 2 * Roll(&d->random);
        d->delay = 0.5f * Roll(&d->random);
    }
}

// Turns towards a heading, no faster than rate
static void TurnTo(Deer *d, float heading, float rate, float seconds) {
    float off = remainderf(heading - d->heading, 2 * PI);
    d->heading += Clamp(off, -rate * seconds, rate * seconds);
}

// The way away from the player that isn't blocked, trying ever wider to each side.
// In thick cover there may be no clear run, so a clear next few steps will do.
static float Escape(const Deer *d) {
    float away = atan2f(d->z - threat.z, d->x - threat.x);
    for (float reach = 7; reach >= 1.75f; reach /= 2) {
        for (int i = 0; i < 11; i++) {
            int wider = (i + 1) / 2; // 0, 1, 1, 2, 2 and so on: each angle to both sides
            float a = away + wider * (i % 2 ? 0.5f : -0.5f);
            if (Open(d->x + cosf(a) * reach, d->z + sinf(a) * reach) && Open(d->x + cosf(a) * reach / 2, d->z + sinf(a) * reach / 2)) return a;
        }
    }
    return away + PI; // cornered: break back past them
}

static bool Move(Deer *d, float speed, float seconds) {
    float x = d->x + cosf(d->heading) * speed * seconds, z = d->z + sinf(d->heading) * speed * seconds;
    if (!Open(x, z)) return false;
    d->x = x, d->z = z;
    return true;
}

static void Live(Deer *d, Herd *herd, float seconds) {
    float notice, distance = Sense(d, &notice);
    if (d->mood != FLEEING) {
        if (distance < notice * BOLT) {
            Startle(herd, d);
            d->delay = 0;
        } else if (distance < notice) {
            d->mood = WATCH;
            d->left = 3; // keeps watching a while after they back off
            if (herd->quiet <= 0) Alarm(herd, d);
        }
    }

    d->left -= seconds;
    if (d->left <= 0) {
        if (d->mood == FLEEING && distance < notice + 20) d->left = 1; // not safe yet
        else if (d->mood == FLEEING) {
            d->mood = LOOK, d->left = 3;
            herd->homeX = d->x, herd->homeZ = d->z; // settles where it ended up
        } else if (d->mood == WATCH) d->mood = LOOK, d->left = 2;
        else Decide(d);
    }

    bool running = d->mood == FLEEING && (d->delay -= seconds) <= 0;
    d->head = Ease(d->head, d->mood == GRAZE ? 1 : d->mood == FLEEING ? 0.2f : 0, d->mood >= WATCH ? 8 : 2.5f, seconds);
    d->tail = Ease(d->tail, d->mood == FLEEING, 10, seconds);
    d->run = Ease(d->run, running, running ? 8 : 3, seconds);
    d->gait = Ease(d->gait, d->mood == STROLL || running, 4, seconds);

    float side = remainderf(atan2f(threat.z - d->z, threat.x - d->x) - d->heading, 2 * PI); // which way the player is
    float look = d->mood == WATCH ? Clamp(side, -NECK, NECK) // eyes on them
               : d->mood == LOOK ? (sinf(d->left * 1.6f + d->size * 40) > 0 ? 0.8f : -0.8f) : 0; // about, to one side and the other
    d->look = Ease(d->look, look, d->mood == WATCH ? 7 : 3, seconds);
    d->alert = Ease(d->alert, d->mood == WATCH, 8, seconds);
    d->clock += seconds;

    if (running || d->run > 0.05f) { // slows to a stop, rather than stopping dead
        TurnTo(d, Escape(d), 6, seconds);
        d->phase = fmodf(d->phase + seconds * 2.4f, 1);
        float speed = FLEE * d->run; // gathers itself for a moment
        bool moved = Move(d, speed, seconds);
        for (int i = 2; i < 12 && !moved; i++) { // something in the way: swerve at once
            int wider = i / 2; // 1, 1, 2, 2 and so on: each angle to both sides
            float swerve = wider * (i % 2 ? 0.5f : -0.5f), facing = d->heading;
            d->heading += swerve;
            moved = Move(d, speed, seconds);
            d->heading = facing;
            if (moved) TurnTo(d, facing + swerve, 12, seconds); // steps aside now, and the body soon follows
        }
    } else if (d->mood == WATCH) {
        if (fabsf(side) > NECK) TurnTo(d, d->heading + side, 0.8f, seconds); // the neck can't reach, so the body helps
    } else if (d->mood == STROLL && d->head < 0.3f) { // lifts its head before setting off
        float turn = d->turning;
        float homeX = herd->homeX - d->x, homeZ = herd->homeZ - d->z;
        float aside = cosf(d->heading) * homeZ - sinf(d->heading) * homeX; // positive if home is to the right
        if (homeX * homeX + homeZ * homeZ > ROAM * ROAM) turn = aside > 0 ? 0.9f : -0.9f;
        if (!Open(d->x + cosf(d->heading) * 3, d->z + sinf(d->heading) * 3)) turn = d->turning < 0 ? -1.8f : 1.8f;
        d->heading += turn * seconds;
        if (Move(d, WALK, seconds)) // otherwise stays put and keeps turning
            d->phase = fmodf(d->phase + seconds * WALK * STANCE / (STRIDE * d->size), 1); // so planted hooves don't slide
    }
}

// Herd mates step apart rather than stand inside each other
static void Space(Herd *herd) {
    for (int i = 0; i < herd->count; i++) {
        for (int k = i + 1; k < herd->count; k++) {
            Deer *a = &herd->deer[i], *b = &herd->deer[k];
            float dx = b->x - a->x, dz = b->z - a->z, d = hypotf(dx, dz);
            if (d >= APART) continue;
            float share = d > 0.01f ? (APART - d) / 2 / d : 0;
            if (d <= 0.01f) dx = 1, share = APART / 2;
            if (Open(a->x - dx * share, a->z - dz * share)) a->x -= dx * share, a->z -= dz * share;
            if (Open(b->x + dx * share, b->z + dz * share)) b->x += dx * share, b->z += dz * share;
        }
    }
}

void DeerUpdate(Vector3 eye, float seconds) {
    static Vector3 last;
    float moved = hypotf(eye.x - last.x, eye.z - last.z);
    last = eye;
    threat.x = eye.x, threat.y = eye.y, threat.z = eye.z;
    threat.height = fmaxf(eye.y - LandHeight(eye.x, eye.z) - 2, 0); // flying high is no danger
    threat.speed = seconds > 0 && moved < 20 ? moved / seconds : 0; // a big jump is not movement

    WakeAndSleep(eye);
    for (int i = 0; i < HERDS; i++) {
        herds[i].quiet -= seconds;
        for (int k = 0; k < herds[i].count; k++) Live(&herds[i].deer[k], &herds[i], seconds);
        Space(&herds[i]);
    }

    // Hoofbeats from all that are running, the nearest counting most
    Vector2 from = {0};
    float total = 0;
    for (int i = 0; i < HERDS; i++) {
        for (int k = 0; k < herds[i].count; k++) {
            const Deer *d = &herds[i].deer[k];
            if (d->run < 0.3f) continue;
            Vector2 towards;
            float far = Bearing(d, &towards), share = d->run / (1 + far * far / 400);
            from = Vector2Add(from, Vector2Scale(towards, share));
            total += share;
        }
    }
    audible.hoofLoud = fminf(total, 1);
    audible.hooves = total > 0 ? Vector2Scale(from, 1 / total) : (Vector2){0};
}

// --- Shape ------------------------------------------------------------------

typedef struct { float x, y, z, paint; } DeerVertex;
typedef enum { COAT, PALE, DARK, HORN } Paint;

typedef struct {
    DeerVertex *out;
    int count;
    Vector3 origin, forward, up, right; // the deer's own space, in camera-relative world space
    float size;
} Body;

// Where a point in the deer's own space (x forward, y up, z right) is in the world
static Vector3 Place(const Body *b, float x, float y, float z) {
    Vector3 at = Vector3Add(Vector3Scale(b->forward, x * b->size), Vector3Scale(b->up, y * b->size));
    return Vector3Add(b->origin, Vector3Add(at, Vector3Scale(b->right, z * b->size)));
}

// A space of its own for a part that turns: carried by the body b, centred at a point, facing yaw to its right
static Body Turned(const Body *b, Vector3 at, float yaw) {
    Body part = *b;
    part.origin = at;
    part.forward = Vector3Add(Vector3Scale(b->forward, cosf(yaw)), Vector3Scale(b->right, sinf(yaw)));
    part.right = Vector3Subtract(Vector3Scale(b->right, cosf(yaw)), Vector3Scale(b->forward, sinf(yaw)));
    return part;
}

// A six-sided tapering beam between two world points
static void Beam(Body *b, Vector3 from, Vector3 to, float fromRadius, float toRadius, Paint paint) {
    Vector3 axis = Vector3Normalize(Vector3Subtract(to, from));
    Vector3 helper = fabsf(axis.y) < 0.9f ? (Vector3){0, 1, 0} : (Vector3){1, 0, 0};
    Vector3 u = Vector3Normalize(Vector3CrossProduct(helper, axis)), w = Vector3CrossProduct(u, axis);
    for (int i = 0; i < 6; i++) {
        float a = i * PI / 3, c = (i + 1) * PI / 3;
        Vector3 one = Vector3Add(Vector3Scale(u, cosf(a)), Vector3Scale(w, sinf(a)));
        Vector3 two = Vector3Add(Vector3Scale(u, cosf(c)), Vector3Scale(w, sinf(c)));
        Vector3 a0 = Vector3Add(from, Vector3Scale(one, fromRadius * b->size)), a1 = Vector3Add(to, Vector3Scale(one, toRadius * b->size));
        Vector3 b0 = Vector3Add(from, Vector3Scale(two, fromRadius * b->size)), b1 = Vector3Add(to, Vector3Scale(two, toRadius * b->size));
        Vector3 corners[6] = {b0, a0, a1, b0, a1, b1};
        int first = fromRadius > 0 ? 0 : 3, last = toRadius > 0 ? 6 : 3;
        for (int k = first; k < last; k++)
            b->out[b->count++] = (DeerVertex){corners[k].x, corners[k].y, corners[k].z, (float)paint};
    }
}

// How far ahead of its hip a hoof is, and how high it is lifted, at this point of the cycle
static void Step(float phase, float run, float *ahead, float *lift) {
    float stance = Lerp(STANCE, 0.35f, run), stride = Lerp(STRIDE, 1.1f, run);
    if (phase < stance) {
        *ahead = stride * (0.5f - phase / stance); // planted: the body passes over it
        *lift = 0;
    } else {
        float t = (phase - stance) / (1 - stance);
        *ahead = stride * (t - 0.5f);
        *lift = Lerp(0.12f, 0.3f, run) * sinf(t * PI);
    }
}

static int Shape(const Deer *d, Vector3 eye, DeerVertex *out) {
    float cosine = cosf(d->heading), sine = sinf(d->heading), s = d->size;
    // The body tilts with the ground under its front and back legs
    float front = LandBed(d->x + cosine * 0.38f * s, d->z + sine * 0.38f * s);
    float back = LandBed(d->x - cosine * 0.42f * s, d->z - sine * 0.42f * s);
    Body b = {.out = out, .size = s};
    b.forward = Vector3Normalize((Vector3){cosine * 0.8f * s, front - back, sine * 0.8f * s});
    b.right = (Vector3){-sine, 0, cosine};
    b.up = Vector3CrossProduct(b.right, b.forward);
    float hop = d->run * 0.3f * fmaxf(sinf(2 * PI * d->phase), 0) * s; // a run leaves the ground
    b.origin = (Vector3){d->x - eye.x, (front + back) / 2 + hop - eye.y, d->z - eye.z};
    // Tilting about the ground would swing the body off its legs, so it's moved back to be right above them
    b.origin = Vector3Add(b.origin, Vector3Scale(Vector3Subtract((Vector3){0, 1, 0}, b.up), 0.77f * s));

    // Trunk of the body: rump, hips, belly, chest, breast
    Beam(&b, Place(&b, -0.62f, 0.82f, 0), Place(&b, -0.48f, 0.80f, 0), 0, 0.19f, PALE);
    Beam(&b, Place(&b, -0.48f, 0.80f, 0), Place(&b, -0.05f, 0.76f, 0), 0.19f, 0.22f, COAT);
    Beam(&b, Place(&b, -0.05f, 0.76f, 0), Place(&b, 0.36f, 0.79f, 0), 0.22f, 0.23f, COAT);
    Beam(&b, Place(&b, 0.36f, 0.79f, 0), Place(&b, 0.54f, 0.80f, 0), 0.23f, 0, COAT);
    float tailX = Lerp(-0.70f, -0.72f, d->tail), tailY = Lerp(0.72f, 1.14f, d->tail); // raised as a warning
    Beam(&b, Place(&b, -0.58f, 0.88f, 0), Place(&b, tailX, tailY, 0), Lerp(0.06f, 0.11f, d->tail), 0, PALE);

    // Neck and head, swinging down to graze. The neck turns on the body, and the head as much again on the neck.
    Body neck = Turned(&b, Place(&b, 0.42f, 0.86f, 0), d->look / 2);
    float tilt = Lerp(56, -58, d->head) * DEG2RAD;
    Vector3 poll = Place(&neck, cosf(tilt) * 0.46f, sinf(tilt) * 0.46f, 0); // where they meet
    Beam(&b, neck.origin, poll, 0.155f, 0.085f, COAT);
    Body head = Turned(&neck, poll, d->look / 2);
    float nose = Lerp(-18, -75, d->head) * DEG2RAD, noseX = cosf(nose), noseY = sinf(nose);
    Vector3 eyes = Place(&head, noseX * 0.12f, noseY * 0.12f, 0), tip = Place(&head, noseX * 0.30f, noseY * 0.30f, 0);
    Beam(&b, Place(&head, noseX * -0.08f, noseY * -0.08f, 0), eyes, 0, 0.095f, COAT);
    Beam(&b, eyes, tip, 0.095f, 0.042f, COAT);
    Beam(&b, tip, Place(&head, noseX * 0.34f, noseY * 0.34f, 0), 0.042f, 0, DARK);
    for (int side = -1; side <= 1; side += 2) {
        // Ears prick forwards when alert, lie back when running, and now and then one flicks
        float beat = fmodf(d->clock + d->size * 40, side < 0 ? 3.7f : 5.3f) / 0.25f;
        float flick = beat < 1 ? sinf(beat * PI) : 0, along = -0.05f + 0.09f * d->alert - 0.10f * d->run;
        Vector3 ear = Place(&head, along - 0.05f * flick, 0.21f + 0.03f * d->alert - 0.08f * flick, (0.15f - 0.05f * d->alert + 0.05f * flick) * side);
        Beam(&b, Place(&head, 0, 0.05f, 0.05f * side), ear, 0.035f, 0, COAT);
        if (!d->antlers) continue;
        Vector3 root = Place(&head, 0.02f, 0.06f, 0.035f * side);
        Vector3 bend = Place(&head, -0.08f, 0.30f, 0.20f * side);
        Vector3 end = Place(&head, 0.12f, 0.45f, 0.20f * side);
        Beam(&b, root, bend, 0.028f, 0.02f, HORN);
        Beam(&b, bend, end, 0.02f, 0, HORN);
        Beam(&b, bend, Place(&head, -0.14f, 0.48f, 0.25f * side), 0.018f, 0, HORN);
    }

    // Walking moves one leg at a time: left hind, left fore, right hind, right fore.
    // Running bounds: both hind legs nearly together, then both fore legs.
    static const struct { float x, z, offset, bound; bool hind; } legs[4] = {
        {-0.42f, -0.13f, 0.00f, 0.00f, true}, {0.38f, -0.12f, 0.75f, 0.50f, false},
        {-0.42f, 0.13f, 0.50f, 0.10f, true}, {0.38f, 0.12f, 0.25f, 0.60f, false}};
    for (int i = 0; i < 4; i++) {
        float ahead, lift;
        float offset = Lerp(legs[i].offset, legs[i].bound, d->run); // eased, so no leg jumps to its new place
        Step(fmodf(d->phase + offset, 1), d->run, &ahead, &lift);
        ahead *= d->gait, lift *= d->gait;
        float along = legs[i].x + ahead;
        float fx = d->x + (cosine * along - sine * legs[i].z) * s, fz = d->z + (sine * along + cosine * legs[i].z) * s;
        Vector3 hoof = {fx - eye.x, LandBed(fx, fz) + lift * s + hop - eye.y, fz - eye.z}; // each on its own ground
        Vector3 top = Place(&b, legs[i].x, 0.74f, legs[i].z);
        Vector3 knee = Vector3Lerp(top, hoof, 0.52f); // hocks point back, fore knees lift forwards
        knee = Vector3Add(knee, Vector3Scale(b.forward, (legs[i].hind ? -0.13f : 0.015f + lift * 1.2f) * s));
        Vector3 ankle = Vector3Add(hoof, (Vector3){0, 0.07f * s, 0});
        Beam(&b, top, knee, legs[i].hind ? 0.10f : 0.075f, 0.035f, COAT);
        Beam(&b, knee, ankle, 0.035f, 0.024f, COAT);
        Beam(&b, ankle, hoof, 0.028f, 0.038f, DARK);
    }
    return b.count;
}

// --- Drawing ----------------------------------------------------------------

#define MOST_VERTICES (MOST_DEER * DEER_VERTICES)

static const char *deerVertexShader =
    "#version 330\n"
    "layout(location = 0) in vec4 vertex;\n" // position relative to the camera, and paint
    "uniform mat4 mvp;\n"
    "out vec3 position;\n"
    "flat out float paint;\n"
    "void main() {\n"
    "    position = vertex.xyz;\n"
    "    paint = vertex.w;\n"
    "    gl_Position = mvp * vec4(position, 1.0);\n"
    "}\n";

static const char *deerFragmentShader =
    "#version 330\n"
    "in vec3 position;\n"
    "flat in float paint;\n"
    "out vec4 color;\n"
    SHADE_GLSL
    "void main() {\n"
    "    vec3 normal = faceNormal(position);\n"
    "    vec3 c = paint < 0.5 ? vec3(0.170, 0.085, 0.038)\n" // coat
    "           : paint < 1.5 ? vec3(0.42, 0.37, 0.28)\n"    // rump and tail
    "           : paint < 2.5 ? vec3(0.025, 0.018, 0.014)\n" // nose and hooves
    "                         : vec3(0.23, 0.18, 0.11);\n"   // antlers
    "    color = finish(haze(c * lightOn(normal, sunShare(position, normal)), position));\n"
    "}\n";

static WorldShader deerShader, deerShadowShader;
// Two buffers taken in turn: refilling one the graphics chip is still reading stalls the frame
static unsigned int vaos[2], vbos[2];
static int turn, built;
static DeerVertex *shapes;

void DeerLoad(void) {
    deerShader = WorldShaderLoad("deer", deerVertexShader, deerFragmentShader);
    deerShadowShader = WorldShaderLoad("deer shadow", deerVertexShader, SHADOW_FRAGMENT);
    shapes = MemAlloc(MOST_VERTICES * sizeof(DeerVertex));
    for (int i = 0; i < 2; i++) {
        vaos[i] = rlLoadVertexArray();
        rlEnableVertexArray(vaos[i]);
        vbos[i] = rlLoadVertexBuffer(NULL, MOST_VERTICES * (int)sizeof(DeerVertex), true);
        rlSetVertexAttribute(0, 4, RL_FLOAT, false, sizeof(DeerVertex), 0);
        rlEnableVertexAttribute(0);
    }
    rlDisableVertexArray();
}

void DeerBuild(Vector3 eye) {
    built = 0;
    for (int i = 0; i < HERDS; i++)
        for (int k = 0; k < herds[i].count && built + DEER_VERTICES <= MOST_VERTICES; k++)
            built += Shape(&herds[i].deer[k], eye, shapes + built);
    turn = !turn;
    if (built) rlUpdateVertexBuffer(vbos[turn], shapes, built * (int)sizeof(DeerVertex), 0);
}

void DeerDraw(Matrix mvp, bool shadow) {
    if (!built) return;
    WorldShaderUse(shadow ? &deerShadowShader : &deerShader, mvp);
    rlEnableVertexArray(vaos[turn]);
    rlDrawVertexArray(0, built);
}

void DeerUnload(void) {
    for (int i = 0; i < 2; i++) {
        rlUnloadVertexArray(vaos[i]);
        rlUnloadVertexBuffer(vbos[i]);
    }
    UnloadShader(deerShader.shader);
    UnloadShader(deerShadowShader.shader);
    MemFree(shapes);
}
