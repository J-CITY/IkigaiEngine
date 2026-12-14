#pragma once
#if USE_IKIGAI_SCRIPT
#include <string>
#include <string_view>

namespace IkigaiScript {
class IkigaiScriptInterpreter;
}

namespace IKIGAI::SCRIPTING {
// Install host bindings first. The interpreter retains spans into sourceStorage.
void loadIkigaiScript(IkigaiScript::IkigaiScriptInterpreter& vm, const std::string& path, std::string_view bytes, std::string& sourceStorage);
}
#endif
