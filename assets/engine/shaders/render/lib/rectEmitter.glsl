#ifndef IKIGAI_RECT_EMITTER
#define IKIGAI_RECT_EMITTER

// Light::Type::RECTANGLE - 1. Half extents occupy the cone angles, the
// polynomial attenuation coefficients carry the emitter's local X axis.
const int RECT_LIGHT = 6;
vec3 rectRight(Light light) {
    return vec3(light.constant, light.linear, light.quadratic);
}

vec3 rectSample(Light light, vec2 uv) {
    vec2 offset = (uv * 2.0 - 1.0) * vec2(light.cutoff, light.outerCutoff);
    vec3 right = rectRight(light);
    return light.pos + right * offset.x + cross(light.forward, right) * offset.y;
}

// Solid-angle weight for one uniform area sample, including the inverse PDF.
float rectSampleWeight(Light light, vec3 p, vec3 toLight, float distanceToSample) {
    float fade = 1.0 - smoothstep(light.radius * 0.9, light.radius, length(light.pos - p));
    float projectedArea = 4.0 * light.cutoff * light.outerCutoff * max(0.0, -dot(light.forward, toLight));
    return fade * projectedArea / max(distanceToSample * distanceToSample, 1e-6);
}
#endif
