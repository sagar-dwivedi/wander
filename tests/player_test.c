// Run with: make test
#undef NDEBUG
#include "../src/terrain.c"
#include "../src/grass.c"
#include "../src/noise.c"
#include "../src/props.c"
#include "../src/shading.c"
#include "../src/player.c"
#include <assert.h>
#include <stdio.h>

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

int main(void) {
    for (int seed = 0; seed < 20; seed++) {
        TerrainSeed(seed);
        Player p = PlayerSpawn();
        assert(Feet(&p) >= 2.99f && p.grounded && !p.flying);
    }
    TerrainSeed(1);

    // Jumps are the same height at any frame rate
    float expected = JUMP_SPEED * JUMP_SPEED / (2 * GRAVITY);
    assert(fabsf(JumpHeight(1 / 240.0f) - expected) < 0.02f);
    assert(fabsf(JumpHeight(1 / 30.0f) - expected) < 0.05f);

    // A long run: feet stay on the ground, or float in deep water, up and down every hill
    Player p = PlayerSpawn();
    int floating = 0, dry = 0, bumped = 0;
    for (int i = 0; i < 40000; i++) {
        Vector3 before = p.camera.position;
        PlayerUpdate(&p, (PlayerInput){.move = {1, 1, 1}, .fast = true}, 1 / 60.0f);
        Vector3 now = p.camera.position;
        float bed = TerrainBed(now.x, now.z);
        assert(p.grounded && fabsf(Feet(&p) - Footing(now.x, now.z)) < 0.001f);
        assert(now.y > 0.7f); // eyes always above water
        float speed = Vector2Distance((Vector2){before.x, before.z}, (Vector2){now.x, now.z}) * 60;
        Vector2 trunk = PropsPush(now.x, now.z, BODY_RADIUS - 0.01f);
        assert(trunk.x == 0 && trunk.y == 0); // never inside a tree
        trunk = PropsPush(now.x, now.z, 1);
        if (trunk.x != 0 || trunk.y != 0) { bumped++; continue; } // brushing past one changes the speed
        if (bed > 1) dry++, assert(fabsf(speed - RUN_SPEED) < 0.2f);
        if (bed < -5) floating++, assert(fabsf(speed - RUN_SPEED * (1 - WATER_SLOWDOWN)) < 0.2f);
    }
    assert(floating > 500 && dry > 500 && bumped > 50); // all were really tested

    // Jumps while running up steep hills aren't cut short by the slope
    int uphill = 0;
    for (int i = 0; i < 20000; i++) {
        Player before = p;
        PlayerInput run = {.move = {1, 1, 0}, .fast = true};
        PlayerUpdate(&p, run, 1 / 60.0f);
        if (Feet(&before) < 1 || Feet(&p) - Feet(&before) < 0.2f) continue; // only steep, dry climbs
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
    assert(Feet(&p) >= TerrainHeight(p.camera.position.x, p.camera.position.z) - 0.001f);
    for (int i = 0; i < 20; i++) PlayerUpdate(&p, (PlayerInput){.move = {0, 0, 1}}, 0.1f);
    p.flying = false;
    PlayerUpdate(&p, (PlayerInput){0}, 0.1f);
    assert(!p.grounded && p.riseSpeed < 0);
    for (int i = 0; i < 100; i++) PlayerUpdate(&p, (PlayerInput){0}, 0.1f);
    assert(p.grounded && fabsf(Feet(&p) - Footing(p.camera.position.x, p.camera.position.z)) < 0.001f);

    puts("player tests passed");
    return 0;
}
