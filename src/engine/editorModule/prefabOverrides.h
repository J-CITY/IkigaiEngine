#pragma once
#ifdef USE_EDITOR
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::SCENE_SYSTEM::DOCUMENT {
struct Instance;
}
namespace IKIGAI::EDITOR::PREFABS {
void ApplyRootOverrides(int id);
void DrawOverrides(const ECS::Object& object, const SCENE_SYSTEM::DOCUMENT::Instance& instance);
}
#endif
