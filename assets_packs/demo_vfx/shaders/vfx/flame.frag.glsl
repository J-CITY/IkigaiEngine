#version 450
#extension GL_GOOGLE_include_directive : require
#include "noise.glsl"
layout(location=0) in vec2 UV;
layout(location=1) in vec4 Tint;
layout(location=2) in vec3 WorldPosition;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Image;

// The fire emitter supplies elapsed simulation seconds through ColorOverLife.
void main() {
    float t = Tint.r;
    vec2 p = vec2(UV.x * 2.0 - 1.0, .94 - UV.y);
    vec2 flow = vec2(p.x * 3.8, p.y * 3.2 - t * 2.3);
    float swirl = fbm(flow * .64 + vec2(.4 * t, 4.0)) - .5;
    float x = p.x + swirl * (.28 + p.y * .8);
    float turbulence = fbm(flow + vec2(2.3 * swirl, 0));
    float tongues = fbm(vec2(x * 7.5, p.y * 3.8 - t * 3.3));
    float heat = .98 - 1.39 * p.y - 1.5 * abs(x) - .23 * abs(p.x) * p.y
               + .95 * (turbulence - .5) + .56 * (tongues - .5);
    float base = smoothstep(-.06, .045, p.y - .15 * x * x);
    float mask = base * (1.0 - smoothstep(.79, .94, p.y)) * (1.0 - smoothstep(.78, 1.0, abs(p.x)));
    vec3 fire = mix(vec3(.93, .055, .006), vec3(1, .56, .018), smoothstep(.06, .48, heat));
    fire = mix(fire, vec3(1, .99, .67), smoothstep(.39, .82, heat));
    float glow = exp(-3.8 * p.x * p.x - 3.7 * p.y);
    vec3 radiance = fire * smoothstep(-.12, .10, heat) + vec3(.52, .082, .01) * glow;
    Color = vec4(radiance, mask * Tint.a * texture(Image, UV).a);
}
