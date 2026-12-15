#ifndef IKIGAI_WATER_PROFILE
#define IKIGAI_WATER_PROFILE
// Inverse Gerstner profile of one train at projected XZ. See WaterComponent
// for the matching buoyancy query. q <= .6 keeps the mapping invertible.
float waterProfilePhase(float phase, float q) {
    float theta = phase;
    if (q > 0.0) {
        for (int iteration = 0; iteration < 3; ++iteration) {
            theta -= (theta + q*cos(theta) - phase) / (1.0 - q*sin(theta));
        }
    }
    return theta;
}
float waterProfileHeight(vec4 wave, vec2 point, float q) {
    return wave.z * sin(waterProfilePhase(dot(wave.xy, point) + wave.w, q));
}
#endif
