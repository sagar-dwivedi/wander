// Run with: make test
#undef NDEBUG
#include "raylib.h"
#include "../src/grass.c"
#include "../src/noise.c"
#include "../src/props.c"
#include "../src/shading.c"
#include "../src/sound.c"
#include "../src/terrain.c"
#include <assert.h>
#include <stdio.h>

// Renders for a while and returns the average loudness, checking nothing goes out of range
static float Loudness(float seconds) {
    static float buffer[2 * 441];
    double sum = 0;
    int blocks = (int)(seconds * 100);
    for (int b = 0; b < blocks; b++) {
        SoundRender(buffer, 441);
        for (int i = 0; i < 2 * 441; i++) {
            assert(isfinite(buffer[i]) && fabsf(buffer[i]) <= 1);
            sum += fabsf(buffer[i]);
        }
    }
    return (float)(sum / (blocks * 882.0));
}

int main(void) {
    assert(Loudness(1) == 0); // silent until something happens

    for (int g = 0; g < GROUND_KINDS; g++) {
        SoundStep((Ground)g, 1);
        assert(Loudness(0.1f) > 0.002f); // every kind of ground can be heard
        Loudness(2);
        assert(Loudness(0.2f) < 0.0002f); // and each step, with its echo, dies away
    }

    SoundSetAmbience((Ambience){.wind = 1});
    Loudness(2);
    assert(Loudness(2) > 0.01f);
    SoundSetAmbience((Ambience){.water = 1});
    Loudness(5);
    assert(Loudness(2) > 0.005f);
    SoundSetAmbience((Ambience){.birds = 1});
    Loudness(6);
    assert(Loudness(20) > 0.0005f); // birds sing now and then
    SoundSetAmbience((Ambience){.leaves = 1});
    Loudness(6);
    assert(Loudness(5) > 0.001f);
    SoundSetAmbience((Ambience){.insects = 1});
    Loudness(12);
    assert(Loudness(5) > 0.0005f);
    // Still chirping after a long session
    SoundSetAmbience((Ambience){.insects = 1});
    Loudness(700);
    assert(Loudness(5) > 0.0002f);
    SoundSetAmbience((Ambience){0});
    Loudness(12);
    assert(Loudness(2) < 0.0001f);

    // Water on one side is louder in that ear
    for (int side = -1; side <= 1; side += 2) {
        static float buffer[2 * 441];
        double ear[2] = {0};
        SoundSetAmbience((Ambience){.water = 1, .waterSide = (float)side});
        for (int block = 0; block < 600; block++) {
            SoundRender(buffer, 441);
            if (block < 200) continue;
            for (int i = 0; i < 2 * 441; i++) ear[i % 2] += fabsf(buffer[i]);
        }
        assert(ear[side > 0] > 1.5 * ear[side < 0]);
    }
    // Facing north (-z), east (+x) is on the right; turn round and it is on the left
    assert(WaterSide((Vector2){1, 0}, (Vector3){0, 0, -1}) > 0.99f);
    assert(WaterSide((Vector2){1, 0}, (Vector3){0, 0, 1}) < -0.99f);
    assert(fabsf(WaterSide((Vector2){1, 0}, (Vector3){1, -0.5f, 0})) < 0.01f); // straight ahead
    SoundSetAmbience((Ambience){0});
    Loudness(10);

    // The ground underfoot and the surroundings come from the world itself
    TerrainSeed(1);
    int seen[GROUND_KINDS] = {0}, nearWater = 0, quiet = 0;
    for (int i = 0; i < 20000; i++) {
        float x = (i % 200) * 61.0f - 6000, z = (float)(i / 200) * 113.0f - 6000;
        Ground g = SoundGroundAt(x, z);
        seen[g]++;
        if (g == GROUND_WATER) assert(TerrainBed(x, z) < 0);
        if (i % 20) continue;
        Vector3 at = {x, TerrainHeight(x, z) + 1.8f, z};
        Ambience a = SoundAmbience(at, 0, 0.6f), night = SoundAmbience(at, 0, -0.5f);
        assert(night.birds == 0 && night.insects >= a.insects);
        assert(a.wind >= 0 && a.wind <= 1 && a.water >= 0 && a.water <= 1 && a.birds >= 0 && a.birds <= 1);
        assert(a.leaves >= 0 && a.leaves <= 1 && a.insects >= 0 && a.insects <= 1);
        if (g == GROUND_WATER) assert(a.water > 0.5f);
        nearWater += a.water > 0;
        quiet += a.water == 0;
    }
    for (int g = 0; g < GROUND_KINDS; g++) assert(seen[g] > 0);
    assert(nearWater > 0 && quiet > 0);
    assert(SoundAmbience((Vector3){0, 200, 0}, 160, 0.5f).wind > SoundAmbience((Vector3){0, 20, 0}, 0, 0.5f).wind);

    // Footsteps come at a human pace, however fast the player covers ground
    static const struct { float speed, fewest, most; } paces[] = {{3.5f, 1.7f, 2.4f}, {7, 2.0f, 2.8f}, {16, 2.7f, 3.5f}};
    for (int i = 0; i < 3; i++) {
        Player player = {.grounded = true};
        SoundUpdate(&player, 1.0f / 60, 0.5f);
        unsigned int before = atomic_load(&stepCount);
        for (int frame = 0; frame < 600; frame++) { // ten seconds
            player.camera.position.x += paces[i].speed / 60;
            SoundUpdate(&player, 1.0f / 60, 0.5f);
        }
        float rate = (atomic_load(&stepCount) - before) / 10.0f;
        printf("%.1f units a second: %.1f steps a second\n", paces[i].speed, rate);
        assert(rate >= paces[i].fewest && rate <= paces[i].most);
    }

    puts("sound tests passed");
    return 0;
}
