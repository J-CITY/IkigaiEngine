layout(std140,set=0,binding=0) uniform EngineUBO {
mat4 View; mat4 Projection; vec3 ViewPos; float Time;
vec2 ViewportSize; float FPS; int FrameCount;
} engine_UBO;
layout(std140,set=0,binding=3) uniform FrameData {
mat4 InvViewProjection; mat4 PreviousViewProjection; mat4 PreviousModel;
vec4 CameraParams; vec4 FrameState;
} engine_Frame;
layout(location=0) in vec2 UV;
layout(location=0) out vec4 Color;
layout(set=0,binding=8) uniform sampler2D Current;
layout(set=0,binding=9) uniform sampler2D History;
layout(set=0,binding=10) uniform sampler2D Velocity;
layout(set=0,binding=11) uniform sampler2D Depth;
layout(set=0,binding=12) uniform sampler2D PreviousDepth;
#ifdef IKIGAI_WEATHER_REACTIVE
layout(set=0,binding=13) uniform sampler2D Reactive;
layout(set=0,binding=14) uniform sampler2D PreviousReactive;
#endif
layout(std140,set=0,binding=4) uniform Parameters {
    float HistoryWeight;
    float DepthThreshold;
    vec2 Jitter;
    // Relative depth tolerance, reactive strength, variance clip width, stable history floor.
    // A zero depth tolerance keeps the original resolve for existing pipelines.
    vec4 Stability;
    // Subpixel coverage recovery and current reconstruction kernel exponent.
    vec2 Coverage;
} data_UBO;

bool inside(vec2 uv) { return all(greaterThanEqual(uv,vec2(0))) && all(lessThanEqual(uv,vec2(1))); }
vec3 worldPosition(vec2 uv,float depth) {
uv.y=mix(uv.y,1-uv.y,engine_Frame.CameraParams.w);
vec4 h=engine_Frame.InvViewProjection*vec4(uv*2.0-1.0,mix(depth*2.0-1.0,depth,engine_Frame.CameraParams.z),1);
return h.xyz/max(abs(h.w),1e-6)*sign(h.w);
}
vec3 projectWorld(vec3 p) {
vec4 h=engine_UBO.Projection*engine_UBO.View*vec4(p,1);
vec2 uv=h.xy/max(h.w,1e-6)*0.5+0.5;
uv.y=mix(uv.y,1-uv.y,engine_Frame.CameraParams.w); return vec3(uv,h.w);
}
float viewDepth(vec3 p) { return -(engine_UBO.View*vec4(p,1)).z; }

vec3 toYCoCg(vec3 rgb) {
    float y = dot(rgb, vec3(0.25, 0.5, 0.25));
    return vec3(y, 0.5 * (rgb.r - rgb.b), rgb.g - y);
}

vec3 toRgb(vec3 c) {
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

void main() {
    // Reconstruct the current sample on the unjittered display grid. Input and output
    // sizes may differ, but velocity and history positions are always normalized.
    ivec2 extent = textureSize(Current, 0);
    vec2 inputPosition = UV * vec2(extent) + data_UBO.Jitter;
    ivec2 center = clamp(ivec2(floor(inputPosition)), ivec2(0), extent - 1);
    vec3 lower = vec3(1e30);
    vec3 upper = -lower;
    vec3 sum = vec3(0.0);
    vec3 squares = vec3(0.0);
    vec3 filtered = vec3(0.0);
    float weights = 0.0;
    ivec2 closest = center;
    float depth = texelFetch(Depth, center, 0).r;
    float centerDepth = depth;
#ifdef IKIGAI_WEATHER_REACTIVE
    float farthest = depth;
    float weatherMask = 0.0;
#endif
    float sharpness = engine_UBO.ViewportSize.x > float(extent.x) ? 3.5 : 2.5;
    if (data_UBO.Stability.x > 0.0 && data_UBO.Coverage.y > 0.0)
        sharpness = clamp(data_UBO.Coverage.y, 1.5, 4.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 offset = center + ivec2(x, y);
            ivec2 pixel = clamp(offset, ivec2(0), extent - 1);
            vec3 c = toYCoCg(texelFetch(Current, pixel, 0).rgb);
            lower = min(lower, c);
            upper = max(upper, c);
            sum += c;
            squares += c * c;
            vec2 delta = vec2(offset) + 0.5 - inputPosition;
            float weight = exp(-sharpness * dot(delta, delta));
            filtered += c * weight;
            weights += weight;
            float d = texelFetch(Depth, pixel, 0).r;
#ifdef IKIGAI_WEATHER_REACTIVE
            farthest = max(farthest, d);
            weatherMask = max(weatherMask, texelFetch(Reactive, pixel, 0).r);
#endif
            if (d < depth) {
                depth = d;
                closest = pixel;
            }
        }
    }
    vec3 current = filtered / weights;
#ifdef IKIGAI_WEATHER_REACTIVE
    // Apply spatial reconstruction at depth discontinuities. Keep the original
    // sample on continuous surfaces and wherever precipitation is visible.
    float spread = (farthest - depth) / max(1.0 - depth, 0.000004);
    float silhouette = smoothstep(0.015, 0.06, spread);
    vec3 source = toYCoCg(texelFetch(Current, center, 0).rgb);
    current = mix(source, current, silhouette * (1.0 - clamp(4.0 * weatherMask, 0.0, 1.0)));
#endif
    Color = vec4(max(toRgb(current), vec3(0.0)), 1.0);
#ifdef IKIGAI_WEATHER_REACTIVE
    // The sky is resolved by CloudHistory and has no opaque velocity.
    if (depth >= 0.999999 || weatherMask >= 0.25) return;
#endif
    if (engine_Frame.FrameState.x < 0.5) return;

    // Foreground velocity dilates over silhouettes. Previous depth was saved on the
    // jittered render grid, whereas the color history is on the stable display grid.
    vec2 motion = texelFetch(Velocity, closest, 0).xy;
    vec2 previousUV = UV - motion;
    vec2 depthUV = (vec2(closest) + 0.5) / vec2(extent);
    vec2 previousDepthUV = depthUV - motion - engine_Frame.FrameState.zw;
    if (!inside(previousUV) || !inside(previousDepthUV)) return;
#ifdef IKIGAI_WEATHER_REACTIVE
    // The mask lives on the previous jittered grid, unlike color history.
    vec2 maskUV = previousUV + data_UBO.Jitter / vec2(extent) - engine_Frame.FrameState.zw;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            weatherMask = max(weatherMask, textureLod(PreviousReactive, maskUV + vec2(x, y) / vec2(extent), 0.0).r);
    if (weatherMask >= 0.25) return;
#endif
    ivec2 oldSize = textureSize(PreviousDepth, 0);
    ivec2 oldPixel = min(ivec2(previousDepthUV * vec2(oldSize)), oldSize - 1);
    float oldDepth = texelFetch(PreviousDepth, oldPixel, 0).r;
    vec4 projected = engine_Frame.PreviousViewProjection * vec4(worldPosition(depthUV, depth), 1.0);
    if (projected.w <= 0.0) return;
    float z = projected.z / projected.w;
    float expected = mix(z * 0.5 + 0.5, z, engine_Frame.CameraParams.z);
    float depthError = abs(expected - oldDepth);
    bool recoverCoverage = data_UBO.Stability.x > 0.0 && data_UBO.Coverage.x > 0.0;
    if (!recoverCoverage && depthError > data_UBO.DepthThreshold) return;

    vec3 mean = sum / 9.0;
    vec3 sigma = sqrt(max(squares / 9.0 - mean * mean, vec3(0.0)));
    vec2 halfTexel = 0.5 / vec2(textureSize(History, 0));
    vec3 history = toYCoCg(texture(History, clamp(previousUV, halfTexel, 1.0 - halfTexel)).rgb);
    float confidence = 1.0;
    float width = 1.5;
    if (data_UBO.Stability.x > 0.0) {
        // In perspective depth, the same absolute z-buffer threshold accepts far
        // more disocclusions in the distance. Keep the absolute test as a cap.
        float tolerance = min(data_UBO.DepthThreshold,
            max(0.000004, data_UBO.Stability.x * max(1.0 - expected, 0.0)));
        confidence = 1.0 - smoothstep(tolerance, 2.0 * tolerance, depthError);
        if (recoverCoverage && depthError > tolerance) {
            // A blade or wire may cover another texel in the reprojected footprint.
            // Accumulate only the bilinear support of matching depths. Do not search
            // outside the footprint, where an unrelated foreground could win.
            vec2 pos = previousDepthUV * vec2(oldSize) - 0.5;
            ivec2 origin = ivec2(floor(pos));
            vec2 f = fract(pos);
            float support = 0.0;
            for (int y = 0; y < 2; ++y) {
                for (int x = 0; x < 2; ++x) {
                    ivec2 q = clamp(origin + ivec2(x, y), ivec2(0), oldSize - 1);
                    float err = abs(texelFetch(PreviousDepth, q, 0).r - expected);
                    vec2 w = mix(1.0 - f, f, vec2(x, y));
                    support += w.x * w.y * (1.0 - smoothstep(tolerance, 2.0 * tolerance, err));
                }
            }
            confidence = max(confidence, clamp(data_UBO.Coverage.x, 0.0, 1.0) * smoothstep(0.03, 0.42, support));
        }
        // Dilation can pull the foreground motion onto a newly exposed background.
        vec2 centerMotion = texelFetch(Velocity, center, 0).xy;
        float mismatch = length((motion - centerMotion) * engine_UBO.ViewportSize);
        float edge = smoothstep(tolerance, 3.0 * tolerance, centerDepth - depth);
        confidence *= 1.0 - edge * smoothstep(0.75, 4.0, mismatch);

        // Compare *unclipped* history with the neighbourhood. Fire, smoke and
        // lighting changes can have no matching opaque motion vector.
        vec3 residual = max(abs(history - mean) - 1.5 * sigma, vec3(0.0));
        float change = max(residual.x, max(residual.y, residual.z)) / max(0.04, max(mean.x, history.x));
        float reactive = smoothstep(0.08, 0.55, change) * clamp(data_UBO.Stability.y, 0.0, 1.0);
        confidence *= 1.0 - reactive;
        width = mix(clamp(data_UBO.Stability.z, 0.75, 2.0), 0.75, reactive);
    }
    history = clamp(history, max(lower, mean - width * sigma), min(upper, mean + width * sigma));
    float speed = length(motion * engine_UBO.ViewportSize);
    float contrast = abs(history.x - current.x) / max(max(history.x, current.x), 0.01);
    float blend = clamp(data_UBO.HistoryWeight, 0.0, 0.95);
    blend *= 1.0 - 0.45 * smoothstep(1.0, 16.0, speed);
    blend *= 1.0 - 0.5 * smoothstep(0.15, 0.8, contrast);
    if (data_UBO.Stability.x > 0.0) {
        float stillness = 1.0 - smoothstep(0.25, 2.0, speed);
        float stable = min(clamp(data_UBO.Stability.w, 0.0, 0.95), data_UBO.HistoryWeight);
        blend = max(blend, stable * stillness) * confidence;
    }
#ifdef IKIGAI_WEATHER_REACTIVE
    blend *= 1.0 - clamp(4.0 * weatherMask, 0.0, 1.0);
#endif
    Color = vec4(max(toRgb(mix(current, history, blend)), vec3(0.0)), 1.0);
}
