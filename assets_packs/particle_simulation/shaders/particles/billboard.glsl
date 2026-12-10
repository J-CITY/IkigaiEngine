layout(location=0) in vec2 Corner;
layout(location=0) out vec2 UV;
layout(location=1) out vec4 Tint;
layout(std140, set=0, binding=2) uniform View {
    mat4 projection;
    vec4 right;
    vec4 up;
    vec4 forward;
    vec4 sizePivot;
    vec4 color;
    vec4 region;
} camera;
void placeBillboard(vec3 position, vec3 velocity) {
    vec3 right = camera.right.xyz;
    vec3 up = camera.up.xyz;
    vec3 projected = right*dot(right,velocity) + up*dot(up,velocity);
    if (camera.forward.w > 0.0 && dot(projected, projected) > 1e-12) {
        up = normalize(projected);
        right = normalize(cross(up, camera.forward.xyz));
    }
    vec2 offset = (Corner-camera.sizePivot.zw)*camera.sizePivot.xy;
    gl_Position = camera.projection * vec4(position + right*offset.x + up*offset.y, 1.0);
    UV = camera.region.xy + Corner*camera.region.zw;
    Tint = camera.color;
}
