#version 450
layout(location=0) in vec2 UV;
layout(location=1) in vec4 Tint;
layout(location=2) in vec3 WorldPosition;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Image;

// The orthographic camera sees four stations spaced 2.9 world units apart.
void main() {
    vec2 p = WorldPosition.xy;
    float x = -p.x;
    float nearX = mod(x, 2.9) - 1.45;
    vec3 accent = x < -2.9 ? vec3(1, .28, .046) :
                  x < 0.0 ? vec3(.52, .73, .91) :
                  x < 2.9 ? vec3(1, .47, .08) : vec3(.19, .55, 1);
    vec3 bg = vec3(.027, .041, .082) + vec3(.044, .072, .101) * exp(-.22 * p.y * p.y);
    float floorMask = 1.0 - smoothstep(.4, 1.5, p.y);
    vec2 grid = vec2(p.x, p.y * 3.5) / max(1.0, 1.52 - .46 * p.y);
    vec2 line = abs(fract(grid - .5) - .5) / max(fwidth(grid), vec2(.001));
    bg += vec3(.036, .06, .082) * floorMask * (1.0 - smoothstep(.0, 1.0, min(line.x, line.y)));
    if (abs(x) < 5.8) {
        float r = length(vec2(nearX, p.y * 4.3));
        float base = length(vec2(nearX, (p.y + .16) * 4.3));
        bg += accent * .12 * exp(-2.0 * nearX * nearX - 1.65 * abs(p.y));
        bg = mix(bg, vec3(.025, .04, .065), 1.0 - smoothstep(1.02, 1.05, base));
        bg = mix(bg, vec3(.095, .13, .17) + accent * .19 * exp(-2.0 * r), 1.0 - smoothstep(1.02, 1.05, r));
        bg += accent * (.74 * exp(-26.0 * abs(r - .95)) + .4 * exp(-19.0 * abs(r - .57)));
        bg += accent * .32 * exp(-23.0 * abs(base - 1.02)) * step(1.04, r);
    }
    bg *= 1.0 - .68 * smoothstep(4.4, 9.8, length(vec2(.88 * p.x, p.y - 1.45)));
    Color = vec4(bg, texture(Image, UV).a);
}
