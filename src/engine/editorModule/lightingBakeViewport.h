#pragma once

#ifdef USE_EDITOR
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
struct LightingBakeJob;
struct LightingBakeScene;
bool DrawLightingBakeViewport(SCENE_SYSTEM::Scene& scene, LightingBakeJob& settings, const LightingBakeScene& snapshot, bool editable);
bool LightingBakeViewportCapturesMouse() noexcept;
}
#endif
