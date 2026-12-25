#include "../src/land.c"
#include "../src/minimap.c"
#include "../src/noise.c"
#include "../src/props.c"
#include "../src/shading.c"
#include "../src/text.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

// Every dot shows the land it should
static void Check(Map *map, float x, float z) {
    Refresh(map, (Vector3){x, 0, z});
    int cellX = (int)floorf(x / map->cell), cellZ = (int)floorf(z / map->cell);
    for (int cz = cellZ - MAP_SIDE / 2; cz < cellZ + MAP_SIDE / 2; cz += 5) {
        for (int cx = cellX - MAP_SIDE / 2; cx < cellX + MAP_SIDE / 2; cx += 3) {
            Color shown = map->dots[cz & (MAP_SIDE - 1)][cx & (MAP_SIDE - 1)], right = CellColor(cx, cz, map->cell);
            assert(!memcmp(&shown, &right, sizeof right));
        }
    }
}

int main(void) {
    LandSeed(1);
    for (int i = 0; i < 2; i++) {
        Map *map = i ? &large : &small;
        Check(map, 0, 0);
        assert(!Refresh(map, (Vector3){1, 50, 1})); // standing still costs nothing
        Check(map, -1, 0);                          // a step
        Check(map, -170, 90);
        Check(map, 90000, -70000);                  // somewhere else altogether
    }

    int water = 0, trees = 0;
    for (int z = -64; z < 64; z++) {
        for (int x = -64; x < 64; x++) {
            Color c = CellColor(x, z, PROP_CELL);
            bool wet = LandBed((x + 0.5f) * PROP_CELL, (z + 0.5f) * PROP_CELL) < 0;
            assert(wet == (c.b > c.g && c.g > c.r && c.b - c.r > 40)); // blue is water, and only water
            water += wet, trees += c.g > c.r + 15 && c.r < 80 && !wet;
        }
    }
    assert(water > 100 && trees > 100);
    // Marks: near ones to scale, far ones on the rim in the right direction, east right and north up
    Vector3 eye = {1000, 5, -300};
    Vector2 near = MarkOffset((Vector2){1000 + small.reach / 2, -300}, eye, MAP_RADIUS, small.reach), far = MarkOffset((Vector2){1000, -9000}, eye, MAP_RADIUS, small.reach);
    assert(fabsf(near.x - MAP_RADIUS / 2) < 0.01f && near.y == 0);
    assert(far.x == 0 && fabsf(far.y + MAP_RADIUS) < 0.01f);
    // The compass: facing north, east is to the right, west to the left, and what lies behind stays at an end
    Vector2 north = {0, -10};
    assert(fabsf(CompassPlace((Vector2){0, -500}, north)) < 0.001f);
    assert(fabsf(CompassPlace((Vector2){7, -7}, north) - 45 / COMPASS_VIEW) < 0.001f);
    assert(CompassPlace((Vector2){3, 0}, north) == 1 && CompassPlace((Vector2){-3, 0}, north) == -1 && fabsf(CompassPlace((Vector2){0, 9}, north)) == 1);
    MinimapMark(eye);
    assert(markCount == 1);
    MinimapMark((Vector3){1010, 90, -300}); // close by: removes it, whatever the height
    assert(markCount == 0);
    for (int i = 0; i <= MARKS; i++) MinimapMark((Vector3){i * 100.0f, 0, 0});
    assert(markCount == MARKS && marks[0].x == 100 && marks[MARKS - 1].x == MARKS * 100); // the oldest went
    MinimapMark((Vector3){500, 0, 0});
    assert(markCount == MARKS - 1 && marks[3].x == 400 && marks[4].x == 600);

    // Marks come back as they were, in a file of the test's own
    snprintf(marksPath, sizeof marksPath, "build/marks-test.txt");
    MinimapMark((Vector3){-1234.5678f, 0, 98765.43f});
    Vector2 kept[MARKS];
    int count = markCount;
    memcpy(kept, marks, sizeof kept);
    memset(marks, 0, sizeof marks);
    LoadMarks();
    assert(markCount == count && !memcmp(kept, marks, count * sizeof *marks));
    while (markCount) MinimapMark((Vector3){marks[0].x, 0, marks[0].y}); // removing them all is kept too
    LoadMarks();
    assert(markCount == 0);
    SaveFileText(marksPath, "10 20\n30 nonsense\n40 50\n"); // damaged: keeps what came before
    LoadMarks();
    assert(markCount == 1 && marks[0].x == 10 && marks[0].y == 20);
    SaveFileText(marksPath, "nan 5\n");
    LoadMarks();
    assert(markCount == 0);
    remove(marksPath);
    LoadMarks(); // no file yet
    assert(markCount == 0);

    puts("minimap tests passed");
    return 0;
}
