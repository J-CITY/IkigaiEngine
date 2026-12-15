// Six GGX-filtered panoramas. Each row wraps through a one-texel horizontal gutter.
layout(std140,set=0,binding=5) uniform LocalLighting {
    vec4 Counts;
    vec4 Centers[4];
    vec4 Bounds[4];
    vec4 Parameters[4];
    vec4 Starts[16];
    vec4 Ends[16];
} engine_LocalLighting;
layout(set=0,binding=20) uniform sampler2D engine_Reflection0;
layout(set=0,binding=21) uniform sampler2D engine_Reflection1;
layout(set=0,binding=22) uniform sampler2D engine_Reflection2;
layout(set=0,binding=23) uniform sampler2D engine_Reflection3;

vec3 probeRadiance(sampler2D atlas,vec3 ray,float rough) {
    vec2 size=vec2(textureSize(atlas,0));
    float height=size.y/6.0;
    vec2 uv=vec2(0.5+atan(ray.z,abs(ray.x)+abs(ray.z)>1e-7?ray.x:1.0)/6.283185307,
                 acos(clamp(ray.y,-1.0,1.0))/3.141592654);
    uv=vec2(1.0+uv.x*(size.x-2.0),clamp(uv.y*height,0.5,height-0.5))/size;
    float level=clamp(rough,0.0,1.0)*5.0;
    vec4 a=textureLod(atlas,uv+vec2(0,floor(level)/6.0),0.0);
    vec4 b=textureLod(atlas,uv+vec2(0,ceil(level)/6.0),0.0);
    return mix(a.rgb*a.a,b.rgb*b.a,fract(level))*16.0;
}

vec3 localReflection(vec3 p,vec3 ray,float rough,vec3 global) {
    vec3 result=vec3(0);
    float remaining=1.0;
    // Higher priorities consume their coverage first. Within a priority group
    // normalize overlapping weights so coincident probes cannot double the energy.
    vec3 sum=vec3(0);
    float total=0.0;
    for(int i=0;i<int(engine_LocalLighting.Counts.x);++i) {
        vec4 bounds=engine_LocalLighting.Bounds[i];
        vec4 center=engine_LocalLighting.Centers[i];
        vec3 offset=p-center.xyz;
        vec3 edge=bounds.xyz-abs(offset);
        bool sphere=engine_LocalLighting.Parameters[i].x>0.5;
        float margin=sphere?bounds.x-length(offset):min(edge.x,min(edge.y,edge.z));
        if(margin>0.0) {
            float w=smoothstep(0.0,max(bounds.w,1e-5),margin);
            vec3 dir=ray;
            if(!sphere) {
                vec3 distances=(bounds.xyz-sign(ray)*offset)/max(abs(ray),vec3(1e-7));
                dir=normalize(offset+ray*min(distances.x,min(distances.y,distances.z)));
            }
            vec3 color;
            if(i==0) color=probeRadiance(engine_Reflection0,dir,rough);
            else if(i==1) color=probeRadiance(engine_Reflection1,dir,rough);
            else if(i==2) color=probeRadiance(engine_Reflection2,dir,rough);
            else color=probeRadiance(engine_Reflection3,dir,rough);
            sum+=color*center.w*w;
            total+=w;
        }
        if(i+1==int(engine_LocalLighting.Counts.x) ||
            engine_LocalLighting.Parameters[min(3,i+1)].y!=engine_LocalLighting.Parameters[i].y) {
            result+=remaining*sum/max(1.0,total);
            remaining*=1.0-min(1.0,total);
            if(remaining<=0.0) break;
            total=0.0;
            sum=vec3(0);
        }
    }
    return result+remaining*global;
}

// Approximate diffuse visibility by the solid angle of the nearest sphere
// along each segment. Use max occlusion to avoid dark seams at joints.
float capsuleVisibility(vec3 p,vec3 n) {
    float occlusion=0.0;
    for(int i=0;i<int(engine_LocalLighting.Counts.y);++i) {
        vec4 a=engine_LocalLighting.Starts[i];
        vec4 b=engine_LocalLighting.Ends[i];
        vec3 axis=b.xyz-a.xyz;
        float t=clamp(dot(p-a.xyz,axis)/max(dot(axis,axis),1e-8),0.0,1.0);
        vec3 delta=a.xyz+t*axis-p;
        float d=max(length(delta),1e-5);
        float angle=min(1.0,a.w/d);
        float facing=clamp(dot(n,delta)/d+0.5*angle,0.0,1.0);
        occlusion=max(occlusion,b.w*angle*angle*facing);
    }
    return 1.0-occlusion;
}
