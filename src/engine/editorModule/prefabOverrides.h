#pragma once
#ifdef USE_EDITOR
#include "sceneModule/sceneDocument.h"
#include <functional>
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::SCENE_SYSTEM::DOCUMENT {
struct Instance;
}
namespace IKIGAI::EDITOR::PREFABS {
void SetTimelinePreviewCallbacks(std::function<bool()> active, std::function<void()> stop);
void StopTimelinePreview();
void ApplyRootOverrides(int id);
void DrawOverrides(const ECS::Object& object, const SCENE_SYSTEM::DOCUMENT::Instance& instance);
std::size_t ReloadInstances(const std::string& path, const SCENE_SYSTEM::DOCUMENT::ReadFn& read);
}
#endif
