#version 450
#include "billboard.glsl"
struct Instance {
    vec4 position;
    vec4 velocity;
};
layout(std430, set=0, binding=0) readonly buffer InstanceData { Instance values[]; } instances;
void main() {
    Instance particle = instances.values[gl_InstanceIndex];
    placeBillboard(particle.position.xyz, particle.velocity.xyz);
}
