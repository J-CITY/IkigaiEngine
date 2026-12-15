#version 450
layout(location=0) in vec2 UV;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Depth;

// Explicit depth pyramid. Keep the nearest surface at discontinuities.
// Record its source UV to avoid shifting a sample to the cell centre.
void main() {
    ivec2 size=textureSize(Depth,0);
    ivec2 base=ivec2(floor(UV*vec2(size)-0.5));
    vec3 nearest=vec3(1.0);
    for(int y=0;y<2;++y) for(int x=0;x<2;++x) {
        ivec2 coord=clamp(base+ivec2(x,y),ivec2(0),size-1);
        float d=texelFetch(Depth,coord,0).r;
        if(d<nearest.x) nearest=vec3(d,(vec2(coord)+0.5)/vec2(size));
    }
    Color=vec4(nearest,1);
}
