#include "scriptUi.h"
#include "utilsModule/stringUtils.h"
#include "view.h"
#include <stdexcept>
#include <string_view>
#if USE_LUA
#include <sol/sol.hpp>
#endif
#if USE_IKIGAI_SCRIPT
#include "scriptModule/ikigaiScriptLoader.h"
#include <Library/ikigaiScript.h>
#endif

namespace IKIGAI::UI {
namespace {
	class ScriptController : public Controller {
		std::string path;
		bool registering = false;
		ScriptUi* drawing = nullptr;

		static std::string identifier(const Json& value) {
			auto name = value.get<std::string>();
			if (name.empty() || name.find('\0') != std::string::npos || name.find("###") != std::string::npos) {
				throw std::runtime_error("Expected a non-empty UI name without NUL or ###");
			}
			return name;
		}

		void exportWidget(const std::string& name, const std::string& function) {
			requireFunction(function, true);
			if (widgets.contains(name)) {
				throw std::runtime_error("Duplicate widget '" + name + "'");
			}
			widgets.emplace(name, [this, function](const std::string& nodeId) {
				if (drawing) {
					throw std::runtime_error("Nested script widget invocation");
				}
				try {
					ScriptUi ui(nodeId);
					drawing = &ui;
					struct Reset {
						ScriptUi*& current;
						~Reset() {
							current = nullptr;
						}
					} reset { drawing };
					run(function, {});
					ui.finish();
				} catch (const std::exception& error) {
					throw std::runtime_error(path + ": " + function + ": " + error.what());
				}
			});
		}

	protected:
		std::shared_ptr<Controller> host;
		bool active = false;
		virtual Json run(const std::string& name, const std::vector<Json>& args) = 0;
		Json call(const std::string& name, const std::vector<Json>& args) {
			try {
				return run(name, args);
			} catch (const std::exception& error) {
				throw std::runtime_error(path + ": " + name + ": " + error.what());
			}
		}
		virtual void requireFunction(const std::string& name, bool drawing = false) = 0;
		Json invokeUi(std::string_view name, const std::vector<Json>& args) {
			if (name == "RegisterWindow" || name == "RegisterCheat") {
				if (!registering || window) {
					throw std::runtime_error("UI." + std::string(name) + " requires a standalone script with exactly one registration");
				}
				if (args.size() != 3 && args.size() != 4) {
					throw std::runtime_error("UI." + std::string(name) + " expects id, title, draw function and optional host");
				}
				window = ScriptWindow { identifier(args[0]), identifier(args[1]), identifier(args[2]),
					args.size() == 4 ? identifier(args[3]) : std::string {}, name == "RegisterCheat" };
				return nullptr;
			}
			if (!drawing) {
				throw std::runtime_error("UI." + std::string(name) + " is only available while drawing a widget");
			}
			return drawing->invoke(name, args);
		}
		Controller& native(bool mutate = false) {
			if (!host)
				throw std::runtime_error("This window has no native host");
			if (mutate && !active)
				throw std::runtime_error("Host mutation is forbidden while loading/validating a view");
			return *host;
		}

	public:
		ScriptController(const Json& descriptor, std::shared_ptr<Controller> api)
			: path(descriptor.value("path", std::string()))
			, registering(descriptor.value("direct", false))
			, host(std::move(api)) { }
		void bindHost(std::shared_ptr<Controller> api) override {
			if (active || !window || window->host.empty() || !api || host) {
				throw std::runtime_error("Invalid host binding for " + path);
			}
			host = std::move(api);
		}
		void activate() override {
			active = true;
		}
		void exports(const Json& descriptor) {
			if (registering) {
				registering = false;
				if (!window) {
					throw std::runtime_error("Standalone script must call UI.RegisterWindow or UI.RegisterCheat");
				}
				exportWidget(window->draw, window->draw);
			}
			const auto drawFunctions = descriptor.value("widgets", Json::object());
			if (!drawFunctions.is_object()) {
				throw std::runtime_error("Controller widgets must be an object");
			}
			for (const auto& [name, function] : drawFunctions.items()) {
				exportWidget(identifier(name), identifier(function));
			}
			const auto props = descriptor.value("properties", Json::object());
			const auto cmds = descriptor.value("commands", Json::object());
			if (!props.is_object() || !cmds.is_object())
				throw std::runtime_error("Script properties/commands must be objects");
			for (const auto& [name, p] : props.items()) {
				const auto getter = p.at("get").get<std::string>();
				const auto setter = p.value("set", std::string());
				const auto commit = p.value("commit", std::string());
				requireFunction(getter);
				const auto type = ParseValueType(p.at("type").get<std::string>());
				const bool integerConditions = descriptor.at("backend") == "ikigai";
				Property property { type,
					[this, getter, type, integerConditions] {
						auto value = call(getter, { });
						// This interpreter represents relational results as Int(0/1).
						if (integerConditions && type == ValueType::Boolean && value.is_number_integer() && (value == 0 || value == 1))
							return Json(value == 1);
						return value;
					},
					{ }, { } };
				if (!setter.empty()) {
					requireFunction(setter);
					property.set = [this, setter](const Json& value) { call(setter, { value }); };
				}
				if (!commit.empty()) {
					requireFunction(commit);
					property.commit = [this, commit](const Json& before, const Json& after) { call(commit, { before, after }); };
				}
				properties.emplace(name, std::move(property));
			}
			for (const auto& [name, c] : cmds.items()) {
				auto function = c.at("call").get<std::string>();
				requireFunction(function);
				Arguments arguments;
				auto args = c.value("args", Json::object());
				if (!args.is_object())
					throw std::runtime_error("Command args must declare an object of types");
				for (const auto& [key, type] : args.items())
					arguments.emplace(key, ParseValueType(type.get<std::string>()));
				commands.emplace(name, Command { std::move(arguments), [this, function](const Json& args) { call(function, { args }); } });
			}
		}
	};

#if USE_LUA
	class LuaController final : public ScriptController {
		sol::state vm;
		sol::object toLua(const Json& value) {
			if (value.is_null())
				return sol::make_object(vm, sol::lua_nil);
			if (value.is_boolean())
				return sol::make_object(vm, value.get<bool>());
			if (value.is_number_integer())
				return sol::make_object(vm, value.get<int64_t>());
			if (value.is_number())
				return sol::make_object(vm, value.get<double>());
			if (value.is_string())
				return sol::make_object(vm, value.get<std::string>());
			if (!value.is_object())
				throw std::runtime_error("Expected scalar or command arguments");
			sol::table table = vm.create_table();
			for (const auto& [key, v] : value.items())
				table[key] = toLua(v);
			return sol::make_object(vm, table);
		}
		Json fromLua(const sol::object& value) {
			switch (value.get_type()) {
			case sol::type::lua_nil:
				return nullptr;
			case sol::type::boolean:
				return value.as<bool>();
			case sol::type::string:
				return value.as<std::string>();
			case sol::type::number:
				if (value.is<int64_t>())
					return value.as<int64_t>();
				return value.as<double>();
			default:
				throw std::runtime_error("UI values must be scalar");
			}
		}
		void requireFunction(const std::string& name, bool drawing) override {
			sol::object function = vm[name];
			if (function.get_type() != sol::type::function)
				throw std::runtime_error("Missing Lua function '" + name + "'");
			if (drawing) {
				lua_Debug info {};
				function.push();
				if (!lua_getinfo(vm.lua_state(), ">u", &info) || info.nparams != 0 || info.isvararg) {
					throw std::runtime_error("Lua widget '" + name + "' must take no arguments");
				}
			}
		}
		Json run(const std::string& name, const std::vector<Json>& args) override {
			sol::protected_function function = vm[name];
			std::vector<sol::object> values;
			for (const auto& arg : args)
				values.push_back(toLua(arg));
			auto result = function(sol::as_args(values));
			if (!result.valid()) {
				sol::error error = result;
				throw std::runtime_error(error.what());
			}
			if (!result.return_count())
				return nullptr;
			return fromLua(result.get<sol::object>());
		}

	public:
		LuaController(const Json& descriptor, const std::string& source, std::shared_ptr<Controller> host)
			: ScriptController(descriptor, std::move(host)) {
			vm.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			auto ui = vm.create_named_table("UI");
			auto install = [&](std::string_view name) {
				ui.set_function(std::string(name), [this, name](const sol::variadic_args& args) {
					std::vector<Json> values;
					values.reserve(args.size());
					for (const auto& value : args) {
						values.push_back(fromLua(value.get<sol::object>()));
					}
					return toLua(invokeUi(name, values));
				});
			};
			for (const auto name : ScriptUi::functions()) {
				install(name);
			}
			install("RegisterWindow");
			install("RegisterCheat");
			auto bridge = vm.create_named_table("Host");
			bridge.set_function("Get", [this](const std::string& name) { return toLua(native().get(name)); });
			bridge.set_function("Set", [this](const std::string& name, sol::object value) { native(true).set(name, fromLua(value)); });
			bridge.set_function("Call", [this](const std::string& name, sol::table args) {
				Json values = Json::object();
				for (const auto& pair : args) {
					if (pair.first.get_type() != sol::type::string)
						throw std::runtime_error("Command keys must be strings");
					values[pair.first.as<std::string>()] = fromLua(pair.second);
				}
				native(true).invoke(name, values);
			});
			auto result = vm.safe_script(UTILS::NormalizeTextInput(source), sol::script_pass_on_error, "@" + descriptor.value("path", std::string()));
			if (!result.valid()) {
				sol::error error = result;
				throw std::runtime_error(error.what());
			}
		}
	};
#endif

#if USE_IKIGAI_SCRIPT
	class IkController final : public ScriptController {
		// The interpreter retains source spans: source must outlive vm.
		std::string source;
		IkigaiScript::IkigaiScriptInterpreter vm;
		using V = IkigaiScript::ValuePtr;
		V toIk(const Json& value) {
			if (value.is_null())
				return vm.makeValue();
			if (value.is_boolean())
				return vm.makeValue(value.get<bool>());
			if (value.is_number_integer())
				return vm.makeValue(static_cast<IkigaiScript::Int>(value.get<int64_t>()));
			if (value.is_number())
				return vm.makeValue(static_cast<IkigaiScript::Float>(value.get<double>()));
			if (value.is_string())
				return vm.makeValue(value.get<std::string>());
			if (!value.is_object())
				throw std::runtime_error("Expected scalar or command arguments");
			auto map = std::make_shared<IkigaiScript::Dictionary>();
			for (const auto& [key, v] : value.items())
				map->emplace(vm.makeValue(key)->getHash(), toIk(v));
			return vm.makeValue(map);
		}
		Json fromIk(const V& value) {
			if (!value)
				return nullptr;
			switch (value->getType()) {
			case IkigaiScript::Type::Null:
				return nullptr;
			case IkigaiScript::Type::Bool:
				return value->getBool();
			case IkigaiScript::Type::Int:
				return value->getInt();
			case IkigaiScript::Type::Float:
				return value->getFloat();
			case IkigaiScript::Type::String:
				return value->getString();
			default:
				throw std::runtime_error("UI values must be scalar");
			}
		}
		std::string string(const V& v) {
			if (!v || v->getType() != IkigaiScript::Type::String)
				throw std::runtime_error("Expected string");
			return v->getString();
		}
		void requireFunction(const std::string& name, bool drawing) override {
			const auto& functions = vm.getGlobalScope()->functions;
			const auto found = functions.find(name);
			if (found == functions.end() || !found->second) {
				throw std::runtime_error("Missing IkigaiScript function '" + name + "'");
			}
			if (drawing) {
				const auto& function = *found->second;
				const auto body = found->second->getBodyType();
				if (!function.argNames.empty() || function.isCoro || function.isSuspending || !function.genericParams.empty()
					|| (body != IkigaiScript::FunctionBodyType::Subexpressions && body != IkigaiScript::FunctionBodyType::Bytecode)) {
					throw std::runtime_error("IkigaiScript widget '" + name + "' must be a synchronous script function with no arguments");
				}
			}
		}
		Json run(const std::string& name, const std::vector<Json>& args) override {
			try {
				IkigaiScript::List values;
				for (const auto& arg : args)
					values.push_back(toIk(arg));
				auto result = vm.callFunction(name, values);
				if (vm.__EXEPTION__ != IkigaiScript::ExceptionType::None)
					throw std::runtime_error(vm.__DEBUG_OUT__);
				return fromIk(result);
			} catch (const IkigaiScript::Exception& e) {
				throw std::runtime_error(e.errStr);
			} catch (const IkigaiScript::YieldSignal&) {
				throw std::runtime_error("A UI callback must complete synchronously");
			}
		}

	public:
		IkController(const Json& descriptor, const std::string& input, std::shared_ptr<Controller> host)
			: ScriptController(descriptor, std::move(host)) {
			auto ui = vm.newModule("UI", 0, {});
			auto install = [&](std::string_view name) {
				vm.newFunction(std::string(name), ui, IkigaiScript::Lambda([this, name](const IkigaiScript::List& args) {
					try {
						std::vector<Json> values;
						values.reserve(args.size());
						for (const auto& value : args) {
							values.push_back(fromIk(value));
						}
						// IkigaiScript represents comparisons as Int(0/1).
						const auto booleanIndex = name == "Checkbox" ? 1u : name == "Rect" ? 5u : values.size();
						if (booleanIndex < values.size()) {
							auto& value = values[booleanIndex];
							if (value.is_number_integer() && (value == 0 || value == 1)) {
								value = value == 1;
							}
						}
						return toIk(invokeUi(name, values));
					} catch (const IkigaiScript::Exception&) {
						throw;
					} catch (const std::exception& error) {
						// The source parser catches native exceptions during top-level evaluation.
						// Keep the diagnostic for loadIkigaiScript as well as the bytecode VM.
						vm.__DEBUG_OUT__ = "UI." + std::string(name) + ": " + error.what();
						throw IkigaiScript::Exception(vm.__DEBUG_OUT__);
					}
				}));
			};
			for (const auto name : ScriptUi::functions()) {
				install(name);
			}
			install("RegisterWindow");
			install("RegisterCheat");
			auto bridge = vm.newModule("Host", 0, { });
			vm.newFunction("Get", bridge, IkigaiScript::Lambda([this](const IkigaiScript::List& args) {
				if (args.size() != 1)
					throw std::runtime_error("Host.Get expects a name");
				return toIk(native().get(string(args[0])));
			}));
			vm.newFunction("Set", bridge, IkigaiScript::Lambda([this](const IkigaiScript::List& args) {
				if (args.size() != 2)
					throw std::runtime_error("Host.Set expects name, value");
				native(true).set(string(args[0]), fromIk(args[1]));
				return vm.makeValue();
			}));
			vm.newFunction("Call", bridge, IkigaiScript::Lambda([this](const IkigaiScript::List& args) {
				if (args.size() != 2 || args[1]->getType() != IkigaiScript::Type::Map)
					throw std::runtime_error("Host.Call expects name, argument map");
				const auto name = string(args[0]);
				auto& api = native(true);
				auto& map = *args[1]->getDictionary();
				const auto& signature = api.commands.at(name).arguments;
				if (map.size() != signature.size())
					throw std::runtime_error("Wrong native argument count");
				Json values = Json::object();
				for (const auto& [key, type] : signature)
					values[key] = fromIk(map.at(vm.makeValue(key)->getHash()));
				api.invoke(name, values);
				return vm.makeValue();
			}));
			SCRIPTING::loadIkigaiScript(vm, descriptor.value("path", std::string()), input, source);
		}
	};
#endif
}
std::shared_ptr<Controller> CreateScriptController(const Json& descriptor, const std::string& source, std::shared_ptr<Controller> host) {
	const auto backend = descriptor.at("backend").get<std::string>();
	std::shared_ptr<ScriptController> result;
	if (backend == "lua") {
#if USE_LUA
		result = std::make_shared<LuaController>(descriptor, source, std::move(host));
#else
		throw std::runtime_error("Lua UI controller requested, but USE_LUA is disabled");
#endif
	}
	else if (backend == "ikigai") {
#if USE_IKIGAI_SCRIPT
		result = std::make_shared<IkController>(descriptor, source, std::move(host));
#else
		throw std::runtime_error("IkigaiScript UI controller requested, but USE_IKIGAI_SCRIPT is disabled");
#endif
	}
	else
		throw std::runtime_error("Unknown UI controller backend '" + backend + "'");
	try {
		result->exports(descriptor);
	} catch (const std::exception& error) {
		throw std::runtime_error(descriptor.value("path", std::string()) + ": " + error.what());
	}
	return result;
}
}
