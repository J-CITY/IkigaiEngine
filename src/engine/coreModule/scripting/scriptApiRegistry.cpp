#include "scriptApiRegistry.h"
#include "scriptApiDomains.h"

#include "coreModule/ecs/object.h"
#if USE_AI
#include "coreModule/ecs/components/behaviorTreeComponent.h"
#endif
#include "reflectionModule/reflection.h"
#include "reflectionModule/reflection_macros.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace IKIGAI::SCRIPTING {
namespace {
	using ECS::Object;
	using UTILS::Any;
	using UTILS::FieldInfo;
	using UTILS::Metadata;
	using UTILS::MethodInfo;
	using UTILS::ReflectionManager;
	using UTILS::TypeId;
	using ScriptReceiver = void* (*)(Object&);

	struct NativeType {
		ScriptApiType scriptType = ScriptApiType::Void;
		Any (*toNative)(const ScriptApiValue&) = nullptr;
		ScriptApiValue (*fromNative)(const Any&) = nullptr;
	};

	template <class T> NativeType integerType() {
		return { ScriptApiType::Integer,
			[](const ScriptApiValue& value) -> Any {
				const auto integer = std::get<std::int64_t>(value);
				if (!std::in_range<T>(integer)) {
					throw std::out_of_range("Integer is out of range");
				}
				return static_cast<T>(integer);
			},
			[](const Any& value) -> ScriptApiValue {
				const auto integer = UTILS::any_cast<T>(value);
				if (!std::in_range<std::int64_t>(integer)) {
					throw std::out_of_range("Integer result is out of range");
				}
				return static_cast<std::int64_t>(integer);
			} };
	}

	template <class T> NativeType floatingType() {
		return { ScriptApiType::Number,
			[](const ScriptApiValue& value) -> Any {
				const auto number = std::get<double>(value);
				if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<T>::max()) {
					throw std::out_of_range("Number is out of range");
				}
				return static_cast<T>(number);
			},
			[](const Any& value) -> ScriptApiValue { return static_cast<double>(UTILS::any_cast<T>(value)); } };
	}

	template <class T> NativeType scalarType(ScriptApiType type) {
		return { type, [](const ScriptApiValue& value) -> Any { return std::get<T>(value); },
			[](const Any& value) -> ScriptApiValue { return UTILS::any_cast<T>(value); } };
	}

	template <class T> bool matches(TypeId id) {
		return id == ReflectionManager::GetTypeId<T>() || id == ReflectionManager::GetTypeId<const T&>();
	}

	NativeType requireType(TypeId id, const std::string& name) {
		if (id == ReflectionManager::GetTypeId<void>()) {
			return {};
		}
		if (matches<bool>(id)) {
			return scalarType<bool>(ScriptApiType::Boolean);
		}
		if (matches<int>(id)) {
			return integerType<int>();
		}
		if (matches<unsigned int>(id)) {
			return integerType<unsigned int>();
		}
		if (matches<std::int64_t>(id)) {
			return integerType<std::int64_t>();
		}
		if (matches<float>(id)) {
			return floatingType<float>();
		}
		if (matches<double>(id)) {
			return floatingType<double>();
		}
		if (matches<std::string>(id)) {
			return scalarType<std::string>(ScriptApiType::String);
		}
		if (matches<std::shared_ptr<Object>>(id)) {
			return scalarType<std::shared_ptr<Object>>(ScriptApiType::Object);
		}
		throw std::invalid_argument(name + " has an unsupported C++ script type");
	}

	struct Call {
		ScriptApiEntry entry {};
		ScriptReceiver receiver = nullptr;
		MethodInfo::Invoker invoke {};
		std::vector<NativeType> parameters {};
		NativeType result {};
	};

	bool identifier(std::string_view name) {
		constexpr std::string_view first = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_";
		constexpr std::string_view rest = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789";
		return !name.empty() && first.find(name.front()) != std::string_view::npos && name.find_first_not_of(rest, 1) == std::string_view::npos;
	}

	Call makeCall(std::string name, ScriptReceiver receiver, bool isStatic, bool pure) {
		if (!identifier(name)) {
			throw std::invalid_argument("Invalid script API name " + name);
		}
		Call call {};
		call.entry.name = std::move(name);
		call.entry.pure = pure;
		if (!isStatic) {
			if (!receiver) {
				throw std::invalid_argument(call.entry.name + " has no script receiver");
			}
			call.receiver = receiver;
			call.entry.parameters.push_back({ "target", ScriptApiType::Object });
		}
		return call;
	}

	void addParameter(Call& call, std::string name, TypeId typeId) {
		auto type = requireType(typeId, call.entry.name);
		if (!identifier(name) || std::ranges::any_of(call.entry.parameters, [&](const auto& item) { return item.name == name; })
			|| type.scriptType == ScriptApiType::Void) {
			throw std::invalid_argument(call.entry.name + " has an invalid parameter " + name);
		}
		call.entry.parameters.push_back({ std::move(name), type.scriptType });
		call.parameters.push_back(type);
	}

	void insert(std::map<std::string, Call>& calls, Call call) {
		auto name = call.entry.name;
		if (!calls.emplace(name, std::move(call)).second) {
			throw std::invalid_argument("Duplicate script API name " + name);
		}
	}

	void collectMethod(std::map<std::string, Call>& calls, const MethodInfo& method, ScriptReceiver receiver) {
		auto name = method.metadata.get<std::string>("ScriptName");
		if (name.empty()) {
			return;
		}
		const auto names = method.metadata.get<std::vector<std::string>>("ScriptArgs");
		if (!names.empty() && names.size() != method.argumentTypes.size()) {
			throw std::invalid_argument(name + " has an invalid ScriptArgs count");
		}
		auto call = makeCall(std::move(name), receiver, method.isStatic, method.metadata.get<bool>("ScriptPure"));
		for (std::size_t index = 0; index < method.argumentTypes.size(); ++index) {
			addParameter(call, names.empty() ? "arg" + std::to_string(index + 1) : names[index], method.argumentTypes[index]);
		}
		call.result = requireType(method.returnType, call.entry.name);
		call.entry.result = call.result.scriptType;
		call.invoke = method.invoke;
		insert(calls, std::move(call));
	}

	void collectField(std::map<std::string, Call>& calls, const FieldInfo& field, ScriptReceiver receiver) {
		if (auto name = field.metadata.get<std::string>("ScriptGetter"); !name.empty()) {
			auto call = makeCall(std::move(name), receiver, field.isStatic, true);
			if (!field.getter) {
				throw std::invalid_argument(call.entry.name + " requires a reflected getter");
			}
			call.result = requireType(field.typeId, call.entry.name);
			call.entry.result = call.result.scriptType;
			call.invoke = [getter = field.getter](void* receiver, const std::vector<Any>&) { return getter(receiver); };
			insert(calls, std::move(call));
		}
		if (auto name = field.metadata.get<std::string>("ScriptSetter"); !name.empty()) {
			auto call = makeCall(std::move(name), receiver, field.isStatic, false);
			if (!field.setter || field.isConst) {
				throw std::invalid_argument(call.entry.name + " requires a reflected setter");
			}
			addParameter(call, "value", field.typeId);
			call.invoke = [setter = field.setter](void* receiver, const std::vector<Any>& arguments) -> Any {
				setter(receiver, arguments.front());
				return {};
			};
			insert(calls, std::move(call));
		}
	}

	void registerObjectApi(ReflectionManager& reflection) {
#if USE_AI
		// BehaviorTreeComponent uses a hand-written descriptor, outside the reflection generator.
		using Tree = ECS::BehaviorTreeComponent;
		reflection.registerType<Tree>();
		reflection.registerStaticField<Tree, ScriptReceiver>(
			"__ScriptReceiver",
			[]() -> ScriptReceiver {
				return [](Object& object) -> void* {
					auto component = object.getComponent<Tree>();
					return component ? component.get() : nullptr;
				};
			},
			nullptr);
		reflection.registerMethod("pause", &Tree::pause,
			Metadata { { "ScriptName", std::string("BehaviorTreePause") }, { "ScriptArgs", std::vector<std::string> { "paused" } } });
		reflection.registerMethod("stop", &Tree::stop, Metadata { { "ScriptName", std::string("BehaviorTreeStop") } });
		reflection.registerMethod("restart", &Tree::restart, Metadata { { "ScriptName", std::string("BehaviorTreeRestart") } });
#endif
		reflection.registerGlobalFunction(
			"StringEquals", +[](const std::string& left, const std::string& right) { return left == right; },
			Metadata {
			{ "ScriptName", std::string("StringEquals") }, { "ScriptArgs", std::vector<std::string> { "left", "right" } }, { "ScriptPure", true } });
		reflection.registerType<Object>();
		reflection.registerStaticField<Object, ScriptReceiver>(
			"__ScriptReceiver", []() -> ScriptReceiver { return [](Object& object) -> void* { return &object; }; }, nullptr);
		reflection.registerMethod("getName", &Object::getName, Metadata { { "ScriptName", std::string("ObjectGetName") }, { "ScriptPure", true } });
		reflection.registerMethod("setName", &Object::setName,
			Metadata { { "ScriptName", std::string("ObjectSetName") }, { "ScriptArgs", std::vector<std::string> { "name" } } });
		reflection.registerField<Object, bool>("Visible", &Object::getIsSelfVisible, &Object::setVisible,
			Metadata { { "ScriptGetter", std::string("ObjectGetVisible") }, { "ScriptSetter", std::string("ObjectSetVisible") } });
	}

	struct Registry {
		std::vector<ScriptApiEntry> entries {};
		std::vector<Call> calls {};

		Registry() {
			UTILS::RegisterGeneratedReflection();
			auto& reflection = ReflectionManager::Instance();
			registerObjectApi(reflection);
			RegisterTransformScriptApi(reflection);
			RegisterComponentScriptApi(reflection);
			RegisterSceneScriptApi(reflection);
			RegisterInputScriptApi(reflection);
			RegisterNetworkScriptApi(reflection);
			RegisterPhysicsScriptApi(reflection);
			std::map<std::string, Call> discovered;
			const auto collect = [&](const UTILS::TypeInfo& type) {
				const auto resolve = type.mFields.find("__ScriptReceiver");
				const auto receiver = resolve != type.mFields.end() ? resolve->second.get<ScriptReceiver>(nullptr) : nullptr;
				for (const auto& [key, method] : type.mMethods) {
					collectMethod(discovered, method, receiver);
				}
				for (const auto& [key, field] : type.mFields) {
					collectField(discovered, field, receiver);
				}
			};
			collect(reflection.getGlobalScope());
			for (const auto& [key, field] : reflection.getGlobalProperties()) {
				collectField(discovered, field, nullptr);
			}
			for (const auto& [id, type] : reflection.getTypes()) {
				collect(type);
			}
			entries.reserve(discovered.size());
			calls.reserve(discovered.size());
			for (auto& [name, call] : discovered) {
				entries.push_back(std::move(call.entry));
				calls.push_back(std::move(call));
			}
		}
	};

	const Registry& registry() {
		static const Registry registered;
		return registered;
	}
}

ECS::Object& RequireScriptTarget(const std::shared_ptr<ECS::Object>& target) {
	if (!target || !target->isAlive()) {
		throw std::invalid_argument("Target object is missing or has expired");
	}
	return *target;
}

const std::vector<ScriptApiEntry>& GetScriptApiEntries() {
	return registry().entries;
}

ScriptApiValue InvokeScriptApi(std::size_t index, std::span<const ScriptApiValue> arguments) {
	const auto& registered = registry();
	const auto& entry = registered.entries.at(index);
	const auto& call = registered.calls[index];
	if (arguments.size() != entry.parameters.size()) {
		throw std::invalid_argument(entry.name + " expects " + std::to_string(entry.parameters.size()) + " arguments");
	}
	void* receiver = nullptr;
	std::size_t offset = 0;
	try {
		if (call.receiver) {
			const auto& target = std::get<std::shared_ptr<Object>>(arguments.front());
			receiver = call.receiver(RequireScriptTarget(target));
			if (!receiver) {
				throw std::invalid_argument("Target object lacks the required component");
			}
			offset = 1;
		}
		std::vector<Any> nativeArguments;
		nativeArguments.reserve(call.parameters.size());
		for (std::size_t position = 0; position < call.parameters.size(); ++position) {
			nativeArguments.push_back(call.parameters[position].toNative(arguments[offset + position]));
		}
		auto result = call.invoke(receiver, nativeArguments);
		return call.result.fromNative ? call.result.fromNative(result) : ScriptApiValue {};
	} catch (const std::exception& error) {
		throw std::runtime_error(entry.name + ": " + error.what());
	}
}
}
