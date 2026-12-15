layout(std140,set=0,binding=0) uniform EngineUBO {
    mat4 View; mat4 Projection; vec3 ViewPos; float Time;
    vec2 ViewportSize; float FPS; int FrameCount;
} engine_UBO;
layout(std140,set=0,binding=3) uniform FrameData {
    mat4 InvViewProjection; mat4 PreviousViewProjection; mat4 PreviousModel;
    vec4 CameraParams; vec4 FrameState;
} engine_Frame;
layout(location=0) in vec2 UV;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Depth;
layout(set=0,binding=9) uniform sampler2D Normals;

vec3 gtaoPosition(vec2 uv,float d) {
    uv.y=mix(uv.y,1.0-uv.y,engine_Frame.CameraParams.w);
    vec4 p=engine_Frame.InvViewProjection*vec4(uv*2.0-1.0,mix(d*2.0-1.0,d,engine_Frame.CameraParams.z),1);
    return (engine_UBO.View*vec4(p.xyz/p.w,1)).xyz;
}
vec3 gtaoNormal(vec2 uv) {
    return normalize(mat3(engine_UBO.View)*textureLod(Normals,uv,0.0).xyz);
}
