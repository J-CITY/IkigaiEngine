#pragma once
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "nodeGraphEditor.h"
#include <nlohmann/json.hpp>
#include <string>

namespace IKIGAI::EDITOR {
class AnimationGraphEditorBase;
class AnimationGraphCanvas {
public:
	void draw(AnimationGraphEditorBase& editor, const std::string& active);
	static void validateLayout(const nlohmann::json& document);

private:
	NodeGraphEditor mGraph {};
};
}
#endif
