// Run with: make test
#undef NDEBUG
#include "../src/deer.c"
#include "../src/grass.c"
#include "../src/noise.c"
#include "../src/props.c"
#include "../src/shading.c"
#include "../src/terrain.c"
#include <assert.h>
#include <stdio.h>

int main(void) {
    TerrainSeed(1);
    Vector3 eye = {0, 20, 0};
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
    int moods[3] = {0};
    float farthest = 0;
    for (int frame = 0; frame < 18000; frame++) {
        DeerUpdate(eye, 1 / 30.0f);
        if (frame % 10) continue;
        for (int i = 0; i < HERDS; i++)
            for (int k = 0; k < herds[i].count; k++) {
                const Deer *d = &herds[i].deer[k];
                assert(Open(d->x, d->z));
                assert(hypotf(d->x - herds[i].homeX, d->z - herds[i].homeZ) < ROAM + 10);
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
                d.phase = pose / 8.0f, d.gait = pose % 2, d.head = pose / 7.0f;
                int n = Shape(&d, (Vector3){d.x, 0, d.z}, v);
                assert(n > 0 && n <= DEER_VERTICES);
                float sunk = INFINITY;
                for (int t = 0; t < n; t++) sunk = fminf(sunk, v[t].y - TerrainBed(v[t].x + d.x, v[t].z + d.z));
                assert(sunk > -0.12f && sunk < 0.08f);
            }
        }

    // A planted hoof stays where it is while the body walks over it
    float rate = WALK * STANCE / STRIDE, first, lift;
    Step(0.1f, &first, &lift);
    float ahead;
    Step(0.1f + 0.4f * rate, &ahead, &lift);
    assert(lift == 0 && fabsf((WALK * 0.4f + ahead) - first) < 0.001f);

    // Far away they are forgotten; coming back, the same herds are at home again
    DeerUpdate((Vector3){5000, 20, 5000}, 0);
    DeerUpdate(eye, 0);
    int again = 0;
    for (int i = 0; i < HERDS; i++)
        for (int k = 0; k < herds[i].count; k++) again++;
    assert(again == total);

    printf("deer tests passed (%d deer near the start, nearest %.0f away)\n", total, nearest);
    return 0;
}
