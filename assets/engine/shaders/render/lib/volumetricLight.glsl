#ifdef IKIGAI_WEATHER_SUN
#include "environment.glsl"
#endif
layout(std140,set=0,binding=0) uniform EngineUBO {
mat4 View; mat4 Projection; vec3 ViewPos; float Time;
vec2 ViewportSize; float FPS; int FrameCount;
} engine_UBO;
layout(std140,set=0,binding=3) uniform FrameData {
mat4 InvViewProjection; mat4 PreviousViewProjection; mat4 PreviousModel;
vec4 CameraParams; vec4 FrameState;
} engine_Frame;
struct Light { vec3 pos; float cutoff; vec3 forward; float outerCutoff;
vec3 color; float constant; int type; float linear; float quadratic; float intensity;
float radius; float padding0; float padding1; float padding2; };
layout(std430,set=0,binding=1) readonly buffer Lights { Light lights[]; } engine_Lights;
layout(std140,set=0,binding=5) uniform ShadowData {
mat4 Matrices[11]; vec4 CascadeSplits; vec4 LightIndices;
vec4 PointPositionRange; vec4 Settings;
vec4 CascadeFilter; vec4 Penumbra; vec4 ShadowPages[16];
} engine_ShadowData;
layout(location=0) in vec2 UV;
layout(location=0) out vec4 Color;
layout(set=0,binding=9) uniform sampler2D Depth;
layout(set=0,binding=10) uniform sampler2D DirectionalShadow;
#ifndef IKIGAI_WEATHER_SUN
layout(set=0,binding=8) uniform sampler2D Scene;
layout(set=0,binding=11) uniform sampler2D SpotShadow;
layout(set=0,binding=12) uniform sampler2D PointShadow;
#endif
layout(std140,set=0,binding=4) uniform Parameters { float MaxDistance; float Density; float Anisotropy; float Strength; int Samples; } data_UBO;

vec3 worldPosition(vec2 uv,float depth) {
uv.y=mix(uv.y,1-uv.y,engine_Frame.CameraParams.w);
vec4 h=engine_Frame.InvViewProjection*vec4(uv*2.0-1.0,mix(depth*2.0-1.0,depth,engine_Frame.CameraParams.z),1);
return h.xyz/max(abs(h.w),1e-6)*sign(h.w);
}
#define IKIGAI_SHADOW engine_ShadowData
#include "cascadedShadow.glsl"
#undef IKIGAI_SHADOW

#ifndef IKIGAI_WEATHER_SUN
bool inside(vec2 uv) { return all(greaterThanEqual(uv,vec2(0))) && all(lessThanEqual(uv,vec2(1))); }

float shadowPCF(int matrixIndex,vec3 p,sampler2D atlas,vec2 tile,vec2 grid) {
vec4 h=engine_ShadowData.Matrices[matrixIndex]*vec4(p,1);
if(h.w<=0) return 1;
vec3 ndc=h.xyz/h.w; vec2 localUV=ndc.xy*0.5+0.5;
localUV.y=mix(localUV.y,1-localUV.y,engine_Frame.CameraParams.w);
float depth=mix(ndc.z*0.5+0.5,ndc.z,engine_Frame.CameraParams.z);
if(!inside(localUV)||depth<0||depth>1) return 1;
vec2 texel=1.0/vec2(textureSize(atlas,0)); vec2 uv=(localUV+tile)/grid;
vec2 low=tile/grid+texel*0.5,high=(tile+1)/grid-texel*0.5;
float visibility=0;
for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) visibility+=step(depth-engine_ShadowData.Settings.x,texture(atlas,clamp(uv+vec2(x,y)*texel,low,high)).r);
return visibility/9;
}
float shadowFor(int index,vec3 p,vec3 n) {
if(index==int(engine_ShadowData.LightIndices.x)) {
return directionalVisibility(p,n);
}
if(index==int(engine_ShadowData.LightIndices.y)) return shadowPCF(4,p,SpotShadow,vec2(0),vec2(1));
if(index==int(engine_ShadowData.LightIndices.z)) {
vec3 v=p-engine_ShadowData.PointPositionRange.xyz,a=abs(v); int face;
if(a.x>=a.y&&a.x>=a.z) face=v.x>=0?0:1;
else if(a.y>=a.z) face=v.y>=0?2:3;
else face=v.z>=0?4:5;
return shadowPCF(5+face,p,PointShadow,vec2(face%3,face/3),vec2(3,2));
} return 1;
}
#endif

void main() {
    float strength = data_UBO.Strength;
    float jitter = 0.5;
#ifdef IKIGAI_WEATHER_SUN
    Color = vec4(0, 0, 0, 1);
    strength *= engine_Environment.FogCount.y;
    if (strength <= 0.0 || !environmentEnabled()) return;
    // Keep the noise stationary on sky pixels, which have no opaque velocity.
    jitter = fract(52.982 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))));
#else
    Color = texture(Scene, UV);
#endif
    int index = int(engine_ShadowData.LightIndices.x);
    if (index < 0 || index >= engine_Lights.lights.length()) return;
    Light light = engine_Lights.lights[index];
    vec3 sun = normalize(-light.forward);
    vec3 radiance = light.color * light.intensity;
    float depth = texture(Depth, UV).r;
    vec3 ray = worldPosition(UV, min(depth, 0.99999)) - engine_UBO.ViewPos;
    float distance = min(length(ray), data_UBO.MaxDistance);
    ray = normalize(ray);
    float cosine = dot(ray, sun);
#ifdef IKIGAI_WEATHER_SUN
    if (!environmentIsSunLight(index) || light.intensity <= 0.0) return;
    distance = min(distance, engine_ShadowData.CascadeSplits.w);
    strength *= smoothstep(0.48, 0.85, cosine);
    if (strength <= 0.0) return;
    radiance = environmentSurfaceLight(engine_UBO.ViewPos, light.type, index, radiance);
    // A little skylight fills the sunlit mist. Keep the warm direct color
    // when the sun is low enough for the atmosphere to redden the whole sky.
    float daylight = smoothstep(0.06, 0.28, sun.y);
    float luminance = dot(radiance, vec3(0.2126, 0.7152, 0.0722));
    radiance = mix(radiance, vec3(luminance), 0.55 * daylight);
#endif
    float g = clamp(data_UBO.Anisotropy, -0.9, 0.9);
    float phase = (1.0 - g*g) / (12.5663706 * pow(max(1.0 + g*g - 2.0*g*cosine, 1e-4), 1.5));
    int count = clamp(data_UBO.Samples, 1, 64);
    float stepLength = distance / float(count);
    float scattering = 0.0;
    for (int i = 0; i < count; ++i) {
        float t = (float(i) + jitter) * stepLength;
        vec3 position = engine_UBO.ViewPos + ray * t;
#ifdef IKIGAI_WEATHER_SUN
        float visibility = directionalVisibility(position, vec3(0));
#else
        float visibility = shadowFor(index, position, vec3(0));
#endif
        scattering += visibility * exp(-data_UBO.Density * t);
    }
    Color.rgb += scattering * stepLength * data_UBO.Density * phase * radiance * strength;
}
