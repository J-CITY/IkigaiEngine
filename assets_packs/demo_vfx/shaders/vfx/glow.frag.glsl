#version 450
layout(location=0) in vec2 UV;
layout(location=1) in vec4 Tint;
layout(location=2) in vec3 WorldPosition;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Image;

void main() {
    vec2 p = UV * 2.0 - 1.0;
    float r2 = dot(p, p);
    float intensity = .62 * exp(-4.5 * r2) + .65 * exp(-17.0 * r2);
    Color = vec4(Tint.rgb, Tint.a * intensity * texture(Image, UV).a);
}
