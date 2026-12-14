#version 450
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
} engine_UBO;
layout(push_constant) uniform Model { mat4 model; } engine_Model;

void main() {
    WorldNormal = transpose(inverse(mat3(engine_Model.model))) * Normal;
    gl_Position = engine_UBO.Projection * engine_UBO.View * engine_Model.model * vec4(Position, 1.0);
}
