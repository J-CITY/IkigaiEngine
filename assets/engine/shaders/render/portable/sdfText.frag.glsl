#version 450
#extension GL_GOOGLE_include_directive : require
layout(location=0) in vec2 UV;
layout(location=1) in vec4 Tint;
layout(location=2) flat in vec4 GlyphBounds;
layout(set=0,binding=8) uniform sampler2D Image;
layout(std140,set=0,binding=9) uniform SdfData {
    vec4 Metrics; // spread, outline in generation pixels, shadow UV offset
    vec4 Outline;
    vec4 Shadow;
} engine_Sdf;
layout(location=0) out vec4 Color;
#include "guiSdf.glsl"
void main() {
    Color = shadeGlyph(UV, engine_Sdf.Metrics, engine_Sdf.Outline, engine_Sdf.Shadow);
}
