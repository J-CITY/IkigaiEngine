#include "virtualShadowPages.glsl"

// A fixed disk stays stationary in shadow space during camera motion. The first
// eight samples span the disk as well, so they double as the blocker search.
const vec2 shadowDisk[16] = vec2[](
    vec2(0.0), vec2(-.36, .32), vec2(.05, -.61), vec2(.46, .59),
    vec2(-.86, -.15), vec2(.81, -.52), vec2(-.22, .82), vec2(-.43, -.78),
    vec2(.55, .09), vec2(-.67, .66), vec2(.31, -.91), vec2(.22, .91),
    vec2(-.51, -.34), vec2(.94, .22), vec2(-.24, .01), vec2(.23, -.27)
);

float cascadeShadow(int cascade, vec3 position, vec3 normal, float incidence) {
    vec4 bias = IKIGAI_SHADOW.CascadeFilter;
    vec4 penumbra = IKIGAI_SHADOW.Penumbra;
    vec2 atlasSize = vec2(textureSize(DirectionalShadow, 0));
    float tilePixels = min(atlasSize.x, atlasSize.y) * .5;
    bool paged = cascade == 0 && IKIGAI_SHADOW.ShadowPages[0].x >= 32.0;
    // The virtual address space has eight pages across with a two-pixel guard on each edge.
    if (paged) tilePixels = tilePixels * 2.0 - 32.0;
    float worldTexel = 2.0 * IKIGAI_SHADOW.CascadeSplits[cascade] / max(tilePixels, 1.0);
    float sine = sqrt(max(1.0 - incidence * incidence, 0.0));
    float slope = min(sine / max(incidence, .1), 3.0);
    float depthBias = (bias.x + bias.z * slope) * worldTexel / penumbra.w;
    vec3 receiver = position + normal * (worldTexel * bias.y * sine);

    vec3 ndc = (IKIGAI_SHADOW.Matrices[cascade] * vec4(receiver, 1.0)).xyz;
    vec2 local = ndc.xy * .5 + .5;
    local.y = mix(local.y, 1.0 - local.y, engine_Frame.CameraParams.w);
    float depth = mix(ndc.z * .5 + .5, ndc.z, engine_Frame.CameraParams.z);
    if (any(lessThan(local, vec2(0))) || any(greaterThan(local, vec2(1))) || depth < 0.0 || depth > 1.0)
        return -1.0;

    vec2 tile = vec2(cascade % 2, cascade / 2);
    vec2 texel = 1.0 / atlasSize;
    vec2 uv = paged ? virtualShadowUV(local, texel) : (local + tile) * .5;
    if (uv.x < 0.0) return -1.0;
    vec2 low = tile * .5 + texel * .5;
    vec2 high = (tile + 1.0) * .5 - texel * .5;
    float compareDepth = depth - depthBias;
#ifdef IKIGAI_VOLUME_SHADOW
    // The volume integrates many staggered samples along the ray. Keep one
    // comparison per step, including the usual cascade transition and page lookup.
    return step(compareDepth, textureLod(DirectionalShadow, clamp(uv, low, high), 0.0).r);
#else
    float visibility = 0.0;
    // A directional light has an angular radius. Its penumbra grows with
    // the blocker-to-receiver distance in world units (orthographic depth).
    float depthToRadius = penumbra.x * penumbra.w / worldTexel;
    float searchRadius = min(penumbra.y, depth * depthToRadius);
    if (float(cascade) < penumbra.z && searchRadius > 1.0 && dot(normal, normal) > 0.0) {
        float sum = 0.0;
        float blockers = 0.0;
        for (int i = 0; i < 8; ++i) {
            vec2 sampleUV = cascadeTapUV(paged, local, uv, shadowDisk[i] * searchRadius, texel, low, high);
            if (sampleUV.x < 0.0) return -1.0;
            float stored = textureLod(DirectionalShadow, sampleUV, 0.0).r;
            if (stored < compareDepth) {
                sum += stored;
                blockers += 1.0;
            }
        }
        if (blockers > 0.0) {
            float radius = clamp((depth - sum / blockers) * depthToRadius, .5, penumbra.y);
            for (int i = 0; i < 16; ++i) {
                vec2 sampleUV = cascadeTapUV(paged, local, uv, shadowDisk[i] * radius, texel, low, high);
                if (sampleUV.x < 0.0) return -1.0;
                visibility += step(compareDepth, textureLod(DirectionalShadow, sampleUV, 0.0).r);
            }
            return visibility / 16.0;
        }
    }
    // Preserve narrow contacts on a search miss. Volumetrics and far cascades use PCF.
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec2 sampleUV = clamp(uv + vec2(x, y) * texel, low, high);
            visibility += step(compareDepth, textureLod(DirectionalShadow, sampleUV, 0.0).r);
        }
    return visibility / 9.0;
#endif
}

float directionalVisibility(vec3 position, vec3 normal) {
    vec4 splits = IKIGAI_SHADOW.CascadeSplits;
    // Each capture encloses a camera-centred sphere. View Z alone can select
    // a tile that misses the corners of a wide field of view.
    float radius = distance(position, engine_UBO.ViewPos);
    if (radius >= splits.w) return 1.0;
    int cascade = radius < splits.x ? 0 : radius < splits.y ? 1 : radius < splits.z ? 2 : 3;
    vec3 lightDir = normalize(transpose(IKIGAI_SHADOW.Matrices[3])[2].xyz);
    float incidence = dot(normal, normal) > 0.0 ? abs(dot(normal, lightDir)) : 1.0;
    float visibility = cascadeShadow(cascade, position, normal, incidence);
    float previous = cascade == 0 ? 0.0 : splits[cascade - 1];
    float width = (splits[cascade] - previous) * IKIGAI_SHADOW.CascadeFilter.w;
    float transition = splits[cascade] - width;
    if (visibility >= 0.0 && radius <= transition) return visibility;
    float next = 1.0;
    if (cascade < 3) {
        next = cascadeShadow(cascade + 1, position, normal, incidence);
        if (next < 0.0) next = 1.0;
    }
    if (visibility < 0.0) return next;
    return mix(visibility, next, smoothstep(transition, splits[cascade], radius));
}
