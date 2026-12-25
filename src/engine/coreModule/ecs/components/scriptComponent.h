#if USE_LUA
#pragma once

#include <sol/sol.hpp>

#include "component.h"
#include "reflectionModule/reflection_macros.h"
#include "scriptParameters.h"
#include <utilsModule/event.h>

namespace IKIGAI::ECS {
class Object;
class ScriptSystem;
}

namespace IKIGAI::SCRIPTING {
class ScriptInterpreter;
}

namespace IKIGAI::ECS {
IKI_CLASS(Groups = [Component])
class ScriptComponent : public ComponentBase {
	IKI_GENERATED_BODY(ScriptComponent)
	friend class ScriptSystem;
	friend class SCRIPTING::ScriptInterpreter;

public:
	IKI_CLASS(Name = ScriptComponent::Descriptor)
	struct Descriptor : public ComponentBase::Descriptor {
		IKI_GENERATED_BODY(ScriptComponent::Descriptor)
		IKI_PROPERTY(SEREALIZE(name = "ScriptComponentType"))
		std::string Type;
		IKI_PROPERTY(SEREALIZE(name = "Path"))
		std::string Path;
		IKI_PROPERTY(SEREALIZE(name = "Parameters", default = ScriptParameters {}))
		IKIGAI::ECS::ScriptParameters Parameters {};
	};
	ScriptComponent(UTILS::Ref<ECS::Object> obj);
	ScriptComponent(UTILS::Ref<ECS::Object> obj, const std::string& name);
	ScriptComponent(UTILS::Ref<ECS::Object> obj, const Descriptor& name);
	ScriptComponent(UTILS::Ref<ECS::Object> obj, const ComponentBase::Descriptor& descriptor)
		: ScriptComponent(obj, static_cast<const Descriptor&>(descriptor)) { };
	~ScriptComponent() override;
	ScriptComponent(const ScriptComponent& other);
	ScriptComponent& operator=(const ScriptComponent& other);
	ScriptComponent(ScriptComponent&&) noexcept = default;
	ScriptComponent& operator=(ScriptComponent&&) noexcept = default;
	sol::table& getTable();
	void onEnable() override;
	void onStart() override;
	const ScriptParameters& getParameters() const;
	void setParameters(ScriptParameters values);

	[[nodiscard]] const std::string& getScriptName() const;

	[[nodiscard]] Descriptor getDescriptor() const;

private:
	void setScript(const std::string& name);

	std::string name;
	ScriptParameters parameters {};
	sol::table object = sol::lua_nil;
	sol::environment scriptEnvironment;
	std::string loadedVfsPath;
	bool readyToInitialize = false;
	bool initialized = false;
	void initializeTable();

public:
	IKI_PROPERTY(
		Name = Path, Type = std::string, Getter = getScriptName, Setter = setScript, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR], EditWidget = STRING)
	static auto GetMembers() {
		return std::tuple { IKIGAI::UTILS::MakeMemberInfo("Path", &ScriptComponent::getScriptName, &ScriptComponent::setScript,
			UTILS::Meta_t {
			{ UTILS::MetaParam::FLAGS, UTILS::MetaInfo::USE_IN_EDITOR_COMPONENT_INSPECTOR },
			{ UTILS::MetaParam::EDIT_WIDGET, UTILS::WidgetType::STRING },
			}) };
	}
};

struct ScriptComponentEvents {
	static IKIGAI::EVENT::Event<UTILS::WeakPtr<IKIGAI::ECS::ScriptComponent>> createdEvent;
	static IKIGAI::EVENT::Event<UTILS::WeakPtr<IKIGAI::ECS::ScriptComponent>> destroyedEvent;
};

template <> inline std::string GetType<ScriptComponent>() {
	return "class IKIGAI::ECS::ScriptComponent";
}

template <> inline std::string GetComponentName<ScriptComponent>() {
	return "ScriptComponent";
}
}

#include "generated/scriptComponent.generated.h"

#endif
