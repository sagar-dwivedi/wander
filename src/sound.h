#ifndef SOUND_H
#define SOUND_H

#include "player.h"

// Wind, water, birds and footsteps, all generated while playing: there are no sound files.

#define SOUND_RATE 44100

typedef enum { GROUND_GRASS, GROUND_LEAVES, GROUND_SAND, GROUND_ROCK, GROUND_SNOW, GROUND_WATER, GROUND_KINDS } Ground;

typedef struct {
    float wind, water, birds, leaves, insects; // each 0 to 1
    Vector2 waterFrom; // direction to the water in world x and z; length 0 to 1, 0 if all around
    float waterSide;   // -1 on the left of the listener to 1 on the right
} Ambience;

void SoundLoad(void); // carries on silently if there is no audio device
void SoundUnload(void);
void SoundUpdate(const Player *player, float seconds, float sunHeight); // call every frame

// The parts, usable without an audio device
Ground SoundGroundAt(float x, float z);
Ambience SoundAmbience(Vector3 eye, float speed, float sunHeight); // sunHeight: y of the direction to the sun
void SoundSetAmbience(Ambience ambience);
void SoundStep(Ground ground, float loudness);
void SoundRender(float *stereo, unsigned int frames); // runs on the audio thread

#endif
