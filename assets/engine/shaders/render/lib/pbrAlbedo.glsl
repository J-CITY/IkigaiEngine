#ifndef IKIGAI_PBR_ALBEDO_GLSL
#define IKIGAI_PBR_ALBEDO_GLSL

// The portable PBR path samples color maps as UNORM. Material factors and
// coverage are already linear, including the constant-color (white map) case.
vec3 pbrLinearAlbedo(vec3 encoded, vec3 factor) {
    return pow(max(encoded, vec3(0.0)), vec3(2.2)) * factor;
}

vec4 pbrLinearAlbedo(vec4 encoded, vec4 factor) {
    return vec4(pbrLinearAlbedo(encoded.rgb, factor.rgb), encoded.a * factor.a);
}

#endif
