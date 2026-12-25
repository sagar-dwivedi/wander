#include "text.h"
#include <stdio.h>

#define FONT_FILE "/System/Library/Fonts/SFNSRounded.ttf" // comes with macOS
#define FONT_SIZE 32 // letters are stored at this size, as distances to their outline, so they stay sharp at any other

static Font textFont;
static Shader textShader;

// Changing shader for every piece of text took 20 times as long as drawing it all together
#define LINES 64
typedef struct Line {
    char text[160];
    Vector2 place;
    float size;
    Color color;
} Line;
static Line lines[LINES];
static int lineCount;
static bool smooth; // false if the font is missing; then raylib's own is used

// Alpha holds the distance: 0.5 on the outline, more inside, down to 0 two stored pixels outside
static const char *textFragmentShader =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "in vec4 fragColor;\n"
    "uniform sampler2D texture0;\n"
    "out vec4 color;\n"
    "void main() {\n"
    "    float inside = texture(texture0, fragTexCoord).a, blur = max(fwidth(inside) * 0.7, 0.001);\n" // one screen pixel
    "    float small = smoothstep(0.08, 0.25, blur), line = 0.5 - 0.1 * small;\n" // small letters are a little bolder, with a darker edge
    "    float letter = smoothstep(line - blur, line + blur, inside), edge = smoothstep(0.0, mix(0.5, 0.3, small), inside) * mix(0.5, 0.8, small);\n"
    "    float cover = letter + (1.0 - letter) * edge;\n"
    "    color = vec4(fragColor.rgb * letter / max(cover, 0.001), cover * fragColor.a);\n"
    "}\n";

void TextLoad(void) {
    int size = 0;
    unsigned char *file = FileExists(FONT_FILE) ? LoadFileData(FONT_FILE, &size) : NULL;
    Font font = {.baseSize = FONT_SIZE};
    if (file) font.glyphs = LoadFontData(file, size, FONT_SIZE, NULL, 95, FONT_SDF, &font.glyphCount);
    UnloadFileData(file);
    if (font.glyphs) textShader = LoadShaderFromMemory(NULL, textFragmentShader);
    smooth = font.glyphs && IsShaderValid(textShader);
    if (!smooth) {
        TraceLog(LOG_WARNING, "TEXT: using the plain font");
        textFont = GetFontDefault();
        return;
    }
    Image letters = GenImageFontAtlas(font.glyphs, &font.recs, font.glyphCount, FONT_SIZE, 0, 1);
    font.texture = LoadTextureFromImage(letters);
    UnloadImage(letters);
    SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
    textFont = font;
}

void TextUnload(void) {
    if (!smooth) return;
    UnloadFont(textFont);
    UnloadShader(textShader);
}

static float Spacing(float size) { return smooth ? size / 40 : size / 10; }

void TextShow(void) {
    if (smooth) BeginShaderMode(textShader);
    for (int i = 0; i < lineCount; i++) {
        const Line *l = &lines[i];
        if (!smooth) DrawTextEx(textFont, l->text, (Vector2){l->place.x + 1, l->place.y + 1}, l->size, Spacing(l->size), Fade(BLACK, l->color.a / 255.0f));
        DrawTextEx(textFont, l->text, l->place, l->size, Spacing(l->size), l->color);
    }
    if (smooth) EndShaderMode();
    lineCount = 0;
}

void TextDraw(const char *text, float x, float y, float size, Color color) {
    if (lineCount == LINES) TextShow();
    Line *l = &lines[lineCount++];
    *l = (Line){.place = {x, y}, .size = size, .color = color};
    snprintf(l->text, sizeof l->text, "%s", text);
}

void TextCentered(const char *text, float x, float y, float size, Color color) {
    Vector2 area = MeasureTextEx(textFont, text, size, Spacing(size));
    TextDraw(text, x - area.x / 2, y - area.y / 2, size, color);
}
