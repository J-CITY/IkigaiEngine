#ifndef IKIGAI_INSTANCES_GLSL
#define IKIGAI_INSTANCES_GLSL
struct InstanceTransform { mat4 Current; mat4 Previous; vec4 Tint; };
layout(std430,set=0,binding=36) readonly buffer InstanceTransforms {
    InstanceTransform Transforms[];
} engine_InstanceTransforms;
layout(std140,set=0,binding=37) uniform InstanceMeta {
    vec4 Parameters; // instance count, fur shell count, camera-relative projection, reserved
    vec4 Tint;
    mat4 PreviousRelativeViewProjection;
    vec4 PreviousCamera;
} engine_InstanceMeta;
// Subtract camera translation before adding small vertex offsets.
vec3 relativeVertex(mat4 model, vec4 local, vec3 eye, vec3 deformation) {
    return (model[3].xyz - eye) * local.w + mat3(model) * local.xyz + deformation;
}
layout(location=7) out vec4 InstanceVariation;
int instanceTransformIndex() {
#ifdef IKIGAI_GPU_GEOMETRY
    return int(InstancePoolIndex);
#else
    return gl_InstanceIndex / max(int(engine_InstanceMeta.Parameters.y), 1);
#endif
}
mat4 instanceModel() {
    if (engine_InstanceMeta.Parameters.x < 0.5) return engine_Model.model;
    int index = instanceTransformIndex();
    return engine_InstanceTransforms.Transforms[index].Current;
}
#ifdef IKIGAI_PBR_LAYER_COUNT
// Affine object transform, including per-instance translation in the w lanes.
layout(location=8) flat out mat3x4 PbrObjectTransform;
#endif
vec4 instanceVariation() {
#ifdef IKIGAI_PBR_LAYER_COUNT
    mat4 model = instanceModel();
    PbrObjectTransform = mat3x4(vec4(model[0].xyz, model[3].x),
                              vec4(model[1].xyz, model[3].y),
                              vec4(model[2].xyz, model[3].z));
#endif
    if (engine_InstanceMeta.Parameters.x < 0.5) return engine_InstanceMeta.Tint;
    int index = instanceTransformIndex();
    return engine_InstanceTransforms.Transforms[index].Tint;
}
mat4 instancePreviousModel() {
    if (engine_InstanceMeta.Parameters.x < 0.5) return engine_Frame.PreviousModel;
    int index = instanceTransformIndex();
    return engine_InstanceTransforms.Transforms[index].Previous;
}
#endif
