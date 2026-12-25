#include "scriptParameters.h"

#include <cmath>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string_view>

namespace IKIGAI::ECS {
namespace {
	constexpr std::string_view ParameterGroups[] { "Numbers", "Booleans", "Strings" };
}

void ScriptParameters::validateDocument(const nlohmann::json& document) {
	if (!document.is_object()) {
		throw std::invalid_argument("Parameters must be an object");
	}
	for (const auto& [name, contents] : document.items()) {
		if (name != "Numbers" && name != "Booleans" && name != "Strings") {
			throw std::invalid_argument("Unknown script parameter group '" + name + "'");
		}
		if (!contents.is_object() && !contents.is_null()) {
			throw std::invalid_argument("Parameters." + name + " must map names to values");
		}
		for (const auto& [key, value] : contents.items()) {
			const bool matchesType
				= (name == "Numbers" && value.is_number()) || (name == "Booleans" && value.is_boolean()) || (name == "Strings" && value.is_string());
			if (!matchesType) {
				throw std::invalid_argument("Parameters." + name + "." + key + " has an invalid value type");
			}
		}
	}
}

void ScriptParameters::normalizeDocument(nlohmann::json& document) {
	for (const auto name : ParameterGroups) {
		if (auto& contents = document[std::string(name)]; contents.is_null()) {
			contents = nlohmann::json::object();
		}
	}
}

void ScriptParameters::validate() const {
	std::set<std::string_view> names;
	const auto registerName = [&names](const std::string& name) {
		if (name.empty() || name.find('\0') != std::string::npos) {
			throw std::invalid_argument("Script parameter names must be nonempty and cannot contain a null character");
		}
		if (!names.insert(name).second) {
			throw std::invalid_argument("Script parameter '" + name + "' has multiple types");
		}
	};
	for (const auto& [name, value] : Numbers) {
		registerName(name);
		if (!std::isfinite(value)) {
			throw std::invalid_argument("Script parameter '" + name + "' must be a finite number");
		}
	}
	for (const auto& parameter : Booleans) {
		registerName(parameter.first);
	}
	for (const auto& parameter : Strings) {
		registerName(parameter.first);
	}
}

}
