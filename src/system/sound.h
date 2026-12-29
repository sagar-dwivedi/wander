#ifndef SOUND_H
#define SOUND_H

#include "actors/deer.h"
#include "actors/player.h"
#include "sky/weather.h"

// Wind, rain, water, birds, deer, footsteps and breath, all generated while playing: there are no sound files.

#define SOUND_RATE 44100

typedef enum { GROUND_GRASS, GROUND_LEAVES, GROUND_SAND, GROUND_ROCK, GROUND_SNOW, GROUND_WATER, GROUND_WOOD, GROUND_KINDS } Ground;

typedef struct {
    float wind, water, birds, leaves, insects, rain; // each 0 to 1
    Vector2 waterFrom; // direction to the water in world x and z; length 0 to 1, 0 if all around
    float waterSide;   // -1 on the left of the listener to 1 on the right
} Ambience;

void SoundLoad(void); // carries on silently if there is no audio device
void SoundUnload(void);
void SoundUpdate(const Player *player, float seconds, float sunHeight, Weather weather); // call every frame
void SoundAnimals(DeerNoise deer, const Camera3D *listener);           // and this

// The parts, usable without an audio device
Ground SoundGroundAt(float x, float z);
Ambience SoundAmbience(Vector3 eye, float speed, float sunHeight); // sunHeight: y of the direction to the sun
void SoundSetAmbience(Ambience ambience);
void SoundStep(Ground ground, float loudness, float side); // side as in Ambience
void SoundBreath(float effort); // how out of breath the player is, 0 to 1
void SoundUnder(bool under); // whether the listener's head is under water
void SoundSnort(float loudness, float side);  // a deer's stamp and snort; side as in Ambience
void SoundHooves(float loudness, float side); // running hooves, until set to 0
// Where a bird sits: far from 0 (close) to 1 (faint), below 0 for none. A new number is a new bird.
void SoundPerch(int singer, unsigned int bird, float far, float side);
void SoundRender(float *stereo, unsigned int frames); // runs on the audio thread

#endif
