#include "scriptEvents.h"

#if USE_IKIGAI_SCRIPT || USE_LUA
#include "coreModule/ecs/object.h"
#if USE_IKIGAI_SCRIPT
#include "coreModule/ecs/components/ikigaiScriptComponent.h"
#endif
#if USE_LUA
#include "coreModule/ecs/systems/scriptSystem.h"
#endif
#include "sceneModule/scene.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewStore.h"
#include "sceneModule/sceneManager.h"
#endif

namespace IKIGAI::SCRIPTING {
void DispatchScriptEvent(ECS::Object& owner, ScriptEvent event, const std::string& name) {
	if (!owner.isAlive() || !owner.getIsActive() || !owner.getScene() || owner.getScene()->isAuthoring() || name.empty()) {
		return;
	}
	const char* callback = event == ScriptEvent::Timeline ? "OnTimelineEvent" : "OnUIEvent";
#if USE_LUA
	if (auto script = owner.getComponent<ECS::ScriptComponent>()) {
		ECS::ScriptSystem::luaCall(*script, callback, name);
	}
#endif
#if USE_IKIGAI_SCRIPT
	if (owner.isAlive() && owner.getIsActive()) {
		if (auto script = owner.getComponent<ECS::IkigaiScriptComponent>()) {
			script->onNamedEvent(callback, name);
		}
	}
#endif
}

#if USE_JSON_VIEWS && !defined(OCULUS)
void RegisterScriptUiBindings(UI::ViewStore& store, SCENE_SYSTEM::SceneManager& manager) {
	store.scriptHosts["script_events"] = UI::ViewScope::Shared;
	store.factories["script_events"] = [&manager] {
		auto controller = std::make_shared<UI::Controller>();
		controller->commands["script.send"]
			= { { { "tag", UI::ValueType::String }, { "name", UI::ValueType::String } }, [&manager](const UI::Json& args) {
				   if (manager.isAuthoring() || manager.isPlayPaused() || manager.isEditingLocked() || !manager.hasCurrentScene()) {
					   return;
				   }
				   const auto tag = args.at("tag").get<std::string>();
				   const auto name = args.at("name").get<std::string>();
				   if (tag.empty() || name.empty()) {
					   throw std::invalid_argument("script.send requires a non-empty tag and event name");
				   }
				   // Resolve in the current world. A view can outlive both scene changes and PIE.
				   const auto targets = manager.getCurrentScene().findObjectsByTag(tag);
				   for (const auto& target : targets) {
					   if (target && target->getScene() == &manager.getCurrentScene()) {
						   DispatchScriptEvent(*target, ScriptEvent::UI, name);
					   }
				   }
			   } };
		return controller;
	};
}
#endif
}
#endif
