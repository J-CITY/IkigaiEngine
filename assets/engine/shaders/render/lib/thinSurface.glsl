// Approximation for light passing through thin leaves and blades. The G-buffer
// roughness alpha stores 1-transmission, retaining 1 for existing opaque surfaces.
vec3 thinSurfaceLight(vec3 color, float metallic, float transmission, vec3 n, vec3 v, vec3 l) {
    float back = clamp(dot(-n, l), 0.0, 1.0);
    float alignment = clamp(dot(-v, l), 0.0, 1.0);
    // Broaden the response at grazing angles when looking towards the light.
    // Both lobes vanish on the lit face and the peak stays bounded by one.
    float response = mix(0.45 * back, back * (2.0 - back), alignment * alignment);
    return color * (1.0 - metallic) * transmission * response / 3.14159265;
}

vec3 thinSurfaceIrradiance(samplerCube irradiance, vec3 n, float transmission) {
    vec3 front = texture(irradiance, n).rgb;
    if (transmission <= 0.0) return front;
    // Share the diffuse energy budget between the two sides before applying AO.
    vec3 back = textureLod(irradiance, -n, 0.0).rgb;
    return mix(front, back, 0.3 * transmission);
}
