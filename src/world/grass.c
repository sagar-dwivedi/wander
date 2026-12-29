#include "world/grass.h"
#include "rlgl.h"
#include "sky/shading.h"

#define PLANT_VERTICES 9
#define CROWDING 7 // how much faster plants thin out than distance grows

static WorldShader grassShader;
static int grassOrigin, grassSeed, grassFirst;

static const char *grassVertexShader =
    "#version 330\n"
    "const int SIDE = " TO_STRING(CHUNK_SIZE) " + 1;\n"
    "layout(location = 0) in float steps;\n"
    "layout(location = 1) in vec2 slope;\n"
    "layout(location = 2) in float canopy;\n"
    "uniform mat4 mvp;\n"
    "uniform vec3 origin;\n"
    "uniform vec2 eye;\n"
    "uniform float time;\n"
    "uniform float wind;\n"
    "uniform sampler2D noise;\n"
    "uniform int seed;\n"
    "uniform int first;\n"
    "out vec3 position;\n"
    "out vec3 ground;\n" // normal of the land underneath
    "out vec3 paint;\n"
    "out float up;\n"    // 0 at the root, 1 at the tip
    "flat out float stone;\n"
    GROUND_GLSL
    POINT_GLSL
    "float random(uint n) {\n"
    "    n = (n ^ 61u) ^ (n >> 16); n *= 9u; n ^= n >> 4; n *= 0x27d4eb2du; n ^= n >> 15;\n"
    "    return float(n & 65535u) / 65536.0;\n"
    "}\n"
    "void main() {\n"
    "    int plant = gl_VertexID / 9, corner = gl_VertexID % 9;\n"
    "    ivec2 cell = pointPlace(first + gl_InstanceID);\n"
    "    int point = cell.y * SIDE + cell.x;\n"
    "    uint id = (uint(point) * 128u + uint(plant)) * 8u + uint(seed) * 0x9e3779b1u;\n"
    "    vec2 offset = vec2(random(id), random(id + 1u));\n"
    "    vec2 n = slope * 2.0 - 1.0;\n"
    "    ground = vec3(n.x, sqrt(max(1.0 - dot(n, n), 0.01)), n.y);\n"
    "    float land = steps / " TO_STRING(HEIGHT_STEPS) ".0 - dot(n, offset) / ground.y;\n"
    "    vec3 root = origin + vec3(float(cell.x) + offset.x, land - 0.04, float(cell.y) + offset.y);\n"
    "    vec2 world = root.xz + eye;\n"
    "    vec4 mid = textureLod(noise, world / 32.0, 0.0), wide = textureLod(noise, world / 256.0, 0.0);\n"
    "    float h = raggedHeight(land, mid, wide), rocky = rockiness(ground.y, h, mid);\n"
    "    float grassy = smoothstep(1.5, 3.5, h) * (1.0 - rocky);\n"
    // Each plant shrinks away as it nears its reach. GrassStanding must match.
    "    float far = length(root);\n"
    "    float reach = " TO_STRING(GRASS_RANGE) ".0 / (1.0 + " TO_STRING(CROWDING) ".0 * (float(plant) + 0.5) / " TO_STRING(GRASS_PLANTS) ".0);\n"
    "    float size = clamp((reach - far) / (reach * 0.3), 0.0, 1.0);\n"
    "    float kind = random(id + 2u), pick = random(id + 3u), turn = random(id + 4u) * 6.283;\n"
    "    vec2 dir = vec2(cos(turn), sin(turn));\n"
    "    bool grows = pick < grassy * (1.0 - 0.92 * canopy);\n" // little grass in the shade
    // Some shaded points grow a fern: their first plants fan out from one root
    "    uint spot = uint(point) * 13u + uint(seed) * 0x2545f491u;\n"
    "    bool fern = canopy > 0.3 && plant < 8 && grassy > 0.5 && random(spot) < 0.07;\n"
    "    bool litter = !grows && !fern && canopy > 0.3 && land > 0.5 && kind > 0.90;\n"
    "    bool mushroom = litter && kind > 0.9985;\n"
    "    bool pebble = land > 0.1 && h < " TO_STRING(SNOW_LINE) ".0 - 12.0 && kind < (grows ? 0.002 : 0.035);\n"
    "    if (size <= 0.0 || !(grows || pebble || fern || litter)) {\n"
    "        gl_Position = vec4(0.0, 0.0, 2.0, 1.0);\n" // off screen
    "        return;\n"
    "    }\n"
    "    float shade = random(id + 5u);\n"
    "    stone = 0.0;\n"
    "    if (fern) {\n"
    "        vec2 shift = vec2(random(spot + 1u), random(spot + 2u));\n"
    "        vec3 centre = origin + vec3(float(cell.x) + shift.x, steps / " TO_STRING(HEIGHT_STEPS) ".0 - dot(n, shift) / ground.y - 0.04, float(cell.y) + shift.y);\n"
    "        float a = float(plant) * 0.785 + random(spot + 3u) * 6.283, t = corner == 0 || corner == 1 || corner == 4 ? 0.0 : corner == 8 ? 1.0 : 0.55;\n"
    "        const float edge[9] = float[9](-0.2, 0.2, -1.0, -1.0, 0.2, 1.0, -1.0, 1.0, 0.0);\n"
    "        vec2 out_ = vec2(cos(a), sin(a));\n"
    "        float length_ = (0.45 + 0.45 * random(spot + 4u)) * size;\n" // arching outwards
    "        float rise = sin(t * 2.4) * 0.65 * length_ + 0.02;\n"
    "        position = centre + vec3(out_.x * t, 0.0, out_.y * t) * length_ + vec3(-out_.y, 0.0, out_.x) * edge[corner] * 0.11 * size + vec3(0.0, rise, 0.0);\n"
    "        paint = mix(vec3(0.035, 0.095, 0.018), vec3(0.095, 0.150, 0.030), shade);\n"
    "        up = 0.35 + 0.65 * t;\n"
    "    } else if (mushroom) {\n" // a pale stem and a cap
    "        float r = (0.04 + 0.05 * shade) * size, a = turn + float(corner % 3) * 2.0944;\n"
    "        if (corner < 6) {\n"
    "            bool tip = corner % 3 == 2;\n"
    "            position = root + (tip ? vec3(0.0, r * 2.4, 0.0) : vec3(cos(a) * r, r * 1.5, sin(a) * r));\n"
    "            if (corner >= 3 && !tip) position.xz = root.xz + vec2(cos(a + 1.047), sin(a + 1.047)) * r;\n"
    "            paint = pick < 0.5 ? vec3(0.45, 0.06, 0.02) : vec3(0.36, 0.22, 0.09);\n"
    "        } else {\n"
    "            position = root + vec3(cos(a) * r * 0.3, corner % 3 == 2 ? r * 1.7 : 0.0, sin(a) * r * 0.3);\n"
    "            paint = vec3(0.62, 0.56, 0.45);\n"
    "        }\n"
    "        up = 1.0;\n"
    "        stone = 1.0;\n"
    "    } else if (litter) {\n" // a fallen leaf or twig lying almost flat
    "        float r = (0.04 + 0.08 * pick) * size, a = turn + float(corner % 3) * 2.0944;\n"
    "        float thin = kind > 0.975 ? 0.12 : 1.0;\n" // twigs are long and narrow
    "        vec2 local = vec2(cos(a), sin(a) * thin) * r * (thin < 1.0 ? 2.5 : 1.0);\n"
    "        position = root + vec3(dir.x * local.x - dir.y * local.y, 0.06 + 0.02 * float(corner % 3), dir.y * local.x + dir.x * local.y);\n"
    "        if (corner > 2) position = root;\n"
    "        paint = thin < 1.0 ? vec3(0.09, 0.06, 0.035) : mix(vec3(0.20, 0.09, 0.02), vec3(0.30, 0.22, 0.06), shade);\n"
    "        up = 0.8;\n"
    "    } else if (pebble) {\n" // a low three-sided point
    "        float r = (0.03 + 0.11 * pick * shade) * size, a = turn + float(corner / 3 + corner % 3) * 2.0944;\n"
    "        bool top = corner % 3 == 2;\n"
    "        position = root + (top ? vec3(dir.x * r * 0.3, 0.04 + r * 0.8, dir.y * r * 0.3) : vec3(cos(a) * r, 0.0, sin(a) * r));\n"
    "        paint = mix(vec3(0.13, 0.12, 0.105), vec3(0.27, 0.25, 0.22), shade);\n"
    "        up = 1.0;\n"
    "        stone = 1.0;\n"
    "    } else {\n"
    "        float meadow = smoothstep(0.30, 0.75, wide.r * 0.5 + mid.r * 0.5);\n" // short turf to tall grass
    "        float tall = (0.20 + 0.45 * meadow) * (0.6 + 0.8 * shade) * size * smoothstep(0.0, 0.6, grassy);\n"
    "        float patch_ = smoothstep(0.52, 0.72, textureLod(noise, world / 128.0 + 0.3, 0.0).g);\n"
    "        bool flower = kind > 1.0 - 0.05 * patch_;\n"
    "        float gust = textureLod(noise, world / 64.0 - time * vec2(0.050, 0.035), 0.0).r;\n" // waves of wind cross the field
    "        vec2 lean = vec2(-dir.y, dir.x) * (0.15 + 0.35 * pick)\n"
    "                  + vec2(0.82, 0.57) * (gust * 0.9 - 0.15 + 0.08 * sin(time * 5.0 + turn)) * wind;\n"
    "        tall /= sqrt(1.0 + dot(lean, lean));\n" // bending brings the tip down, rather than making the blade longer
    "        paint = grassColor(mid, wide) * (0.75 + 0.5 * shade);\n"
    "        if (flower && corner > 2) {\n" // two triangles facing the camera
    "            tall = tall * 0.9 + 0.12 * size;\n"
    "            vec3 side = normalize(vec3(-root.z, 0.0, root.x)) * 0.035 * size;\n"
    "            float across = corner % 3 == 0 ? -1.0 : corner % 3 == 1 ? 1.0 : 0.0, rise = corner == 5 ? 1.0 : corner == 8 ? -1.0 : 0.0;\n"
    "            position = root + vec3(lean.x, 1.0, lean.y) * tall + side * across + vec3(0.0, 0.035 * size * rise, 0.0);\n"
    "            float tone = random(uint(floor(mid.r * 6.0)) * 97u);\n" // neighbours share a colour
    "            paint = tone < 0.35 ? vec3(0.75, 0.72, 0.62) : tone < 0.7 ? vec3(0.80, 0.52, 0.05) : vec3(0.36, 0.16, 0.50);\n"
    "            up = 1.0;\n"
    "        } else {\n"
    "            const float along[9] = float[9](0.0, 0.0, 0.5, 0.5, 0.0, 0.5, 0.5, 0.5, 1.0);\n"
    "            const float side[9] = float[9](-1.0, 1.0, -0.7, -0.7, 1.0, 0.7, -0.7, 0.7, 0.0);\n"
    "            if (flower) tall = tall * 0.9 + 0.12 * size;\n"
    "            float t = flower ? (corner == 2 ? 1.0 : 0.0) : along[corner];\n"
    "            float w = (flower ? (corner == 2 ? 0.0 : float(corner) * 2.0 - 1.0) * 0.4 : side[corner]) * 0.020 * (1.0 + far * 0.045);\n"
    "            position = root + vec3(dir.x * w, 0.0, dir.y * w) + vec3(lean.x * t * t, t, lean.y * t * t) * tall;\n"
    "            up = t;\n"
    "        }\n"
    "    }\n"
    "    gl_Position = mvp * vec4(position, 1.0);\n"
    "}\n";

static const char *grassFragmentShader =
    "#version 330\n"
    "in vec3 position;\n"
    "in vec3 ground;\n"
    "in vec3 paint;\n"
    "in float up;\n"
    "flat in float stone;\n"
    "out vec4 color;\n"
    SHADE_GLSL
    "void main() {\n"
    "    vec3 normal = normalize(ground);\n" // lit like the land, so grass and ground blend together
    "    if (stone > 0.5) normal = normalize(cross(dFdx(position), dFdy(position)));\n" // thin faces, seen from both sides: the side in view
    "    float sun = sunShare(position, normal);\n"
    "    vec3 light = lightOn(normal, sun);\n"
    "    if (stone < 0.5) {\n"
    "        light *= mix(0.45, 1.25, up);\n" // dark between the roots
    "        light += SUNLIGHT * sun * 0.5 * up * pow(max(dot(normalize(position), SUN), 0.0), 4.0);\n" // glows against the sun
    "    }\n"
    "    color = finish(haze(paint * light, position));\n"
    "}\n";

void GrassLoad(void) {
    grassShader = WorldShaderLoad("grass", grassVertexShader, grassFragmentShader);
    grassOrigin = GetShaderLocation(grassShader.shader, "origin");
    grassSeed = GetShaderLocation(grassShader.shader, "seed");
    grassFirst = GetShaderLocation(grassShader.shader, "first");
}

void GrassUnload(void) { UnloadShader(grassShader.shader); }

static float GrassReach(int plant) { return GRASS_RANGE / (1 + CROWDING * (plant + 0.5f) / GRASS_PLANTS); }

int GrassStanding(float distance) {
    int plants = 0;
    while (plants < GRASS_PLANTS && GrassReach(plants) > distance) plants++;
    return plants;
}

void GrassBegin(Matrix mvp) {
    WorldShaderUse(&grassShader, mvp);
    rlDisableBackfaceCulling(); // blades are seen from both sides
}

void GrassChunk(Vector3 origin, unsigned int seed) {
    int bits = (int)(seed & 0x7fffffff);
    rlSetUniform(grassOrigin, &origin, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(grassSeed, &bits, RL_SHADER_UNIFORM_INT, 1);
}

void GrassDraw(int firstPoint, int points, int plants) {
    rlSetUniform(grassFirst, &firstPoint, RL_SHADER_UNIFORM_INT, 1);
    rlDrawVertexArrayInstanced(0, plants * PLANT_VERTICES, points);
}

void GrassEnd(void) { rlEnableBackfaceCulling(); }
