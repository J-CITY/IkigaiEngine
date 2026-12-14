#define IKIGAI_CLUSTERED_LIGHTING
#include "grid.glsl"
layout(std430, set=0, binding=7) readonly buffer ClusterMasks {
    uint words[];
} engine_ClusterMasks;

struct LightCursor {
    uint offset;
    uint word;
    uint bits;
    bool fullLoop;
};

LightCursor clusterLights(vec3 world) {
    vec4 view = engine_UBO.View * vec4(world, 1.0);
    uvec4 grid = uvec4(engine_ClusterParams.Grid);
    float d = -view.z;
    if (grid.w == 0u || d < engine_ClusterParams.NearPlane || d > engine_ClusterParams.FarPlane) return LightCursor(0u, 0u, 0u, true);
    vec4 clip = engine_UBO.Projection * view;
    // A stage can render at a different resolution from the view used for dispatch.
    vec2 tile = (clip.xy / clip.w * 0.5 + 0.5) * engine_ClusterParams.Grid.xy;
    vec3 address = vec3(tile, log(d / engine_ClusterParams.NearPlane) * engine_ClusterParams.SliceScale);
    uvec3 cell = uvec3(clamp(address, vec3(0.0), vec3(grid.xyz) - 1.0));
    return LightCursor(maskOffset(cell), 0u, 0u, false);
}

int nextLight(inout LightCursor cursor) {
    if (cursor.fullLoop) {
        if (cursor.word >= engine_ClusterParams.LightCount) return -1;
        return int(cursor.word++);
    }
    while (cursor.bits == 0u) {
        if (cursor.word >= uint(engine_ClusterParams.Grid.w)) return -1;
        cursor.bits = engine_ClusterMasks.words[cursor.offset + cursor.word++];
    }
    int index = int(cursor.word - 1u) * 32 + findLSB(cursor.bits);
    cursor.bits &= cursor.bits - 1u;
    return index;
}
