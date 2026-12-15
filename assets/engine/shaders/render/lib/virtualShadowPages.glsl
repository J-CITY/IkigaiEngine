// The table uses +Y up. The incoming coordinate and physical slots are in
// texture space, so invert only the virtual row index on explicit APIs.
vec2 virtualShadowUV(vec2 local, vec2 texel) {
    vec2 address = local * 8.0;
    if (any(lessThan(address, vec2(0))) || any(greaterThanEqual(address, vec2(8))))
        return vec2(-1.0);
    ivec2 page = ivec2(address);
    if (engine_Frame.CameraParams.w > 0.5) page.y = 7 - page.y;
    int index = page.x + 8 * page.y;
    int slot = int(IKIGAI_SHADOW.ShadowPages[index / 4][index % 4]) % 32 - 1;
    if (slot < 0) return vec2(-1.0);

    // The projection renders two extra texels on every edge, so a 3x3
    // footprint cannot leak into an unrelated physical page, even with linear filtering.
    vec2 origin = vec2(slot % 4, slot / 4) * 0.125;
    return origin + 2.0 * texel + fract(address) * (0.125 - 4.0 * texel);
}

// Large PCSS kernels can span several virtual pages. Move the tap in virtual
// space before the table lookup. A missing tap retries the entire filter on CSM 1.
vec2 cascadeTapUV(bool paged, vec2 local, vec2 uv, vec2 offset, vec2 texel, vec2 low, vec2 high) {
    if (paged) return virtualShadowUV(local + offset * texel / (1.0 - 32.0 * texel), texel);
    return clamp(uv + offset * texel, low, high);
}
