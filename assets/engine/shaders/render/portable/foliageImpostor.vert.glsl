#version 450
#extension GL_GOOGLE_include_directive : require
layout(std140,set=0,binding=0) uniform EngineUBO {
    mat4 View; mat4 Projection; vec3 ViewPos; float Time;
    vec2 ViewportSize; float FPS; int FrameCount;
} engine_UBO;
layout(std140,set=0,binding=3) uniform FrameData {
    mat4 InvViewProjection; mat4 PreviousViewProjection; mat4 PreviousModel;
    vec4 CameraParams; vec4 FrameState;
} engine_Frame;
layout(push_constant) uniform Model { mat4 model; } engine_Model;
layout(location=0) in vec3 Center;
layout(location=1) in vec2 Corner;
layout(location=0) out vec2 UV;
layout(location=1) out vec3 World;
layout(location=2) out mat3 TBN;
layout(location=5) out vec4 PreviousClip;
layout(location=6) out float SurfaceShell;
#include "../lib/instances.glsl"
layout(set=0,binding=11) uniform sampler2D u_ViewTable;

float tableValue(int column, int row) {
    uvec4 bytes = uvec4(round(texelFetch(u_ViewTable, ivec2(column, row), 0) * 255.0));
    return uintBitsToFloat(bytes.x | (bytes.y << 8) | (bytes.z << 16) | (bytes.w << 24));
}

void main() {
    mat4 model = instanceModel();
    mat3 worldToLocal = inverse(mat3(model));
    vec3 ray = engine_UBO.ViewPos - (model * vec4(Center, 1)).xyz;
    if (abs(engine_UBO.Projection[3][3]) > 0.5)
        ray = transpose(mat3(engine_UBO.View)) * vec3(0, 0, 1);
    vec3 view = worldToLocal * ray;
    float pitch = atan(view.y, length(view.xz));
    ivec2 size = textureSize(u_ViewTable, 0);
    int ring = 0;
    float elevation = tableValue(0, 0);
    for (int i = 1; i < size.y; ++i) {
        float next = tableValue(0, i);
        if (abs(pitch-next) >= abs(pitch-elevation)) break;
        ring = i;
        elevation = next;
    }
    const float turn = 6.28318530718;
    int directions = (size.x - 2) / 8;
    float first = tableValue(1, ring);
    float azimuth = dot(view.xz, view.xz) > 1e-12 ? atan(view.x, view.z) : 0.0;
    float slot = mod(azimuth-first, turn) * float(directions) / turn;
    int index = int(ceil(slot - 0.5) + float(directions)) % directions;
    float yaw = first + turn * float(index) / float(directions);
    int col = 2 + 8 * index;
    float x = tableValue(col, ring) + Corner.x * tableValue(col+2, ring);
    float y = tableValue(col+1, ring) - Corner.y * tableValue(col+3, ring);
    vec3 right = vec3(cos(yaw), 0, -sin(yaw));
    vec3 up = vec3(-sin(yaw)*sin(elevation), cos(elevation), -cos(yaw)*sin(elevation));
    vec4 local = vec4(x*right + y*up, 1);
    UV = vec2(tableValue(col+4, ring), tableValue(col+5, ring))
       + Corner * vec2(tableValue(col+6, ring), tableValue(col+7, ring));
    mat3 n = transpose(worldToLocal);
    TBN = mat3(normalize(n[0]), normalize(-n[2]), normalize(n[1]));
    InstanceVariation = instanceVariation();
    SurfaceShell = 0.0;
    World = (model * local).xyz;
    if (engine_InstanceMeta.Parameters.z > 0.5) {
        vec3 current = relativeVertex(model, local, engine_UBO.ViewPos, vec3(0));
        vec3 prior = relativeVertex(instancePreviousModel(), local, engine_InstanceMeta.PreviousCamera.xyz, vec3(0));
        PreviousClip = engine_InstanceMeta.PreviousRelativeViewProjection * vec4(prior, 1);
        gl_Position = engine_UBO.Projection * vec4(mat3(engine_UBO.View) * current, 1);
    } else {
        PreviousClip = engine_Frame.PreviousViewProjection * instancePreviousModel() * local;
        gl_Position = engine_UBO.Projection * engine_UBO.View * vec4(World, 1);
    }
}
