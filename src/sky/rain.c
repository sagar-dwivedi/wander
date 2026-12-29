#include "sky/rain.h"
#include "raymath.h"
#include "rlgl.h"
#include "sky/shading.h"
#include <math.h>

#define DROPS 8000  // in a downpour
#define SPECKS 5000 // drifting under water, which show a diver that they move
#define BOX 32      // units: the drops fill a cube this wide around the camera, repeating through the world

static const char *rainVertexShader =
    "#version 330\n"
    "uniform mat4 mvp;\n"
    "uniform vec3 rainOffset, snowOffset;\n" // how far the drops have fallen, as seen from the camera
    "uniform vec3 streak;\n" // from a drop back along the way it seems to come
    "uniform float snowShare, time, speck;\n"
    "out vec3 position;\n"
    "out float alpha;\n"
    "flat out float snow;\n"
    "void main() {\n"
    "    int corner = gl_VertexID % 6;\n"
    "    float n = float(gl_VertexID / 6);\n"
    "    vec4 h = fract(sin(n * vec4(12.9898, 78.233, 39.425, 93.989)) * 43758.5453);\n"
    "    snow = h.w < snowShare ? 1.0 : 0.0;\n"
    "    vec3 p = mod(h.xyz * " TO_STRING(BOX) ".0 + mix(rainOffset, snowOffset, snow), " TO_STRING(BOX) ".0) - 0.5 * " TO_STRING(BOX) ".0;\n"
    "    p.xz += snow * 0.25 * vec2(sin(time * 1.3 + n), cos(time * 1.1 + n * 1.7));\n" // flakes flutter
    "    vec3 right = normalize(cross(p, snow > 0.5 ? vec3(0.0, 1.0, 0.0) : streak) + 1e-5);\n"
    // A drop is a thin streak along the way it falls; a flake is a speck facing the camera
    "    vec3 along = snow > 0.5 ? normalize(cross(p, right) + 1e-5) * 0.035 : streak;\n"
    "    float x = corner == 1 || corner == 2 || corner == 4 ? 0.5 : -0.5;\n"
    "    float y = corner == 2 || corner == 4 || corner == 5 ? 1.0 : 0.0;\n"
    "    if (speck > 0.0) along *= speck / 0.035, right *= speck / 0.035;\n"
    "    position = p + right * x * mix(0.008, 0.035, snow) + along * y;\n"
    "    alpha = mix(0.35, speck > 0.0 ? 0.55 : 0.85, snow) * smoothstep(0.6, 2.5, length(p));\n" // none right in the eye
    "    gl_Position = mvp * vec4(position, 1.0);\n"
    "}\n";

static const char *rainFragmentShader =
    "#version 330\n"
    "in vec3 position;\n"
    "in float alpha;\n"
    "flat in float snow;\n"
    "out vec4 color;\n"
    SHADE_GLSL
    "void main() {\n"
    "    vec3 c = (skyLight(vec3(0.0, 1.0, 0.0)) * 1.5 + SUNLIGHT * 0.15) * mix(0.9, 1.1, snow);\n" // lit by the sky
    "    color = vec4(finish(haze(c, position)).rgb, alpha);\n"
    "}\n";

static WorldShader shader;
static unsigned int vao;
static int rainOffsetAt, snowOffsetAt, snowShareAt, streakAt, speckAt;
static double rainFallen[3], snowFallen[3];

void RainLoad(void) {
    shader = WorldShaderLoad("rain", rainVertexShader, rainFragmentShader);
    rainOffsetAt = GetShaderLocation(shader.shader, "rainOffset");
    snowOffsetAt = GetShaderLocation(shader.shader, "snowOffset");
    snowShareAt = GetShaderLocation(shader.shader, "snowShare");
    streakAt = GetShaderLocation(shader.shader, "streak");
    speckAt = GetShaderLocation(shader.shader, "speck");
    vao = rlLoadVertexArray();
}

// Moves the drops on, and returns where the pattern now sits relative to the camera
static Vector3 Fall(double fallen[3], Vector3 velocity, Vector3 eye, float seconds) {
    const float v[3] = {velocity.x, velocity.y, velocity.z}, e[3] = {eye.x, eye.y, eye.z};
    float offset[3];
    for (int i = 0; i < 3; i++) {
        fallen[i] = fmod(fallen[i] + v[i] * seconds, BOX);
        offset[i] = (float)fmod(fallen[i] - e[i], BOX);
    }
    return (Vector3){offset[0], offset[1], offset[2]};
}

void RainDraw(Vector3 eye, Weather weather, float seconds) {
    bool under = eye.y < 0; // specks are snow that hardly falls
    float wind = weather.wind;
    Vector3 falling = {0.98f * wind, -9, 0.68f * wind};
    Vector3 rain = Fall(rainFallen, falling, eye, seconds);
    Vector3 snow = Fall(snowFallen, under ? (Vector3){0.05f, -0.03f, 0.03f} : (Vector3){0.66f * wind, -1.2f, 0.46f * wind}, eye, seconds);
    // To someone moving, drops seem to come from ahead
    static Vector3 last, moving;
    Vector3 moved = Vector3Subtract(eye, last);
    last = eye;
    if (seconds > 0 && Vector3Length(moved) < 20) moving = Vector3Lerp(moving, Vector3Scale(moved, 1 / seconds), 1 - expf(-10 * seconds));
    Vector3 streak = Vector3ClampValue(Vector3Scale(Vector3Subtract(moving, falling), 0.05f), 0, 1);

    int count = under ? SPECKS : (int)(DROPS * RainFalling(weather));
    static bool ready; // one drop is drawn behind the opening: the first time is slow, and would freeze the first shower
    if (count <= 0 && ready) return;
    ready = true;
    count = count > 0 ? count : 1;

    Matrix look = rlGetMatrixModelview();
    look.m12 = look.m13 = look.m14 = 0; // drawn relative to the camera, like the land
    float share = under ? 1 : SnowShare(eye.y), speck = under ? 0.018f : 0;
    rlDrawRenderBatchActive();
    WorldShaderUse(&shader, MatrixMultiply(look, rlGetMatrixProjection()));
    rlSetUniform(rainOffsetAt, &rain, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(snowOffsetAt, &snow, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(streakAt, &streak, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(speckAt, &speck, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(snowShareAt, &share, RL_SHADER_UNIFORM_FLOAT, 1);
    rlDisableDepthMask(); // drops don't hide one another
    rlDisableBackfaceCulling();
    rlEnableVertexArray(vao);
    rlDrawVertexArray(0, count * 6);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    rlDisableVertexArray();
    rlDisableShader();
}

void RainUnload(void) {
    UnloadShader(shader.shader);
    rlUnloadVertexArray(vao);
}
