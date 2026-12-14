#version 450
#include "grid.glsl"
layout(local_size_x=4, local_size_y=4, local_size_z=4) in;
layout(std430, set=0, binding=7) writeonly buffer ClusterMasks {
    uint words[];
} engine_ClusterMasks;

// Both producer and consumers address tiles in projected NDC, independent of framebuffer origin.
vec2 viewSlope(vec2 boundary) {
    vec2 ndc = boundary / engine_ClusterParams.Grid.xy * 2.0 - 1.0;
    mat4 projection = engine_UBO.Projection;
    return (ndc + projection[2].xy) / vec2(projection[0].x, projection[1].y);
}

void main() {
    uvec3 cell = gl_GlobalInvocationID;
    uvec4 grid = uvec4(engine_ClusterParams.Grid);
    if (any(greaterThanEqual(cell, grid.xyz))) return;

    vec2 z = engine_ClusterParams.NearPlane * exp((float(cell.z) + vec2(0.0, 1.0)) / engine_ClusterParams.SliceScale);
    vec2 a = viewSlope(vec2(cell.xy));
    vec2 b = viewSlope(vec2(cell.xy) + 1.0);
    vec2 lo = min(a, b);
    vec2 hi = max(a, b);
    // Conservative view-space AABB for the eight corners, padded at shared boundaries.
    float pad = max(1e-5, z.y * 1e-5);
    vec3 lower = vec3(min(lo * z.x, lo * z.y), -z.y) - pad;
    vec3 upper = vec3(max(hi * z.x, hi * z.y), -z.x) + pad;

    // One invocation owns a cell. Preserve the original shadow and sun indices without atomics.
    uint start = maskOffset(cell);
    uint count = engine_ClusterParams.LightCount;
    for (uint word = 0u; word < grid.w; ++word) {
        uint bits = 0u;
        uint first = word * 32u;
        for (uint i = first; i < min(first + 32u, count); ++i) {
            Light light = engine_Lights.lights[i];
            if (light.type < 0 || light.type > 4) continue;
            if (boundedLight(light)) {
                vec3 center = (engine_UBO.View * vec4(light.pos, 1.0)).xyz;
                vec3 delta = center - clamp(center, lower, upper);
                if (dot(delta, delta) > light.radius * light.radius) continue;
            }
            bits |= 1u << (i - first);
        }
        engine_ClusterMasks.words[start + word] = bits;
    }
}
