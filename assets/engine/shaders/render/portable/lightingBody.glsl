#include "../lib/thinSurface.glsl"
#include "../lib/cloudShadow.glsl"

layout(std140,set=0,binding=3) uniform FrameData {
mat4 InvViewProjection; mat4 PreviousViewProjection; mat4 PreviousModel;
vec4 CameraParams; vec4 FrameState;
} engine_Frame;

layout(std140,set=0,binding=5) uniform ShadowData {
mat4 Matrices[11]; vec4 CascadeSplits; vec4 LightIndices;
vec4 PointPositionRange; vec4 Settings;
vec4 CascadeFilter; vec4 Penumbra; vec4 ShadowPages[16];
} engine_ShadowData;
layout(location=0) in vec2 UV;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Depth;
layout(set=0,binding=9) uniform sampler2D Normals;
layout(set=0,binding=10) uniform sampler2D Albedo;
layout(set=0,binding=11) uniform sampler2D Roughness;
layout(set=0,binding=12) uniform sampler2D AO;
layout(set=0,binding=13) uniform sampler2D ScreenShadow;
layout(set=0,binding=14) uniform sampler2D DirectionalShadow;
layout(set=0,binding=15) uniform sampler2D SpotShadow;
layout(set=0,binding=16) uniform sampler2D PointShadow;
layout(std140,set=0,binding=4) uniform Parameters { vec3 Ambient; vec3 Background; } data_UBO;

bool inside(vec2 uv) { return all(greaterThanEqual(uv,vec2(0))) && all(lessThanEqual(uv,vec2(1))); }
vec3 worldPosition(vec2 uv,float depth) {
uv.y=mix(uv.y,1-uv.y,engine_Frame.CameraParams.w);
vec4 h=engine_Frame.InvViewProjection*vec4(uv*2.0-1.0,mix(depth*2.0-1.0,depth,engine_Frame.CameraParams.z),1);
return h.xyz/max(abs(h.w),1e-6)*sign(h.w);
}
vec3 projectWorld(vec3 p) {
vec4 h=engine_UBO.Projection*engine_UBO.View*vec4(p,1);
vec2 uv=h.xy/max(h.w,1e-6)*0.5+0.5;
uv.y=mix(uv.y,1-uv.y,engine_Frame.CameraParams.w); return vec3(uv,h.w);
}
float viewDepth(vec3 p) { return -(engine_UBO.View*vec4(p,1)).z; }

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
#define IKIGAI_SHADOW engine_ShadowData
#include "../lib/cascadedShadow.glsl"
#undef IKIGAI_SHADOW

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

#include "../lib/rectLight.glsl"
void main() {
#ifdef IKIGAI_MATERIAL_OPTICS
Scattered=vec4(0);
#endif
float d=texture(Depth,UV).r; if(d>=0.999999) { Color=vec4(data_UBO.Background,1); return; }
vec3 p=worldPosition(UV,d),n=normalize(texture(Normals,UV).xyz);
vec4 a=texture(Albedo,UV); float rough=texture(Roughness,UV).r;
vec3 v=normalize(engine_UBO.ViewPos-p),result=a.rgb*data_UBO.Ambient*(texture(AO,UV).r*texture(Roughness,UV).g);
#ifdef IKIGAI_MATERIAL_OPTICS
ivec2 pixel=ivec2(gl_FragCoord.xy);
int model=surfaceModel(texelFetch(Normals,pixel,0).w);
vec3 parameters=vec3(texelFetch(MotionParameters,pixel,0).zw,texelFetch(Roughness,pixel,0).w);
vec3 scatter=vec3(0);
if(model==SUBSURFACE) {
    scatter=result;
    result=vec3(0);
}
if(model==TOON) result+=toonRim(a.rgb,n,v,parameters);
#endif
#ifdef IKIGAI_CLUSTERED_LIGHTING
LightCursor cursor = clusterLights(p);
for (int i = nextLight(cursor); i >= 0; i = nextLight(cursor)) {
#else
for(int i=0;i<engine_Lights.lights.length();++i) {
#endif
Light light=engine_Lights.lights[i];
if(light.type==3 || light.type==4) {
bool affected=light.type==3 ? all(lessThanEqual(abs(p-light.pos),abs(vec3(light.constant,light.linear,light.quadratic)))) : distance(p,light.pos)<=light.constant;
if(affected) {
vec3 ambient=a.rgb*light.color*light.intensity*(texture(AO,UV).r*texture(Roughness,UV).g);
#ifdef IKIGAI_MATERIAL_OPTICS
if(model==SUBSURFACE) scatter+=ambient; else
#endif
result+=ambient;
}
continue;
}
if (light.type == RECT_LIGHT) {
    result += rectLighting(light, p, n, v, a, rough);
    continue;
}
if(light.type<0||light.type>2) continue;
vec3 delta=light.pos-p; float distance=max(length(delta),1e-4);
vec3 l=light.type==1?normalize(-light.forward):delta/distance;
float attenuation=light.type==1?1:1/max(light.constant+light.linear*distance+light.quadratic*distance*distance,1e-4);
#ifdef IKIGAI_CLUSTERED_LIGHTING
if (engine_ClusterParams.Grid.z > 0.0 && boundedLight(light)) {
    if (distance >= light.radius) continue;
    attenuation *= 1.0 - smoothstep(0.9 * light.radius, light.radius, distance);
}
#endif
if(light.type==2) {float outer=cos(radians(light.outerCutoff)),inner=cos(radians(light.cutoff)); attenuation*=clamp((dot(-l,normalize(light.forward))-outer)/max(inner-outer,1e-4),0,1);}
vec3 h=normalize(l+v),f0=mix(vec3(0.04),a.rgb,a.a);
float nl=max(dot(n,l),0),nv=max(dot(n,v),0),nh=max(dot(n,h),0),hv=max(dot(h,v),0);
float alpha=rough*rough,alpha2=alpha*alpha,denom=nh*nh*(alpha2-1)+1;
float distribution=alpha2/max(3.14159265*denom*denom,1e-5);
float k=(rough+1)*(rough+1)/8;
float geometry=(nv/max(nv*(1-k)+k,1e-5))*(nl/max(nl*(1-k)+k,1e-5));
vec3 fresnel=f0+(1-f0)*pow(1-hv,5);
vec3 spec=distribution*geometry*fresnel/max(4*nv*nl,1e-5);
float shadow=shadowFor(i,p,n);
if(light.type==1 && environmentIsSunLight(i)) shadow*=environmentCloudShadow(p,l);
if(light.type==1) shadow*=texture(ScreenShadow,UV).r;
vec3 transmitted=thinSurfaceLight(a.rgb,a.a,clamp(1-texture(Roughness,UV).a,0,1),n,v,l);
#ifdef IKIGAI_MATERIAL_OPTICS
vec3 incident=environmentSurfaceLight(p,light.type,i,light.color*light.intensity)*attenuation*shadow;
result+=surfaceLighting(model,parameters,a,rough,n,v,l,fresnel,spec,transmitted,incident,scatter);
#else
result+=(((1-fresnel)*a.rgb*(1-a.a)/3.14159265+spec)*nl+transmitted)*environmentSurfaceLight(p,light.type,i,light.color*light.intensity)*attenuation*shadow;
#endif
}
#ifdef IKIGAI_MATERIAL_OPTICS
if(model==SUBSURFACE) Scattered=vec4(max(scatter,vec3(0)),parameters.y);
if(model==CLEAR_COAT && environmentEnabled()) {
    result+=coatSky(n,v,parameters.xy,environmentSky(reflect(-v,n)));
}
#endif
Color=vec4(max(result,vec3(0)),1);
}
