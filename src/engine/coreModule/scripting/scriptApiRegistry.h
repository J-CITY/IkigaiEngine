#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace IKIGAI::ECS {
class Object;
}

namespace IKIGAI::SCRIPTING {
enum class ScriptApiType { Void, Boolean, Integer, Number, String, Object };

struct ScriptApiParameter {
	std::string name {};
	ScriptApiType type = ScriptApiType::Void;
};

struct ScriptApiEntry {
	std::string name {};
	std::vector<ScriptApiParameter> parameters {};
	ScriptApiType result = ScriptApiType::Void;
	bool pure = false;
};

using ScriptApiValue = std::variant<std::monostate, bool, std::int64_t, double, std::string, std::shared_ptr<ECS::Object>>;

// Indices are shared with InvokeScriptApi. Generated reflection is registered before discovery.
const std::vector<ScriptApiEntry>& GetScriptApiEntries();
ScriptApiValue InvokeScriptApi(std::size_t index, std::span<const ScriptApiValue> arguments);
}
