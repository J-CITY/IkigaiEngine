#ifndef IKIGAI_RECT_LIGHT
#define IKIGAI_RECT_LIGHT

#include "rectEmitter.glsl"

// Project a spherical edge onto the cosine axis. atan(y,x) makes this
// independent of vertex length, including near the edges of a large light.
float rectEdge(vec3 a, vec3 b) {
    vec3 axis = cross(a, b);
    float sine = length(axis);
    if (sine < 1e-20) return 0.0;
    return axis.z * (atan(sine, dot(a, b)) / sine);
}

// LTC with a closed-form approximation for the inverse transform. Start
// with the GGX slope width alpha and linearize reflection about the normal.
// Reflection doubles the angular width, foreshortened across the view plane.
// Broader lobes move back toward the normal to keep the grazing limit finite.
// This avoids two extra LUT bindings on the portable path.
mat3 rectLtcInverse(float nv, float alpha) {
    vec2 axis = normalize(mix(vec2(-sqrt(max(0.0, 1.0 - nv * nv)), nv), vec2(0, 1), alpha));
    float width = 2.0 * alpha / (1.0 + alpha);
    float z = max(axis.y, 0.02);
    return mat3(vec3(z / width, 0, 0),
                vec3(0, 1.0 / (width * z), 0),
                vec3(-axis.x / width, 0, 1.0 / z));
}

vec2 rectLtcIntegrals(vec3 center, vec3 x, vec3 y, mat3 inverseLobe) {
    // Clip in the receiver's tangent frame. Both lobes preserve the horizon,
    // so they share a single polygon with at most five vertices.
    vec3 corners[4] = vec3[4](center - x - y, center + x - y, center + x + y, center - x + y);
    vec3 clipped[5];
    int count = 0;
    vec3 previous = corners[3];
    for (int i = 0; i < 4; ++i) {
        vec3 current = corners[i];
        if ((previous.z > 0.0) != (current.z > 0.0)) {
            vec3 intersection = mix(previous, current, previous.z / (previous.z - current.z));
            clipped[count++] = vec3(intersection.xy, 0.0);
        }
        if (current.z > 0.0) clipped[count++] = current;
        previous = current;
    }
    if (count < 3) return vec2(0.0);
    previous = clipped[count - 1];
    vec3 transformed = inverseLobe * previous;
    vec2 integral = vec2(0.0);
    for (int i = 0; i < count; ++i) {
        vec3 current = clipped[i];
        vec3 next = inverseLobe * current;
        integral += vec2(rectEdge(previous, current), rectEdge(transformed, next));
        previous = current;
        transformed = next;
    }
    return clamp(abs(integral) / 6.28318530718, 0.0, 1.0);
}

vec3 rectLighting(Light light, vec3 p, vec3 n, vec3 v, vec4 albedoMetal, float roughness) {
    vec3 center = light.pos - p;
    float d = length(center);
    if (light.intensity <= 0.0 || dot(light.forward, center) >= -1e-5 || d >= light.radius) return vec3(0.0);
    vec3 right = rectRight(light);
    vec3 up = cross(light.forward, right);
    float nv = clamp(dot(n, v), 0.0, 1.0);
    vec3 tangent = v - n * dot(n, v);
    if (dot(tangent, tangent) < 1e-8) tangent = cross(n, abs(n.z) < 0.9 ? vec3(0,0,1) : vec3(0,1,0));
    tangent = normalize(tangent);
    mat3 frame = transpose(mat3(tangent, cross(n, tangent), n));
    float alpha = clamp(roughness * roughness, 0.0016, 1.0);
    vec2 integral = rectLtcIntegrals(frame * center, frame * right * light.cutoff,
                                    frame * up * light.outerCutoff, rectLtcInverse(nv, alpha));
    vec3 f0 = mix(vec3(0.04), albedoMetal.rgb, albedoMetal.a);
    vec3 fresnel = f0 + (max(vec3(1.0 - roughness), f0) - f0) * pow(1.0 - nv, 5.0);
    vec3 diffuse = (1.0 - fresnel) * albedoMetal.rgb * (1.0 - albedoMetal.a);
    float fade = 1.0 - smoothstep(light.radius * 0.9, light.radius, d);
    return (diffuse * integral.x + fresnel * integral.y) * light.color * (light.intensity * fade);
}
#endif
