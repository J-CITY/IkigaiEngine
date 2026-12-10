struct Instance {
    vec4 position;
    vec4 velocity;
};
layout(std140, set=0, binding=3) uniform Simulation {
    mat4 birth;
    vec4 accelerationAge;
    vec4 offsetRadius;
    vec4 ranges;
    uvec4 counts;
} sim;

uint hashBits(uint value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    return value ^ (value >> 16);
}
float sample01(uint key) {
    return float(hashBits(key) >> 8) * (1.0 / 16777216.0);
}
bool evaluateParticle(uint slot, out Instance particle) {
    uint key = slot ^ sim.counts.y;
    // Ordered lifetime strata keep the final death time knowable to the scene clock.
    float fraction = (float(slot) + sample01(key)) / float(sim.counts.x);
    precise float lifetime = sim.ranges.x + (sim.ranges.y - sim.ranges.x) * fraction;
    float age = sim.accelerationAge.w;
    if (age >= lifetime) return false;
    float azimuth = 6.28318530718 * sample01(key ^ 0x81c4a529u);
    float y = 2.0 * sample01(key ^ 0x29bdf451u) - 1.0;
    float ring = sqrt(max(0.0, 1.0 - y*y));
    vec3 direction = vec3(ring*cos(azimuth), y, ring*sin(azimuth));
    float radius = sim.offsetRadius.w;
    if (sim.counts.z == 0u) radius *= pow(sample01(key ^ 0xe39c6721u), 1.0/3.0);
    vec3 origin = (sim.birth * vec4(sim.offsetRadius.xyz + direction*radius, 1.0)).xyz;
    vec3 velocity = mat3(sim.birth) * direction * mix(sim.ranges.z, sim.ranges.w, sample01(key ^ 0x601d3bcfu));
    vec3 acceleration = sim.accelerationAge.xyz;
    // Closed form of velocity += acceleration * step, followed by position += velocity * step.
    particle.position = vec4(origin + velocity*age + acceleration*(0.5*age*(age+1.0/60.0)), 1.0);
    particle.velocity = vec4(velocity + acceleration*age, 0.0);
    return true;
}
