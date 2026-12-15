#include "waterProfile.glsl"

float opticalWaterLevel(vec2 point) {
    float q = engine_Environment.WaterScattering.w;
    return engine_Environment.WaterOptics.x
         + waterProfileHeight(engine_Environment.WaterWaveA, point, q)
         + waterProfileHeight(engine_Environment.WaterWaveB, point, q)
         + waterProfileHeight(engine_Environment.WaterWaveC, point, q);
}

// The camera lies inside the water footprint whenever attenuation is active.
// Clip the ray to the horizontal slab, and interpolate the signed waterline
// distances for the upper boundary. The visible ocean already writes depth.
float underwaterLength(vec3 eye, vec3 delta, float endDepth) {
    vec4 bounds = engine_Environment.WaterBounds;
    vec2 exitPlanes = bounds.zw - sign(delta.xz) * (eye.xz - bounds.xy);
    vec2 exitT = exitPlanes / max(abs(delta.xz), vec2(1e-6));
    float t = min(1.0, min(exitT.x, exitT.y));
    if (endDepth < 0.0) {
        float eyeDepth = opticalWaterLevel(eye.xz) - eye.y;
        t = min(t, eyeDepth / max(eyeDepth - endDepth, 1e-6));
    }
    return length(delta) * max(t, 0.0);
}

vec3 underwaterScatter(vec3 color, float path) {
    vec3 transmission = exp(-path * engine_Environment.WaterOptics.y * vec3(2.1, .95, .68));
    return mix(engine_Environment.WaterScattering.rgb, color, transmission);
}
