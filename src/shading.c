#include "shading.h"
#include "noise.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>

#define NOISE_SIZE 256
#define SHADOW_SIZE 2048 // pixels per side
#define SHADOW_DEPTH 300 // how far towards the sun something can be and still cast a shadow
#define EYE_WRAP 4096.0f // every texture repeats a whole number of times in this distance

static const Vector3 SUN = {SUN_DIRECTION};

static Texture2D noiseTexture;
static unsigned int shadowBuffer, shadowTexture, skyVao;
static WorldShader skyShader;
static Matrix sunMvp;
static Vector2 wrappedEye;
static float frameTime;

static const char *skyVertexShader =
    "#version 330\n"
    "uniform mat4 mvp;\n"
    "out vec3 ray;\n"
    "void main() {\n" // one triangle that covers the screen, at the furthest depth
    "    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);\n"
    "    vec4 far = inverse(mvp) * vec4(p, 1.0, 1.0);\n"
    "    ray = far.xyz / far.w;\n"
    "    gl_Position = vec4(p, 1.0, 1.0);\n"
    "}\n";

static const char *skyFragmentShader =
    "#version 330\n"
    "in vec3 ray;\n"
    "out vec4 color;\n"
    SHADE_GLSL
    "void main() {\n"
    "    vec3 dir = normalize(ray);\n"
    "    vec3 c = skyColor(dir);\n"
    "    float sun = dot(dir, SUN);\n"
    "    c += vec3(40.0, 34.0, 25.0) * smoothstep(0.99980, 0.99990, sun);\n"
    "    vec2 p = dir.xz / (max(dir.y, 0.0) + 0.1) * 0.12 + time * 0.0008;\n" // clouds on a flat layer above
    "    float d = texture(noise, p).r * 0.6 + texture(noise, p * 3.0 + 0.3).r * 0.27 + texture(noise, p * 9.0).g * 0.13;\n"
    "    float cloud = smoothstep(0.50, 0.72, d) * smoothstep(0.02, 0.22, dir.y);\n"
    "    vec3 lit = mix(vec3(1.5, 1.42, 1.3), vec3(0.62, 0.68, 0.78), smoothstep(0.55, 0.95, d));\n" // thick parts are greyer
    "    lit += vec3(1.2, 0.9, 0.6) * pow(max(sun, 0.0), 24.0);\n"
    "    color = finish(mix(c, lit, cloud * 0.92));\n"
    "}\n";

WorldShader WorldShaderLoad(const char *name, const char *vertex, const char *fragment) {
    Shader shader = LoadShaderFromMemory(vertex, fragment);
    // If either half has an error, raylib swaps in its own, which has these names
    if (GetShaderLocationAttrib(shader, "vertexPosition") >= 0 || GetShaderLocation(shader, "colDiffuse") >= 0)
        TraceLog(LOG_FATAL, "SHADING: the %s shader did not compile, see the warnings above", name); // exits
    return (WorldShader){
        .shader = shader,
        .mvp = GetShaderLocation(shader, "mvp"),
        .sunMvp = GetShaderLocation(shader, "sunMvp"),
        .eye = GetShaderLocation(shader, "eye"),
        .time = GetShaderLocation(shader, "time"),
        .noise = GetShaderLocation(shader, "noise"),
        .shadowMap = GetShaderLocation(shader, "shadowMap"),
    };
}

// Fills out with several sizes of noise, stretched to 0..1, that repeats without a seam
static void FillNoise(float *out, int cells, float offset) {
    float low = INFINITY, high = -INFINITY;
    for (int i = 0; i < NOISE_SIZE * NOISE_SIZE; i++) {
        float x = (float)(i % NOISE_SIZE) / NOISE_SIZE, z = (float)(i / NOISE_SIZE) / NOISE_SIZE;
        out[i] = 0;
        float amplitude = 1;
        for (int c = cells; c <= NOISE_SIZE / 4; c *= 2, amplitude *= 0.6f)
            out[i] += amplitude * NoiseRepeating(x * c + offset, z * c, c);
        low = fminf(low, out[i]);
        high = fmaxf(high, out[i]);
    }
    for (int i = 0; i < NOISE_SIZE * NOISE_SIZE; i++) out[i] = (out[i] - low) / (high - low);
}

static Texture2D LoadNoise(void) {
    static float r[NOISE_SIZE * NOISE_SIZE], g[NOISE_SIZE * NOISE_SIZE];
    static Color pixels[NOISE_SIZE * NOISE_SIZE];
    FillNoise(r, 4, 0);
    FillNoise(g, 8, 0.5f);
    for (int z = 0; z < NOISE_SIZE; z++) {
        for (int x = 0; x < NOISE_SIZE; x++) {
            int i = z * NOISE_SIZE + x, right = z * NOISE_SIZE + (x + 1) % NOISE_SIZE, down = (z + 1) % NOISE_SIZE * NOISE_SIZE + x;
            float slopeX = Clamp((r[i] - r[right]) * 6 + 0.5f, 0, 1), slopeZ = Clamp((r[i] - r[down]) * 6 + 0.5f, 0, 1);
            pixels[i] = (Color){(unsigned char)(r[i] * 255 + 0.5f), (unsigned char)(g[i] * 255 + 0.5f),
                                (unsigned char)(slopeX * 255 + 0.5f), (unsigned char)(slopeZ * 255 + 0.5f)};
        }
    }
    Texture2D texture = LoadTextureFromImage((Image){pixels, NOISE_SIZE, NOISE_SIZE, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
    GenTextureMipmaps(&texture); // averages out far away instead of shimmering
    SetTextureFilter(texture, TEXTURE_FILTER_TRILINEAR);
    SetTextureFilter(texture, TEXTURE_FILTER_ANISOTROPIC_8X);
    SetTextureWrap(texture, TEXTURE_WRAP_REPEAT);
    return texture;
}

void ShadingLoad(void) {
    noiseTexture = LoadNoise();
    skyShader = WorldShaderLoad("sky", skyVertexShader, skyFragmentShader);
    skyVao = rlLoadVertexArray();

    shadowBuffer = rlLoadFramebuffer();
    shadowTexture = rlLoadTextureDepth(SHADOW_SIZE, SHADOW_SIZE, false);
    rlFramebufferAttach(shadowBuffer, shadowTexture, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(shadowBuffer)) TraceLog(LOG_FATAL, "SHADING: could not create the shadow map");
    rlDisableFramebuffer();
}

void ShadingUnload(void) {
    UnloadTexture(noiseTexture);
    UnloadShader(skyShader.shader);
    rlUnloadVertexArray(skyVao);
    rlUnloadFramebuffer(shadowBuffer); // also frees its depth texture
}

void ShadingFrame(Vector3 eye) {
    frameTime = (float)GetTime();
    wrappedEye = (Vector2){fmodf(eye.x, EYE_WRAP), fmodf(eye.z, EYE_WRAP)};

    // Look from the sun towards the camera. Moving only by whole shadow pixels stops shadow edges crawling.
    Matrix look = MatrixLookAt(Vector3Scale(SUN, SHADOW_DEPTH), Vector3Zero(), (Vector3){0, 1, 0});
    double pixel = 2.0 * SHADOW_RANGE / SHADOW_SIZE;
    look.m12 += (float)fmod((double)look.m0 * eye.x + (double)look.m4 * eye.y + (double)look.m8 * eye.z, pixel);
    look.m13 += (float)fmod((double)look.m1 * eye.x + (double)look.m5 * eye.y + (double)look.m9 * eye.z, pixel);
    sunMvp = MatrixMultiply(look, MatrixOrtho(-SHADOW_RANGE, SHADOW_RANGE, -SHADOW_RANGE, SHADOW_RANGE, 1, 2 * SHADOW_DEPTH));
}

static void BindTexture(int slot, unsigned int id, int location) {
    rlActiveTextureSlot(slot);
    rlEnableTexture(id);
    rlSetUniform(location, &slot, RL_SHADER_UNIFORM_INT, 1);
}

void WorldShaderUse(const WorldShader *s, Matrix mvp) { // names a shader doesn't use are ignored
    rlEnableShader(s->shader.id);
    rlSetUniformMatrix(s->mvp, mvp);
    rlSetUniform(s->time, &frameTime, RL_SHADER_UNIFORM_FLOAT, 1); // tree shadows sway too
    if (s->noise < 0) return; // only casting shadows
    rlSetUniformMatrix(s->sunMvp, sunMvp);
    rlSetUniform(s->eye, &wrappedEye, RL_SHADER_UNIFORM_VEC2, 1);
    BindTexture(1, noiseTexture.id, s->noise);
    BindTexture(2, shadowTexture, s->shadowMap);
    rlActiveTextureSlot(0); // where raylib expects it
}

Matrix ShadowBegin(void) {
    rlEnableFramebuffer(shadowBuffer);
    rlViewport(0, 0, SHADOW_SIZE, SHADOW_SIZE);
    rlClearScreenBuffers();
    return sunMvp;
}

void ShadowEnd(void) {
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
}

void SkyDraw(Matrix mvp) {
    WorldShaderUse(&skyShader, mvp);
    rlEnableVertexArray(skyVao);
    rlDrawVertexArray(0, 3);
}
