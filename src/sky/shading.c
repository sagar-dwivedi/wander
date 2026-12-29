#include "sky/shading.h"
#include "raymath.h"
#include "rlgl.h"
#include "world/noise.h"
#include <math.h>
#include <stddef.h>

#define SHADOW_SIZE 2048 // pixels per side

static Daylight current;
static Weather sky = {.wind = 1};

// --- Time of day ------------------------------------------------------------

// The sun and moon share a path, tilted so that they are never straight overhead
static Vector3 OnPath(float angle) { return (Vector3){cosf(angle), sinf(angle) * 0.866f, sinf(angle) * 0.5f}; }

Daylight DaylightAt(double hours) {
    // Sky and light colours for some heights of the sun, blended in between
    static const struct { float height; Vector3 sunColor, zenith, horizon, glow, skyAmbient, groundAmbient; } keys[] = {
        {-0.20f, {0, 0, 0}, {0.006f, 0.011f, 0.032f}, {0.022f, 0.036f, 0.075f}, {0, 0, 0}, {0.16f, 0.23f, 0.42f}, {0.08f, 0.09f, 0.12f}},
        {0.00f, {2.2f, 0.75f, 0.25f}, {0.045f, 0.070f, 0.20f}, {0.50f, 0.24f, 0.16f}, {0.90f, 0.32f, 0.08f}, {0.18f, 0.20f, 0.32f}, {0.09f, 0.07f, 0.065f}},
        {0.18f, {3.0f, 1.9f, 0.95f}, {0.09f, 0.19f, 0.45f}, {0.75f, 0.52f, 0.36f}, {0.75f, 0.42f, 0.14f}, {0.28f, 0.33f, 0.48f}, {0.14f, 0.11f, 0.07f}},
        {0.50f, {3.0f, 2.6f, 2.05f}, {0.10f, 0.26f, 0.58f}, {0.55f, 0.68f, 0.82f}, {0.50f, 0.36f, 0.20f}, {0.34f, 0.45f, 0.62f}, {0.16f, 0.14f, 0.09f}},
    };
    const int last = sizeof keys / sizeof *keys - 1;

    float angle = (float)fmod(hours - 6, 24) / 24 * 2 * PI;
    // Each day the moon falls further behind the sun, and opposite it is full
    float behind = PI + (float)fmod(hours - 24, 24 * MOON_DAYS) / (24 * MOON_DAYS) * 2 * PI;
    Vector3 sun = OnPath(angle), moon = OnPath(angle - behind);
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
        .night = {SmoothStep(0.05f, -0.2f, sun.y), 0, (1 - cosf(behind)) / 2},
        .moon = moon,
    };
    // Shadows come from the sun, then the moon. The sun has faded to nothing as it sets, and only then
    // does moonlight begin to show, so the swap can't be seen.
    bool day = sun.y > 0;
    d.light = day ? sun : moon;
    d.lightColor = Vector3Scale(day ? BLEND(sunColor) : (Vector3){0.50f, 0.65f, 1.0f}, SmoothStep(0, 0.08f, d.light.y));
    if (!day) d.lightColor = Vector3Scale(d.lightColor, SmoothStep(0, -0.08f, sun.y) * d.night.z);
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

void ShadingSetHour(double hours) { current = Weathered(DaylightAt(hours), sky); }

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
    // The view's sides are at right angles, so there's no need for the inverse, which is too rough: the stars would jitter
    "    mat4 rows = transpose(mvp);\n"
    "    vec3 right = rows[0].xyz, up = rows[1].xyz;\n"
    "    ray = right * p.x / dot(right, right) + up * p.y / dot(up, up) + rows[3].xyz;\n"
    "    gl_Position = vec4(p, 1.0, 1.0);\n"
    "}\n";

#define MOON_SIZE "0.024" // radius, in radians: larger than life, as the sun is
static const char *skyFragmentShader =
    "#version 330\n"
    "in vec3 ray;\n"
    "out vec4 color;\n"
    SHADE_GLSL
    "void main() {\n"
    "    vec3 dir = normalize(ray);\n"
    "    if (EYE_UNDER > 0.0) { color = finish(sea(dir)); return; }\n"
    "    vec3 c = skyColor(dir);\n"
    "    float sun = dot(dir, daylight[7]);\n"
    "    float cover = daylight[9].x, fog = daylight[9].y, open = (1.0 - cover * cover) * (1.0 - fog);\n" // how much shows of what's behind
    "    float above = smoothstep(-0.02, 0.02, dir.y), night = daylight[8].x, full = daylight[8].z;\n"
    "    float low = smoothstep(0.25, 0.0, dir.y);\n" // air near the ground reddens what is seen through it
    // How far from the middle of the sun and moon, in radii. By subtracting, as a dot product is too rough this close to 1
    "    vec3 fromSun = dir - daylight[7], fromMoon = dir - daylight[10];\n"
    "    fromSun.y *= 1.0 + 0.1 * smoothstep(0.12, 0.0, dir.y);\n" // and squashes a setting sun
    "    float s = length(fromSun) / 0.0175, m = length(fromMoon) / " MOON_SIZE ";\n"
    // High up it is too bright to have an edge: the glare is as white as the disc there, and thins out in faint rays.
    // Low down the air dims it to a ball, brightest in the middle
    "    const vec3 axis = vec3(0.0, -0.5, 0.866);\n" // that the sky turns around
    "    float turn = atan(dot(fromSun, axis), dot(fromSun, cross(axis, daylight[7]))), beyond = max(s - 1.0, 0.0);\n"
    "    float rays = 1.0 + 0.35 * sin(turn * 6.0) * sin(turn * 11.0 + 1.0) * smoothstep(0.5, 4.0, beyond);\n"
    "    float spill = mix(9.0, 0.0, low) * exp(-1.6 * beyond) + mix(1.1, 0.3, low) * exp(-0.45 * beyond) * rays + mix(0.35, 0.10, low) * exp(-0.13 * beyond);\n"
    "    c += mix(vec3(1.0, 0.90, 0.72), vec3(1.0, 0.36, 0.07), low) * spill * above * open;\n"
    "    c = mix(c, vec3(3.4, 0.62, 0.07), low * 0.85 * exp(-0.8 * beyond) * above * open);\n" // mixed, as orange added to a bright sky turns white
    "    float middle = sqrt(max(1.0 - s * s, 0.0));\n" // how far the ball bulges towards us
    "    vec3 disc = vec3(40.0, 34.0, 25.0) * pow(mix(vec3(0.20, 0.06, 0.008), vec3(0.60, 0.35, 0.12), middle), vec3(low));\n"
    "    c = mix(c, disc, smoothstep(1.1, 0.7, s) * smoothstep(-0.015, 0.0, dir.y) * open);\n"
    "    vec3 spot = dir * 220.0, cell = floor(spot);\n" // a star in a few of many small boxes of sky
    "    float pick = fract(sin(dot(cell, vec3(12.99, 78.23, 37.72))) * 43758.55);\n"
    "    float star = step(0.994, pick) * smoothstep(0.45, 0.1, length(spot - cell - 0.5)) * smoothstep(1.0, 1.2 + 4.8 * full, m);\n" // lost in the moon's glare
    "    c += vec3(0.9, 0.95, 1.1) * star * fract(pick * 977.0) * night * smoothstep(0.0, 0.2, dir.y);\n"
    // The moon's face, across the sky's axis and along the moon's path, so its markings travel and turn with it
    "    vec2 face = vec2(dot(fromMoon, axis), dot(fromMoon, cross(daylight[10], axis))) / " MOON_SIZE ";\n"
    "    vec3 ball = vec3(face, sqrt(max(1.0 - dot(face, face), 0.0)));\n" // which way its surface faces, z towards us
    "    face *= 1.0 + 0.3 * dot(face, face);\n" // markings crowd together at the edge
    "    vec4 rough = texture(noise, face * 0.45);\n"
    "    float seas = smoothstep(0.36, 0.68, texture(noise, face * 0.2 + 0.62).r + 0.25 * (rough.g - 0.5));\n"
    "    ball.xy += (rough.ba - 0.5) * 0.7 * (1.0 - 0.7 * seas);\n" // highlands are hilly, seas are smooth
    "    for (float size = 2.2; size < 6.0; size *= 2.1) {\n" // big craters, then small: at most one in each square
    "        vec2 square = floor(face * size), chance = fract(sin(vec2(dot(square, vec2(12.99, 78.23)), dot(square, vec2(39.35, 11.14))) + size) * 43758.55);\n"
    "        float wide = 0.16 + 0.16 * chance.x;\n"
    "        vec2 away = (fract(face * size) - 0.5 - (chance - 0.5) * (1.0 - 2.4 * wide)) / wide;\n"
    "        float r = length(away);\n"
    "        ball.xy += away * (smoothstep(1.4, 1.0, r) * smoothstep(0.6, 1.0, r) * 0.28 - smoothstep(1.0, 0.4, r) * 0.3) * step(0.35, chance.y) * (1.0 - 0.7 * seas) * ball.z;\n" // the rim, and the bowl inside it
    "    }\n"
    // Lit by the sun, wherever it is: that makes the phases. A full moon is lit a little from one side, or it would look flat
    "    vec3 sunward = vec3(0.0, dot(daylight[7], cross(daylight[10], axis)), -dot(daylight[7], daylight[10]));\n"
    "    float facing = dot(normalize(ball), normalize(sunward + vec3(0.62, 0.30, 0.0) * max(sunward.z, 0.0)));\n"
    "    float sunny = mix(smoothstep(-0.05, 0.40, facing), mix(0.3, 1.0, smoothstep(-0.15, 0.95, facing)), smoothstep(0.80, 1.0, full));\n"
    "    float crater = length(face - vec2(0.25, -0.75));\n" // one young, bright one
    "    float surface = (0.52 - 0.36 * seas + 0.22 * (rough.r - 0.5) + 0.25 * exp(-crater * 6.0)) * (sunny + 0.02);\n" // the rest is faintly lit by the earth
    "    vec3 moon = vec3(1.5, 1.6, 1.8) * surface * smoothstep(1.0, 0.95, m);\n"
    "    moon *= max(night, 0.35);\n" // pale by day
    "    moon += night * full * (vec3(0.07, 0.09, 0.14) * exp(-0.7 * max(m - 1.0, 0.0)) + vec3(0.012, 0.016, 0.028) * exp(-0.10 * m));\n"
    "    c += moon * mix(vec3(1.0), vec3(1.3, 0.72, 0.36), low) * above * open;\n"
    "    float rise = max(" TO_STRING(CLOUD_HEIGHT) ".0 - cloudAt.z, 60.0) / " TO_STRING(CLOUD_SPAN) ".0;\n" // the flat layer they're on
    "    float d = cloudNoise(cloudAt.xy + dir.xz / (max(dir.y, 0.0) + 0.1) * rise);\n"
    "    float cloud = cloudThickness(d) * smoothstep(0.02, 0.22, dir.y);\n"
    "    vec3 bright = daylight[5] * 1.2 + SUNLIGHT * 0.36 + daylight[4] * 0.3;\n"
    "    vec3 lit = mix(bright, daylight[5] * 1.3, smoothstep(0.55, 0.95, d));\n" // thick parts are greyer
    "    lit += daylight[4] * 2.0 * pow(max(sun, 0.0), 24.0);\n"
    "    lit += mix(vec3(1.0, 0.92, 0.78), vec3(1.0, 0.36, 0.07), low) * (4.0 * exp(-0.6 * beyond) + mix(0.8, 0.0, low) * exp(-0.12 * beyond)) * above * open;\n" // cloud over the sun glows, and hides its edge
    "    lit += vec3(0.10, 0.13, 0.20) * exp(-0.12 * m) * night * full;\n" // moonlight through the cloud in front of it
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

static Texture2D LoadNoise(void) {
    static Color pixels[PATTERN_SIZE * PATTERN_SIZE];
    for (int z = 0; z < PATTERN_SIZE; z++) {
        for (int x = 0; x < PATTERN_SIZE; x++) {
            const float pixel = 1.0f / PATTERN_SIZE;
            float u = (x + 0.5f) * pixel, v = (z + 0.5f) * pixel; // the middle of each pixel
            Vector2 here = NoisePattern(u, v);
            float slopeX = Clamp((here.x - NoisePattern(u + pixel, v).x) * 6 + 0.5f, 0, 1), slopeZ = Clamp((here.x - NoisePattern(u, v + pixel).x) * 6 + 0.5f, 0, 1);
            pixels[z * PATTERN_SIZE + x] = (Color){(unsigned char)(here.x * 255 + 0.5f), (unsigned char)(here.y * 255 + 0.5f),
                                (unsigned char)(slopeX * 255 + 0.5f), (unsigned char)(slopeZ * 255 + 0.5f)};
        }
    }
    Texture2D texture = LoadTextureFromImage((Image){pixels, PATTERN_SIZE, PATTERN_SIZE, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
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

// Looks from the sun towards the camera. Moving only by whole shadow pixels stops shadow edges crawling.
// They are counted from a point close by: the sun always turns, and would sweep pixels counted from
// the start of the world along the ground, faster the further away it is.
static Matrix SunMatrix(Vector3 light, Vector3 eye) {
    Matrix look = MatrixLookAt(Vector3Scale(light, SHADOW_DEPTH), Vector3Zero(), (Vector3){0, 1, 0});
    double x = fmod(eye.x, 64), y = eye.y, z = fmod(eye.z, 64), pixel = 2.0 * SHADOW_RANGE / SHADOW_SIZE;
    look.m12 += (float)fmod(look.m0 * x + look.m4 * y + look.m8 * z, pixel);
    look.m13 += (float)fmod(look.m1 * x + look.m5 * y + look.m9 * z, pixel);
    return MatrixMultiply(look, MatrixOrtho(-SHADOW_RANGE, SHADOW_RANGE, -SHADOW_RANGE, SHADOW_RANGE, 1, 2 * SHADOW_DEPTH));
}

void ShadingFrame(Vector3 eye) {
    frameTime = (float)GetTime();
    current.sea.x = fmaxf(-eye.y, 0);
    // Added up frame by frame, so a change of wind doesn't make the clouds jump
    double carried = sky.wind * fminf(GetFrameTime(), 0.1f);
    cloudDrift[0] = fmod(cloudDrift[0] + 0.0028 * carried, 1.0);
    cloudDrift[1] = fmod(cloudDrift[1] + 0.0019 * carried, 1.0);
    cloudsAt = CloudsAt(eye, cloudDrift);
    wrappedEye = (Vector2){fmodf(eye.x, EYE_WRAP), fmodf(eye.z, EYE_WRAP)};

    sunMvp = SunMatrix(current.light, eye);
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
