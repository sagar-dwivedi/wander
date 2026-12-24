#include "../src/minimap.c"
#include "../src/noise.c"
#include "../src/props.c"
#include "../src/shading.c"
#include "../src/deer.c"
#include "../src/grass.c"
#include "../src/terrain.c"
#include "../src/weather.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

// Every dot shows the land it should
static void Check(int cellX, int cellZ) {
    for (int z = cellZ - MAP_SIDE / 2; z < cellZ + MAP_SIDE / 2; z += 3) {
        for (int x = cellX - MAP_SIDE / 2; x < cellX + MAP_SIDE / 2; x += 3) {
            Color shown = dots[z & (MAP_SIDE - 1)][x & (MAP_SIDE - 1)], right = CellColor(x, z);
            assert(!memcmp(&shown, &right, sizeof right));
        }
    }
}

int main(void) {
    TerrainSeed(1);
    behind = true;
    for (int i = 0; i < MAP_SIDE * MAP_SIDE; i++) shownCells[i / MAP_SIDE][i % MAP_SIDE].x = 1 << 30;
    assert(Refresh(0, 0, MAP_SIDE * MAP_SIDE) == MAP_SIDE * MAP_SIDE);
    Check(0, 0);
    assert(Refresh(0, 0, 9999) == 0); // standing still costs nothing
    assert(Refresh(-1, 0, 9999) == MAP_SIDE); // a step works out one new column
    Check(-1, 0);
    // Further than the limit allows at once: catches up over the next frames
    int frames = 1;
    while (Refresh(-9, 5, DOTS_PER_FRAME) == DOTS_PER_FRAME) frames++;
    assert(frames > 1 && !behind);
    Check(-9, 5);

    int water = 0, trees = 0;
    for (int z = -64; z < 64; z++) {
        for (int x = -64; x < 64; x++) {
            Color c = CellColor(x, z);
            bool wet = TerrainBed((x + 0.5f) * PROP_CELL, (z + 0.5f) * PROP_CELL) < 0;
            assert(wet == (c.b > c.g && c.g > c.r && c.b - c.r > 40)); // blue is water, and only water
            water += wet, trees += c.g > c.r + 15 && c.r < 80 && !wet;
        }
    }
    assert(water > 100 && trees > 100);
    // Marks: near ones to scale, far ones on the rim in the right direction, east right and north up
    Vector3 eye = {1000, 5, -300};
    Vector2 near = MarkOffset((Vector2){1000 + MAP_REACH / 2, -300}, eye), far = MarkOffset((Vector2){1000, -9000}, eye);
    assert(fabsf(near.x - MAP_RADIUS / 2) < 0.01f && near.y == 0);
    assert(far.x == 0 && fabsf(far.y + MAP_RADIUS) < 0.01f);
    MinimapMark(eye);
    assert(markCount == 1);
    MinimapMark((Vector3){1010, 90, -300}); // close by: removes it, whatever the height
    assert(markCount == 0);
    for (int i = 0; i <= MARKS; i++) MinimapMark((Vector3){i * 100.0f, 0, 0});
    assert(markCount == MARKS && marks[0].x == 100 && marks[MARKS - 1].x == MARKS * 100); // the oldest went
    MinimapMark((Vector3){500, 0, 0});
    assert(markCount == MARKS - 1 && marks[3].x == 400 && marks[4].x == 600);

    puts("minimap tests passed");
    return 0;
}
