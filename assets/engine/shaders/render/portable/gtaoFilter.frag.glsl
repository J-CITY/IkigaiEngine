#version 450
#include "gtaoCommon.glsl"
layout(set=0,binding=10) uniform sampler2D RawAO;
void main() {
    float depth=textureLod(Depth,UV,0.0).r;
    if(depth>=0.999999) {Color=vec4(1);return;}
    vec3 p=gtaoPosition(UV,depth);
    vec3 n=gtaoNormal(UV);
    ivec2 size=textureSize(RawAO,0);
    vec2 coord=UV*vec2(size);
    float total=0.0;
    float result=0.0;
    for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        ivec2 pixel=ivec2(coord)+ivec2(x,y);
        if(any(lessThan(pixel,ivec2(0)))||any(greaterThanEqual(pixel,size)))continue;
        vec4 raw=texelFetch(RawAO,pixel,0);
        if(raw.y<=0.0)continue;
        vec2 delta=vec2(pixel)+0.5-coord;
        float w=exp2(-dot(delta,delta)-abs(raw.y+p.z)/max(0.005,-p.z*0.015));
        w*=pow(max(0.0,dot(n,gtaoNormal(raw.zw))),8.0);
        result+=w*raw.x;
        total+=w;
    }
    Color=vec4(vec3(total>0.0001?result/total:1.0),1);
}
