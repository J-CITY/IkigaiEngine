#if USE_LUA

#include "scriptComponent.h"
#include "../object.h"
#include "../systems/scriptSystem.h"
#include "sceneModule/scene.h"

using namespace IKIGAI;
using namespace IKIGAI::ECS;

EVENT::Event<UTILS::WeakPtr<IKIGAI::ECS::ScriptComponent>> ScriptComponentEvents::destroyedEvent;
EVENT::Event<UTILS::WeakPtr<IKIGAI::ECS::ScriptComponent>> ScriptComponentEvents::createdEvent;

ScriptComponent::ScriptComponent(UTILS::Ref<ECS::Object> obj)
	: ComponentBase(obj) {
	__NAME__ = "ScriptComponent";
}

ScriptComponent::ScriptComponent(UTILS::Ref<ECS::Object> _obj, const std::string& _name)
	: ComponentBase(_obj)
	, name(_name) {
	__NAME__ = "ScriptComponent";
}

ScriptComponent::ScriptComponent(UTILS::Ref<ECS::Object> _obj, const Descriptor& _descriptor)
	: ComponentBase(_obj)
	, name(_descriptor.Path) {
	__NAME__ = "ScriptComponent";
	setParameters(_descriptor.Parameters);
}

ScriptComponent::ScriptComponent(const ScriptComponent& other)
	: ComponentBase(other)
	, name(other.name)
	, parameters(other.parameters) { }

ScriptComponent& ScriptComponent::operator=(const ScriptComponent& other) {
	if (this != &other) {
		ComponentBase::operator=(other);
		name = other.name;
		parameters = other.parameters;
		object = sol::lua_nil;
		scriptEnvironment = sol::environment();
		loadedVfsPath.clear();
		readyToInitialize = false;
		initialized = false;
	}
	return *this;
}

ScriptComponent::~ScriptComponent() = default;

sol::table& ScriptComponent::getTable() {
	return object;
}

const std::string& ScriptComponent::getScriptName() const {
	return name;
}

const ScriptParameters& ScriptComponent::getParameters() const {
	return parameters;
}

void ScriptComponent::setParameters(ScriptParameters values) {
	values.validate();
	parameters = std::move(values);
}

void ScriptComponent::onEnable() {
	if (const auto* scene = obj->getScene(); scene && scene->isAuthoring()) {
		return;
	}
	readyToInitialize = true;
	initializeTable();
}

void ScriptComponent::onStart() {
	onEnable();
}

void ScriptComponent::initializeTable() {
	if (readyToInitialize && !initialized && object.valid()) {
		initialized = true;
		ScriptSystem::luaCall(*this, "OnInitialize");
	}
}

void ScriptComponent::setScript(const std::string& _name) {
	if (_name != name) {
		initialized = false;
	}
	name = _name;
	if (name.empty()) {
		ScriptComponentEvents::destroyedEvent.run(getWeak<ScriptComponent>());
	}
	else if (const auto* scene = obj->getScene(); !scene || !scene->isAuthoring()) {
		ScriptComponentEvents::createdEvent.run(getWeak<ScriptComponent>());
	}
}

ScriptComponent::Descriptor ScriptComponent::getDescriptor() const {
	Descriptor descriptor;
	descriptor.Type = GetType<ScriptComponent>();
	descriptor.Path = getScriptName();
	descriptor.Parameters = parameters;
	return descriptor;
}
// #include <rttr/registration>
//
// RTTR_REGISTRATION
//{
//	rttr::registration::class_<IKIGAI::ECS::ScriptComponent>("ScriptComponent")
//	(
//		rttr::metadata(MetaInfo::FLAGS, MetaInfo::SERIALIZABLE)
//	)
//	.property("Path", &IKIGAI::ECS::ScriptComponent::getScriptName, &IKIGAI::ECS::ScriptComponent::setScript)
//	(
//		rttr::metadata(MetaInfo::FLAGS, MetaInfo::SERIALIZABLE | MetaInfo::USE_IN_EDITOR_COMPONENT_INSPECTOR),
//		rttr::metadata(EditorMetaInfo::EDIT_WIDGET, EditorMetaInfo::WidgetType::STRING)
//	);
// }


#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::ScriptComponent>();
	return true;
}();
}

#endif
