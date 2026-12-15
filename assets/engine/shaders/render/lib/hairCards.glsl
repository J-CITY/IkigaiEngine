// HairRenderer supplies world-space cards. UV.y and the bitangent run from root to tip.
void hairCoverage(inout vec4 color, vec2 uv) {
    float u = uv.x + 0.018 * sin(12.0 * uv.y + 4.0 * uv.x);
    float detail = 1.0 - smoothstep(0.008, 0.045, fwidth(u));
    float fiber = 0.5 + 0.25 * sin(105.0 * u) + 0.25 * sin(232.0 * u + uv.y);
    float edge = smoothstep(0.0, 0.14, min(uv.x, 1.0 - uv.x));
    color.rgb *= mix(0.68, 1.0, uv.y) * (1.0 + detail * (fiber - 0.5) * 0.5);
    color.a *= edge * (1.0 - smoothstep(0.78 + 0.12 * fiber, 1.0, uv.y)) * mix(1.0, 0.65 + 0.35 * fiber, detail);
}

// Kajiya-Kay lobe around the fiber tangent, with cylindrical diffuse response.
void hairLighting(vec3 tangent, vec3 lightDir, vec3 halfDir, float roughness, inout float diffuse, inout vec3 specular) {
    float tl = dot(tangent, lightDir);
    float th = dot(tangent, halfDir);
    diffuse = sqrt(max(0.0, 1.0 - tl * tl));
    float exponent = mix(110.0, 4.0, roughness);
    specular = vec3(0.12, 0.105, 0.09) * pow(max(0.0, 1.0 - th * th), exponent);
}
