// Private to the terrain G-buffer variant. The paint masks use the original UV.
struct TerrainDetail {
    vec3 position;
    vec3 normal;
    mat3 normalToWorld;
    vec3 warp;
    vec2 slope;
    float variation;
    float patches;
    float grain;
};

TerrainDetail terrain;

float terrainHash(ivec2 cell) {
    uvec2 key = uvec2(cell);
    uint h = key.x * 0x8da6b343u ^ key.y * 0xd8163841u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    return float(h >> 8) * (2.0 / 16777216.0) - 1.0;
}

// Return a continuous height and its analytic slope. Suppress subpixel octaves.
vec3 terrainNoise(vec2 position, float footprint) {
    float visibility = 1.0 - smoothstep(0.18, 0.65, footprint);
    if (visibility <= 0.0) return vec3(0.0);
    ivec2 cell = ivec2(floor(position));
    vec2 f = fract(position);
    vec2 blend = f * f * (3.0 - 2.0 * f);
    float a = terrainHash(cell);
    float b = terrainHash(cell + ivec2(1, 0));
    float c = terrainHash(cell + ivec2(0, 1));
    float d = terrainHash(cell + ivec2(1, 1));
    vec2 gradient = vec2(mix(b - a, d - c, blend.y), mix(c - a, d - b, blend.x));
    return visibility * vec3(mix(mix(a, b, blend.x), mix(c, d, blend.x), blend.y),
                             gradient * (6.0 * f * (1.0 - f)));
}

void terrainPrepare() {
    terrain.position = World;
    terrain.normal = pbrSafeNormal(TBN[2], vec3(0, 1, 0));
    terrain.normalToWorld = mat3(1.0);
    mat3 model = mat3(PbrObjectTransform);
    if (abs(determinant(model)) > 1e-12) {
        mat3 toObject = inverse(model);
        vec3 origin = vec3(PbrObjectTransform[0].w, PbrObjectTransform[1].w, PbrObjectTransform[2].w);
        terrain.position = toObject * (World - origin);
        terrain.normal = transpose(model) * terrain.normal;
        terrain.normalToWorld = transpose(toObject) * length(terrain.normal);
        terrain.normal = normalize(terrain.normal);
    }

    // Tilt the noise plane a little so the detail also varies along steep banks.
    vec2 p = World.xz + World.y * vec2(0.57, -0.71);
    float footprint = max(length(dFdx(World)), length(dFdy(World)));
    vec3 broad = terrainNoise(p * 0.18, footprint * 0.18);
    vec3 patches = terrainNoise(p * 0.73 + 37.0, footprint * 0.73);
    vec3 grit = terrainNoise(p * 5.5 - 20.0, footprint * 5.5);
    vec3 fine = terrainNoise(p * 21.0 + 61.0, footprint * 21.0);
    terrain.warp = vec3(broad.x, patches.x, patches.x - broad.x) * vec3(0.21, 0.14, 0.13);
    terrain.variation = broad.x;
    terrain.patches = patches.x;
    terrain.grain = grit.x * 0.65 + fine.x * 0.35;
    terrain.slope = grit.yz * 0.18 + fine.yz * 0.13;
}

void terrainProject(inout PbrCoordinates coords, vec4 transform) {
    // Keep the authored top projection including its phase. Only add the two
    // side projections where the horizontal map would stretch over a bank.
    coords.uv += terrain.warp.xz;
    float sides = 1.0 - smoothstep(0.55, 0.86, abs(terrain.normal.y));
    vec2 axis = terrain.normal.xz * terrain.normal.xz;
    axis *= axis;
    axis *= sides / max(axis.x + axis.y, 1e-6);
    vec2 top = coords.uv;
    coords.planar = true;
    coords.terrainTop = true;
    coords.weights = vec3(axis.x, 1.0 - sides, axis.y);
    coords.normalToWorld = terrain.normalToWorld;
    coords.uv = terrain.position.yz * transform.xy + transform.zw + terrain.warp.yz;
    coords.uvY = top;
    coords.uvZ = terrain.position.xy * transform.xy + transform.zw + terrain.warp.xy;
}

void terrainGradients(inout PbrCoordinates coords) {
    if (!coords.planar) return;
    coords.dx = dFdx(coords.uv);
    coords.dy = dFdy(coords.uv);
    coords.gradientsY = mat2(dFdx(coords.uvY), dFdy(coords.uvY));
    coords.gradientsZ = mat2(dFdx(coords.uvZ), dFdy(coords.uvZ));
}

vec4 terrainTile(sampler2D tex, vec2 uv, mat2 gradients, float weight) {
    if (weight <= 0.0) return vec4(0.0);
    return textureGrad(tex, fract(uv), gradients[0], gradients[1]);
}

vec4 terrainSample(sampler2D tex, PbrCoordinates coords) {
    return terrainTile(tex, coords.uv, mat2(coords.dx, coords.dy), coords.weights.x) * coords.weights.x
         + terrainTile(tex, coords.uvY, coords.gradientsY, coords.weights.y) * coords.weights.y
         + terrainTile(tex, coords.uvZ, coords.gradientsZ, coords.weights.z) * coords.weights.z;
}
