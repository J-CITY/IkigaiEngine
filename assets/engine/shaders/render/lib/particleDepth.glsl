// Compare distances along the view axis, in world units, for either projection.
float particleDepthFade(vec2 screenUV, float depth, vec3 particleWorld, float fadeDistance) {
    if (fadeDistance <= 0.0 || depth >= .999999) return 1.0;
    vec2 clipUV = vec2(screenUV.x, mix(screenUV.y, 1.0-screenUV.y, engine_Frame.CameraParams.w));
    float clipDepth = mix(depth*2.0-1.0, depth, engine_Frame.CameraParams.z);
    vec4 sceneH = engine_Frame.InvViewProjection * vec4(clipUV*2.0-1.0, clipDepth, 1.0);
    vec3 sceneWorld = sceneH.xyz / max(abs(sceneH.w), 1e-6) * sign(sceneH.w);
    float separation = -(engine_UBO.View * vec4(sceneWorld-particleWorld, 0.0)).z;
    return smoothstep(0.0, fadeDistance, separation);
}
