#version 450
#extension GL_GOOGLE_include_directive : require
#include "../lib/rasterLights.glsl"

layout(location=0) in vec3 WorldNormal;
layout(location=0) out vec4 Color;
layout(std140,set=0,binding=4) uniform Parameters { vec4 u_Albedo; } data_UBO;

void main() {
    vec3 normal = normalize(WorldNormal);
    vec3 lighting = vec3(0.0);
    for (int i = 0; i < engine_Lights.lights.length(); ++i) {
        Light light = engine_Lights.lights[i];
        if (light.type == 1) {
            lighting += light.color * light.intensity * max(dot(normal, normalize(-light.forward)), 0.0);
        } else if (light.type == 3) {
            lighting += light.color * light.intensity;
        }
    }
    Color = vec4(data_UBO.u_Albedo.rgb * lighting, data_UBO.u_Albedo.a);
}
