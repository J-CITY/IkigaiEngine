vec3 terrainAlbedo(sampler2D tex, PbrCoordinates coords, vec3 encoded, vec3 factor) {
    vec3 color = pbrLinearAlbedo(encoded, factor);
    if (!coords.terrainTop || abs(terrain.normal.y) <= 0.86) return color;
    // Sample at an unrelated scale and angle. Match the mip footprint to the
    // transformed UV and mix the decoded colors, leaving alpha untouched.
    const mat2 rotation = mat2(1.81, -1.27, 1.27, 1.81);
    vec2 uv = rotation * coords.uvY + vec2(0.37, 0.61);
    vec3 detail = textureGrad(tex, fract(uv), rotation * coords.gradientsY[0], rotation * coords.gradientsY[1]).rgb;
    float blend = 0.36 + 0.17 * terrain.variation + 0.12 * terrain.patches;
    blend *= smoothstep(0.86, 0.96, abs(terrain.normal.y));
    return mix(color, pbrLinearAlbedo(detail, factor), blend);
}

void terrainFinish(inout PbrSurface surface, inout vec3 normal) {
    // Patch brightness and a slight warm/cool shift remain relative to the
    // painted material. Fine relief modulates the same area across all layers.
    float variation = 0.22 * terrain.variation + 0.15 * terrain.patches;
    float detail = 0.2 * terrain.grain;
    surface.color *= (1.0 + variation + detail) * (vec3(1.0) + terrain.patches * vec3(0.06, 0.01, -0.07));
    surface.roughness = clamp(surface.roughness + 0.06 * terrain.grain - 0.04 * terrain.variation, 0.04, 1.0);

    vec3 gradient = vec3(terrain.slope.x, dot(terrain.slope, vec2(0.57, -0.71)), terrain.slope.y);
    vec3 geometric = pbrSafeNormal(TBN[2], vec3(0, 1, 0));
    gradient -= geometric * dot(gradient, geometric);
    normal = pbrSafeNormal(normal - gradient, normal);
}
