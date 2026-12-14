#include "../lib/rasterLights.glsl"
layout(std140, set=0, binding=32) uniform ClusterParams {
    vec4 Grid;  // tiles X/Y, depth slices, 32-bit words per cell
    float NearPlane;
    float FarPlane;
    uint LightCount;
    float SliceScale;
} engine_ClusterParams;

bool boundedLight(Light light) {
    return (light.type == 0 || light.type == 2) && light.radius > 0.0 && !isinf(light.radius);
}

uint maskOffset(uvec3 cell) {
    uvec4 grid = uvec4(engine_ClusterParams.Grid);
    return (cell.x + grid.x * (cell.y + grid.y * cell.z)) * grid.w;
}
