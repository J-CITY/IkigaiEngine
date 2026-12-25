#pragma once

#if USE_IKIGAI_SCRIPT || USE_LUA
#include <string>
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::SCENE_SYSTEM {
class SceneManager;
}
namespace IKIGAI::UI {
class ViewStore;
}
namespace IKIGAI::SCRIPTING {
enum class ScriptEvent { Timeline, UI };
void DispatchScriptEvent(ECS::Object& owner, ScriptEvent event, const std::string& name);
#if USE_JSON_VIEWS && !defined(OCULUS)
void RegisterScriptUiBindings(UI::ViewStore& store, SCENE_SYSTEM::SceneManager& manager);
#endif
}
#endif
