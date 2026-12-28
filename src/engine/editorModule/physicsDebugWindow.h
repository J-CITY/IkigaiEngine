#pragma once

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::CHEATS {
class CheatRender;
}

namespace IKIGAI::EDITOR {
void DrawArenaPrompt(SCENE_SYSTEM::Scene& scene);
void DrawPhysicsDebug(SCENE_SYSTEM::Scene& scene, bool clothPreview = false, CHEATS::CheatRender* cheats = nullptr);
}
