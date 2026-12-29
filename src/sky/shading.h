#ifndef SHADING_H
#define SHADING_H

#include "raylib.h"
#include "sky/weather.h"
#include "world/land.h"
#include "world/terrain.h"

// Light, shadow, sky and haze, shared by everything in the world.
// Shaders work in positions relative to the camera, and in linear light until finish().

#define STRING(...) #__VA_ARGS__
#define TO_STRING(...) STRING(__VA_ARGS__)

// Shaders get the eye's position wrapped at this distance, which every texture repeats a whole
// number of times in. Anything else that depends on the place must repeat in it too.
#define EYE_WRAP 4096
#define SHADOW_RANGE 120 // units around the camera that have shadows
#define FOG_DISTANCE 180 // how far can be seen in thick fog
#define CLOUD_HEIGHT 250 // the layer the clouds float in
#define CLOUD_SPAN 2048  // the cloud pattern repeats after this distance
#define SHADOW_DEPTH 500 // how far towards the sun something can be and still cast one

// The light at one time of day. All Vector3, so shaders take it as one array of vec3.
typedef struct {
    Vector3 light;      // towards whatever casts the shadows: the sun, or the moon after it sets
    Vector3 lightColor;
    Vector3 zenith, horizon, glow;  // the sky: overhead, at the edge, around the sun
    Vector3 skyAmbient, groundAmbient;
    Vector3 sun;        // towards the sun, also when it has set
    Vector3 night;      // x: how clearly the stars show, 0 to 1; y: how hard it rains; z: how much of the moon is lit
    Vector3 weather;    // x: cloud cover, y: fog, z: wet ground
    Vector3 moon;       // towards the moon, also when it has set
    Vector3 sea;        // x: how far under water the eye is, 0 above it
} Daylight;

#define MOON_DAYS 8 // from one full moon to the next: short, so that players see it change
// hours since the midnight before the game began: the sun rises at 6 and sets at 18 each day, and the
// first night has a full moon
Daylight DaylightAt(double hours);
// Where the cloud pattern sits over the eye (xy, in repeats of the pattern), and the eye's height (z)
Vector3 CloudsAt(Vector3 eye, const double drift[2]);
Daylight Weathered(Daylight clear, Weather weather); // the same hour under that sky
void ShadingSetHour(double hours);    // used from the next ShadingFrame on
void ShadingSetWeather(Weather weather); // from the next ShadingSetHour on

// Each frame draws the world up to three times
typedef enum { PASS_PICTURE, PASS_SHADOW, PASS_MIRROR, PASSES } Pass;

typedef struct {
    Shader shader;
    int mvp, sunMvp, eye, time, wind, noise, shadowMap, mirror, daylight, cloudAt;
} WorldShader;

void ShadingLoad(void); // needs an open window
void ShadingUnload(void);
WorldShader WorldShaderLoad(const char *name, const char *vertex, const char *fragment); // exits on an error

void ShadingFrame(Vector3 eye);                         // call once, before drawing a frame
void WorldShaderUse(const WorldShader *s, Matrix mvp);
Matrix ShadowBegin(void);                               // what's drawn until ShadowEnd casts shadows
void ShadowEnd(void);
Matrix MirrorMatrix(float eyeHeight);                   // flips what's relative to the eye over the water, at height 0
Matrix MirrorBegin(Matrix mvp, float eyeHeight);        // what's drawn until MirrorEnd is reflected in water
void MirrorEnd(void);                                   // adds the sky first
void SkyDraw(Matrix mvp);                               // fills whatever is still empty

// Fragment shader for casting shadows: only depth matters
#define SHADOW_FRAGMENT "#version 330\nvoid main() {}\n"

// What the ground is made of, shared by the land and what grows on it.
// "mid" and "wide" are the noise image sampled at world / 32 and world / 256.
// LandKindAt works out the same thing for the game, so change both together.
#define GROUND_GLSL \
    "float raggedHeight(float land, vec4 mid, vec4 wide) {\n" /* uneven edges between kinds of ground */ \
    "    return land + (mid.r - 0.5) * 5.0 * smoothstep(1.0, 8.0, land)\n" \
    "                + (wide.g - 0.5) * 40.0 * smoothstep(20.0, 60.0, land);\n" \
    "}\n" \
    "float rockiness(float up, float h, vec4 mid) {\n" /* steep or high */ \
    "    float steep = 1.0 - smoothstep(0.70, 0.82, up + (mid.g - 0.5) * 0.25);\n" \
    "    return max(steep, smoothstep(" TO_STRING(TREE_LINE) ".0 - 6.0, " TO_STRING(TREE_LINE) ".0 + 10.0, h));\n" \
    "}\n" \
    "vec3 grassColor(vec4 mid, vec4 wide) {\n" \
    "    return mix(vec3(0.045, 0.090, 0.020), vec3(0.135, 0.150, 0.045), smoothstep(0.3, 0.75, wide.r * 0.6 + mid.g * 0.4));\n" \
    "}\n"

#define SHADE_GLSL \
    "uniform mat4 sunMvp;\n" \
    "uniform vec2 eye;\n"            /* world x and z of the camera, wrapped every 4096 units */ \
    "uniform float time;\n" \
    "uniform sampler2D noise;\n"     /* r, g: two patterns; b, a: slope of r */ \
    "uniform sampler2D shadowMap;\n" \
    "uniform vec3 daylight[12];\n"    /* a Daylight */ \
    "#define SUN daylight[0]\n" \
    "#define SUNLIGHT daylight[1]\n" \
    "uniform vec3 cloudAt;\n" \
    "\n" \
    "vec3 unfinish(vec3 c) {\n" /* back to linear light, for the picture that water reflects */ \
    "    c = pow(c, vec3(2.2)) * 0.98;\n" \
    "    vec3 a = 2.51 - 2.43 * c, b = 0.03 - 0.59 * c;\n" \
    "    return (sqrt(b * b + 0.56 * a * c) - b) / (2.0 * a) / 0.7;\n" \
    "}\n" \
    "float cloudNoise(vec2 p) {\n" /* shared by the clouds in the sky and their shadows */ \
    "    return texture(noise, p).r * 0.6 + texture(noise, p * 3.0 + 0.3).r * 0.27 + texture(noise, p * 9.0).g * 0.13;\n" \
    "}\n" \
    "float cloudThickness(float d) {\n" /* 0 is blue sky */ \
    "    float cover = daylight[9].x;\n" \
    "    return smoothstep(mix(0.50, 0.12, cover), mix(0.72, 0.45, cover), d);\n" \
    "}\n" \
    "float cloudShade(vec3 position) {\n" /* share of the sun let through by the cloud towards it */ \
    "    vec2 up = position.xz + SUN.xz / (SUN.y + 0.1) * (" TO_STRING(CLOUD_HEIGHT) ".0 - cloudAt.z - position.y);\n" \
    "    float cover = daylight[9].x;\n" /* a covered sky has already dimmed the sun */ \
    "    return 1.0 - 0.75 * cloudThickness(cloudNoise(cloudAt.xy + up / " TO_STRING(CLOUD_SPAN) ".0)) * (1.0 - cover * cover);\n" \
    "}\n" \
    "\n" \
    "vec3 faceNormal(vec3 position) {\n" /* of a flat face, outwards. A mirror turns faces inside out, so the sign turns too */ \
    "    return normalize(cross(dFdx(position), dFdy(position))) * (gl_FrontFacing ? 1.0 : -1.0);\n" \
    "}\n" \
    "vec3 skyColor(vec3 dir) {\n" \
    "    vec3 c = mix(daylight[2], daylight[3], exp(-3.5 * max(dir.y, 0.0)));\n" \
    "    return c + daylight[4] * pow(max(dot(dir, daylight[7]), 0.0), 12.0);\n" /* glow around the sun */ \
    "}\n" \
    "vec3 skyLight(vec3 normal) {\n" /* light from the sky above and bounced off the ground below */ \
    "    return mix(daylight[6], daylight[5], normal.y * 0.5 + 0.5);\n" \
    "}\n" \
    "float sunShare(vec3 position, vec3 normal) {\n" /* 0 in full shadow, 1 in full sun */ \
    "    vec4 s = sunMvp * vec4(position + normal * 0.15, 1.0);\n" \
    "    float edge = max(abs(s.x), abs(s.y));\n" \
    "    float open = cloudShade(position);\n" \
    "    if (edge >= 1.0) return open;\n" \
    "    vec3 q = s.xyz * 0.5 + 0.5;\n" \
    "    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));\n" \
    "    float lit = 0.0;\n" \
    "    for (int y = -1; y <= 1; y++)\n" \
    "        for (int x = -1; x <= 1; x++)\n" \
    "            lit += step(q.z - 0.09 / float(" TO_STRING(SHADOW_DEPTH) "), textureLod(shadowMap, q.xy + vec2(x, y) * texel, 0.0).r);\n" \
    "    return mix(lit / 9.0, 1.0, smoothstep(0.8, 1.0, edge)) * open;\n" \
    "}\n" \
    "vec3 fullLight(vec3 normal, float sun) {\n" \
    "    return SUNLIGHT * sun * max(dot(normal, SUN), 0.0) + skyLight(normal);\n" \
    "}\n" \
    "vec3 lightOn(vec3 normal, float sun) {\n" \
    "    return fullLight(normal, sun) * (1.0 - 0.35 * daylight[9].z);\n" /* wet things are darker */ \
    "}\n" \
    "#define EYE_UNDER daylight[11].x\n" \
    "vec3 sea(vec3 dir) {\n" /* what lies that way through endless water: light from above, scattered back */ \
    "    vec3 sunk = vec3(SUN.x * 0.75, sqrt(1.0 - 0.5625 * (1.0 - SUN.y * SUN.y)), SUN.z * 0.75);\n" /* its rays bend at the surface */ \
    "    vec3 light = skyLight(vec3(0.0, 1.0, 0.0)) + SUNLIGHT * SUN.y * (0.6 + 1.2 * pow(max(dot(dir, sunk), 0.0), 6.0));\n" \
    "    return vec3(0.032, 0.108, 0.118) * light * exp((0.9 * dir.y - 0.2) - EYE_UNDER * vec3(0.16, 0.05, 0.06));\n" \
    "}\n" \
    /* Distance fades to the colour of the sky behind, so the edge of the world can't be seen. */ \
    /* 0.5% of the land shows through at VIEW_DISTANCE. */ \
    "vec3 haze(vec3 c, vec3 position) {\n" \
    "    if (EYE_UNDER > 0.0) {\n" /* water takes red first */ \
    "        vec3 clear = exp(-length(position) * vec3(0.24, 0.105, 0.105));\n" \
    "        return c * clear + sea(normalize(position)) * (1.0 - clear);\n" \
    "    }\n" \
    "    float reach = float" TO_STRING(VIEW_DISTANCE) ";\n" \
    "    reach *= pow(" TO_STRING(FOG_DISTANCE) ".0 / reach, daylight[9].y) / (1.0 + 0.4 * daylight[9].x);\n" \
    "    float d = length(position) * 2.3 / reach;\n" \
    "    return mix(skyColor(normalize(position)), c, exp(-d * d));\n" \
    "}\n" \
    "vec4 finish(vec3 c) {\n" /* like a camera: bright parts roll off to white */ \
    "    c = mix(c, dot(c, vec3(0.2, 0.6, 0.2)) * vec3(0.75, 0.95, 1.35), daylight[8].x * 0.65);\n" /* eyes see little colour by moonlight */ \
    "    c *= 0.7;\n" \
    "    c = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14);\n" \
    "    c = pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));\n" \
    "    float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n" \
    "    return vec4(c + (grain - 0.5) / 255.0, 1.0);\n" /* hides bands in smooth gradients */ \
    "}\n"

#endif
