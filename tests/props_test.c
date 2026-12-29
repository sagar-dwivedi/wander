// Run with: make test
#undef NDEBUG
#include "../src/world/land.c"
#include "../src/world/noise.c"
#include "../src/world/props.c"
#include "../src/sky/shading.c"
#include <assert.h>
#include <stdio.h>

// Feet rest on a rock's drawn faces, and neither rocks nor bushes hang over the ground on a slope
static void TestShapes(void) {
    static MeshVertex mesh[PROP_KINDS][MESH_MAX];
    int length[PROP_KINDS], places = 0, off = 0, count[PROP_KINDS] = {0}, hanging[PROP_KINDS] = {0};
    for (int kind = 0; kind < PROP_KINDS; kind++) length[kind] = BuildShape(mesh[kind], kind, false);
    for (int cell = 0; cell < 400 * 400; cell++) {
        Prop p;
        if (!PropInCell(cell % 400 - 200, cell / 400 - 200, &p) || (p.kind != PROP_ROCK && p.kind != PROP_BUSH)) continue;
        const MeshVertex *v = mesh[p.kind];
        float cosine = cosf(p.turn), sine = sinf(p.turn), gap = -INFINITY;
        int part = p.kind == PROP_BUSH ? length[p.kind] / 4 : length[p.kind]; // a bush is four lumps, each with its own underside
        float bottom = 0;
        for (int i = 0; i < length[p.kind]; i++) {
            if (i % part == 0) {
                bottom = INFINITY;
                for (int k = i; k < i + part; k++) bottom = fminf(bottom, v[k].y);
            }
            if (v[i].y > bottom + 0.12f) continue;
            float x = p.position.x + (v[i].x * cosine - v[i].z * sine) * p.width * p.size;
            float z = p.position.z + (v[i].x * sine + v[i].z * cosine) * p.width * p.size;
            gap = fmaxf(gap, p.position.y + (v[i].y + v[i].x * p.tilt) * p.size - LandBed(x, z));
        }
        count[p.kind]++, hanging[p.kind] += gap > 0.05f;
        for (int i = 0; p.kind == PROP_ROCK && i < length[p.kind]; i += 3) {
            if (fminf(v[i].y, fminf(v[i + 1].y, v[i + 2].y)) < 0) continue; // the sides, below where feet go
            float x = (v[i].x + v[i + 1].x + v[i + 2].x) / 3, y = (v[i].y + v[i + 1].y + v[i + 2].y) / 3, z = (v[i].z + v[i + 1].z + v[i + 2].z) / 3;
            float ground = PropsGround(p.position.x + (x * cosine - z * sine) * p.width * p.size, p.position.z + (x * sine + z * cosine) * p.width * p.size);
            places++, off += fabsf(ground - p.position.y - y * p.size) > 0.01f;
        }
    }
    printf("feet off a rock's faces in %d of %d places; %d of %d rocks and %d of %d bushes hang over the ground\n",
           off, places, hanging[PROP_ROCK], count[PROP_ROCK], hanging[PROP_BUSH], count[PROP_BUSH]);
    assert(places > 10000 && off < places / 50); // a few rocks overlap, and feet stand on the higher
    assert(count[PROP_ROCK] > 1000 && hanging[PROP_ROCK] < count[PROP_ROCK] / 200);
    assert(count[PROP_BUSH] > 1000 && hanging[PROP_BUSH] < count[PROP_BUSH] / 200);
}

int main(void) {
    LandSeed(1);
    TestShapes();
    int count[PROP_KINDS] = {0}, tilted = 0, young = 0, forests = 0, clearings = 0;
    for (int blockZ = -40; blockZ < 40; blockZ++) {
        for (int blockX = -40; blockX < 40; blockX++) {
            int here = 0;
            static float slimmest = 2, broadest = 0;
            for (int i = 0; i < 64; i++) { // one chunk's worth of cells
                int cx = blockX * 8 + i % 8, cz = blockZ * 8 + i / 8;
                Prop p, again;
                if (!PropInCell(cx, cz, &p)) continue;
                assert(PropInCell(cx, cz, &again) && again.position.x == p.position.x && again.size == p.size);
                assert(CellAt(p.position.x) == cx && CellAt(p.position.z) == cz); // or collision would miss it
                assert(LandBed(p.position.x, p.position.z) >= 3); // never in water
                count[p.kind]++;
                assert(p.width >= 0.75f && p.width <= 1.25f && (p.kind != PROP_LOG || p.width == 1));
                if (p.kind != PROP_LOG) slimmest = fminf(slimmest, p.width), broadest = fmaxf(broadest, p.width);
                assert(!(blockX == 39 && i == 63) || (slimmest < 0.8f && broadest > 1.2f));
                if (PropIsTree(p.kind)) {
                    here++;
                    young += p.size < 7;
                    assert(p.size <= TREE_MAX_HEIGHT && LandBed(p.position.x, p.position.z) < TREE_LINE);
                    if (p.kind == PROP_BROADLEAF) assert(LandBed(p.position.x, p.position.z) < 32);
                    // Pushed out from any side, to just touching the trunk
                    float x = p.position.x + 0.1f, z = p.position.z - 0.2f;
                    Vector2 push = PropsPush(x, z, 0.35f);
                    float d = hypotf(x + push.x - p.position.x, z + push.y - p.position.z);
                    assert(fabsf(d - (TrunkRadius(p.kind) * p.size * p.width + 0.35f)) < 0.01f);
                } else if (p.kind == PROP_LOG) { // can be stood on all along its length
                    float dx = cosf(p.turn) * p.size * 0.4f, dz = sinf(p.turn) * p.size * 0.4f;
                    float top = p.position.y + LOG_RADIUS * p.size * 1.69f;
                    assert(PropsGround(p.position.x + dx, p.position.z + dz) >= top + p.tilt * p.size * 0.4f);
                    assert(PropsGround(p.position.x - dx, p.position.z - dz) >= top - p.tilt * p.size * 0.4f);
                    for (int end = -1; end <= 1; end += 2) // both ends rest on the ground
                        assert(fabsf(p.position.y + p.tilt * end * p.size / 2 -
                                     LandBed(p.position.x + dx * 1.25f * end, p.position.z + dz * 1.25f * end)) < 0.01f);
                    tilted += fabsf(p.tilt) * p.size > 0.6f;
                } else if (p.kind == PROP_ROCK) {
                    assert(PropsGround(p.position.x, p.position.z) >= p.position.y + ROCK_HEIGHT * p.size - 0.001f);
                }
            }
            forests += here > 25;
            clearings += here < 3;
        }
    }
    int trees = count[PROP_PINE] + count[PROP_BROADLEAF] + count[PROP_DEAD];
    printf("%d pines, %d broadleaf, %d dead, %d logs, %d rocks, %d bushes; %d young; %d dense forest, %d bare chunks\n",
           count[PROP_PINE], count[PROP_BROADLEAF], count[PROP_DEAD], count[PROP_LOG], count[PROP_ROCK], count[PROP_BUSH], young, forests, clearings);
    assert(trees > 10000 && count[PROP_ROCK] > 5000 && count[PROP_BUSH] > 5000 && forests > 200 && clearings > 1000);
    assert(count[PROP_PINE] > count[PROP_BROADLEAF] && count[PROP_BROADLEAF] > trees / 20);
    printf("%d of the logs lie on slopes\n", tilted);
    assert(tilted > count[PROP_LOG] / 10);
    assert(count[PROP_DEAD] > trees / 50 && count[PROP_LOG] > trees / 100 && young > trees / 10);

    // Shade lies under trees, and neighbouring chunks agree along their shared edge
    static unsigned char a[65 * 65], b[65 * 65];
    int shaded = 0;
    for (int chunk = -20; chunk < 20; chunk++) {
        PropsCanopy(chunk, 3, a);
        PropsCanopy(chunk + 1, 3, b);
        for (int row = 0; row < 65; row++) assert(a[row * 65 + 64] == b[row * 65]);
        for (int i = 0; i < 65 * 65; i++) shaded += a[i] > 128;
    }
    assert(shaded > 1000);

    MeshVertex v[MESH_MAX * 2];
    for (int kind = 0; kind < PROP_KINDS; kind++) {
        int full = BuildShape(v, kind, false), simple = BuildShape(v, kind, true);
        assert(full <= MESH_MAX && simple < full);
    }
    puts("props tests passed");
    return 0;
}
