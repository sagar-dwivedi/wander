// Run with: make test
#undef NDEBUG
#include "../src/actors/deer.c"
#include "../src/world/land.c"
#include "../src/world/noise.c"
#include "../src/world/props.c"
#include "../src/sky/shading.c"
#include <assert.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static Deer *Subject(Herd **herd) { // the first of the herd nearest the start, alone in mind
    Herd *best = NULL;
    for (int i = 0; i < HERDS; i++)
        if (herds[i].count && (!best || hypotf(herds[i].homeX, herds[i].homeZ) < hypotf(best->homeX, best->homeZ))) best = &herds[i];
    *herd = best;
    return &best->deer[0];
}

static void Fresh(void) {
    for (int i = 0; i < HERDS; i++) herds[i].count = 0;
    DeerUpdate((Vector3){0, 500, 0}, 0);
}

static Vector3 Standing(float x, float z) { return (Vector3){x, LandHeight(x, z) + 1.8f, z}; }

// The mood of a deer facing (or turned from) someone standing still this far off
static Mood StoodBy(float distance, bool behind) {
    Fresh();
    Herd *herd;
    Deer *d = Subject(&herd);
    d->heading = behind ? PI : 0;
    Vector3 eye = Standing(d->x + distance, d->z);
    DeerUpdate(eye, 0);
    DeerUpdate(eye, 1 / 60.0f);
    return d->mood;
}

static void Reactions(void) {
    assert(StoodBy(45, false) < WATCH);          // too far to care
    assert(StoodBy(25, false) == WATCH);         // seen: looks up
    assert(StoodBy(12, false) == FLEEING);       // too close
    assert(StoodBy(14, true) < WATCH);           // behind it, unnoticed
    assert(StoodBy(4, true) == FLEEING);

    // Walking up, it watches first and bolts later
    Fresh();
    Herd *herd;
    Deer *d = Subject(&herd);
    float watched = 0, bolted = 0;
    unsigned int alarms = DeerListen().alarms;
    assert(DeerListen().hoofLoud == 0);
    for (float gap = 80; gap > 5 && !bolted; gap -= 3.5f / 60) { // at the player's walk
        d->heading = 0;
        DeerUpdate(Standing(d->x + gap, d->z), 1 / 60.0f);
        if (!watched && d->mood == WATCH) {
            watched = gap;
            assert(DeerListen().alarms > alarms && DeerListen().alarm.x < -0.9f); // snorts, off to the west
        }
        if (d->mood == FLEEING) bolted = gap;
    }
    assert(watched > 45 && watched < 65 && bolted > 25 && bolted < 40);
    for (int k = 0; k < herd->count; k++) assert(herd->deer[k].mood == FLEEING); // together
    Vector3 stood = Standing(d->x + bolted, d->z);
    for (int frame = 0; frame < 60; frame++) DeerUpdate(stood, 1 / 60.0f);
    assert(DeerListen().hoofLoud > 0.05f && DeerListen().hooves.x < 0); // drumming away
    for (int frame = 0; frame < 1800; frame++) DeerUpdate((Vector3){stood.x, 500, stood.z}, 1 / 60.0f);
    assert(DeerListen().hoofLoud == 0);

}

// The mood of a deer with no herd, when someone stands still this far to its east
static Mood Alone(float x, float z, float distance, bool behind) {
    Vector3 eye = Standing(x + distance, z);
    DeerUpdate(eye, 0);
    DeerUpdate(eye, 1 / 60.0f); // standing still
    Herd herd = {.count = 1, .homeX = x, .homeZ = z, .deer = {{.x = x, .z = z, .heading = behind ? PI : 0, .size = 1, .left = 9, .random = 1}}};
    Live(&herd.deer[0], &herd, 1 / 60.0f);
    return herd.deer[0].mood;
}

// A deer watching someone to one side turns its head to them, and its body only if they're out of reach
static void Heads(void) {
    Fresh();
    Herd *near;
    Deer *d = Subject(&near);
    float x = d->x, z = d->z;
    for (float side = -2.4f; side < 2.5f; side += 0.4f) {
        Vector3 eye = Standing(x + 24 * cosf(side), z + 24 * sinf(side));
        DeerUpdate(eye, 0);
        DeerUpdate(eye, 1 / 60.0f); // standing still
        Herd herd = {.count = 1, .homeX = x, .homeZ = z, .deer = {{.x = x, .z = z, .size = 1, .left = 9, .random = 1}}};
        Deer *alone = &herd.deer[0];
        for (int frame = 0; frame < 240; frame++) Live(alone, &herd, 1 / 60.0f);
        assert(alone->mood == WATCH && fabsf(alone->heading + alone->look - side) < 0.05f && fabsf(alone->look) <= NECK);
        assert(fabsf(side) > NECK || alone->heading == 0);

        // The nose really points that way: the drawn deer, less one looking straight ahead
        static DeerVertex turned[DEER_VERTICES], ahead[DEER_VERTICES];
        Deer straight = *alone;
        straight.heading += straight.look, straight.look = 0;
        int count = Shape(alone, (Vector3){x, 0, z}, turned), first = 0;
        assert(Shape(&straight, (Vector3){x, 0, z}, ahead) == count);
        while (turned[first].paint != DARK) first++;
        Vector2 a = {0}, b = {0}; // from the nose's wide end to its tip
        for (int i = first; turned[i].paint == DARK; i += 3) {
            a = Vector2Add(a, (Vector2){turned[i + 2].x - turned[i].x, turned[i + 2].z - turned[i].z});
            b = Vector2Add(b, (Vector2){ahead[i + 2].x - ahead[i].x, ahead[i + 2].z - ahead[i].z});
        }
        assert(Vector2Distance(Vector2Normalize(a), Vector2Normalize(b)) < 0.25f); // the two stand on slightly different slopes
    }
}

// From high above, deer are far off and to neither side
static void Overhead(void) {
    Deer d = {.x = 100, .z = 100, .size = 1};
    float ground = LandBed(d.x, d.z) + EYES;
    Vector2 level, above;
    threat.x = 90, threat.z = 100, threat.y = ground;
    assert(fabsf(Bearing(&d, &level) - 10) < 0.001f && fabsf(level.x - 1) < 0.001f);
    threat.y = ground + 60;
    assert(fabsf(Bearing(&d, &above) - hypotf(10, 60)) < 0.001f && above.x > 0 && above.x < 0.2f);
}

// However steep the ground, the body stays over the hooves
static void Balanced(void) {
    int steep = 0;
    for (int i = 0; i < 20000; i++) {
        Deer d = {.x = i % 200 * 23.7f - 2000, .z = i / 200 * 41.3f - 2000, .heading = (float)i, .size = 1};
        if (!Open(d.x, d.z)) continue;
        static DeerVertex v[DEER_VERTICES];
        Shape(&d, (Vector3){d.x, 0, d.z}, v);
        float along = 0;
        for (int k = 18; k < 90; k++) along += (v[k].x * cosf(d.heading) + v[k].z * sinf(d.heading)) / 72; // hips to chest
        assert(fabsf(along + 0.055f) < 0.05f); // where it is on level ground
        steep += fabsf(LandBed(d.x + cosf(d.heading), d.z + sinf(d.heading)) - LandBed(d.x, d.z)) > 0.4f;
    }
    assert(steep > 50); // or this showed nothing
}

// Legs pass smoothly from walking to running, whatever point of the stride they're at
static void Gaits(void) {
    static DeerVertex walk[DEER_VERTICES], run[DEER_VERTICES];
    for (int i = 0; i < 100; i++) {
        Deer d = {.phase = i / 100.0f, .gait = 1, .run = 0.499f, .size = 1};
        int n = Shape(&d, (Vector3){0}, walk);
        d.run = 0.501f;
        Shape(&d, (Vector3){0}, run);
        for (int part = n - 12 * 36; part < n; part += 36) { // three beams a leg: their middles, as a beam's corners may spin round it
            float x = 0, y = 0;
            for (int k = part; k < part + 36; k++) x += (walk[k].x - run[k].x) / 36, y += (walk[k].y - run[k].y) / 36;
            assert(hypotf(x, y) < 0.05f);
        }
    }
}

// Smell reaches deer downwind, even those facing away; hills hide the player from sight
static void Stalking(void) {
    Fresh();
    Herd *near;
    Deer *d = Subject(&near);
    float atX = d->x, atZ = d->z;
    assert(Alone(atX, atZ, 14, true) < WATCH);
    DeerWind(-1); // from the east, where the player stands
    assert(Alone(atX, atZ, 14, true) == WATCH);
    DeerWind(1); // away from the deer: no help to it, and no hindrance
    assert(Alone(atX, atZ, 14, true) < WATCH && Alone(atX, atZ, 25, false) == WATCH);
    DeerWind(0);

    int hills = 0, open = 0;
    for (float x = -4000; x < 4000; x += 20) { // the land near the start is too gentle to hide anyone this close
        for (float z = -4000; z < 4000; z += 50) {
            float top = -INFINITY, a = LandBed(x, z), b = LandBed(x + 24, z);
            if (!Open(x, z) || b < 0) continue;
            for (int i = 1; i < 24; i++) top = fmaxf(top, LandBed(x + i, z));
            bool hill = top > fmaxf(a, b) + 3, flat = top < fminf(a, b) + 0.5f;
            if (!hill && !flat) continue;
            Mood mood = Alone(x, z, 24, false);
            assert(hill ? mood < WATCH : mood == WATCH);
            if (hill) hills++;
            else open++;
        }
    }
    printf("hidden behind %d hills, seen in %d open places\n", hills, open);
    assert(hills > 5 && open > 5);
}

// Chased from every side, nearly all get well away, on open ground, then settle.
// Each side starts afresh, so each has a process of its own: one after another takes a minute.
static void Chases(void) {
    enum { SIDES = 8 };
    struct { int chased, away; } *shared = mmap(NULL, SIDES * sizeof *shared, PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED, -1, 0);
    assert(shared != MAP_FAILED);
    for (int side = 0; side < SIDES; side++) {
        pid_t child = fork();
        assert(child >= 0);
        if (child > 0) continue;
        int chased = 0, away = 0;
        Fresh();
        for (int i = 0; i < HERDS; i++) {
            Herd *h = &herds[i];
            if (!h->count) continue;
            float x = h->homeX + 12 * cosf(side * PI / 4), z = h->homeZ + 12 * sinf(side * PI / 4);
            DeerUpdate(Standing(x, z), 0);
            int fled = 0;
            for (int frame = 0; frame < 300; frame++) {
                Herd before = *h;
                DeerUpdate(Standing(x, z), 1 / 60.0f);
                for (int k = 0; k < h->count; k++) {
                    assert(Open(h->deer[k].x, h->deer[k].z)), fled |= h->deer[k].mood == FLEEING;
                    assert(fabsf(h->deer[k].heading - before.deer[k].heading) < 18.1f / 60); // even a swerve is a turn, not a snap
                }
            }
            for (int k = 0; fled && k < h->count; k++, chased++) away += hypotf(h->deer[k].x - x, h->deer[k].z - z) > 45;
            float speed[HERD_MOST] = {0};
            for (int frame = 0; frame < 1200; frame++) {
                Herd before = *h;
                DeerUpdate((Vector3){x, 500, z}, 1 / 60.0f);
                for (int k = 0; k < h->count; k++) {
                    float now = hypotf(h->deer[k].x - before.deer[k].x, h->deer[k].z - before.deer[k].z) * 60;
                    if (before.deer[k].mood == FLEEING && h->deer[k].mood != FLEEING) assert(now > speed[k] * 0.8f); // slows down, rather than stopping dead
                    speed[k] = now;
                }
            }
            for (int k = 0; k < h->count; k++) assert(h->deer[k].mood != FLEEING && h->deer[k].tail < 0.01f);
        }
        shared[side].chased = chased, shared[side].away = away;
        _exit(0);
    }
    int chased = 0, away = 0;
    for (int side = 0; side < SIDES; side++) {
        int status;
        assert(wait(&status) > 0 && status == 0); // a failed check in a child fails here too
    }
    for (int side = 0; side < SIDES; side++) chased += shared[side].chased, away += shared[side].away;
    printf("chased %d times, got well away %d\n", chased, away);
    assert(chased > 50 && away > chased * 9 / 10);
}

int main(void) {
    LandSeed(1);
    Vector3 eye = {0, 500, 0}; // high above: nobody to run from
    DeerUpdate(eye, 0);
    int total = 0;
    float nearest = INFINITY;
    for (int i = 0; i < HERDS; i++)
        for (int k = 0; k < herds[i].count; k++, total++)
            nearest = fminf(nearest, hypotf(herds[i].deer[k].x, herds[i].deer[k].z));
    assert(total >= 8 && nearest < 150); // there are deer to be found from the start

    // Ten minutes of life: always on open ground and near home, doing all three things
    static Herd start[HERDS];
    for (int i = 0; i < HERDS; i++) start[i] = herds[i];
    int moods[5] = {0};
    float farthest = 0;
    for (int frame = 0; frame < 18000; frame++) {
        DeerUpdate(eye, 1 / 30.0f);
        if (frame % 10) continue;
        for (int i = 0; i < HERDS; i++)
            for (int k = 0; k < herds[i].count; k++) {
                const Deer *d = &herds[i].deer[k];
                assert(Open(d->x, d->z));
                assert(hypotf(d->x - herds[i].homeX, d->z - herds[i].homeZ) < ROAM + 10);
                for (int j = 0; j < k && frame > 100; j++) assert(hypotf(d->x - herds[i].deer[j].x, d->z - herds[i].deer[j].z) > 0.9f);
                moods[d->mood]++;
                farthest = fmaxf(farthest, hypotf(d->x - start[i].deer[k].x, d->z - start[i].deer[k].z));
            }
    }
    assert(moods[GRAZE] && moods[LOOK] && moods[STROLL] && farthest > 8);

    // Beams face outwards: two meeting cones enclose a positive volume
    static DeerVertex cone[72];
    Body body = {.out = cone, .size = 1};
    Beam(&body, (Vector3){0, 0, 0}, (Vector3){1, 1, 0}, 0, 1, COAT);
    Beam(&body, (Vector3){1, 1, 0}, (Vector3){2, 2, 0}, 1, 0, COAT);
    float volume = 0;
    for (int t = 0; t < body.count; t += 3) {
        Vector3 a = {cone[t].x, cone[t].y, cone[t].z}, b = {cone[t + 1].x, cone[t + 1].y, cone[t + 1].z}, c = {cone[t + 2].x, cone[t + 2].y, cone[t + 2].z};
        volume += Vector3DotProduct(a, Vector3CrossProduct(b, c)) / 6;
    }
    assert(volume > 2);

    // Shapes: fit their room, and stand on the ground rather than in or above it
    static DeerVertex v[DEER_VERTICES * 2];
    for (int i = 0; i < HERDS; i++)
        for (int k = 0; k < herds[i].count; k++) {
            Deer d = herds[i].deer[k];
            d.antlers = true;
            for (int pose = 0; pose < 8; pose++) {
                d.phase = pose / 8.0f, d.gait = pose % 2, d.head = pose / 7.0f, d.run = 0, d.tail = pose % 2;
                int n = Shape(&d, (Vector3){d.x, 0, d.z}, v);
                assert(n > 0 && n <= DEER_VERTICES);
                float sunk = INFINITY;
                for (int t = 0; t < n; t++) sunk = fminf(sunk, v[t].y - LandBed(v[t].x + d.x, v[t].z + d.z));
                assert(sunk > -0.12f && sunk < 0.08f);
            }
        }

    // A planted hoof stays where it is while the body walks over it
    float rate = WALK * STANCE / STRIDE, first, lift;
    Step(0.1f, 0, &first, &lift);
    float ahead;
    Step(0.1f + 0.4f * rate, 0, &ahead, &lift);
    assert(lift == 0 && fabsf((WALK * 0.4f + ahead) - first) < 0.001f);

    Reactions();
    Overhead();
    Balanced();
    Gaits();
    Heads();
    Stalking();
    Chases();

    // A herd that fled far is not replaced by a new one at its old home, nor dropped while near
    Fresh();
    Herd *fled;
    Subject(&fled);
    float oldX = fled->homeX, oldZ = fled->homeZ;
    int cellX = fled->cellX, cellZ = fled->cellZ;
    for (int k = 0; k < fled->count; k++) fled->deer[k].x += 150;
    for (int far = 0; far < 2; far++) { // standing by the old home's side, then by the herd
        DeerUpdate((Vector3){far ? oldX + 330 : oldX - 110, 500, oldZ}, 0);
        int copies = 0;
        for (int i = 0; i < HERDS; i++)
            if (herds[i].count && herds[i].cellX == cellX && herds[i].cellZ == cellZ) copies++, assert(herds[i].deer[0].x > oldX + 100);
        assert(copies == 1);
    }
    Fresh();
    DeerUpdate(eye, 0);

    // Chased for a minute, a herd is still there however far it has run from home
    Herd *chased;
    Deer *prey = Subject(&chased);
    float homeX = chased->homeX, homeZ = chased->homeZ, ranTo = 0;
    Vector3 hunter = Standing(prey->x + 20, prey->z);
    for (int i = 0; i < 60 * 30; i++) {
        float dx = prey->x - hunter.x, dz = prey->z - hunter.z, gap = hypotf(dx, dz);
        if (gap > 4) hunter = Standing(hunter.x + dx / gap * 16 / 30, hunter.z + dz / gap * 16 / 30);
        DeerUpdate(hunter, 1 / 30.0f);
        assert(chased->count > 0);
        ranTo = fmaxf(ranTo, hypotf(prey->x - homeX, prey->z - homeZ));
    }
    assert(ranTo > SLEEP_RANGE + 100);
    Fresh();
    DeerUpdate(eye, 0);

    // Far away they are forgotten; coming back, the same herds are at home again
    DeerUpdate((Vector3){5000, 500, 5000}, 0);
    DeerUpdate(eye, 0);
    int again = 0;
    for (int i = 0; i < HERDS; i++)
        for (int k = 0; k < herds[i].count; k++) again++;
    assert(again == total);

    printf("deer tests passed (%d deer near the start, nearest %.0f away)\n", total, nearest);
    return 0;
}
