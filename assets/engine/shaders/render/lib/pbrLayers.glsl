// Included after the base PBR uniforms/samplers. Factors are linear; color maps
// use the engine's existing manual gamma decode. ORM/masks/heights are data.
#include "pbrAlbedo.glsl"
#ifndef IKIGAI_PBR_LAYER_COUNT
#define IKIGAI_PBR_LAYER_COUNT 0
const mat3x4 PbrObjectTransform = mat3x4(1.0);
#else
layout(location=8) flat in mat3x4 PbrObjectTransform;
#endif

struct PbrSurface {
    vec3 color;
    float opacity;
    vec3 normal;
    float metallic;
    float roughness;
    float ao;
    float height;
};

// Flat members deliberately match the material reflection/UBO uploader.
#include "pbrLayerBindings.glsl"

float pbrHeightWeight(float weight, float baseHeight, float layerHeight, float influence, float width) {
    if (weight <= 0.0 || weight >= 1.0 || influence == 0.0) return weight;
    float shifted = weight + 4.0 * weight * (1.0 - weight) * influence * (layerHeight - baseHeight);
    float safeWidth = max(width, 0.0001);
    return smoothstep(0.5 - safeWidth * 0.5, 0.5 + safeWidth * 0.5, shifted);
}

vec3 pbrSafeNormal(vec3 value, vec3 fallback) {
    float magnitude = dot(value, value);
    return magnitude > 1e-10 ? value * inversesqrt(magnitude) : fallback;
}

#include "pbrMapping.glsl"
#ifdef IKIGAI_TERRAIN
#include "terrainFinish.glsl"
#endif

float pbrLayerWeight(vec2 inputUV, float baseHeight, vec4 blend, vec4 height, vec4 maskUV,
    sampler2D maskMap, sampler2D heightMap, PbrCoordinates coords, out float layerHeight) {
    int flags = int(height.z);
    // Coverage masks retain independent mesh UVs, including terrain paint masks.
    float mask = (flags & 16) != 0 ? texture(maskMap, inputUV * maskUV.xy + maskUV.zw)[int(blend.w)] : 1.0;
    if ((flags & 32) != 0) mask = 1.0 - mask;
    float weight = clamp(mask * blend.x, 0.0, 1.0);
    layerHeight = ((flags & 8) != 0 ? pbrSample(heightMap, coords).r : 0.5) * height.x + height.y;
    return pbrHeightWeight(weight, baseHeight, layerHeight, blend.y, blend.z);
}

void pbrApplyCoverage(inout PbrSurface surface, vec2 inputUV, vec4 color, vec4 uvTransform,
    vec4 maskUV, vec4 blend, vec4 height, vec4 mapping, vec4 trace,
    sampler2D albedoMap, sampler2D maskMap, sampler2D heightMap) {
    // Neither coatings nor surface detail change the silhouette or layer height.
    if (blend.x <= 0.0 || (int(height.z) & (128 | 256)) != 0) return;
    PbrCoordinates coords = pbrCoordinates(inputUV, uvTransform, mapping, trace, heightMap);
    float layerHeight;
    float weight = pbrLayerWeight(inputUV, surface.height, blend, height, maskUV, maskMap, heightMap, coords, layerHeight);
    float opacity = color.a * (((int(height.z) & 1) != 0) ? pbrSample(albedoMap, coords).a : 1.0);
    surface.opacity = mix(surface.opacity, opacity, weight);
    surface.height = mix(surface.height, layerHeight, weight);
}

#ifndef IKIGAI_PBR_COVERAGE_ONLY
// Remove the local mean so an existing atlas can supply fine variation
// without transferring whole painted regions to the material underneath.
float pbrRoughnessDetail(sampler2D tex, vec2 uv, vec2 dx, vec2 dy) {
    vec2 size = vec2(textureSize(tex, 0));
    float footprint = max(length(dx * size), length(dy * size));
    // Fade before the ordinary mip catches up to the eight-texel reference.
    float fade = 1.0 - smoothstep(2.0, 8.0, footprint);
    float fine = textureGrad(tex, uv, dx, dy).g;
    float localMean = textureLod(tex, uv, 3.0).g;
    return (fine - localMean) * fade;
}

float pbrRoughnessDetail(sampler2D tex, PbrCoordinates coords) {
    if (!coords.planar) return pbrRoughnessDetail(tex, coords.uv, coords.dx, coords.dy);
    return pbrRoughnessDetail(tex, fract(coords.uv), dFdx(coords.uv), dFdy(coords.uv)) * coords.weights.x
         + pbrRoughnessDetail(tex, fract(coords.uvY), dFdx(coords.uvY), dFdy(coords.uvY)) * coords.weights.y
         + pbrRoughnessDetail(tex, fract(coords.uvZ), dFdx(coords.uvZ), dFdy(coords.uvZ)) * coords.weights.z;
}

vec3 pbrReorientNormal(vec3 normal, vec3 detailNormal) {
    vec3 base = normal + vec3(0.0, 0.0, 1.0);
    vec3 detail = detailNormal * vec3(-1.0, -1.0, 1.0);
    return pbrSafeNormal(base * dot(base, detail) - detail * base.z, normal);
}

vec3 pbrDecodeAlbedo(vec4 albedo, vec3 factor) {
#ifdef IKIGAI_PREMULTIPLIED_ALBEDO
    // Masked atlases with black transparent texels lose RGB in proportion to
    // coverage. Undo that filtering in the encoded domain before gamma decode.
    if (data_UBO.u_PremultipliedAlbedo > 0.5 && int(pbr_Layers.Alpha.w) == 1)
        albedo.rgb = clamp(albedo.rgb / max(albedo.a, 1e-4), 0.0, 1.0);
#endif
    return pbrLinearAlbedo(albedo.rgb, factor);
}

void pbrApplySurface(inout PbrSurface surface, vec2 inputUV, vec4 color, vec4 factors,
    vec4 uvTransform, vec4 maskUV, vec4 blend, vec4 height, vec4 mapping, vec4 trace, sampler2D albedoMap,
    sampler2D normalMap, sampler2D ormMap, sampler2D maskMap, sampler2D heightMap) {
    if (blend.x <= 0.0) return;
    PbrCoordinates coords = pbrCoordinates(inputUV, uvTransform, mapping, trace, heightMap);
    float layerHeight;
    float weight = pbrLayerWeight(inputUV, surface.height, blend, height, maskUV, maskMap, heightMap, coords, layerHeight);
    int flags = int(height.z);
#ifdef IKIGAI_TERRAIN
    if (weight <= 0.0) return;
#endif
    if ((flags & 256) != 0) {
        if ((flags & 2) != 0) {
            vec3 detail = pbrReorientNormal(surface.normal, pbrNormal(normalMap, coords, factors.w));
            surface.normal = pbrSafeNormal(mix(surface.normal, detail, weight), surface.normal);
        }
        if ((flags & 4) != 0)
            surface.roughness += weight * factors.y * pbrRoughnessDetail(ormMap, coords);
        return;
    }
    vec4 albedo = (flags & 1) != 0 ? pbrSample(albedoMap, coords) : vec4(1.0);
    vec3 orm = (flags & 4) != 0 ? pbrSample(ormMap, coords).rgb : vec3(1.0);
    // A thin coating tints the accumulated substrate and changes its finish.
    // Coverage, relief and metallic response still come from the surface below.
    if ((flags & 128) != 0) {
        surface.color *= mix(vec3(1.0), pbrDecodeAlbedo(albedo, color.rgb), weight);
        surface.roughness = mix(surface.roughness, orm.g * factors.y, weight);
        return;
    }
    vec3 layerNormal = vec3(0.0, 0.0, 1.0);
    if ((flags & 2) != 0) {
        layerNormal = pbrNormal(normalMap, coords, factors.w);
    }
    if ((flags & 64) != 0) {
        // RNM detail composition; interpolate strength separately from coverage.
        layerNormal = pbrReorientNormal(surface.normal, layerNormal);
    }
#ifdef IKIGAI_TERRAIN
    vec3 layerColor = (flags & 1) != 0 ? terrainAlbedo(albedoMap, coords, albedo.rgb, color.rgb) : color.rgb;
    surface.color = mix(surface.color, layerColor, weight);
#else
    surface.color = mix(surface.color, pbrDecodeAlbedo(albedo, color.rgb), weight);
#endif
    surface.opacity = mix(surface.opacity, albedo.a * color.a, weight);
    surface.normal = pbrSafeNormal(mix(surface.normal, layerNormal, weight), surface.normal);
    surface.metallic = mix(surface.metallic, orm.b * factors.x, weight);
    surface.roughness = mix(surface.roughness, orm.g * factors.y, weight);
    surface.ao = mix(surface.ao, orm.r * factors.z, weight);
    surface.height = mix(surface.height, layerHeight, weight);
}
#endif

PbrSurface EvaluatePbrSurface(vec2 inputUV) {
    PbrCoordinates coords = pbrCoordinates(inputUV, vec4(data_UBO.u_TextureTiling, data_UBO.u_TextureOffset),
        pbr_Layers.BaseMapping, pbr_Layers.BaseTrace, u_HeightMap);
    vec4 albedo = pbrSample(u_AlbedoMap, coords);
    PbrSurface surface;
    surface.color = vec3(1.0);
    surface.opacity = albedo.a * data_UBO.u_Albedo.a;
    surface.normal = vec3(0.0, 0.0, 1.0);
    surface.metallic = 0.0;
    surface.roughness = 1.0;
    surface.ao = 1.0;
    surface.height = (pbr_Layers.Base.x > 0.5 ? pbrSample(u_HeightMap, coords).r : 0.5) * pbr_Layers.Alpha.y + pbr_Layers.Alpha.z;
#ifndef IKIGAI_PBR_COVERAGE_ONLY
#ifdef IKIGAI_TERRAIN
    surface.color = terrainAlbedo(u_AlbedoMap, coords, albedo.rgb, data_UBO.u_Albedo.rgb);
#else
    surface.color = pbrDecodeAlbedo(albedo, data_UBO.u_Albedo.rgb);
#endif
    vec3 metal = pbrSample(u_MetallicMap, coords).rgb;
    vec3 rough = pbrSample(u_RoughnessMap, coords).rgb;
    surface.metallic = (pbr_Layers.Base.y > 0.5 ? metal.b : metal.r) * data_UBO.u_Metallic;
    surface.roughness = (pbr_Layers.Base.y > 0.5 ? rough.g : rough.r) * data_UBO.u_Roughness;
    surface.ao = pbrSample(u_AmbientOcclusionMap, coords).r * pbr_Layers.Base.z;
    if (data_UBO.u_EnableNormalMapping) {
        surface.normal = pbrNormal(u_NormalMap, coords, pbr_Layers.Base.w);
    }
#endif
    // Unrolled by compile-time layer count; the zero-layer variant declares no
    // additional samplers and executes no layer texture fetches.
#include "pbrLayerEvaluate.glsl"
    surface.metallic = clamp(surface.metallic, 0.0, 1.0);
    surface.roughness = clamp(surface.roughness, 0.04, 1.0);
    surface.ao = clamp(surface.ao, 0.0, 1.0);
    surface.opacity = clamp(surface.opacity, 0.0, 1.0);
    return surface;
}

float EvaluatePbrCoverage(vec2 inputUV) { return EvaluatePbrSurface(inputUV).opacity; }
bool PbrDiscard(float opacity) {
    int mode = int(pbr_Layers.Alpha.w);
    return mode == 1 ? opacity < pbr_Layers.Alpha.x : (mode == 2 && opacity < 0.001);
}
