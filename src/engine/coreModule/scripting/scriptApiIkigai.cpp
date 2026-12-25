#if USE_IKIGAI_SCRIPT
#include "ikigaiScriptBinder.h"

#include "coreModule/ecs/object.h"
#include "scriptApiRegistry.h"

#include <utility>

namespace IKIGAI::SCRIPTING {
void IkigaiScriptBinder::bindScriptApi() {
	const auto& entries = GetScriptApiEntries();
	for (std::size_t index = 0; index < entries.size(); ++index) {
		const auto& entry = entries[index];
		vm.newFunction(entry.name, IkigaiScript::Lambda([this, index](const Args& arguments) -> V {
			const auto& signature = GetScriptApiEntries()[index];
			if (arguments.size() != signature.parameters.size()) {
				throw std::invalid_argument(signature.name + " expects " + std::to_string(signature.parameters.size()) + " arguments");
			}
			std::vector<ScriptApiValue> values;
			values.reserve(arguments.size());
			for (std::size_t position = 0; position < arguments.size(); ++position) {
				const auto& parameter = signature.parameters[position];
				const auto& argument = arguments[position];
				try {
					switch (parameter.type) {
					case ScriptApiType::Void:
						throw std::logic_error("Void is not a parameter type");
					case ScriptApiType::Boolean:
						values.emplace_back(read<bool>(argument));
						break;
					case ScriptApiType::Integer:
						values.emplace_back(read<std::int64_t>(argument));
						break;
					case ScriptApiType::Number:
						values.emplace_back(read<double>(argument));
						break;
					case ScriptApiType::String:
						values.emplace_back(read<std::string>(argument));
						break;
					case ScriptApiType::Object: {
						if (argument && argument->getType() == IkigaiScript::Type::Null) {
							values.emplace_back(std::shared_ptr<ECS::Object> {});
							break;
						}
						if (!argument || argument->getType() != IkigaiScript::Type::Class || !argument->getClass()
							|| argument->getClass()->name != names.at(typeid(ECS::Object))) {
							throw std::invalid_argument("Expected object reference");
						}
						const auto id = read<size_t>(argument->getClass()->variables.at("__handle"));
						const auto& handle = handles.at(id);
						if (handle.type != typeid(ECS::Object)) {
							throw std::invalid_argument("Wrong object handle type");
						}
						// Allow ObjectIsValid to inspect an expired handle. Receivers check liveness before access.
						values.emplace_back(std::any_cast<const std::weak_ptr<ECS::Object>&>(handle.value).lock());
						break;
					}
					}
				} catch (const std::exception& error) {
					throw std::invalid_argument(signature.name + "." + parameter.name + ": " + error.what());
				}
			}
			return std::visit(
				[this](const auto& result) -> V {
					using T = std::decay_t<decltype(result)>;
					if constexpr (std::is_same_v<T, std::monostate>) {
						return vm.makeValue();
					}
					else if constexpr (std::is_same_v<T, std::shared_ptr<ECS::Object>>) {
						return result ? object(*result) : vm.makeValue();
					}
					else {
						if constexpr (std::is_same_v<T, std::int64_t>) {
							if (!std::in_range<IkigaiScript::Int>(result)) {
								throw std::out_of_range("Integer result cannot be represented by IkigaiScript");
							}
						}
						return value(result);
					}
				},
				InvokeScriptApi(index, values));
		}));
	}
}
}
#endif
