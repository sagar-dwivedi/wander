#include "interface/minimap.h"
#include "interface/text.h"
#include "raymath.h"
#include "rlgl.h"
#include "system/platform.h"
#include "world/land.h"
#include "world/props.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define MAP_SIDE 256      // dots per side; must be a power of two
#define MAP_CELL 16       // units of land per dot, each way
#define MAP_REACH ((MAP_SIDE / 2.0f - 8) * MAP_CELL) // units from the middle to the rim, which must stay inside the dots
#define MARK_COLOR (Color){255, 120, 40, 255}

// The map wraps around as the land's chunks do: cell (x, z) always lives at dot
// (x % MAP_SIDE, z % MAP_SIDE), so moving only works out what is new.
static struct {
    bool filled;
    int middleX, middleZ;
    Color dots[MAP_SIDE][MAP_SIDE];
    struct { int x, z; } shown[MAP_SIDE][MAP_SIDE]; // which cell each dot shows
    Texture2D texture;
} map;

#define MARKS 16
#define MARK_NEAR 25.0f // marking again within this many units removes the mark
static Vector2 marks[MARKS]; // world x and z, oldest first
static int markCount;
static char marksPath[512]; // where they are kept; empty to keep them only for this game

// Whether any tree is near: dots are too coarse to show one
static bool Wooded(float x, float z) {
    Prop prop;
    return PropInCell((int)floorf(x / PROP_CELL), (int)floorf(z / PROP_CELL), &prop) && PropIsTree(prop.kind);
}

static Color CellColor(int cellX, int cellZ) {
    float x = (cellX + 0.5f) * MAP_CELL, z = (cellZ + 0.5f) * MAP_CELL;
    float height = LandBed(x, z);
    if (height < 0) return ColorLerp((Color){96, 158, 190, 255}, (Color){38, 84, 128, 255}, fminf(-height / 8, 1));

    float east = (LandBed(x + MAP_CELL, z) - height) / MAP_CELL, south = (LandBed(x, z + MAP_CELL) - height) / MAP_CELL;
    LandKind kind = LandKindAt(x, z);
    Color c = kind == LAND_SNOW ? (Color){226, 232, 240, 255}
            : kind == LAND_ROCK ? (Color){134, 128, 118, 255}
            : kind == LAND_SAND ? (Color){204, 188, 138, 255}
            : Wooded(x, z) ? (Color){52, 92, 48, 255}
                                 : (Color){118, 152, 78, 255};
    return ColorBrightness(c, Clamp((east + south) * 0.45f, -0.45f, 0.3f)); // lit from the north-west, as maps are
}

static void RefreshRow(void *context, size_t row) {
    (void)context;
    int z = map.middleZ - MAP_SIDE / 2 + (int)row, west = map.middleX - MAP_SIDE / 2;
    for (int x = west; x < west + MAP_SIDE; x++) {
        int column = x & (MAP_SIDE - 1), at = z & (MAP_SIDE - 1);
        if (map.filled && map.shown[at][column].x == x && map.shown[at][column].z == z) continue;
        map.dots[at][column] = CellColor(x, z);
        map.shown[at][column].x = x, map.shown[at][column].z = z;
    }
}

// Brings the dots around the eye up to date, on several cores. Returns whether any may have changed.
static bool Refresh(Vector3 eye) {
    int x = (int)floorf(eye.x / MAP_CELL), z = (int)floorf(eye.z / MAP_CELL);
    if (map.filled && x == map.middleX && z == map.middleZ) return false;
    map.middleX = x, map.middleZ = z;
    DoTogether(MAP_SIDE, RefreshRow);
    map.filled = true;
    return true;
}

#ifdef _WIN32
#define HOME "APPDATA"
#define SAVE_FOLDER "%s/Wander"
#elif defined __APPLE__
#define HOME "HOME"
#define SAVE_FOLDER "%s/Library/Application Support/Wander"
#else
#define HOME "HOME"
#define SAVE_FOLDER "%s/.local/share/wander"
#endif

// One mark a line: x then z
static void SaveMarks(void) {
    if (!marksPath[0]) return;
    char text[MARKS * 40] = "", fresh[sizeof marksPath + 4];
    for (size_t i = 0, used = 0; i < (size_t)markCount; i++) {
        int length = snprintf(text + used, sizeof text - used, "%.9g %.9g\n", marks[i].x, marks[i].y);
        if (length < 0 || (size_t)length >= sizeof text - used) break; // never: there is room for them all
        used += (size_t)length;
    }
    // Written beside the old file, then swapped in, so a crash can't leave half a file
    snprintf(fresh, sizeof fresh, "%s.new", marksPath);
    bool saved = SaveFileText(fresh, text);
#ifdef _WIN32
    if (saved) remove(marksPath); // Windows won't rename over a file
#endif
    if (!saved || rename(fresh, marksPath) != 0) TraceLog(LOG_WARNING, "Could not save marks to %s", marksPath);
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
    const char *home = getenv(HOME);
    if (home) {
        const char *folder = TextFormat(SAVE_FOLDER, home);
        MakeDirectory(folder);
        snprintf(marksPath, sizeof marksPath, "%s/marks-%u.txt", folder, seed);
        LoadMarks();
    }
    Refresh(eye); // or opening it the first time would hold up the game
    map.texture = LoadTextureFromImage((Image){map.dots, MAP_SIDE, MAP_SIDE, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
    SetTextureFilter(map.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(map.texture, TEXTURE_WRAP_REPEAT);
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
static Vector2 MarkOffset(Vector2 mark, Vector3 eye, float radius, float reach) {
    Vector2 away = {mark.x - eye.x, mark.y - eye.z};
    return Vector2ClampValue(Vector2Scale(away, radius / reach), 0, radius);
}

// scale: how much of the texture one unit of screen covers
static void MapPoint(Vector2 middle, Vector2 at, float angle, float radius, float scale) {
    float x = cosf(angle) * radius, y = sinf(angle) * radius;
    rlTexCoord2f(at.x + x * scale, at.y + y * scale);
    rlVertex2f(middle.x + x, middle.y + y);
}

void MinimapDraw(const Camera3D *camera, float shown) {
    if (shown <= 0) return;
    Vector3 eye = camera->position;
    if (Refresh(eye)) UpdateTexture(map.texture, map.dots);

    float radius = 0.4f * fminf(GetScreenWidth(), GetScreenHeight());
    Vector2 middle = {GetScreenWidth() / 2.0f, GetScreenHeight() / 2.0f};
    Color black = Fade(BLACK, shown), white = Fade(RAYWHITE, shown);
    // Where the eye is in the wrapped texture, kept small so far from the origin stays sharp
    float span = (float)MAP_CELL * MAP_SIDE, scale = MAP_REACH / (radius * span);
    Vector2 at = {fmodf(eye.x, span) / span, fmodf(eye.z, span) / span};
    DrawCircleV(middle, radius + 3, Fade((Color){20, 24, 28, 255}, 0.78f * shown));
    rlSetTexture(map.texture.id);
    rlBegin(RL_QUADS); // as raylib draws circles: each quad is two slices
    rlColor4ub(255, 255, 255, (unsigned char)(235 * shown));
    const int slices = 128;
    const float slice = 2 * PI / slices;
    for (int i = 0; i < slices; i += 2) {
        MapPoint(middle, at, 0, 0, scale);
        MapPoint(middle, at, (i + 2) * slice, radius, scale);
        MapPoint(middle, at, (i + 1) * slice, radius, scale);
        MapPoint(middle, at, i * slice, radius, scale);
    }
    rlEnd();
    rlSetTexture(0);

    for (int i = 0; i < markCount; i++) {
        Vector2 offset = MarkOffset(marks[i], eye, radius, MAP_REACH), dot = Vector2Add(middle, offset);
        DrawCircleV(dot, 6, black);
        DrawCircleV(dot, 4.5f, Fade(MARK_COLOR, shown));
        float distance = Vector2Distance(marks[i], (Vector2){eye.x, eye.z});
        if (distance <= MAP_REACH) continue;
        const char *label = TextFormat("%.0f", distance); // just inside the rim
        Vector2 inside = Vector2Add(middle, Vector2Scale(offset, 0.9f));
        TextCentered(label, inside.x, inside.y, 22, white);
    }

    // An arrow the way the player faces. The sun rises at +x, so north is -z: up on the map.
    Vector2 ahead = Vector2Normalize((Vector2){camera->target.x - eye.x, camera->target.z - eye.z}), side = {-ahead.y, ahead.x};
    for (int edge = 1; edge >= 0; edge--) { // a dark one behind, a little larger
        float size = edge ? 14 : 10;
        Vector2 tip = Vector2Add(middle, Vector2Scale(ahead, size)), back = Vector2Subtract(middle, Vector2Scale(ahead, size * 0.7f));
        Vector2 wing = Vector2Scale(side, size * 0.55f);
        DrawTriangle(tip, Vector2Subtract(back, wing), Vector2Add(back, wing), edge ? black : white);
    }
    TextCentered("N", middle.x, middle.y - radius + 14, 22, white);
}

#define COMPASS_WIDTH 440
#define COMPASS_TOP 14
#define COMPASS_VIEW 70.0f // degrees it shows to each side

// Where a direction goes along the compass, from -1 at its left end to 1 at its right. Those behind stay at the nearer end.
static float CompassPlace(Vector2 way, Vector2 ahead) {
    float right = ahead.x * way.y - ahead.y * way.x, forward = ahead.x * way.x + ahead.y * way.y;
    return Clamp(atan2f(right, forward) * RAD2DEG / COMPASS_VIEW, -1, 1);
}

void CompassDraw(const Camera3D *camera) {
    Vector2 eye = {camera->position.x, camera->position.z};
    Vector2 ahead = {camera->target.x - eye.x, camera->target.z - eye.y};
    const float middle = GetScreenWidth() / 2.0f, half = COMPASS_WIDTH / 2.0f;
    static const char *names[] = {"E", "SE", "S", "SW", "W", "NW", "N", "NE"}; // clockwise from +x
    for (int i = 0; i < 24; i++) { // every 15 degrees
        float angle = i * PI / 12, place = CompassPlace((Vector2){cosf(angle), sinf(angle)}, ahead);
        if (fabsf(place) == 1) continue;
        Color color = Fade(RAYWHITE, fminf((1 - fabsf(place)) * 4, 1)); // fades out at both ends
        float x = middle + place * half;
        if (i % 3) DrawRectangle((int)x, COMPASS_TOP + 7, 2, 6, Fade(color, color.a / 255.0f * 0.6f));
        else TextCentered(names[i / 3], x, COMPASS_TOP + 10, i % 6 ? 16 : 25, color);
    }

    int facing = -1; // the mark nearest to straight ahead gets its distance written
    float nearest = 1;
    for (int i = 0; i < markCount; i++) {
        float place = CompassPlace(Vector2Subtract(marks[i], eye), ahead);
        Vector2 dot = {middle + place * half, COMPASS_TOP + 30};
        DrawCircleV(dot, 6, BLACK);
        DrawCircleV(dot, 4.5f, MARK_COLOR);
        if (fabsf(place) < nearest) nearest = fabsf(place), facing = i;
    }
    if (facing < 0) return;
    float x = middle + CompassPlace(Vector2Subtract(marks[facing], eye), ahead) * half;
    TextCentered(TextFormat("%.0f", Vector2Distance(marks[facing], eye)), x, COMPASS_TOP + 47, 16, RAYWHITE);
}

void MinimapUnload(void) {
    UnloadTexture(map.texture);
}
