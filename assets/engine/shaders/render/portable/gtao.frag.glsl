#version 450
#include "gtaoCommon.glsl"
layout(set=0,binding=10) uniform sampler2D HalfDepth;
layout(std140,set=0,binding=4) uniform Parameters {
    float Radius; int Slices; int Steps; float Strength;
} data_UBO;
const float PI=3.141592654;

// Evaluate both horizons in each view-aligned slice. Fade distant occluders
// towards the surface tangent before integrating the cosine-weighted arc.
float horizon(vec2 center,vec3 p,vec3 n,vec3 view,vec2 offset,float base,int steps,float phase,float radius) {
    float maximum=base;
    vec2 size=vec2(textureSize(Depth,0));
    for(int j=0;j<steps;++j) {
        float t=(float(j)+phase)/float(steps);
        vec2 delta=offset*t*t;
        vec2 uv=center+delta;
        if(any(lessThan(uv,vec2(0))) || any(greaterThanEqual(uv,vec2(1)))) break;
        float d;
        if(length(delta*size)>6.0) {
            vec3 nearest=textureLod(HalfDepth,uv,0.0).xyz;
            d=nearest.x;
            uv=nearest.yz;
        } else {
            uv=(floor(uv*size)+0.5)/size;
            d=textureLod(Depth,uv,0.0).r;
        }
        if(d>=0.999999) continue;
        vec3 sampleDelta=gtaoPosition(uv,d)-p;
        // A snapped sample usually falls slightly outside this slice. Reject
        // coplanar samples before the angle test, especially on grazing floors.
        if(dot(n,sampleDelta)<=max(0.001*radius,abs(p.z)*0.00003)) continue;
        float dist=length(sampleDelta);
        if(dist<0.0001 || dist>=radius) continue;
        float cosine=dot(sampleDelta,view)/dist;
        maximum=max(maximum,mix(cosine,base,smoothstep(radius*0.35,radius,dist)));
    }
    return acos(clamp(maximum,-1.0,1.0));
}
void main() {
    vec2 size=vec2(textureSize(Depth,0));
    vec2 center=(floor(UV*size)+0.5)/size;
    float d=textureLod(Depth,center,0.0).r;
    if(d>=0.999999) { Color=vec4(1,0,0,0); return; }
    vec3 p=gtaoPosition(center,d);
    vec3 n=gtaoNormal(center);
    bool ortho=abs(engine_UBO.Projection[3][3])>0.5;
    vec3 view=ortho?vec3(0,0,1):normalize(-p);
    float radius=max(0.001,data_UBO.Radius);
    vec2 extent=0.5*radius*vec2(engine_UBO.Projection[0][0],engine_UBO.Projection[1][1])/(ortho?1.0:max(0.001,-p.z));
    extent.y*=1.0-2.0*engine_Frame.CameraParams.w;
    int slices=clamp(data_UBO.Slices,1,8);
    int steps=clamp(data_UBO.Steps,1,8);
    float noise=fract(52.982*fract(dot(floor(gl_FragCoord.xy),vec2(0.06711056,0.00583715))));
    float sum=0.0;
    float openSum=0.0;
    for(int i=0;i<slices;++i) {
        float phi=PI*(float(i)+noise)/float(slices);
        vec3 dir=vec3(cos(phi),sin(phi),0);
        vec3 tangent=normalize(dir-dot(dir,view)*view);
        vec2 projected=vec2(dot(n,view),dot(n,tangent));
        float scale=length(projected);
        if(scale<0.0001) continue;
        float angle=atan(projected.y,max(projected.x,0.0001));
        float phase=0.5+0.5*fract(noise+float(i)*0.618034);
        vec2 offset=extent*dir.xy;
        float h0=-horizon(center,p,n,view,-offset,cos(angle-PI*0.5),steps,phase,radius);
        float h1=horizon(center,p,n,view,offset,cos(angle+PI*0.5),steps,phase,radius);
        openSum+=scale*(cos(angle)+angle*sin(angle));
        sum+=0.25*scale*(2.0*cos(angle)+2.0*(h0+h1)*sin(angle)-cos(2.0*h0-angle)-cos(2.0*h1-angle));
    }
    float ao=openSum>0.0001?clamp(sum/openSum,0.0,1.0):1.0;
    Color=vec4(pow(ao,max(0.001,data_UBO.Strength)),-p.z,center);
}
