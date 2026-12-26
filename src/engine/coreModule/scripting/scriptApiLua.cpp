#if USE_LUA
#include "scriptApiRegistry.h"

#include "coreModule/ecs/object.h"
#include <sol/sol.hpp>

namespace IKIGAI::SCRIPTING {
namespace {
	ScriptApiValue convert(const sol::stack_proxy& argument, ScriptApiType expected) {
		const auto type = argument.get_type();
		switch (expected) {
		case ScriptApiType::Void:
			break;
		case ScriptApiType::Boolean:
			if (type == sol::type::boolean) {
				return argument.get<bool>();
			}
			break;
		case ScriptApiType::Integer:
			if (type == sol::type::number && lua_isinteger(argument.lua_state(), argument.stack_index())) {
				return argument.get<std::int64_t>();
			}
			break;
		case ScriptApiType::Number:
			if (type == sol::type::number) {
				return argument.get<double>();
			}
			break;
		case ScriptApiType::String:
			if (type == sol::type::string) {
				return argument.get<std::string>();
			}
			break;
		case ScriptApiType::Object:
			if (type == sol::type::lua_nil) {
				return std::shared_ptr<ECS::Object> {};
			}
			if (argument.is<ECS::Object*>()) {
				if (auto* object = argument.get<ECS::Object*>()) {
					return object->weak_from_this().lock();
				}
			}
			break;
		}
		throw std::invalid_argument("Unexpected argument type");
	}
}

void BindLuaScriptApi(sol::state& state) {
	const auto& entries = GetScriptApiEntries();
	for (std::size_t index = 0; index < entries.size(); ++index) {
		state.set_function(entries[index].name, [index](const sol::variadic_args& arguments, sol::this_state luaState) {
			const auto& signature = GetScriptApiEntries()[index];
			if (arguments.size() != signature.parameters.size()) {
				throw std::invalid_argument(signature.name + " expects " + std::to_string(signature.parameters.size()) + " arguments");
			}
			std::vector<ScriptApiValue> values;
			values.reserve(arguments.size());
			std::size_t position = 0;
			for (const auto& argument : arguments) {
				const auto& parameter = signature.parameters[position++];
				try {
					values.push_back(convert(argument, parameter.type));
				} catch (const std::exception& error) {
					throw std::invalid_argument(signature.name + "." + parameter.name + ": " + error.what());
				}
			}
			return std::visit(
				[luaState](const auto& result) -> sol::object {
					using T = std::decay_t<decltype(result)>;
					if constexpr (std::is_same_v<T, std::monostate>) {
						return sol::make_object(luaState, sol::lua_nil);
					}
					else if constexpr (std::is_same_v<T, std::shared_ptr<ECS::Object>>) {
						return result ? sol::make_object(luaState, result) : sol::make_object(luaState, sol::lua_nil);
					}
					else {
						return sol::make_object(luaState, result);
					}
				},
				InvokeScriptApi(index, values));
		});
	}
}
}
#endif
