#version 450
layout(location=0) in vec2 UV;
layout(location=1) in vec4 Tint;
layout(location=2) in vec3 WorldPosition;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Image;

// Each short-lived billboard has one random seed. Keep both ends pinned.
float hash(float i) {
    return fract(sin(i * 73.17 + Tint.r * 357.0) * 4375.13) - .5;
}

float zigzag(float y, float sections, float seed) {
    float index = floor(y * sections);
    return mix(hash(index + seed), hash(index + seed + 1.0), fract(y * sections));
}

float channelX(float y) {
    float bend = .68 * zigzag(y, 7.0, 1.0) + .29 * zigzag(y, 21.0, 13.0)
               + .14 * zigzag(y, 63.0, 52.0);
    return bend * smoothstep(0.0, .15, min(y, 1.0 - y));
}

// Distances use half the billboard width as one unit on both axes.
const float height = 2.0 * 4.3 * .9 / 3.18;

float segmentDistance(vec2 p, vec2 a, vec2 b) {
    vec2 ab = b - a;
    float t = clamp(dot(p - a, ab) / dot(ab, ab), 0.0, 1.0);
    return length(p - a - t * ab);
}

float forkX(float t, float seed, float side) {
    float bend = .21 * zigzag(t, 6.0, seed + 3.0) + .1 * zigzag(t, 18.0, seed + 14.0);
    return side * t * (.59 + .26 * hash(seed + 2.0)) + bend * smoothstep(.0, .15, t);
}

vec3 discharge(float d, float width, float aa, float radius) {
    float core = 1.0 - smoothstep(width - aa, width + aa, d);
    // Fade out before a segment leaves the local search window.
    float halo = 1.0 - smoothstep(.35 * radius, radius, d);
    return vec3(.94, .98, 1) * core + halo * (vec3(.13, .47, 1) * exp(-48.0 * d)
         + vec3(.11, .09, .59) * exp(-10.0 * d));
}

void main() {
    float y = (UV.y - .055) / .90;
    float x = UV.x * 2.0 - 1.0;
    vec2 p = vec2(x, y * height);
    float distanceToBolt = 2.0;
    for (int j = -3; j <= 3; ++j) {
        float a = clamp(floor(y * 63.0) + float(j), 0.0, 62.0) / 63.0;
        float b = a + 1.0 / 63.0;
        distanceToBolt = min(distanceToBolt, segmentDistance(p, vec2(channelX(a), a * height), vec2(channelX(b), b * height)));
    }
    float aa = max(.002, fwidth(UV.x));
    vec3 arc = discharge(distanceToBolt, .008, aa, 3.0 * height / 63.0);
    float center = .55 * zigzag(y, 7.0, 1.0) * smoothstep(.0, .18, min(y, 1.0 - y));
    arc += vec3(.052, .035, .21) * exp(-5.0 * abs(x - center));
    for (int i = 0; i < 5; ++i) {
        float seed = 310.0 + 64.0 * float(i);
        float start = round((.11 + .135 * float(i) + hash(seed) * .11) * 63.0) / 63.0;
        float span = .21 + .15 * hash(seed + 1.0);
        float t = (y - start) / span;
        if (t < -.12 || t >= 1.0) {
            continue;
        }
        float side = i % 2 == 0 ? 1.0 : -1.0;
        vec2 local = p - vec2(channelX(start), start * height);
        float distanceToFork = 2.0;
        for (int j = -2; j <= 2; ++j) {
            float a = clamp(floor(t * 18.0) + float(j), 0.0, 17.0) / 18.0;
            float b = a + 1.0 / 18.0;
            distanceToFork = min(distanceToFork, segmentDistance(local,
                vec2(forkX(a, seed, side), a * span * height), vec2(forkX(b, seed, side), b * span * height)));
        }
        arc += discharge(distanceToFork, .003, aa, 2.0 * span * height / 18.0) * (1.0 - smoothstep(.0, 1.0, t)) * .61;
    }
    float pole = length(vec2(x, min(abs(y), abs(1.0-y)) * height));
    arc += vec3(.38, .64, 1) * (exp(-12.0 * pole) + exp(-50.0 * pole));
    float edge = 1.0 - smoothstep(.83, 1.0, max(abs(x), abs(UV.y * 2.0 - 1.0)));
    Color = vec4(arc * edge, Tint.a * texture(Image, UV).a);
}
