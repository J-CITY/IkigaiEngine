#version 450
layout(location=0) in vec2 UV;
layout(location=1) in vec4 Tint;
layout(location=2) in vec3 WorldPosition;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Image;

void main() {
    float r = length(UV * 2.0 - 1.0);
    float d = abs(r - .88);
    float rim = .8 * exp(-72.0 * d) + .24 * exp(-14.0 * d);
    Color = vec4(Tint.rgb, rim * Tint.a * texture(Image, UV).a);
}
