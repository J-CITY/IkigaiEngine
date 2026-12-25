#pragma once

#include <map>
#include <nlohmann/json_fwd.hpp>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>
#include <string>
#include <type_traits>

namespace IKIGAI::ECS {

struct ScriptParameters {
	using NumberMap = std::map<std::string, double>;
	using BooleanMap = std::map<std::string, bool>;
	using StringMap = std::map<std::string, std::string>;

	NumberMap Numbers {};
	BooleanMap Booleans {};
	StringMap Strings {};

	void validate() const;

	template <class Context> static constexpr auto serde(Context& context, ScriptParameters& value) {
		constexpr bool jsonContext = std::is_same_v<typename Context::Adaptor, nlohmann::json>;
		if constexpr (jsonContext && !Context::is_serialize) {
			validateDocument(context.adaptor);
		}
		auto descriptor = serde::serde_struct(context, value)
							  .field(&ScriptParameters::Numbers, "Numbers", serde::attribute::default_ { NumberMap {} })
							  .field(&ScriptParameters::Booleans, "Booleans", serde::attribute::default_ { BooleanMap {} })
							  .field(&ScriptParameters::Strings, "Strings", serde::attribute::default_ { StringMap {} });
		if constexpr (jsonContext && Context::is_serialize) {
			normalizeDocument(context.adaptor);
		}
		return descriptor;
	}

private:
	static void validateDocument(const nlohmann::json& document);
	static void normalizeDocument(nlohmann::json& document);
};

}
