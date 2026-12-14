float lattice(vec2 cell) {
    vec3 p = fract(cell.xyx * vec3(.1031, .1030, .0973));
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float valueNoise(vec2 p) {
    vec2 cell = floor(p);
    vec2 t = fract(p);
    t = t * t * (3.0 - 2.0 * t);
    return mix(mix(lattice(cell), lattice(cell + vec2(1, 0)), t.x),
               mix(lattice(cell + vec2(0, 1)), lattice(cell + vec2(1, 1)), t.x), t.y);
}

float fbm(vec2 p) {
    float sum = 0.0;
    float weight = .54;
    for (int octave = 0; octave < 4; ++octave) {
        sum += weight * valueNoise(p);
        p = mat2(1.62, 1.23, -1.23, 1.62) * p + 17.1;
        weight *= .5;
    }
    return sum;
}
