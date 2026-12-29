#include "world/land.h"
#include "raymath.h"
#include "world/noise.h"
#include <math.h>

void LandSeed(unsigned int seed) { NoiseSeed(seed); }

// Height of the land, including lake beds below 0. The offsets added to each
// Noise call only make sure that no two of them line up.
float LandShape(float x, float z, River *river) {
    // Bend the map, so nothing runs in straight or even waves
    float bentX = x + 90 * Noise(x / 400 + 11.3f, z / 400 + 47.1f);
    float bentZ = z + 90 * Noise(x / 400 + 83.7f, z / 400 + 29.9f);

    // Large regions: lakes where this is low, mountains where it's high, plains between
    float region = Noise(bentX / 1700 + 5.2f, bentZ / 1700 + 71.8f) + 0.35f * Noise(bentX / 700 + 61.4f, bentZ / 700 + 3.6f);
    float mountains = SmoothStep(0.06f, 0.42f, region), lakes = SmoothStep(-0.16f, -0.36f, region);

    float rough = 0.25f + 0.75f * SmoothStep(-0.3f, 0.3f, Noise(x / 900 + 19.1f, z / 900 + 88.2f)); // flat to rolling
    float hills = 0, amplitude = 26, frequency = 1 / 260.0f;
    for (int octave = 0; octave < 5; octave++) { // big hills first, then finer detail
        hills += amplitude * Noise(x * frequency + octave * 37.7f, z * frequency + octave * 91.3f);
        amplitude *= 0.42f;
        frequency *= 2.03f;
    }
    float height = 11 + hills * rough * (1 - 0.6f * lakes) - 32 * lakes;

    if (mountains > 0) {
        float ridges = 0, weight = 1;
        amplitude = 1;
        frequency = 1 / 620.0f;
        for (int octave = 0; octave < 5; octave++) { // crests where the noise crosses zero
            float n = 1 - 1.7f * fabsf(Noise(bentX * frequency + octave * 17.3f, bentZ * frequency + octave * 53.9f));
            n *= n;
            ridges += amplitude * n * weight;
            weight = Clamp(n * 1.6f, 0, 1); // crests are rugged, valleys stay smooth
            amplitude *= 0.45f;
            frequency *= 2.07f;
        }
        height += mountains * (25 + 115 * ridges);
    }

    // Rivers wind along the line where another noise crosses zero, and end at the mountains
    float across = 1100 * Noise(bentX / 1100 + 33.3f, bentZ / 1100 + 9.4f), distance = fabsf(across); // roughly, in units
    float valley = 0.9f * SmoothStep(130, 14, distance) * SmoothStep(0.35f, 0, mountains);
    float channel = SmoothStep(26, 5, distance) * SmoothStep(0.2f, 0, mountains);
    height = Lerp(height, fminf(height, 2.5f), valley);
    *river = (River){across, SmoothStep(26, 3, distance) * SmoothStep(0.2f, 0, mountains) * (1 - lakes)}; // lakes are still
    return Lerp(height, fminf(height, -4), channel);
}

static float PointHeight(float x, float z) {
    River river;
    return LandShape(x, z, &river);
}

// The current, from how far across the river the points 1 unit to each side are. It runs
// at right angles to that slope, so always along the river and never against itself.
Vector2 LandCurrent(float west, float east, float north, float south, float pace) {
    return Vector2Scale(Vector2Normalize((Vector2){south - north, west - east}), pace);
}

static River RiverAt(float x, float z) {
    River river;
    LandShape(x, z, &river);
    return river;
}

Vector2 LandFlow(float x, float z) {
    if (LandBed(x, z) >= 0) return (Vector2){0};
    return LandCurrent(RiverAt(x - 1, z).across, RiverAt(x + 1, z).across, RiverAt(x, z - 1).across, RiverAt(x, z + 1).across, RiverAt(x, z).pace);
}

// Height on the triangle that is drawn at (x, z), so feet and ground agree exactly.
// Points lower than the floor are raised to it first, as the vertex shader does for water.
static float TriangleHeight(float x, float z, float floor) {
    float fx = floorf(x), fz = floorf(z), u = x - fx, v = z - fz;
    float b = fmaxf(PointHeight(fx + 1, fz), floor), c = fmaxf(PointHeight(fx, fz + 1), floor);
    if (u + v <= 1) {
        float a = fmaxf(PointHeight(fx, fz), floor);
        return a + (b - a) * u + (c - a) * v;
    }
    float d = fmaxf(PointHeight(fx + 1, fz + 1), floor);
    return d + (c - d) * (1 - u) + (b - d) * (1 - v);
}

float LandHeight(float x, float z) { return TriangleHeight(x, z, 0); }
float LandBed(float x, float z) { return TriangleHeight(x, z, -INFINITY); }

// Must match raggedHeight and rockiness in shading.h, and the end of the land's fragment
// shader. Each limit is where the shader is halfway from one kind of ground to the next.
LandKind LandKindAt(float x, float z) {
    float land = LandBed(x, z);
    if (land < 0) return LAND_WATER;
    Vector3 normal = Vector3Normalize((Vector3){LandBed(x - 1, z) - LandBed(x + 1, z), 2, LandBed(x, z - 1) - LandBed(x, z + 1)});
    Vector2 mid = NoisePattern(x / 32, z / 32), wide = NoisePattern(x / 256, z / 256);
    float h = land + (mid.x - 0.5f) * 5 * SmoothStep(1, 8, land) + (wide.y - 0.5f) * 40 * SmoothStep(20, 60, land);
    if (h > SNOW_LINE && normal.y > 0.675f) return LAND_SNOW;
    if (h > TREE_LINE + 2 || normal.y + (mid.y - 0.5f) * 0.25f < 0.76f) return LAND_ROCK;
    return h < 2 ? LAND_SAND : LAND_GRASS;
}
