#version 450
layout(location=0) in vec3 Position;
layout(location=1) in vec2 Texcoord;
layout(location=2) in vec3 EyeVector;
layout(location=3) in vec3 MaterialParams;
layout(location=4) in vec3 NextTexcoordWeight;
layout(location=6) in vec4 Surface;
layout(std140,set=0,binding=5) uniform GuiData { mat4 Projection; } engine_Gui;

layout(location=0) out vec2 UV;
layout(location=1) out vec3 World;
layout(location=2) flat out vec4 OrientationMode;
layout(location=3) out vec3 ToEye;
layout(location=4) flat out vec3 Material;
layout(location=5) out vec3 NextView;

void main() {
    UV = Texcoord;
    World = Position;
    OrientationMode = Surface;
    ToEye = EyeVector;
    Material = MaterialParams;
    NextView = NextTexcoordWeight;
    gl_Position = engine_Gui.Projection * vec4(Position, 1.0);
}
