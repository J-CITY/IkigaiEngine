#version 450
layout(location=0) in vec4 UV01;
layout(location=1) in vec4 UV23;
layout(location=2) flat in vec4 Weights;
layout(location=3) in vec4 Color;
layout(set=0,binding=8) uniform sampler2D Image;
layout(set=0,binding=9) uniform sampler2D ImageB;
layout(set=0,binding=10) uniform sampler2D ImageC;
layout(set=0,binding=11) uniform sampler2D ImageD;
layout(location=0) out vec4 Result;
void main() {
    // A negative U marks a cell outside the corresponding trimmed image.
    // Mix premultiplied samples before compositing the slot once.
    vec4 sum = vec4(0.0);
    if (UV01.x >= 0.0) sum += Weights.x * texture(Image, UV01.xy);
    if (UV01.z >= 0.0) sum += Weights.y * texture(ImageB, UV01.zw);
    if (UV23.x >= 0.0) sum += Weights.z * texture(ImageC, UV23.xy);
    if (UV23.z >= 0.0) sum += Weights.w * texture(ImageD, UV23.zw);
    Result = sum * Color;
}
