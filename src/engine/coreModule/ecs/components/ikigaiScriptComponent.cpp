#if USE_IKIGAI_SCRIPT
// Parse the script AST before Windows headers define the Yield macro.
#include "coreModule/scripting/ikigaiScriptBinder.h"

#include "coreModule/ecs/object.h"
#include "coreModule/scripting/scriptResourceHost.h"
#include "ikigaiScriptComponent.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "scriptModule/ikigaiScriptRuntime.h"
#include "scriptModule/scriptFileWatcher.h"
#include "scriptModule/scriptVfsPath.h"
#include "windowModule/inputManager/inputManager.h"
#include "windowModule/window/window.h"
#include <limits>

namespace IKIGAI::ECS {
namespace {
	bool canControlCamera() {
		const bool focused = RESOURCES::ServiceManager::Get<WINDOW::Window>().hasFocus();
#if !defined(OCULUS)
		if (focused && RESOURCES::ServiceManager::Check<INPUT_SYSTEM::InputManager>()) {
			const auto capture = RESOURCES::ServiceManager::Get<INPUT_SYSTEM::InputManager>().getUiCapture();
			return !capture.keyboard && !capture.mouse;
		}
#endif
		return focused;
	}

	template <class T>
	void bindParameter(IkigaiScript::IkigaiScriptInterpreter& vm, const char* functionName, std::shared_ptr<const ScriptParameters> settings,
		std::map<std::string, T> ScriptParameters::* field) {
		using namespace IkigaiScript;
		vm.newFunction(functionName, [&vm, settings = std::move(settings), field, functionName](const List& args) {
			if (args.size() != 2 || !args[0] || args[0]->getType() != Type::String || !args[1]) {
				throw std::invalid_argument(std::string(functionName) + " expects a string name and a fallback value");
			}
			const auto& values = (*settings).*field;
			const auto found = values.find(args[0]->getString());
			const auto& fallback = args[1];
			if constexpr (std::is_same_v<T, double>) {
				if (fallback->getType() != Type::Float && fallback->getType() != Type::Int) {
					throw std::invalid_argument(std::string(functionName) + " expects a numeric fallback");
				}
				if (found == values.end()) {
					return vm.makeValue(fallback->getType() == Type::Float ? fallback->getFloat() : static_cast<Float>(fallback->getInt()));
				}
				if (found->second < std::numeric_limits<Float>::lowest() || found->second > std::numeric_limits<Float>::max()) {
					throw std::invalid_argument("Script parameter '" + found->first + "' exceeds the range of IkigaiScript numbers");
				}
				return vm.makeValue(static_cast<Float>(found->second));
			}
			else if constexpr (std::is_same_v<T, bool>) {
				if (fallback->getType() != Type::Bool && fallback->getType() != Type::Int) {
					throw std::invalid_argument(std::string(functionName) + " expects a boolean fallback");
				}
				return vm.makeValue(found == values.end() ? fallback->getBool() : found->second);
			}
			else {
				if (fallback->getType() != Type::String) {
					throw std::invalid_argument(std::string(functionName) + " expects a string fallback");
				}
				return vm.makeValue(found == values.end() ? fallback->getString() : found->second);
			}
		});
	}

	SCRIPTING::IkigaiScriptRuntime::InstallBindings scriptBindings(Object& owner, const ScriptParameters& parameters) {
		return [&owner, &parameters](IkigaiScript::IkigaiScriptInterpreter& vm) {
			auto bindings = std::make_shared<SCRIPTING::IkigaiScriptBinder>(vm, canControlCamera);
			vm.getGlobalScope()->insertVar("owner", bindings->object(owner));
			const auto settings = std::make_shared<const ScriptParameters>(parameters);
			bindParameter(vm, "parameterNumber", settings, &ScriptParameters::Numbers);
			bindParameter(vm, "parameterBool", settings, &ScriptParameters::Booleans);
			bindParameter(vm, "parameterString", settings, &ScriptParameters::Strings);
			return bindings;
		};
	}
}

IkigaiScriptComponent::IkigaiScriptComponent(UTILS::Ref<Object> object)
	: ComponentBase(object) {
	__NAME__ = "IkigaiScriptComponent";
}
IkigaiScriptComponent::IkigaiScriptComponent(UTILS::Ref<Object> object, const std::string& script)
	: IkigaiScriptComponent(object) {
	path = script;
}
IkigaiScriptComponent::IkigaiScriptComponent(UTILS::Ref<Object> object, const Descriptor& d)
	: IkigaiScriptComponent(object, d.Path) {
	setParameters(d.Parameters);
}
IkigaiScriptComponent::IkigaiScriptComponent(const IkigaiScriptComponent& o)
	: ComponentBase(o)
	, path(o.path)
	, parameters(o.parameters) { }
IkigaiScriptComponent& IkigaiScriptComponent::operator=(const IkigaiScriptComponent& o) {
	if (this != &o) {
		onDestroy();
		ComponentBase::operator=(o);
		path = o.path;
		parameters = o.parameters;
	}
	return *this;
}
IkigaiScriptComponent::IkigaiScriptComponent(IkigaiScriptComponent&&) noexcept = default;
IkigaiScriptComponent& IkigaiScriptComponent::operator=(IkigaiScriptComponent&&) noexcept = default;
IkigaiScriptComponent::~IkigaiScriptComponent() {
	onDestroy();
}
IkigaiScriptComponent::Descriptor IkigaiScriptComponent::getDescriptor() const {
	Descriptor d;
	d.Type = GetType<IkigaiScriptComponent>();
	d.Path = path;
	d.Parameters = parameters;
	return d;
}
const ScriptParameters& IkigaiScriptComponent::getParameters() const {
	return parameters;
}
void IkigaiScriptComponent::setParameters(ScriptParameters values) {
	values.validate();
	parameters = std::move(values);
}
bool IkigaiScriptComponent::isScriptOk() const {
	return runtime && runtime->isOk();
}
void IkigaiScriptComponent::attachFileWatch() {
#if defined(USE_FILE_WATCHER)
	if (fileWatchHandle || path.empty()) {
		return;
	}
	auto& world = obj->getWorld();
	auto* manager = world.getComponentManager();
	const auto handle = manager->getComponentHandle<IkigaiScriptComponent>(obj->getID());
	if (manager->resolveComponent(handle) != this) {
		// OnAwake may run on the temporary component before insertion.
		return;
	}
	const auto vfsPath = SCRIPTING::IkigaiScriptVfsPath(path);
	fileWatchHandle = SCRIPTING::scriptFileWatcher().watch(vfsPath, [components = world.getComponentManagerWeak(), handle]() {
		if (const auto manager = components.lock()) {
			if (auto* script = manager->resolveComponent(handle)) {
				script->reloadScript();
			}
		}
	});
#endif
}

void IkigaiScriptComponent::detachFileWatch() {
#if defined(USE_FILE_WATCHER)
	if (fileWatchHandle) {
		SCRIPTING::scriptFileWatcher().unwatch(*fileWatchHandle);
		fileWatchHandle.reset();
	}
#endif
}

void IkigaiScriptComponent::ensureRuntime() {
	if (runtime) {
		attachFileWatch();
		return;
	}
	const auto* scene = obj->getScene();
	if (!path.empty() && !obj.get().weak_from_this().expired() && (!scene || !scene->isAuthoring())) {
		runtime = std::make_unique<SCRIPTING::IkigaiScriptRuntime>(path, SCRIPTING::readScriptFromVfs, scriptBindings(obj.get(), parameters));
		attachFileWatch();
		if (awake) {
			runtime->call("OnAwake");
		}
		if (enabled) {
			initializeRuntime();
			runtime->call("OnEnable");
		}
		if (started) {
			initializeRuntime();
			runtime->call("OnStart");
		}
	}
}

void IkigaiScriptComponent::initializeRuntime() {
	if (!initialized && runtime && runtime->isOk()) {
		initialized = true;
		runtime->call("OnInitialize");
	}
}

void IkigaiScriptComponent::reloadScript() {
	if (path.empty() || obj.get().weak_from_this().expired()) {
		return;
	}
	if (!runtime) {
		ensureRuntime();
		return;
	}
	const bool wasInitialized = initialized;
	if (!runtime->reload(scriptBindings(obj.get(), parameters))) {
		return;
	}
	if (awake) {
		runtime->call("OnAwake");
	}
	if (enabled) {
		initializeRuntime();
		runtime->call("OnEnable");
	}
	if (started) {
		initializeRuntime();
		runtime->call("OnStart");
	}
	if (wasInitialized) {
		runtime->call("OnReload");
	}
}

void IkigaiScriptComponent::setScript(const std::string& script) {
	if (path == script) {
		reloadScript();
		return;
	}
	if (runtime) {
		if (enabled) {
			runtime->call("OnDisable");
		}
		runtime->call("OnDestroy");
		detachFileWatch();
		runtime.reset();
	}
	path = script;
	initialized = false;
	if (awake) {
		ensureRuntime();
	}
}
void IkigaiScriptComponent::onAwake() {
	if (awake) {
		return;
	}
	awake = true;
	ensureRuntime();
}
void IkigaiScriptComponent::onEnable() {
	onAwake();
	if (enabled) {
		return;
	}
	enabled = true;
	if (runtime) {
		initializeRuntime();
		runtime->call("OnEnable");
	}
}
void IkigaiScriptComponent::onStart() {
	if (const auto* scene = obj->getScene(); scene && scene->isAuthoring()) {
		return;
	}
	onAwake();
	if (started) {
		return;
	}
	started = true;
	if (runtime) {
		initializeRuntime();
		runtime->call("OnStart");
	}
}
void IkigaiScriptComponent::onDisable() {
	if (!enabled) {
		return;
	}
	enabled = false;
	if (runtime) {
		runtime->call("OnDisable");
	}
}
void IkigaiScriptComponent::onDestroy() {
	if (runtime) {
		onDisable();
		runtime->call("OnDestroy");
		detachFileWatch();
		runtime.reset();
	}
	awake = false;
	started = false;
	enabled = false;
	initialized = false;
}
void IkigaiScriptComponent::onUpdate(std::chrono::duration<double> dt) {
	ensureRuntime();
	if (runtime) {
		runtime->call("OnUpdate", dt.count());
	}
}
void IkigaiScriptComponent::onTrigger(const char* method, int other) {
	if (runtime && enabled) {
		runtime->callEntity(method, other);
	}
}
void IkigaiScriptComponent::onPrefabSpawned(int id) {
	if (runtime && enabled) {
		runtime->callEntity("OnPrefabSpawned", id);
	}
}
void IkigaiScriptComponent::onNamedEvent(const char* method, const std::string& name) {
	if (runtime && enabled) {
		runtime->callNamedEvent(method, name);
	}
}
void IkigaiScriptComponent::onAnimationEvent(
	const std::string& name, const std::string& clip, double timeSeconds, int phase, double value, const std::string& text) {
	if (runtime && enabled) {
		runtime->callAnimation("OnAnimationEvent", name, clip, timeSeconds, phase, value, text);
	}
}
void IkigaiScriptComponent::onFixedUpdate(std::chrono::duration<double> dt) {
	if (runtime) {
		runtime->call("OnFixedUpdate", dt.count());
	}
}
void IkigaiScriptComponent::onLateUpdate(std::chrono::duration<double> dt) {
	if (runtime) {
		runtime->call("OnLateUpdate", dt.count());
	}
}
}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::IkigaiScriptComponent>();
	return true;
}();
}

#endif
