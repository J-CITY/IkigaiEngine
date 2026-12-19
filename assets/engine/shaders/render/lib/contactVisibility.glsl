// The deferred G-buffer stores positive linear view depth in Roughness.b.
// Contact = ray length, maximum blocker thickness, strength, far fade (world units).
float contactVisibility(vec3 p, vec3 n, vec3 l, float range, vec4 contact) {
    float nl = dot(n, l);
    float z = -(engine_UBO.View * vec4(p, 1.0)).z;
    if (nl <= 0.0 || contact.z <= 0.0 || z <= 0.0 || z >= contact.w) return 1.0;
    float travel = min(contact.x, range);
    float pixel = 2.0 * z / (abs(engine_UBO.Projection[1][1]) * float(textureSize(Roughness, 0).y));
    float bias = max(0.0015, 0.8 * pixel);
    if (travel <= bias || contact.y <= 2.0 * bias) return 1.0;

    vec3 start = p + n * bias;
    vec4 view = engine_UBO.View * vec4(start, 1.0);
    vec4 delta = engine_UBO.View * vec4(l * travel, 0.0);
    vec4 clip = engine_UBO.Projection * view;
    vec4 clipDelta = engine_UBO.Projection * delta;
    float hit = 0.0;
    ivec2 size = textureSize(Roughness, 0);
    for (int i = 1; i <= CONTACT_STEPS; ++i) {
        // Concentrate samples near the receiver, without frame-varying noise.
        float t = float(i) / float(CONTACT_STEPS);
        t *= 0.45 + 0.55 * t;
        vec4 h = clip + t * clipDelta;
        if (h.w <= 0.0) break;
        vec2 uv = h.xy / h.w * 0.5 + 0.5;
        uv.y = mix(uv.y, 1.0 - uv.y, engine_Frame.CameraParams.w);
        vec2 edge = min(uv, 1.0 - uv) * vec2(size);
        if (min(edge.x, edge.y) <= 0.0) break;
        float surface = texelFetch(Roughness, ivec2(uv * vec2(size)), 0).b;
        if (surface <= 0.0) continue;
        float gap = -(view.z + t * delta.z) - surface;
        float blocker = smoothstep(bias, 2.0 * bias, gap)
                      * (1.0 - smoothstep(0.55 * contact.y, contact.y, gap));
        hit = max(hit, blocker * (1.0 - smoothstep(0.32, 1.0, t))
                       * smoothstep(0.0, 6.0, min(edge.x, edge.y)));
        if (hit > 0.99) break;
    }
    float fade = (1.0 - smoothstep(0.6 * contact.w, contact.w, z)) * smoothstep(0.0, 0.3, nl);
    return 1.0 - clamp(contact.z, 0.0, 1.0) * fade * hit;
}
