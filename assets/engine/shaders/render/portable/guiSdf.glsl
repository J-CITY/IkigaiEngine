// Shared glyph fill, outline and shadow. Both callers produce premultiplied output.
float distanceAt(vec2 uv, float spread) {
    float d = (texture(Image, uv).r * 255.0 - 128.0) / 128.0 * spread;
    return any(lessThan(uv, GlyphBounds.xy)) || any(greaterThan(uv, GlyphBounds.zw)) ? -spread : d;
}
vec4 shadeGlyph(vec2 uv, vec4 metrics, vec4 outlineColor, vec4 shadowColor) {
    float d = distanceAt(uv, metrics.x);
    float aa = max(fwidth(d) * 0.5, 0.001);
    float fill = smoothstep(-aa, aa, d);
    float outline = smoothstep(-aa, aa, d + metrics.y);
    float shadow = smoothstep(-aa, aa, distanceAt(uv - metrics.zw, metrics.x));
    float sa = shadow * shadowColor.a * Tint.a;
    vec4 c = vec4(shadowColor.rgb * sa, sa);
    float oa = max(outline - fill, 0.0) * outlineColor.a * Tint.a;
    float fa = fill * Tint.a;
    return vec4(Tint.rgb * fa + outlineColor.rgb * oa, fa + oa) + c * (1.0 - fa - oa);
}
