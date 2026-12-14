#version 450
#extension GL_GOOGLE_include_directive : require
#include "noise.glsl"
layout(location=0) in vec2 UV;
layout(location=1) in vec4 Tint;
layout(location=2) in vec3 WorldPosition;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Image;

void main() {
    vec2 p = UV * 2.0 - 1.0;
    float density = fbm(p * 3.2 + 4.43);
    float body = 1.0 - length(p) + .78 * (density - .5);
    float coverage = smoothstep(.02, .61, body) * (1.0 - smoothstep(.78, 1.0, length(p)));
    float light = .32 + .82 * density + .17 * body;
    Color = vec4(Tint.rgb * light, Tint.a * coverage * texture(Image, UV).a);
}
