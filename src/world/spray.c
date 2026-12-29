#include "world/spray.h"
#include "raymath.h"
#include "rlgl.h"
#include "sky/shading.h"
#include "world/terrain.h"

#define SPLASHES 8
#define DROPS 420  // in the biggest splash
#define SECONDS 1.2 // until the last drop has fallen back

static struct { float x, z, strength; Vector2 carried; double start; } splashes[SPLASHES]; // reused in turn
static int next;

// Nothing is stored for a drop: where it is follows from its number and the splash's age
static const char *sprayVertexShader =
    "#version 330\n"
    "uniform mat4 mvp;\n"
    "uniform vec4 splashes[" TO_STRING(SPLASHES) "];\n" // x and z from the camera, age, strength
    "uniform vec4 carried[" TO_STRING(SPLASHES) "];\n"  // x and z speed
    "uniform float surface;\n" // the water's height from the camera
    "out vec3 position;\n"
    "out float alpha;\n"
    "out vec2 across;\n" // -1 to 1 over the drop
    "void main() {\n"
    "    int corner = gl_VertexID % 6, drop = gl_VertexID / 6;\n"
    "    vec4 s = splashes[drop / " TO_STRING(DROPS) "];\n"
    "    vec4 h = fract(sin(float(drop) * vec4(12.9898, 78.233, 39.425, 93.989) + s.w * 7.0) * 43758.5453);\n"
    "    float power = sqrt(s.w), age = s.z;\n"
    "    vec2 way = vec2(cos(h.x * 6.2832), sin(h.x * 6.2832));\n"
    "    vec3 speed = vec3(way * (0.3 + 1.6 * h.y) * power + carried[drop / " TO_STRING(DROPS) "].xy, (1.0 + 3.6 * h.z * h.z) * power).xzy;\n"
    "    vec3 p = vec3(s.x, surface, s.y) + vec3(way.x, 0.0, way.y) * 0.3 * h.w + speed * age;\n"
    "    p.y -= 5.5 * age * age;\n"
    "    speed.y -= 11.0 * age;\n"
    "    bool gone = s.w <= 0.0 || p.y < surface || float(drop % " TO_STRING(DROPS) ") > s.w * " TO_STRING(DROPS) ".0;\n"
    "    float size = mix(0.007, 0.03, h.w * h.w * h.w);\n"
    "    vec3 along = normalize(speed) * (size + length(speed) * 0.01);\n" // stretched the way it flies
    "    vec3 right = normalize(cross(p, along) + 1e-5) * size;\n"
    "    float x = corner == 1 || corner == 2 || corner == 4 ? 0.5 : -0.5;\n"
    "    float y = corner == 2 || corner == 4 || corner == 5 ? 0.5 : -0.5;\n"
    "    position = p + right * x + along * y;\n"
    "    across = 2.0 * vec2(x, y);\n"
    "    alpha = 0.65 * smoothstep(0.25, 0.7, length(p));\n" // none right in the eye
    "    gl_Position = gone ? vec4(2.0, 2.0, 2.0, 1.0) : mvp * vec4(position, 1.0);\n"
    "}\n";

static const char *sprayFragmentShader =
    "#version 330\n"
    "in vec3 position;\n"
    "in float alpha;\n"
    "in vec2 across;\n"
    "out vec4 color;\n"
    SHADE_GLSL
    "void main() {\n"
    "    vec3 c = skyLight(vec3(0.0, 1.0, 0.0)) * 1.5 + SUNLIGHT * 0.35;\n"
    "    color = vec4(finish(haze(c, position)).rgb, alpha * smoothstep(1.0, 0.4, length(across)));\n"
    "}\n";

static WorldShader shader;
static unsigned int vao;
static int splashesAt, carriedAt, surfaceAt;

void SprayLoad(void) {
    shader = WorldShaderLoad("spray", sprayVertexShader, sprayFragmentShader);
    splashesAt = GetShaderLocation(shader.shader, "splashes");
    carriedAt = GetShaderLocation(shader.shader, "carried");
    surfaceAt = GetShaderLocation(shader.shader, "surface");
    vao = rlLoadVertexArray();
}

void SpraySplash(Vector3 at, Vector2 carried, float strength) {
    TerrainRipple(at.x, at.z, fminf(strength, 1));
    splashes[next].x = at.x, splashes[next].z = at.z;
    splashes[next].carried = carried;
    splashes[next].strength = fminf(strength, 1);
    splashes[next].start = GetTime();
    next = (next + 1) % SPLASHES;
}

void SprayDraw(Vector3 eye) {
    Vector4 now[SPLASHES], carried[SPLASHES];
    bool any = false;
    for (int i = 0; i < SPLASHES; i++) {
        float age = (float)(GetTime() - splashes[i].start), strength = age < SECONDS ? splashes[i].strength : 0;
        now[i] = (Vector4){splashes[i].x - eye.x, splashes[i].z - eye.z, age, strength};
        carried[i] = (Vector4){splashes[i].carried.x, splashes[i].carried.y, 0, 0};
        any |= strength > 0;
    }
    static bool ready; // drawn once with no drops, behind the opening: the first time is slow, and would freeze the first splash
    if ((!any || eye.y < 0) && ready) return;
    ready = true;

    Matrix look = rlGetMatrixModelview();
    look.m12 = look.m13 = look.m14 = 0; // drawn relative to the camera, like the land
    float surface = -eye.y;
    rlDrawRenderBatchActive();
    WorldShaderUse(&shader, MatrixMultiply(look, rlGetMatrixProjection()));
    rlSetUniform(splashesAt, now, RL_SHADER_UNIFORM_VEC4, SPLASHES);
    rlSetUniform(carriedAt, carried, RL_SHADER_UNIFORM_VEC4, SPLASHES);
    rlSetUniform(surfaceAt, &surface, RL_SHADER_UNIFORM_FLOAT, 1);
    rlDisableDepthMask(); // drops don't hide one another
    rlDisableBackfaceCulling();
    rlEnableVertexArray(vao);
    rlDrawVertexArray(0, SPLASHES * DROPS * 6);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    rlDisableVertexArray();
    rlDisableShader();
}

void SprayUnload(void) {
    UnloadShader(shader.shader);
    rlUnloadVertexArray(vao);
}
