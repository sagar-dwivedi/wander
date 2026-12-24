#include "shading.h"
#include "noise.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stddef.h>

#define NOISE_SIZE 256
#define SHADOW_SIZE 2048 // pixels per side
#define EYE_WRAP 4096.0f // every texture repeats a whole number of times in this distance

static Daylight current;
static Weather sky = {.wind = 1};

// --- Time of day ------------------------------------------------------------

Daylight DaylightAt(float hour) {
    // Sky and light colours for some heights of the sun, blended in between
    static const struct { float height; Vector3 sunColor, zenith, horizon, glow, skyAmbient, groundAmbient; } keys[] = {
        {-0.20f, {0, 0, 0}, {0.006f, 0.011f, 0.032f}, {0.022f, 0.036f, 0.075f}, {0, 0, 0}, {0.16f, 0.23f, 0.42f}, {0.08f, 0.09f, 0.12f}},
        {0.00f, {2.2f, 0.75f, 0.25f}, {0.045f, 0.070f, 0.20f}, {0.50f, 0.24f, 0.16f}, {0.90f, 0.32f, 0.08f}, {0.18f, 0.20f, 0.32f}, {0.09f, 0.07f, 0.065f}},
        {0.18f, {3.0f, 1.9f, 0.95f}, {0.09f, 0.19f, 0.45f}, {0.75f, 0.52f, 0.36f}, {0.75f, 0.42f, 0.14f}, {0.28f, 0.33f, 0.48f}, {0.14f, 0.11f, 0.07f}},
        {0.50f, {3.0f, 2.6f, 2.05f}, {0.10f, 0.26f, 0.58f}, {0.55f, 0.68f, 0.82f}, {0.50f, 0.36f, 0.20f}, {0.34f, 0.45f, 0.62f}, {0.16f, 0.14f, 0.09f}},
    };
    const int last = sizeof keys / sizeof *keys - 1;

    float angle = (hour - 6) / 24 * 2 * PI;
    // The path is tilted, so the sun is never straight overhead
    Vector3 sun = {cosf(angle), sinf(angle) * 0.866f, sinf(angle) * 0.5f};
    int i = 0;
    while (i < last - 1 && sun.y > keys[i + 1].height) i++;
    float t = SmoothStep(keys[i].height, keys[i + 1].height, sun.y);
#define BLEND(field) Vector3Lerp(keys[i].field, keys[i + 1].field, t)
    Daylight d = {
        .zenith = BLEND(zenith),
        .horizon = BLEND(horizon),
        .glow = BLEND(glow),
        .skyAmbient = BLEND(skyAmbient),
        .groundAmbient = BLEND(groundAmbient),
        .sun = sun,
        .night = {SmoothStep(0.05f, -0.2f, sun.y), 0, 0},
    };
    // Shadows come from whichever is up. Both fade to nothing at the horizon, so the swap can't be seen.
    bool day = sun.y > 0;
    d.light = day ? sun : Vector3Negate(sun);
    d.lightColor = Vector3Scale(day ? BLEND(sunColor) : (Vector3){0.50f, 0.65f, 1.0f}, SmoothStep(0, 0.08f, d.light.y));
#undef BLEND
    d.light.y = fmaxf(d.light.y, 0.12f); // or shadows would stretch without end
    d.light = Vector3Normalize(d.light);
    return d;
}

static float Luminance(Vector3 c) { return 0.2f * c.x + 0.6f * c.y + 0.2f * c.z; }

static Vector3 Grey(float level) { return (Vector3){level * 0.95f, level, level * 1.07f}; } // faintly blue

Daylight Weathered(Daylight d, Weather weather) {
    float cloud = weather.cloud, fog = weather.fog;
    float sun = Luminance(d.lightColor);
    // Thin cloud lets most sunlight through; a covered sky spreads it over the whole sky instead
    d.lightColor = Vector3Scale(d.lightColor, (1 - 0.9f * cloud * cloud) * (1 - 0.8f * fog));
    d.skyAmbient = Vector3Lerp(d.skyAmbient, Grey(Luminance(d.skyAmbient) + 0.12f * sun), cloud);
    d.groundAmbient = Vector3Lerp(d.groundAmbient, Grey(Luminance(d.groundAmbient) + 0.05f * sun), cloud);
    float grey = (Luminance(d.zenith) + Luminance(d.horizon)) / 2;
    d.zenith = Vector3Lerp(d.zenith, Grey(grey * 0.85f), cloud);
    d.horizon = Vector3Lerp(d.horizon, Grey(grey * 1.1f), cloud);
    d.zenith = Vector3Lerp(d.zenith, d.horizon, fog);
    d.glow = Vector3Scale(d.glow, (1 - cloud) * (1 - fog));
    d.night.x *= (1 - cloud) * (1 - fog); // no stars through it
    d.weather = (Vector3){cloud, fog, weather.wet};
    d.night.y = RainFalling(weather);
    return d;
}

void ShadingSetWeather(Weather weather) { sky = weather; }

void ShadingSetHour(float hour) { current = Weathered(DaylightAt(hour), sky); }

static Texture2D noiseTexture;
static unsigned int shadowBuffer, shadowTexture, skyVao;
static unsigned int mirrorBuffer, mirrorTexture;
static int mirrorWidth, mirrorHeight;
static bool mirroring;
static Matrix mirrorSky;
static WorldShader skyShader;
static Matrix sunMvp;
static Vector2 wrappedEye;
static float frameTime;
static double cloudDrift[2]; // how far the wind has carried the clouds, in repeats of the pattern
static Vector3 cloudsAt;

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
    "    float sun = dot(dir, daylight[7]);\n"
    "    float cover = daylight[9].x, fog = daylight[9].y, open = (1.0 - cover * cover) * (1.0 - fog);\n" // how much shows of what's behind
    "    float above = smoothstep(-0.02, 0.02, dir.y), night = daylight[8].x;\n"
    "    c += mix(vec3(30.0, 9.0, 2.0), vec3(40.0, 34.0, 25.0), smoothstep(0.0, 0.3, daylight[7].y)) * smoothstep(0.99980, 0.99990, sun) * above * open;\n"
    "    vec3 spot = dir * 220.0, cell = floor(spot);\n" // a star in a few of many small boxes of sky
    "    float pick = fract(sin(dot(cell, vec3(12.99, 78.23, 37.72))) * 43758.55);\n"
    "    float star = step(0.994, pick) * smoothstep(0.45, 0.1, length(spot - cell - 0.5));\n"
    "    c += vec3(0.9, 0.95, 1.1) * star * fract(pick * 977.0) * night * smoothstep(0.0, 0.2, dir.y);\n"
    "    float moon = smoothstep(0.99975, 0.99982, -sun);\n"
    "    c += vec3(1.5, 1.6, 1.8) * moon * above * night * open * (0.7 + 0.6 * texture(noise, dir.xz * 9.0).g);\n"
    "    float rise = max(" TO_STRING(CLOUD_HEIGHT) ".0 - cloudAt.z, 60.0) / " TO_STRING(CLOUD_SPAN) ".0;\n" // the flat layer they're on
    "    float d = cloudNoise(cloudAt.xy + dir.xz / (max(dir.y, 0.0) + 0.1) * rise);\n"
    "    float cloud = cloudThickness(d) * smoothstep(0.02, 0.22, dir.y);\n"
    "    vec3 bright = daylight[5] * 1.2 + SUNLIGHT * 0.36 + daylight[4] * 0.3;\n"
    "    vec3 lit = mix(bright, daylight[5] * 1.3, smoothstep(0.55, 0.95, d));\n" // thick parts are greyer
    "    lit += daylight[4] * 2.0 * pow(max(sun, 0.0), 24.0);\n"
    "    lit = mix(lit, daylight[2] * (1.45 - 0.7 * d), cover * cover);\n" // overcast: shades of grey
    "    color = finish(mix(c, lit, cloud * mix(0.92, 1.0, cover) * (1.0 - fog)));\n"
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
        .wind = GetShaderLocation(shader, "wind"),
        .noise = GetShaderLocation(shader, "noise"),
        .shadowMap = GetShaderLocation(shader, "shadowMap"),
        .mirror = GetShaderLocation(shader, "mirror"),
        .daylight = GetShaderLocation(shader, "daylight"),
        .cloudAt = GetShaderLocation(shader, "cloudAt"),
    };
}

// Fills out with several sizes of noise, stretched to 0..1, that repeats without a seam
static void FillNoise(float *out, int cells, float offset) {
    float low = INFINITY, high = -INFINITY;
    for (int i = 0; i < NOISE_SIZE * NOISE_SIZE; i++) {
        int column = i % NOISE_SIZE, row = i / NOISE_SIZE;
        float x = (float)column / NOISE_SIZE, z = (float)row / NOISE_SIZE;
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
    if (current.sun.y == 0) ShadingSetHour(12); // unless the game has set a time already
    noiseTexture = LoadNoise();
    skyShader = WorldShaderLoad("sky", skyVertexShader, skyFragmentShader);
    skyVao = rlLoadVertexArray();

    shadowBuffer = rlLoadFramebuffer();
    shadowTexture = rlLoadTextureDepth(SHADOW_SIZE, SHADOW_SIZE, false);
    rlFramebufferAttach(shadowBuffer, shadowTexture, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(shadowBuffer)) TraceLog(LOG_FATAL, "SHADING: could not create the shadow map");
    rlDisableFramebuffer();
}

static void UnloadMirror(void) {
    if (!mirrorBuffer) return;
    rlUnloadFramebuffer(mirrorBuffer); // also frees its depth
    rlUnloadTexture(mirrorTexture);
    mirrorBuffer = mirrorTexture = 0;
}

void ShadingUnload(void) {
    UnloadTexture(noiseTexture);
    UnloadShader(skyShader.shader);
    rlUnloadVertexArray(skyVao);
    rlUnloadFramebuffer(shadowBuffer); // also frees its depth texture
    UnloadMirror();
}

Vector3 CloudsAt(Vector3 eye, const double drift[2]) {
    double x = (double)eye.x / CLOUD_SPAN - drift[0], z = (double)eye.z / CLOUD_SPAN - drift[1];
    return (Vector3){(float)(x - floor(x)), (float)(z - floor(z)), eye.y};
}

void ShadingFrame(Vector3 eye) {
    frameTime = (float)GetTime();
    // Added up frame by frame, so a change of wind doesn't make the clouds jump
    double carried = sky.wind * fminf(GetFrameTime(), 0.1f);
    cloudDrift[0] = fmod(cloudDrift[0] + 0.0028 * carried, 1.0);
    cloudDrift[1] = fmod(cloudDrift[1] + 0.0019 * carried, 1.0);
    cloudsAt = CloudsAt(eye, cloudDrift);
    wrappedEye = (Vector2){fmodf(eye.x, EYE_WRAP), fmodf(eye.z, EYE_WRAP)};

    // Look from the sun towards the camera. Moving only by whole shadow pixels stops shadow edges crawling.
    Matrix look = MatrixLookAt(Vector3Scale(current.light, SHADOW_DEPTH), Vector3Zero(), (Vector3){0, 1, 0});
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
    rlSetUniform(s->wind, &sky.wind, RL_SHADER_UNIFORM_FLOAT, 1);
    if (s->daylight < 0) return; // only casting shadows
    rlSetUniformMatrix(s->sunMvp, sunMvp);
    rlSetUniform(s->daylight, &current, RL_SHADER_UNIFORM_VEC3, sizeof current / sizeof(Vector3));
    rlSetUniform(s->eye, &wrappedEye, RL_SHADER_UNIFORM_VEC2, 1);
    rlSetUniform(s->cloudAt, &cloudsAt, RL_SHADER_UNIFORM_VEC3, 1);
    BindTexture(1, noiseTexture.id, s->noise);
    BindTexture(2, shadowTexture, s->shadowMap);
    BindTexture(3, mirroring || !mirrorTexture ? noiseTexture.id : mirrorTexture, s->mirror); // never the one being drawn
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

Matrix MirrorMatrix(float eyeHeight) {
    Matrix m = MatrixIdentity();
    m.m5 = -1;
    m.m13 = -2 * eyeHeight;
    return m;
}

Matrix MirrorBegin(Matrix mvp, float eyeHeight) {
    int width = (GetRenderWidth() + 1) / 2, height = (GetRenderHeight() + 1) / 2; // ripples hide the lost detail
    if (width != mirrorWidth || height != mirrorHeight || !mirrorBuffer) {
        UnloadMirror();
        mirrorWidth = width, mirrorHeight = height;
        mirrorBuffer = rlLoadFramebuffer();
        mirrorTexture = rlLoadTexture(NULL, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
        rlTextureParameters(mirrorTexture, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
        rlTextureParameters(mirrorTexture, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
        rlTextureParameters(mirrorTexture, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
        rlTextureParameters(mirrorTexture, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
        rlFramebufferAttach(mirrorBuffer, mirrorTexture, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
        rlFramebufferAttach(mirrorBuffer, rlLoadTextureDepth(width, height, true), RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_RENDERBUFFER, 0);
        if (!rlFramebufferComplete(mirrorBuffer)) TraceLog(LOG_FATAL, "SHADING: could not create the reflections");
    }
    mirroring = true;
    rlEnableFramebuffer(mirrorBuffer);
    rlViewport(0, 0, width, height);
    rlClearScreenBuffers();
    rlSetCullFace(RL_CULL_FACE_FRONT); // a mirror turns triangles inside out
    mirrorSky = MatrixMultiply(MirrorMatrix(0), mvp); // the sky is too far for the eye's height to matter
    return MatrixMultiply(MirrorMatrix(eyeHeight), mvp);
}

void MirrorEnd(void) {
    rlSetCullFace(RL_CULL_FACE_BACK);
    SkyDraw(mirrorSky);
    mirroring = false;
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
}
