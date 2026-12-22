#ifndef SHADING_H
#define SHADING_H

#include "terrain.h"

#define STRING(x) #x
#define TO_STRING(x) STRING(x)

// GLSL shared by everything in the world: sunlight, then haze by distance.
// "position" is relative to the camera. 0.5% of the land shows through at VIEW_DISTANCE.
#define SHADE_GLSL \
    "uniform vec3 sky;\n" \
    "vec3 shade(vec3 c, vec3 normal, vec3 position) {\n" \
    "    float light = 0.4 + 0.6 * max(dot(normal, vec3(0.48, 0.72, 0.50)), 0.0);\n" \
    "    float d = length(position) * 2.3 / float" TO_STRING(VIEW_DISTANCE) ";\n" \
    "    return mix(sky, c * light, exp(-d * d));\n" \
    "}\n"

#endif
