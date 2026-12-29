// Run with: make sounds
#include "raylib.h"
#include "../src/world/land.c"
#include "../src/world/noise.c"
#include "../src/world/props.c"
#include "../src/sky/shading.c"
#include "../src/system/sound.c"
#include "../src/sky/weather.c"
#include <stdio.h>

#define SECONDS 122

static float samples[SECONDS * SOUND_RATE * 2];
static int filled;

static void Play(float seconds) {
    unsigned int frames = (unsigned int)(seconds * SOUND_RATE);
    SoundRender(samples + 2 * filled, frames);
    filled += frames;
}

int main(void) {
    static const struct { const char *name; Ambience ambience; } places[] = {
        {"rain", {.rain = 1, .wind = 0.4f}},
        {"wind on a mountain", {.wind = 1}},
        {"lake shore", {.water = 1, .wind = 0.2f}},
        {"forest", {.birds = 1, .leaves = 1, .wind = 0.15f}},
        {"meadow", {.insects = 1, .birds = 0.4f, .wind = 0.3f}},
    };
    for (int i = 0; i < SINGERS; i++) SoundPerch(i, 1, 0.2f + 0.3f * i, i - 1.0f); // left, ahead and right
    for (int i = 0; i < 5; i++) {
        printf("%2d s  %s\n", filled / SOUND_RATE, places[i].name);
        SoundSetAmbience(places[i].ambience);
        Play(10);
    }
    SoundSetAmbience((Ambience){0});
    Play(4);
    static const char *grounds[GROUND_KINDS] = {"grass", "fallen leaves", "sand", "rock", "snow", "water", "wood"};
    for (int g = 0; g < GROUND_KINDS; g++) {
        printf("%2d s  steps on %s\n", filled / SOUND_RATE, grounds[g]);
        for (int n = 0; n < 5; n++) SoundStep((Ground)g, 0.8f, n & 1 ? -1 : 1), Play(0.55f);
        Play(0.25f);
    }
    printf("%2d s  a deer spots you: near on the left, then farther on the right\n", filled / SOUND_RATE);
    SoundSnort(0.7f, -1), Play(3);
    SoundSnort(0.4f, 1), Play(3);
    printf("%2d s  a herd running off\n", filled / SOUND_RATE);
    for (int i = 0; i < 16; i++) SoundHooves(1 - i / 17.0f, i / 16.0f), Play(0.4f);
    SoundHooves(0, 0), Play(1.5f);
    printf("%2d s  out of breath, then resting\n", filled / SOUND_RATE);
    SoundBreath(1), Play(10);
    for (int i = 9; i >= 0; i--) SoundBreath(i / 10.0f), Play(1.5f);
    static short pcm[SECONDS * SOUND_RATE * 2];
    for (int i = 0; i < filled * 2; i++) pcm[i] = (short)(samples[i] * 32767);
    return ExportWave((Wave){filled, SOUND_RATE, 16, 2, pcm}, "build/sounds.wav") ? 0 : 1;
}
