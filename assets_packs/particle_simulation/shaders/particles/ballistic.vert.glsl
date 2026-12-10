#version 450
#include "ballistic.glsl"
#include "billboard.glsl"
void main() {
    Instance particle;
    if (evaluateParticle(uint(gl_InstanceIndex), particle)) {
        placeBillboard(particle.position.xyz, particle.velocity.xyz);
    } else {
        // All four corners of an expired instance fall outside the clip volume.
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        UV = vec2(0.0);
        Tint = vec4(0.0);
    }
}
