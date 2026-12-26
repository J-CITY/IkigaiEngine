#include "scriptApiDomains.h"

#include "coreModule/ecs/componentCatalog.h"
#if USE_IKIGAI_SCRIPT
#include "coreModule/ecs/components/ikigaiScriptComponent.h"
#endif
#if USE_LUA
#include "coreModule/ecs/systems/scriptSystem.h"
#endif
#include "coreModule/ecs/components/transform.h"
#include "coreModule/gui/components/vectorComponents.h"
#include "sceneModule/scene.h"

namespace IKIGAI::SCRIPTING {
namespace {
	using Target = std::shared_ptr<ECS::Object>;
	using Catalog = ECS::ComponentCatalog;

	bool registered(const std::string& component) {
		return Catalog::instance().findByName(component) != nullptr;
	}

	bool setText(Target target, const std::string& text) {
		auto label = RequireScriptTarget(target).getComponent<ECS::SdfTextComponent>();
		if (!label) {
			return false;
		}
		if (label->displayText() != text) {
			label->setRuntimeText(text);
		}
		return true;
	}

	bool hasComponent(Target target, const std::string& component) {
		const auto* record = Catalog::instance().findByName(component);
		return record && target && target->isAlive() && record->resolve(*target);
	}

	template <bool Add> bool changeComponent(Target target, const std::string& component) {
		auto& owner = RequireScriptTarget(target);
		auto* scene = owner.getScene();
		const auto* record = Catalog::instance().findByName(component);
		if (!scene || scene->isAuthoring() || !record || record->type == typeid(ECS::TransformComponent) || record->name == "ScriptComponent"
			|| record->name == "IkigaiScriptComponent") {
			return false;
		}
		// Capture the resolved type and identity. A later object can reuse the same entity ID.
		scene->enqueueScriptCommand([weak = owner.weak_from_this(), type = record->type](SCENE_SYSTEM::Scene& current) {
			auto object = weak.lock();
			if (!object || !object->isAlive() || object->getScene() != &current) {
				return;
			}
			const auto* resolved = Catalog::instance().findByType(type);
			if (!resolved || static_cast<bool>(resolved->resolve(*object)) == Add) {
				return;
			}
			if constexpr (Add) {
				resolved->create(*object);
			}
			else {
				resolved->remove(*object);
			}
		});
		return true;
	}
}

void RegisterComponentScriptApi(UTILS::ReflectionManager& reflection) {
	RegisterScriptFunction(reflection, "TextSet", &setText, { "target", "text" });
	RegisterScriptFunction(reflection, "ComponentIsRegistered", &registered, { "component" }, true);
	RegisterScriptFunction(reflection, "ObjectHasComponent", &hasComponent, { "target", "component" }, true);
	RegisterScriptFunction(reflection, "ObjectAddComponent", &changeComponent<true>, { "target", "component" });
	RegisterScriptFunction(reflection, "ObjectRemoveComponent", &changeComponent<false>, { "target", "component" });
}

void DispatchPrefabSpawned([[maybe_unused]] ECS::Object& requester, [[maybe_unused]] int id) {
#if USE_LUA
	if (requester.isAlive() && requester.getIsActive()) {
		if (auto script = requester.getComponent<ECS::ScriptComponent>()) {
			ECS::ScriptSystem::luaCall(*script, "OnPrefabSpawned", id);
		}
	}
#endif
#if USE_IKIGAI_SCRIPT
	if (requester.isAlive() && requester.getIsActive()) {
		if (auto script = requester.getComponent<ECS::IkigaiScriptComponent>()) {
			script->onPrefabSpawned(id);
		}
	}
#endif
}
}
