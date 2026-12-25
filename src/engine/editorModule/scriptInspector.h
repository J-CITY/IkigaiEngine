#pragma once

#if defined(USE_EDITOR) && (USE_LUA || USE_IKIGAI_SCRIPT)
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace IKIGAI::ECS {
class ComponentBase;
class Object;
}

namespace IKIGAI::EDITOR {
struct ScriptInspectorState {
	std::string parameterName {};
	std::string directory = "/scripts";
	int parameterType = 0;
};

// Returns true when this component is handled by the script inspector.
bool DrawSceneScript(ECS::Object& object, ECS::ComponentBase& component, ScriptInspectorState& state);
bool DrawPrefabScripts(nlohmann::json& components, ScriptInspectorState& state);
bool IsScriptComponentKey(const std::string& type);

#if USE_IKIGAI_SCRIPT
void AssignIkigaiScript(ECS::Object& object, std::string path);
#endif
}
#endif
