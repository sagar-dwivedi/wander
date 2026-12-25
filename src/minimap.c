#include "minimap.h"
#include "land.h"
#include "props.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define MAP_SIDE 128      // dots per side; must be a power of two
#define MAP_REACH 480.0f  // units from the middle to the rim
#define MAP_RADIUS 90.0f  // on screen
#define MAP_MARGIN 20.0f
#define DOTS_PER_FRAME 256 // most worked out in one frame; flying flat out needs about 90

// One dot covers one prop cell. The map wraps around as the land's chunks do: cell (x, z)
// always lives at dot (x % MAP_SIDE, z % MAP_SIDE), so moving only works out what is new.
static Color dots[MAP_SIDE][MAP_SIDE];
static struct { int x, z; } shownCells[MAP_SIDE][MAP_SIDE]; // which cell each dot shows
static int middleX, middleZ;
static bool behind; // some dots still show old land
static Texture2D mapTexture;
_Static_assert(2 * (MAP_REACH / PROP_CELL + 2) <= MAP_SIDE, "the rim must stay inside the dots");

#define MARKS 16
#define MARK_NEAR 25.0f // marking again within this many units removes the mark
static Vector2 marks[MARKS]; // world x and z, oldest first
static int markCount;
static char marksPath[512]; // where they are kept; empty to keep them only for this game

static Color CellColor(int cellX, int cellZ) {
    float x = (cellX + 0.5f) * PROP_CELL, z = (cellZ + 0.5f) * PROP_CELL;
    float height = LandBed(x, z);
    if (height < 0) return ColorLerp((Color){96, 158, 190, 255}, (Color){38, 84, 128, 255}, fminf(-height / 8, 1));

    float east = (LandBed(x + 4, z) - height) / 4, south = (LandBed(x, z + 4) - height) / 4;
    LandKind kind = LandKindAt(x, z);
    Prop prop;
    Color c = kind == LAND_SNOW ? (Color){226, 232, 240, 255}
            : kind == LAND_ROCK ? (Color){134, 128, 118, 255}
            : kind == LAND_SAND ? (Color){204, 188, 138, 255}
            : PropInCell(cellX, cellZ, &prop) && PropIsTree(prop.kind) ? (Color){52, 92, 48, 255}
                                                                      : (Color){118, 152, 78, 255};
    return ColorBrightness(c, Clamp((east + south) * 0.45f, -0.45f, 0.3f)); // lit from the north-west, as maps are
}

// Brings dots up to date around a cell, at most limit of them. Returns how many changed.
static int Refresh(int cellX, int cellZ, int limit) {
    if (cellX == middleX && cellZ == middleZ && !behind) return 0;
    middleX = cellX, middleZ = cellZ;
    behind = false;
    int changed = 0, west = cellX - MAP_SIDE / 2, north = cellZ - MAP_SIDE / 2;
    for (int z = north; z < north + MAP_SIDE; z++) {
        for (int x = west; x < west + MAP_SIDE; x++) {
            int column = x & (MAP_SIDE - 1), row = z & (MAP_SIDE - 1);
            if (shownCells[row][column].x == x && shownCells[row][column].z == z) continue;
            if (changed == limit) {
                behind = true;
                return changed;
            }
            dots[row][column] = CellColor(x, z);
            shownCells[row][column].x = x, shownCells[row][column].z = z;
            changed++;
        }
    }
    return changed;
}

static int CellOf(float v) { return (int)floorf(v / PROP_CELL); }

// One mark a line: x then z
static void SaveMarks(void) {
    if (!marksPath[0]) return;
    char text[MARKS * 40] = "", fresh[sizeof marksPath + 4];
    for (int i = 0, used = 0; i < markCount; i++) {
        used += snprintf(text + used, sizeof text - used, "%.9g %.9g\n", marks[i].x, marks[i].y);
    }
    // Written beside the old file, then swapped in, so a crash can't leave half a file
    snprintf(fresh, sizeof fresh, "%s.new", marksPath);
    if (!SaveFileText(fresh, text) || rename(fresh, marksPath) != 0) TraceLog(LOG_WARNING, "Could not save marks to %s", marksPath);
}

static void LoadMarks(void) {
    markCount = 0;
    if (!FileExists(marksPath) || GetFileLength(marksPath) == 0) return;
    char *text = LoadFileText(marksPath);
    if (!text) return;
    char *at = text, *end;
    while (markCount < MARKS) { // stops at anything that isn't a pair of numbers
        Vector2 mark;
        mark.x = strtof(at, &end);
        if (end == at) break;
        at = end;
        mark.y = strtof(at, &end);
        if (end == at || !isfinite(mark.x) || !isfinite(mark.y)) break;
        at = end;
        marks[markCount++] = mark;
    }
    UnloadFileText(text);
}

void MinimapLoad(Vector3 eye, unsigned int seed) {
    const char *home = getenv("HOME");
    if (home) {
        const char *folder = TextFormat("%s/Library/Application Support/Wander", home);
        MakeDirectory(folder);
        snprintf(marksPath, sizeof marksPath, "%s/marks-%u.txt", folder, seed);
        LoadMarks();
    }
    for (int i = 0; i < MAP_SIDE * MAP_SIDE; i++) shownCells[i / MAP_SIDE][i % MAP_SIDE].x = 1 << 30; // nothing worked out yet
    behind = true;
    Refresh(CellOf(eye.x), CellOf(eye.z), MAP_SIDE * MAP_SIDE);
    mapTexture = LoadTextureFromImage((Image){dots, MAP_SIDE, MAP_SIDE, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
    SetTextureFilter(mapTexture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(mapTexture, TEXTURE_WRAP_REPEAT);
}

void MinimapMark(Vector3 place) {
    Vector2 here = {place.x, place.z};
    int gone = 0;
    while (gone < markCount && Vector2Distance(marks[gone], here) > MARK_NEAR) gone++;
    bool removing = gone < markCount;
    if (!removing && markCount == MARKS) gone = 0; // full: the oldest makes room
    if (gone < markCount) {
        markCount--;
        for (int i = gone; i < markCount; i++) marks[i] = marks[i + 1];
    }
    if (!removing) marks[markCount++] = here;
    SaveMarks();
}

// Where a mark goes on screen, from the middle of the map. Those out of reach sit on the rim.
static Vector2 MarkOffset(Vector2 mark, Vector3 eye) {
    Vector2 away = {mark.x - eye.x, mark.y - eye.z};
    return Vector2ClampValue(Vector2Scale(away, MAP_RADIUS / MAP_REACH), 0, MAP_RADIUS);
}

static void MapPoint(Vector2 middle, Vector2 at, float angle, float radius) {
    float x = cosf(angle) * radius, y = sinf(angle) * radius, scale = MAP_REACH / (MAP_RADIUS * PROP_CELL * MAP_SIDE);
    rlTexCoord2f(at.x + x * scale, at.y + y * scale);
    rlVertex2f(middle.x + x, middle.y + y);
}

void MinimapDraw(const Camera3D *camera) {
    Vector3 eye = camera->position;
    if (Refresh(CellOf(eye.x), CellOf(eye.z), DOTS_PER_FRAME)) UpdateTexture(mapTexture, dots);

    Vector2 middle = {GetScreenWidth() - MAP_MARGIN - MAP_RADIUS, GetScreenHeight() - MAP_MARGIN - MAP_RADIUS};
    // Where the eye is in the wrapped texture, kept small so far from the origin stays sharp
    float span = PROP_CELL * MAP_SIDE;
    Vector2 at = {fmodf(eye.x, span) / span, fmodf(eye.z, span) / span};
    DrawCircleV(middle, MAP_RADIUS + 3, (Color){20, 24, 28, 200});
    rlSetTexture(mapTexture.id);
    rlBegin(RL_QUADS); // as raylib draws circles: each quad is two slices
    rlColor4ub(255, 255, 255, 235);
    const float slice = 2 * PI / 64;
    for (int i = 0; i < 64; i += 2) {
        MapPoint(middle, at, 0, 0);
        MapPoint(middle, at, (i + 2) * slice, MAP_RADIUS);
        MapPoint(middle, at, (i + 1) * slice, MAP_RADIUS);
        MapPoint(middle, at, i * slice, MAP_RADIUS);
    }
    rlEnd();
    rlSetTexture(0);

    for (int i = 0; i < markCount; i++) {
        Vector2 offset = MarkOffset(marks[i], eye), dot = Vector2Add(middle, offset);
        DrawCircleV(dot, 6, BLACK);
        DrawCircleV(dot, 4.5f, (Color){255, 120, 40, 255});
        float distance = Vector2Distance(marks[i], (Vector2){eye.x, eye.z});
        if (distance <= MAP_REACH) continue;
        const char *label = TextFormat("%.0f", distance); // just inside the rim
        Vector2 text = Vector2Add(middle, Vector2Scale(offset, 0.72f));
        int left = (int)text.x - MeasureText(label, 10) / 2, top = (int)text.y - 5;
        DrawText(label, left + 1, top + 1, 10, BLACK);
        DrawText(label, left, top, 10, RAYWHITE);
    }

    // An arrow the way the player faces. The sun rises at +x, so north is -z: up on the map.
    Vector2 ahead = Vector2Normalize((Vector2){camera->target.x - eye.x, camera->target.z - eye.z}), side = {-ahead.y, ahead.x};
    for (int edge = 1; edge >= 0; edge--) { // a dark one behind, a little larger
        float size = edge ? 14 : 10;
        Vector2 tip = Vector2Add(middle, Vector2Scale(ahead, size)), back = Vector2Subtract(middle, Vector2Scale(ahead, size * 0.7f));
        Vector2 wing = Vector2Scale(side, size * 0.55f);
        DrawTriangle(tip, Vector2Subtract(back, wing), Vector2Add(back, wing), edge ? BLACK : RAYWHITE);
    }
    int x = (int)middle.x - MeasureText("N", 20) / 2, y = (int)(middle.y - MAP_RADIUS) + 4;
    DrawText("N", x + 1, y + 1, 20, BLACK);
    DrawText("N", x, y, 20, RAYWHITE);
}

void MinimapUnload(void) { UnloadTexture(mapTexture); }
