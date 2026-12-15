#version 450
layout(location=0) in vec3 Position;
layout(location=1) in vec2 Texcoord;
layout(location=2) in vec3 Second;
layout(location=3) in vec3 Third;
layout(location=4) in vec3 Fourth;
layout(location=6) in vec4 VertexColor;
layout(std140,set=0,binding=5) uniform GuiData { mat4 Projection; } engine_Gui;

layout(location=0) out vec4 UV01;
layout(location=1) out vec4 UV23;
layout(location=2) flat out vec4 Weights;
layout(location=3) out vec4 Tint;
layout(location=4) out vec3 MaskPosition;
layout(location=5) flat out vec4 GlyphBounds;

void main() {
    UV01 = vec4(Texcoord, Second.xy);
    UV23 = vec4(Third.xy, Fourth.xy);
    vec3 w = vec3(Second.z, Third.z, Fourth.z);
    Weights = vec4(w, max(0.0, 1.0 - w.x - w.y - w.z));
    GlyphBounds = vec4(Second.xy, Third.xy);
    Tint = VertexColor;
    // Screen pixels or world coordinates, interpolated before the perspective divide.
    MaskPosition = Position;
    gl_Position = engine_Gui.Projection * vec4(Position, 1.0);
}
