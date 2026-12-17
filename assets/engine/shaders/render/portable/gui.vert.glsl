#version 450
#include "guiProjection.glsl"
layout(location=0) in vec3 Position; layout(location=1) in vec2 Texcoord; layout(location=6) in vec4 VertexColor;
layout(location=0) out vec2 UV; layout(location=1) out vec4 Tint;
void main() { UV=Texcoord; Tint=VertexColor; gl_Position=GUI_PROJECTION*vec4(Position,1); }
