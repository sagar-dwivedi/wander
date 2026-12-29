#include "world/noise.h"
#include "raymath.h"
#include <math.h>

static unsigned int worldSeed = 1;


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

// --- The repeating pattern --------------------------------------------------

static float patterns[2][PATTERN_SIZE * PATTERN_SIZE];

// Fills out with several sizes of noise, stretched to 0..1, that repeats without a seam
static void FillNoise(float *out, int cells, float offset) {
    float low = INFINITY, high = -INFINITY;
    for (int i = 0; i < PATTERN_SIZE * PATTERN_SIZE; i++) {
        int column = i % PATTERN_SIZE, row = i / PATTERN_SIZE;
        float x = (float)column / PATTERN_SIZE, z = (float)row / PATTERN_SIZE;
        out[i] = 0;
        float amplitude = 1;
        for (int c = cells; c <= PATTERN_SIZE / 4; c *= 2, amplitude *= 0.6f)
            out[i] += amplitude * NoiseRepeating(x * c + offset, z * c, c);
        low = fminf(low, out[i]);
        high = fmaxf(high, out[i]);
    }
    for (int i = 0; i < PATTERN_SIZE * PATTERN_SIZE; i++) out[i] = (out[i] - low) / (high - low);
}

void NoiseSeed(unsigned int seed) {
    worldSeed = seed;
    FillNoise(patterns[0], 4, 0);
    FillNoise(patterns[1], 8, 0.5f);
}

// Blends the four nearest pixels, as the graphics chip does
Vector2 NoisePattern(float x, float z) {
    x = x * PATTERN_SIZE - 0.5f, z = z * PATTERN_SIZE - 0.5f;
    float left = floorf(x), top = floorf(z), mix[2];
    int x0 = (int)left & (PATTERN_SIZE - 1), x1 = (x0 + 1) & (PATTERN_SIZE - 1);
    int z0 = ((int)top & (PATTERN_SIZE - 1)) * PATTERN_SIZE, z1 = (z0 + PATTERN_SIZE) % (PATTERN_SIZE * PATTERN_SIZE);
    for (int i = 0; i < 2; i++) {
        const float *p = patterns[i];
        mix[i] = Lerp(Lerp(p[z0 + x0], p[z0 + x1], x - left), Lerp(p[z1 + x0], p[z1 + x1], x - left), z - top);
    }
    return (Vector2){mix[0], mix[1]};
}
