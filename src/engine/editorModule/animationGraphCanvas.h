#pragma once

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include <functional>
#include <nlohmann/json.hpp>
#include <string>

namespace IKIGAI::EDITOR {
void DrawAnimationGraphCanvas(const nlohmann::json& document, const std::string& selectedState,
	const std::function<std::string(const nlohmann::json&)>& labelForState, const std::function<void(const std::string&)>& selectState);
}
#endif
