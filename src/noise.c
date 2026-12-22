#include "noise.h"
#include "raylib.h"
#include "raymath.h"
#include <math.h>

static unsigned int worldSeed = 1;

void NoiseSeed(unsigned int seed) { worldSeed = seed; }

unsigned int NoiseHash(int x, int z, unsigned int salt) {
    unsigned int h = worldSeed ^ ((unsigned int)x * 374761393u) ^ ((unsigned int)z * 668265263u) ^ (salt * 2246822519u);
    h = (h ^ (h >> 16)) * 0x85ebca6bu; // mix well, or similar seeds give related worlds
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

// Dot product of (dx, dz) with a pseudo-random direction fixed to a grid corner
static float Corner(int ix, int iz, float dx, float dz) {
    static const float dirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
        {0.7071f, 0.7071f}, {-0.7071f, 0.7071f}, {0.7071f, -0.7071f}, {-0.7071f, -0.7071f},
    };
    unsigned int h = NoiseHash(ix, iz, 0);
    return dirs[h & 7][0] * dx + dirs[h & 7][1] * dz;
}

static float Smooth(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }

static float Blend(float x, float z, int mask) {
    float fx = floorf(x), fz = floorf(z);
    int ix = (int)fx, iz = (int)fz, x0 = ix & mask, x1 = (ix + 1) & mask, z0 = iz & mask, z1 = (iz + 1) & mask;
    float dx = x - fx, dz = z - fz, u = Smooth(dx);
    float near = Lerp(Corner(x0, z0, dx, dz), Corner(x1, z0, dx - 1, dz), u);
    float far = Lerp(Corner(x0, z1, dx, dz - 1), Corner(x1, z1, dx - 1, dz - 1), u);
    return Lerp(near, far, Smooth(dz));
}

float Noise(float x, float z) { return Blend(x, z, -1); }
float NoiseRepeating(float x, float z, int period) { return Blend(x, z, period - 1); }

float SmoothStep(float from, float to, float v) {
    float t = Clamp((v - from) / (to - from), 0, 1);
    return t * t * (3 - 2 * t);
}
