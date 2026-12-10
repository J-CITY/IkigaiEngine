#version 450
layout(location=0) in vec2 UV;
layout(location=1) in vec3 World;
layout(location=2) flat in vec4 OrientationMode;
layout(location=3) in vec3 ToEye;
// Material.z is -1 for baked color, otherwise bit 0 enables ORM and bit 1 directional visibility.
layout(location=4) flat in vec3 Material;
layout(location=5) in vec3 NextView;
layout(location=0) out vec4 Color;

layout(std140,set=0,binding=6) uniform SpriteRegions {
    vec4 first;
    vec4 second;
} engine_SpriteRegions;
layout(set=0,binding=8) uniform sampler2D Image;
layout(set=0,binding=9) uniform sampler2D NormalMap;
layout(set=0,binding=10) uniform sampler2D OrmMap;
layout(set=0,binding=11) uniform sampler2D NextImage;
layout(set=0,binding=12) uniform sampler2D NextNormal;
layout(set=0,binding=13) uniform sampler2D NextOrm;
layout(set=0,binding=14) uniform sampler2D SelfShadow;
layout(set=0,binding=15) uniform sampler2D NextSelfShadow;

// Matches LightOGL and the portable forward pass.
struct Light {
    vec3 pos; float cutoff;
    vec3 forward; float outerCutoff;
    vec3 color; float constant;
    int type; float linear; float quadratic; float intensity;
    float radius; int shadowEnabled; float shadowNear; float shadowFar;
};
layout(std430,set=0,binding=1) readonly buffer Lights { Light lights[]; } engine_Lights;

vec3 unitVector(vec3 v) {
    return v * inversesqrt(max(dot(v, v), 1e-12));
}

// GGX with Schlick Fresnel and Smith visibility. The engine measures light
// intensity against a white Lambert surface, so both lobes include a PI gain.
vec3 directResponse(vec3 base, vec3 orm, vec3 n, vec3 v, vec3 l, float nl) {
    vec3 h = unitVector(l + v);
    float nv = clamp(dot(n, v), 0.0001, 1.0);
    float nh = clamp(dot(n, h), 0.0, 1.0);
    float vh = clamp(dot(v, h), 0.0, 1.0);
    float roughness = max(orm.g, 0.08);
    float alpha = roughness * roughness;
    float a2 = alpha * alpha;
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float distribution = a2 / (d * d);
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float visibility = 0.25 / (mix(nv, 1.0, k) * mix(nl, 1.0, k));
    vec3 f0 = mix(vec3(0.04), base, orm.b);
    vec3 fresnel = f0 + (1.0 - f0) * pow(1.0 - vh, 5.0);
    vec3 diffuse = (1.0 - fresnel) * (1.0 - orm.b) * base;
    return diffuse + distribution * visibility * fresnel;
}

vec3 illumination(Light light, vec3 normal, vec3 eye, vec3 base, vec3 orm, bool pbr, vec4 visibility) {
    vec3 energy = light.color * light.intensity;
    vec3 delta = light.pos - World;
    if (light.type == 3) {
        vec3 extent = abs(vec3(light.constant, light.linear, light.quadratic));
        return all(lessThanEqual(abs(delta), extent)) ? energy * base * orm.r : vec3(0.0);
    }
    if (light.type == 4)
        return length(delta) <= light.constant ? energy * base * orm.r : vec3(0.0);
    if (light.type < 0 || light.type > 2)
        return vec3(0.0);
    float d = max(length(delta), 0.0001);
    vec3 direction = light.type == 1 ? unitVector(-light.forward) : delta / d;
    float attenuation = light.type == 1 ? 1.0 :
        1.0 / max(light.constant + d * (light.linear + d * light.quadratic), 0.0001);
    if (light.type == 1 && Material.z >= 2.0) {
        float c = OrientationMode.x, s = OrientationMode.y;
        vec2 local = vec2(c * direction.x - s * direction.z, s * direction.x + c * direction.z);
        vec4 weights = max(vec4(local, -local), 0.0);
        float sum = dot(weights, vec4(1.0));
        attenuation *= sum > 1e-4 ? dot(weights, visibility) / sum : dot(visibility, vec4(0.25));
    }
    if (light.type == 2) {
        float outer = cos(radians(light.outerCutoff));
        float inner = cos(radians(light.cutoff));
        attenuation *= clamp((dot(-direction, normalize(light.forward)) - outer) / max(inner - outer, 0.0001), 0.0, 1.0);
    }
    float nl = max(dot(normal, direction), 0.0);
    if (nl <= 0.0) return vec3(0.0);
    vec3 response = pbr ? directResponse(base, orm, normal, eye, direction, nl) : base;
    float normalization = OrientationMode.w > 0.5 ? 1.0 / 3.14159265 : 1.0;
    return energy * attenuation * nl * response * normalization;
}

vec3 linearFromSrgb(vec3 x) {
    return mix(x / 12.92, pow((x + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), x));
}

vec3 srgbFromLinear(vec3 x) {
    return mix(12.92 * x, 1.055 * pow(max(x, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), x));
}

vec3 shade(vec3 base, vec3 encoded, vec3 orm, vec4 visibility) {
    int mode = int(OrientationMode.z);
    if (Material.z < 0.0 || mode == 1) return base;
    if (mode == 2) return encoded;
    bool pbr = mod(Material.z, 2.0) > 0.5 && mode != 3;
    if (pbr) {
        if (Material.x >= 0.0) orm.g = clamp(Material.x, 0.0, 1.0);
        if (Material.y >= 0.0) orm.b = clamp(Material.y, 0.0, 1.0);
        if (mode >= 4 && mode <= 6) return vec3(orm[mode - 4]);
    } else {
        orm = vec3(1.0, 0.5, 0.0);
    }

    // Blender +Z is up and the zero-degree camera looks from -Y.
    // Rotate the baked normal by the actor heading, independently of the billboard.
    vec3 n = encoded * 2.0 - 1.0;
    float c = OrientationMode.x;
    float s = OrientationMode.y;
    vec3 normal = unitVector(vec3(c * n.x - s * n.y, n.z, -s * n.x - c * n.y));
    vec3 eye = unitVector(ToEye);
    // The four oblique probes sample the sides of the crown. Leave half of the
    // ambient sky term unoccluded to account for the unsampled overhead light.
    orm.r *= mix(1.0, dot(visibility, vec4(0.25)), 0.5);
    vec3 light = 0.16 * base * orm.r;
    for (int i = 0; i < engine_Lights.lights.length(); ++i)
        light += illumination(engine_Lights.lights[i], normal, eye, base, orm, pbr, visibility);
    return light;
}

// Shade each view independently. Mixing unrelated normals before GGX would
// invent highlights between silhouettes. Return premultiplied linear color.
vec4 sampleView(sampler2D imageMap, sampler2D normals, sampler2D ormMap, sampler2D visibilityMap, vec2 uv, vec4 bounds) {
    if (NextView.z > 0.0) {
        if (any(lessThan(uv, bounds.xy)) || any(greaterThan(uv, bounds.zw))) return vec4(0.0);
        vec2 inset = 0.5 / vec2(textureSize(imageMap, 0));
        uv = clamp(uv, bounds.xy + inset, bounds.zw - inset);
    }
    vec4 albedo = textureLod(imageMap, uv, 0.0);
    if (albedo.a <= 0.0) return vec4(0.0);
    vec3 normal = Material.z >= 0.0 ? textureLod(normals, uv, 0.0).rgb : vec3(0.0);
    vec3 orm = mod(Material.z, 2.0) > 0.5 && Material.z >= 0.0 ? textureLod(ormMap, uv, 0.0).rgb : vec3(1.0);
    vec4 visibility = Material.z >= 2.0 ? textureLod(visibilityMap, uv, 0.0) : vec4(1.0);
    vec3 color = shade(linearFromSrgb(albedo.rgb), normal, orm, visibility);
    return vec4(color * albedo.a, albedo.a);
}

void main() {
    vec4 result = sampleView(Image, NormalMap, OrmMap, SelfShadow, UV, engine_SpriteRegions.first);
    if (NextView.z > 0.0) {
        vec4 other = sampleView(NextImage, NextNormal, NextOrm, NextSelfShadow, NextView.xy, engine_SpriteRegions.second);
        result = mix(result, other, NextView.z);
    }
    if (result.a <= 0.0) discard;
    // The vector pass uses straight alpha. Debug channels display raw values.
    vec3 color = result.rgb / result.a;
    int mode = int(OrientationMode.z);
    bool raw = Material.z >= 0.0 && (mode == 2 || mode >= 4);
    Color = vec4(raw || OrientationMode.w > 0.5 ? color : srgbFromLinear(color), result.a);
}
