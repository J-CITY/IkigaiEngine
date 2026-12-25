// The same frame is used for projection, parallax and the final world normal.
// Meshes generated without UV tangents still support triplanar normal maps.
mat3 pbrFrame() {
    vec3 n = pbrSafeNormal(TBN[2], vec3(0, 1, 0));
    vec3 t = TBN[0] - n * dot(n, TBN[0]);
    vec3 axis = abs(n.z) < 0.99 ? vec3(0, 0, 1) : vec3(0, 1, 0);
    t = pbrSafeNormal(t, normalize(cross(axis, n)));
    vec3 b = cross(n, t);
    if (dot(b, TBN[1]) < 0.0) b = -b;
    return mat3(t, b, n);
}

vec3 pbrWorldNormal(vec3 tangentNormal) {
    return normalize(pbrFrame() * tangentNormal);
}

#ifndef IKIGAI_PBR_COVERAGE_ONLY
// White is the top of the relief. Use the undisplaced gradients for every
// step so divergent ray lengths cannot corrupt the selected mip level.
vec2 pbrParallax(sampler2D heights, vec2 uv, vec2 dx, vec2 dy, vec4 mapping, vec4 trace) {
    vec3 toEye = engine_UBO.ViewPos - World;
    float fade = 1.0 - smoothstep(0.75 * trace.z, trace.z, length(toEye));
    if (fade <= 0.0 || mapping.w <= 0.0) return uv;
    if (abs(engine_UBO.Projection[3][3]) > 0.5)
        toEye = transpose(mat3(engine_UBO.View)) * vec3(0, 0, 1);
    vec3 view = transpose(pbrFrame()) * pbrSafeNormal(toEye, TBN[2]);
    float cosine = clamp(abs(view.z), 0.0, 1.0);
    vec2 ray = -view.xy * (mapping.w * fade / max(cosine, 0.15));
    float residual = 1.0 - textureGrad(heights, uv, dx, dy).r;
    if (mapping.z < 1.5 || residual <= 0.0) return uv + ray * residual;

    int steps = int(round(mix(trace.y, trace.x, cosine)));
    float stride = 1.0 / float(steps);
    for (int i = 1; i <= steps; ++i) {
        float depth = float(i) * stride;
        float next = 1.0 - textureGrad(heights, uv + ray * depth, dx, dy).r - depth;
        if (next <= 0.0) {
            // Interpolate the zero crossing between the two bracketing samples.
            return uv + ray * (depth + stride * next / max(residual - next, 1e-6));
        }
        residual = next;
    }
    return uv + ray;
}
#endif

struct PbrCoordinates {
    bool planar;
    vec2 uv;
    vec2 dx;
    vec2 dy;
    vec2 uvY;
    vec2 uvZ;
    vec3 weights;
    mat3 normalToWorld;
#ifdef IKIGAI_TERRAIN
    bool terrainTop;
    mat2 gradientsY;
    mat2 gradientsZ;
#endif
};

#ifdef IKIGAI_TERRAIN
#include "terrainMapping.glsl"
#endif

PbrCoordinates pbrCoordinates(vec2 inputUV, vec4 transform, vec4 mapping, vec4 trace, sampler2D heights) {
    vec2 uv = inputUV * transform.xy + transform.zw;
    PbrCoordinates coords;
    coords.planar = mapping.x > 0.5;
    coords.uv = uv;
    coords.dx = dFdx(uv);
    coords.dy = dFdy(uv);
    coords.uvY = vec2(0);
    coords.uvZ = vec2(0);
    coords.weights = vec3(1, 0, 0);
    coords.normalToWorld = mat3(1);
#ifdef IKIGAI_TERRAIN
    coords.terrainTop = false;
#endif
    if (!coords.planar) {
#ifndef IKIGAI_PBR_COVERAGE_ONLY
        // Camera-dependent UV offsets do not move the shadow caster.
        if (mapping.z > 0.5) coords.uv = pbrParallax(heights, uv, coords.dx, coords.dy, mapping, trace);
#ifdef IKIGAI_TERRAIN
        else terrainProject(coords, transform);
#endif
#endif
#ifdef IKIGAI_TERRAIN
        terrainGradients(coords);
#endif
        return coords;
    }
    vec3 position = World;
    vec3 n = pbrSafeNormal(TBN[2], vec3(0, 1, 0));
    if (mapping.x > 1.5) {
        mat3 model = mat3(PbrObjectTransform);
        vec3 origin = vec3(PbrObjectTransform[0].w, PbrObjectTransform[1].w, PbrObjectTransform[2].w);
        if (abs(determinant(model)) > 1e-12) {
            mat3 toObject = inverse(model);
            position = toObject * (World - origin);
            n = transpose(model) * n;
            coords.normalToWorld = transpose(toObject) * length(n);
        }
    }
    // Fixed world/object axes keep UV gradients continuous across normal sign changes.
    coords.uv = position.yz * transform.xy + transform.zw;
    coords.uvY = position.zx * transform.xy + transform.zw;
    coords.uvZ = position.xy * transform.xy + transform.zw;
    vec3 magnitude = abs(n);
    magnitude /= max(max(magnitude.x, magnitude.y), magnitude.z);
    vec3 weights = pow(magnitude, vec3(mapping.y));
    coords.weights = weights / dot(weights, vec3(1));
#ifdef IKIGAI_TERRAIN
    terrainGradients(coords);
#endif
    return coords;
}

// Raster pipelines can bind clamp samplers. Repeat the planar coordinates
// explicitly, keeping derivatives continuous across integer tile boundaries.
vec4 pbrTile(sampler2D tex, vec2 uv) {
    return textureGrad(tex, fract(uv), dFdx(uv), dFdy(uv));
}

vec4 pbrSample(sampler2D tex, PbrCoordinates coords) {
    if (!coords.planar) return textureGrad(tex, coords.uv, coords.dx, coords.dy);
#ifdef IKIGAI_TERRAIN
    return terrainSample(tex, coords);
#else
    return pbrTile(tex, coords.uv) * coords.weights.x
         + pbrTile(tex, coords.uvY) * coords.weights.y
         + pbrTile(tex, coords.uvZ) * coords.weights.z;
#endif
}

#ifndef IKIGAI_PBR_COVERAGE_ONLY
vec2 pbrSlope(vec3 encoded) {
    vec3 n = encoded * 2.0 - 1.0;
    return n.xy / max(n.z, 0.05);
}

vec3 pbrNormal(sampler2D tex, PbrCoordinates coords, float strength) {
    vec3 normal;
    if (!coords.planar) {
        normal = pbrSample(tex, coords).xyz * 2.0 - 1.0;
    } else {
        // Blend slopes in a common space, then project onto the surface.
        // A flat map must preserve the geometric normal even on diagonal faces.
#ifdef IKIGAI_TERRAIN
        vec2 sx = pbrSlope(terrainTile(tex, coords.uv, mat2(coords.dx, coords.dy), coords.weights.x).xyz) * coords.weights.x;
        vec2 sy = pbrSlope(terrainTile(tex, coords.uvY, coords.gradientsY, coords.weights.y).xyz) * coords.weights.y;
        if (coords.terrainTop) sy = sy.yx;
        vec2 sz = pbrSlope(terrainTile(tex, coords.uvZ, coords.gradientsZ, coords.weights.z).xyz) * coords.weights.z;
#else
        vec2 sx = pbrSlope(pbrTile(tex, coords.uv).xyz) * coords.weights.x;
        vec2 sy = pbrSlope(pbrTile(tex, coords.uvY).xyz) * coords.weights.y;
        vec2 sz = pbrSlope(pbrTile(tex, coords.uvZ).xyz) * coords.weights.z;
#endif
        vec3 gradient = vec3(sy.y + sz.x, sx.x + sz.y, sx.y + sy.x);
        vec3 tangent = transpose(pbrFrame()) * (coords.normalToWorld * gradient);
        normal = vec3(tangent.xy, 1.0);
    }
    normal.xy *= strength;
    return pbrSafeNormal(normal, vec3(0, 0, 1));
}
#endif
