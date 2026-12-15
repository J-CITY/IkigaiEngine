#version 450
#extension GL_GOOGLE_include_directive : require
layout(location=0) in vec4 UV01;
layout(location=1) in vec4 UV23;
layout(location=2) flat in vec4 Weights;
layout(location=3) in vec4 Tint;
layout(location=4) in vec3 MaskPosition;
layout(location=5) flat in vec4 GlyphBounds;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Image;
layout(set=0,binding=9) uniform sampler2D ImageB;
layout(set=0,binding=10) uniform sampler2D ImageC;
layout(set=0,binding=11) uniform sampler2D ImageD;
layout(set=0,binding=12) uniform sampler2D MaskAtlas;

// Matches MaskBuffer in guiShaderMask.cpp. Four rows per layer and two polygon points per vec4.
layout(std140,set=0,binding=6) uniform GuiMaskData {
    vec4 Header;
    vec4 Metrics;
    vec4 Outline;
    vec4 Shadow;
    vec4 Layers[64];
    vec4 Points[512];
} engine_GuiMask;
#include "guiSdf.glsl"

vec2 pointAt(int index) {
    vec4 pair = engine_GuiMask.Points[index / 2];
    return (index & 1) == 0 ? pair.xy : pair.zw;
}

float polygonCoverage(vec2 p, int first, int count) {
    bool inside = false;
    vec2 a = pointAt(first + count - 1);
    for (int i = 0; i < count; ++i) {
        vec2 b = pointAt(first + i);
        if ((a.y > p.y) != (b.y > p.y)) {
            float x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
            if (p.x < x) inside = !inside;
        }
        a = b;
    }
    return inside ? 1.0 : 0.0;
}

float coverage() {
    vec4 p = vec4(MaskPosition, 1.0);
    float opacity = 1.0;
    for (int layer = 0; layer < int(engine_GuiMask.Header.x); ++layer) {
        int base = layer * 4;
        vec2 uv = vec2(dot(p, engine_GuiMask.Layers[base]), dot(p, engine_GuiMask.Layers[base+1]));
        vec4 shape = engine_GuiMask.Layers[base+2];
        vec4 extra = engine_GuiMask.Layers[base+3];
        int kind = int(shape.x);
        vec2 size = shape.yz;
        if (kind == 5) {
            // Nearest alpha is shared with picking. A zero border prevents sampling an adjacent tile.
            ivec2 pixel = ivec2(clamp(floor(uv * extra.xy), vec2(0.0), extra.xy - 1.0));
            float a = texelFetch(MaskAtlas, pixel + ivec2(extra.zw), 0).r;
            bool inBounds = all(greaterThanEqual(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)));
            opacity *= inBounds ? a : 0.0;
        } else if (kind == 4) {
            opacity *= polygonCoverage(uv, int(extra.x), int(extra.y));
        } else {
            vec2 centered = uv - 0.5;
            float d;
            if (kind == 3) {
                d = length(centered * 2.0) - 1.0;
            } else if (kind == 2) {
                d = length(centered * size) - min(size.x, size.y) * 0.5;
            } else {
                float r = kind == 1 ? shape.w : 0.0;
                vec2 q = abs(centered * size) - size * 0.5 + r;
                d = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - r;
            }
            opacity *= clamp(0.5 - d / max(fwidth(d), 1e-6), 0.0, 1.0);
        }
    }
    return opacity;
}

void main() {
    float alpha = coverage();
    int source = int(engine_GuiMask.Header.y);
    vec4 c;
    if (source == 4) {
        c = shadeGlyph(UV01.xy, engine_GuiMask.Metrics, engine_GuiMask.Outline, engine_GuiMask.Shadow);
    } else if (source >= 5) {
        c = vec4(0.0);
        if (UV01.x >= 0.0) c += Weights.x * texture(Image, UV01.xy);
        if (UV01.z >= 0.0) c += Weights.y * texture(ImageB, UV01.zw);
        if (UV23.x >= 0.0) c += Weights.z * texture(ImageC, UV23.xy);
        if (UV23.z >= 0.0) c += Weights.w * texture(ImageD, UV23.zw);
        c *= Tint;
    } else if (source == 2) {
        c = vec4(Tint.rgb, Tint.a * texture(Image, UV01.xy).r);
    } else {
        c = texture(Image, UV01.xy) * Tint;
        if (source == 3) c.rgb *= c.a;
    }
    bool premultiplied = source == 1 || source == 3 || source == 4 || source == 6;
    Color = premultiplied ? c * alpha : vec4(c.rgb, c.a * alpha);
}
