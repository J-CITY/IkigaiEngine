#ifndef IKIGAI_SURFACE_WEATHER_GLSL
#define IKIGAI_SURFACE_WEATHER_GLSL
#include "environment.glsl"
// Fragment counterpart of SurfaceState; vertex-only helpers live in deformation.glsl.
layout(std140,set=0,binding=41) uniform SurfaceState {
    vec4 Parameters; vec4 Shape; vec4 Fur; vec4 Pivot;
} engine_Surface;
layout(std140,set=0,binding=47) uniform SurfaceWeatherState {
    vec4 Grid; // origin xz, cell size, enabled
    vec4 Projection; // precipitation slope xz, reference height, grid dimension
    vec4 Cells[256]; // first-hit height, wetness, snow, known
    vec4 TrackGrid; // XZ origin, reciprocal cell size, active stamps
    uvec4 TrackTiles[256]; // 16 one-based indices per tile
    vec4 TrackStartRadius[192];
    vec4 TrackEndStrength[192];
} engine_SurfaceWeather;
layout(location=6) in float SurfaceShell;
layout(location=7) in vec4 InstanceVariation;
float surfaceNoise(vec2 p) { return fract(sin(dot(floor(p),vec2(127.1,311.7)))*43758.5453); }
void surfaceCoverage(vec2 uv) {
    float dither=fract(52.9829189*fract(dot(floor(gl_FragCoord.xy),vec2(.06711056,.00583715))));
    if (InstanceVariation.w < 1.0 && dither >= InstanceVariation.w) discard;
    if(engine_Surface.Fur.w>.5 && engine_Surface.Parameters.x>.5 && engine_Surface.Parameters.x<1.5) {
        float width=mix(.43,.025,smoothstep(.1,1,uv.y));
        if(abs(uv.x-.5)>width) discard;
    }
    if(engine_Surface.Fur.w>.5 && engine_Surface.Parameters.x>1.5 && engine_Surface.Parameters.x<2.5) {
        if(length((uv-.5)*2)>1) discard;
    }
    if(engine_Surface.Parameters.x>2.5 && SurfaceShell>.001) {
        float strand=surfaceNoise(uv*350);
        if(strand>engine_Surface.Fur.z*(1-SurfaceShell*.75)) discard;
    }
}
vec3 surfaceWeatherCell(ivec2 index,vec3 world) {
    int dimension=int(engine_SurfaceWeather.Projection.w);
    index=clamp(index,ivec2(0),ivec2(dimension-1));
    vec4 cell=engine_SurfaceWeather.Cells[index.y*dimension+index.x];
    float exposure=cell.w*smoothstep(cell.x-.25,cell.x-.05,world.y);
    return vec3(cell.yz,exposure);
}
vec2 surfaceWeatherAmount(vec3 world) {
    vec2 global=engine_Environment.WeatherState.zw;
    if(engine_SurfaceWeather.Grid.w<.5) return global;
    vec2 projected=world.xz+engine_SurfaceWeather.Projection.xy*(world.y-engine_SurfaceWeather.Projection.z);
    vec2 coordinate=(projected-engine_SurfaceWeather.Grid.xy)/engine_SurfaceWeather.Grid.z-.5;
    float dimension=engine_SurfaceWeather.Projection.w;
    float border=min(min(coordinate.x,coordinate.y),min(dimension-1-coordinate.x,dimension-1-coordinate.y));
    if(border<=0) return global;
    ivec2 index=ivec2(floor(coordinate));
    vec2 blend=fract(coordinate);
    vec3 a=surfaceWeatherCell(index,world),b=surfaceWeatherCell(index+ivec2(1,0),world);
    vec3 c=surfaceWeatherCell(index+ivec2(0,1),world),d=surfaceWeatherCell(index+ivec2(1,1),world);
    // Conservatively close shelter edges instead of blending rain through a roof.
    float exposure=min(min(a.z,b.z),min(c.z,d.z));
    vec2 amount=mix(mix(a.xy,b.xy,blend.x),mix(c.xy,d.xy,blend.x),blend.y)*exposure;
    return mix(global,amount,smoothstep(0,1,border));
}
// World-space value noise and its analytic XZ gradient form a procedural bump map.
vec3 snowGrain(vec2 p) {
    vec2 cell=floor(p),f=fract(p),u=f*f*(3.0-2.0*f);
    float a=surfaceNoise(cell),b=surfaceNoise(cell+vec2(1,0));
    float c=surfaceNoise(cell+vec2(0,1)),d=surfaceNoise(cell+vec2(1,1));
    float value=mix(mix(a,b,u.x),mix(c,d,u.x),u.y);
    vec2 gradient=vec2(mix(b-a,d-c,u.y),mix(c-a,d-b,u.x))*6.0*f*(1.0-f);
    return vec3(value,gradient);
}
float surfaceTrack(vec3 world) {
    vec4 grid=engine_SurfaceWeather.TrackGrid;
    if(grid.w<.5) return 0.0;
    vec2 tile=(world.xz-grid.xy)*grid.z;
    if(any(lessThan(tile,vec2(0))) || any(greaterThanEqual(tile,vec2(16)))) return 0.0;
    uvec4 packedIds=engine_SurfaceWeather.TrackTiles[int(tile.y)*16+int(tile.x)];
    float strength=0.0;
    for(int slot=0;slot<16;++slot) {
        int index=int((packedIds[slot/4]>>uint(8*(slot%4)))&255u)-1;
        if(index<0) break;
        vec4 a=engine_SurfaceWeather.TrackStartRadius[index],b=engine_SurfaceWeather.TrackEndStrength[index];
        vec3 axis=b.xyz-a.xyz;
        float t=clamp(dot(world.xz-a.xz,axis.xz)/max(dot(axis.xz,axis.xz),.000001),0.0,1.0);
        vec3 delta=world-(a.xyz+t*axis);
        float footprint=1.0-smoothstep(.65,1.0,length(delta.xz)/a.w);
        float contact=1.0-smoothstep(.03,.1,abs(delta.y));
        strength=max(strength,footprint*contact*b.w);
    }
    vec2 edge=min(tile,vec2(16)-tile);
    return strength*smoothstep(0.0,.5,min(edge.x,edge.y));
}
void surfaceWeather(inout vec3 color,inout float roughness,inout vec3 normal,vec3 world) {
    color*=InstanceVariation.rgb;
    if(!environmentEnabled()) return;
    float response=engine_Surface.Shape.w;
    vec2 amount=surfaceWeatherAmount(world);
    float wet=amount.x*response;
    float upward=response*smoothstep(.25,.85,normal.y);
    float snow=amount.y*upward;
    float track=0.0;
    if(upward>0.0 && (snow>0.0 || engine_Environment.Snow.y>0.0)) track=surfaceTrack(world);
    vec3 tint=vec3(.82,.88,.95);
    if(engine_Environment.Snow.x>.5 && snow>0.0) {
        vec3 grain=snowGrain(world.xz*7.0);
        float variation=snowGrain(world.xz*.75).x;
        // Preserve the two endpoints, bare ground and full cover.
        snow+=snow*(1.0-snow)*(variation-.5)*1.8;
        tint*=.92+.16*grain.x;
        normal=normalize(normal-vec3(grain.y,0,grain.z)*(.14*snow*(1.0-track)));
    }
    snow*=1.0-.8*track;
    color=mix(color,color*.65,wet);
    roughness=mix(roughness,max(.06,roughness*.3),wet);
    color*=1.0-.4*track*upward*engine_Environment.Snow.y;
    color=mix(color,tint,snow);
    roughness=mix(roughness,.85-.25*track,snow);
    if(engine_Surface.Parameters.x>2.5) color*=mix(.45,1,SurfaceShell);
}
#endif
