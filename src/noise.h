#ifndef NOISE_H
#define NOISE_H

void NoiseSeed(unsigned int seed);
unsigned int NoiseHash(int x, int z, unsigned int salt); // random bits, fixed for each spot
float Noise(float x, float z);                           // smooth, roughly -0.7 to 0.7
float NoiseRepeating(float x, float z, int period);        // same, but repeats; period must be a power of two
float SmoothStep(float from, float to, float v);               // eases from 0 to 1; from may be the larger

#endif
