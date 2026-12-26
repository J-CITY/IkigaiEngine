#pragma once
#include "../api/editorApi.h"
#include <functional>
#include <nlohmann/json.hpp>

namespace IKIGAI::EDITOR::MCP {
struct ToolSpec {
	nlohmann::json definition {};
	std::function<EditorQuery(const nlohmann::json&)> decode {};
	Feature feature = Feature::Read;
};
std::span<const ToolSpec> tools();
std::string invalidArgument(const ToolSpec& spec, const nlohmann::json& arguments);
nlohmann::json errorContent(EditorError error, std::string_view field = {});
nlohmann::json encodeReply(const EditorResult& result);
}
