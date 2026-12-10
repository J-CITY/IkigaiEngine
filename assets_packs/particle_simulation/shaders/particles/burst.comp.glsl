#version 450
layout(local_size_x = 64) in;

#include "ballistic.glsl"
layout(std430, set=0, binding=0) writeonly buffer InstanceData { Instance values[]; } instances;
layout(std430, set=0, binding=1) buffer DrawArguments {
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int vertexOffset;
    uint firstInstance;
} args;
void main() {
    uint slot = gl_GlobalInvocationID.x;
    Instance particle;
    if (slot < sim.counts.x && evaluateParticle(slot, particle)) {
        instances.values[atomicAdd(args.instanceCount, 1u)] = particle;
    }
}
