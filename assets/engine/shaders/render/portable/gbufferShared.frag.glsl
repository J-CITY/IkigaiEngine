layout(std140,set=0,binding=0) uniform EngineUBO {
mat4 View; mat4 Projection; vec3 ViewPos; float Time;
vec2 ViewportSize; float FPS; int FrameCount;
} engine_UBO;
layout(std140,set=0,binding=3) uniform FrameData {
mat4 InvViewProjection; mat4 PreviousViewProjection; mat4 PreviousModel;
vec4 CameraParams; vec4 FrameState;
} engine_Frame;

layout(location=0) in vec2 UV; layout(location=1) in vec3 World;
layout(location=2) in mat3 TBN; layout(location=5) in vec4 PreviousClip;
#ifdef IKIGAI_GPU_MATERIALS
layout(location=8) flat in uint GpuMaterialId;
struct GpuMaterial { vec4 Albedo; vec4 UvTransform; vec4 Surface; uvec4 Textures; };
layout(std430,set=0,binding=61) readonly buffer GpuMaterials { GpuMaterial Rows[]; } engine_GpuMaterials;
layout(set=0,binding=62) uniform sampler2D engine_GpuMaterialTextures[128];
#else
layout(set=0,binding=8) uniform sampler2D u_AlbedoMap;
layout(set=0,binding=9) uniform sampler2D u_NormalMap;
layout(std140,set=0,binding=4) uniform Parameters {
vec4 u_Albedo; vec2 u_TextureTiling; vec2 u_TextureOffset;
float u_Metallic; float u_Roughness; bool u_EnableNormalMapping; float u_DecalChannels;
#ifdef IKIGAI_LIGHTMAP_UV
vec4 u_LightmapScaleOffset;
#endif
} data_UBO;
#endif
layout(location=1) out vec4 NormalOut;
layout(location=2) out vec4 AlbedoOut; layout(location=3) out vec4 RoughOut;
layout(location=0) out vec4 VelocityOut;
#include "../lib/pbrAlbedo.glsl"
#include "../lib/surfaceWeather.glsl"
void main() { surfaceCoverage(UV);
#ifdef IKIGAI_GPU_MATERIALS
GpuMaterial material=engine_GpuMaterials.Rows[GpuMaterialId];
vec2 uv=UV*material.UvTransform.xy+material.UvTransform.zw;
vec4 albedo=pbrLinearAlbedo(texture(engine_GpuMaterialTextures[nonuniformEXT(material.Textures.x)],uv),material.Albedo);
#else
vec2 uv=UV*data_UBO.u_TextureTiling+data_UBO.u_TextureOffset;
vec4 albedo=pbrLinearAlbedo(texture(u_AlbedoMap,uv),data_UBO.u_Albedo);
#endif
if(albedo.a<0.5) discard;
vec3 n=normalize(TBN[2]);
#ifdef IKIGAI_GPU_MATERIALS
if(material.Textures.z!=0u) n=normalize(TBN*(texture(engine_GpuMaterialTextures[nonuniformEXT(material.Textures.y)],uv).xyz*2-1));
#else
if(data_UBO.u_EnableNormalMapping) n=normalize(TBN*(texture(u_NormalMap,uv).xyz*2-1));
#endif
if(!gl_FrontFacing) n=-n;
#ifdef IKIGAI_GPU_MATERIALS
#define GBUFFER_METALLIC material.Surface.x
#define GBUFFER_ROUGHNESS material.Surface.y
#define GBUFFER_DECAL_CHANNELS material.Surface.z
#else
#define GBUFFER_METALLIC data_UBO.u_Metallic
#define GBUFFER_ROUGHNESS data_UBO.u_Roughness
#define GBUFFER_DECAL_CHANNELS data_UBO.u_DecalChannels
#endif
AlbedoOut=vec4(albedo.rgb,clamp(GBUFFER_METALLIC,0,1));
RoughOut=vec4(clamp(GBUFFER_ROUGHNESS,0.04,1),1,-(engine_UBO.View*vec4(World,1)).z,1);
surfaceWeather(AlbedoOut.rgb,RoughOut.r,n,World);
NormalOut=vec4(n,1.0+8.0*round(clamp(GBUFFER_DECAL_CHANNELS,0.0,7.0)));
vec2 previous=PreviousClip.xy/max(abs(PreviousClip.w),1e-5)*sign(PreviousClip.w)*0.5+0.5;
previous.y=mix(previous.y,1-previous.y,engine_Frame.CameraParams.w);
VelocityOut=vec4(engine_Frame.FrameState.x>0.5 ? gl_FragCoord.xy/engine_UBO.ViewportSize-previous-engine_Frame.FrameState.zw : vec2(0),0,1);
#ifdef IKIGAI_LIGHTMAP_UV
VelocityOut.zw = encodeLightmapUv(data_UBO.u_LightmapScaleOffset);
#endif
}
