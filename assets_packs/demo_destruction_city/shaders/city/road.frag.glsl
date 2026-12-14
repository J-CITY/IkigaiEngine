#version 450
#extension GL_GOOGLE_include_directive : require

// Keep the common G-buffer encoding, coverage, weather and motion vectors.
#define main shadePavement
#include "../render/portable/gbufferShared.frag.glsl"
#undef main

layout(set=0,binding=11) uniform sampler2D u_GravelMap;
layout(set=0,binding=12) uniform sampler2D u_GravelNormalMap;
layout(set=0,binding=13) uniform sampler2D u_GravelRoughnessMap;

void main() {
    shadePavement();

    // The undamaged city pavement is at y=0. A continuous world-space projection
    // exposes the same aggregate through the asphalt, stripes and adjacent tiles.
    vec2 groundUV = World.xz * 0.33;
    vec2 dx = dFdx(groundUV);
    vec2 dy = dFdy(groundUV);
    float depth = -World.y;
    if (depth <= 0.001) return;

    vec3 soil = textureGrad(u_GravelMap, groundUV, dx, dy).rgb;
    vec3 detail = textureGrad(u_GravelNormalMap, groundUV, dx, dy).xyz * 2.0 - 1.0;
    float roughness = textureGrad(u_GravelRoughnessMap, groundUV, dx, dy).r;
    // Coarse chunks of broken pavement at the rim, then exposed aggregate.
    float breakup = dot(soil, vec3(0.3, 0.58, 0.12)) + 0.28 * detail.x;
    float edge = clamp(0.116 - 0.135 * breakup, 0.012, 0.11);
    float chipped = smoothstep(0.001, min(edge * 0.45, 0.018), depth);
    float earth = smoothstep(edge * 0.6, edge + 0.028, depth);
    // Darken the recessed subgrade under the sunlit, dry asphalt.
    float cavity = mix(0.92, 0.32, smoothstep(0.08, 0.56, depth));
    vec3 gravel = pow(soil * vec3(0.54, 0.45, 0.39), vec3(2.2)) * cavity;
    vec3 crust = vec3(0.007 + 0.024 * breakup * breakup);
    AlbedoOut.rgb = mix(mix(AlbedoOut.rgb, crust, chipped), gravel, earth);
    NormalOut.xyz = normalize(mix(NormalOut.xyz, normalize(TBN * detail), earth));
    RoughOut.r = mix(RoughOut.r, clamp(roughness, 0.65, 1.0), earth);
}
