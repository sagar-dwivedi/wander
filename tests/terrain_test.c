// Run with: make test
#undef NDEBUG
#include "../src/terrain.h"
#include "raymath.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void) {
    // Same seed gives the same world, another seed a different one, with no cliffs
    float low = 1e9f, high = -1e9f, changed = 0;
    for (float x = -500; x < 500; x += 7.3f) {
        for (float z = -500; z < 500; z += 7.3f) {
            TerrainSeed(1);
            float h = TerrainHeight(x, z);
            assert(h == TerrainHeight(x, z));
            assert(fabsf(h - TerrainHeight(x + 0.01f, z)) < 0.1f);
            low = fminf(low, h);
            high = fmaxf(high, h);
            TerrainSeed(2);
            changed += h != TerrainHeight(x, z);
        }
    }
    assert(low >= 0 && high > 20 && changed > 1000);

    // A box containing any on-screen point must never be hidden
    Matrix projection = MatrixPerspective(60 * DEG2RAD, 16 / 9.0, 0.1, 2000);
    int onScreen = 0, hidden = 0;
    for (int i = 0; i < 200000; i++) {
        #define R(a) ((float)GetRandomValue(-(a), (a)))
        Matrix m = MatrixMultiply(MatrixLookAt((Vector3){R(300), R(100), R(300)}, (Vector3){R(300), R(100) + 0.5f, R(300)}, (Vector3){0, 1, 0}), projection);
        Vector3 p = {R(500), R(60), R(500)};
        BoundingBox box = {{p.x - 32, p.y - 5, p.z - 32}, {p.x + 32, p.y + 5, p.z + 32}};
        Frustum f = FrustumFromMatrix(m);
        Quaternion c = QuaternionTransform((Quaternion){p.x, p.y, p.z, 1}, m);
        bool visible = fabsf(c.x) < c.w && fabsf(c.y) < c.w && fabsf(c.z) < c.w;
        bool seen = FrustumSeesBox(&f, box);
        assert(!visible || seen);
        onScreen += visible;
        hidden += !seen;
    }
    assert(onScreen > 1000 && hidden > 1000); // both cases were really tested

    printf("terrain tests passed (heights %.1f to %.1f)\n", low, high);
    return 0;
}
