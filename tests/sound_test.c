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

    // The ground underfoot and the surroundings come from the world itself
    TerrainSeed(1);
    int seen[GROUND_KINDS] = {0}, nearWater = 0, quiet = 0;
    for (int i = 0; i < 20000; i++) {
        float x = (i % 200) * 61.0f - 6000, z = (float)(i / 200) * 113.0f - 6000;
        Ground g = SoundGroundAt(x, z);
        seen[g]++;
        if (g == GROUND_WATER) assert(TerrainBed(x, z) < 0);
        if (i % 20) continue;
        Ambience a = SoundAmbience((Vector3){x, TerrainHeight(x, z) + 1.8f, z}, 0);
        assert(a.wind >= 0 && a.wind <= 1 && a.water >= 0 && a.water <= 1 && a.birds >= 0 && a.birds <= 1);
        assert(a.leaves >= 0 && a.leaves <= 1 && a.insects >= 0 && a.insects <= 1);
        if (g == GROUND_WATER) assert(a.water > 0.5f);
        nearWater += a.water > 0;
        quiet += a.water == 0;
    }
    for (int g = 0; g < GROUND_KINDS; g++) assert(seen[g] > 0);
    assert(nearWater > 0 && quiet > 0);
    assert(SoundAmbience((Vector3){0, 200, 0}, 160).wind > SoundAmbience((Vector3){0, 20, 0}, 0).wind);

    puts("sound tests passed");
    return 0;
}
