#pragma once
#include "../api/editorApi.h"
#include <nlohmann/json.hpp>

namespace IKIGAI::EDITOR::MCP {
struct ToolSpec {
	nlohmann::json definition {};
	EditorQuery (*decode)(const nlohmann::json&) = nullptr;
};
std::span<const ToolSpec> tools();
std::string invalidArgument(const ToolSpec& spec, const nlohmann::json& arguments);
nlohmann::json errorContent(EditorError error, std::string_view field = {});
nlohmann::json encodeReply(const EditorResult& result);
}
