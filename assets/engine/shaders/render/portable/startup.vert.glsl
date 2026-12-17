#version 450
#ifdef IKIGAI_XR_MULTIVIEW
#extension GL_EXT_multiview : require
#endif
layout(location=0) in vec3 Position;
layout(location=2) in vec3 Normal;
layout(location=0) out vec3 WorldNormal;

layout(std140,set=0,binding=0) uniform EngineUBO {
    mat4 View;
    mat4 Projection;
    vec3 ViewPos;
    float Time;
    vec2 ViewportSize;
    float FPS;
    int FrameCount;
#ifdef IKIGAI_XR_MULTIVIEW
    mat4 RightViewProjection;
#endif
} engine_UBO;
layout(push_constant) uniform Model { mat4 model; } engine_Model;

void main() {
    WorldNormal = transpose(inverse(mat3(engine_Model.model))) * Normal;
    mat4 viewProjection = engine_UBO.Projection * engine_UBO.View;
#ifdef IKIGAI_XR_MULTIVIEW
    if (gl_ViewIndex == 1) viewProjection = engine_UBO.RightViewProjection;
#endif
    gl_Position = viewProjection * engine_Model.model * vec4(Position, 1.0);
}
