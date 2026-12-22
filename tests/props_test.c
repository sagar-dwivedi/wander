// Run with: make test
#undef NDEBUG
#include "../src/grass.c"
#include "../src/noise.c"
#include "../src/props.c"
#include "../src/shading.c"
#include "../src/terrain.c"
#include <assert.h>
#include <stdio.h>

int main(void) {
    TerrainSeed(1);
    int trees = 0, rocks = 0, bushes = 0, forests = 0, clearings = 0;
    for (int blockZ = -40; blockZ < 40; blockZ++) {
        for (int blockX = -40; blockX < 40; blockX++) {
            int here = 0;
            for (int i = 0; i < 64; i++) { // one chunk's worth of cells
                int cx = blockX * 8 + i % 8, cz = blockZ * 8 + i / 8;
                Prop p, again;
                if (!PropInCell(cx, cz, &p)) continue;
                assert(PropInCell(cx, cz, &again) && again.position.x == p.position.x && again.size == p.size);
                assert(CellAt(p.position.x) == cx && CellAt(p.position.z) == cz); // or collision would miss it
                assert(TerrainBed(p.position.x, p.position.z) >= 3); // never in water
                if (p.kind == PROP_TREE) {
                    trees++, here++;
                    assert(p.size <= TREE_MAX_HEIGHT && TerrainBed(p.position.x, p.position.z) < TREE_LINE);
                    // Pushed out from any side, to just touching the trunk
                    float x = p.position.x + 0.1f, z = p.position.z - 0.2f;
                    Vector2 push = PropsPush(x, z, 0.35f);
                    float d = hypotf(x + push.x - p.position.x, z + push.y - p.position.z);
                    assert(fabsf(d - (TRUNK_RADIUS * p.size + 0.35f)) < 0.01f);
                } else if (p.kind == PROP_BUSH) {
                    bushes++;
                } else {
                    rocks++;
                    assert(PropsGround(p.position.x, p.position.z) >= p.position.y + ROCK_HEIGHT * p.size - 0.001f);
                }
            }
            forests += here > 25;
            clearings += here < 3;
        }
    }
    printf("%d trees, %d rocks, %d bushes in 6400 chunks; %d dense forest, %d nearly bare\n", trees, rocks, bushes, forests, clearings);
    assert(trees > 10000 && rocks > 5000 && bushes > 5000 && forests > 200 && clearings > 1000);

    MeshVertex v[MESH_MAX];
    assert(BuildTree(v) <= MESH_MAX && BuildRock(v) <= MESH_MAX && BuildBush(v) <= MESH_MAX);
    puts("props tests passed");
    return 0;
}
