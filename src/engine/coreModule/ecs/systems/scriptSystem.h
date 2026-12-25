#if USE_LUA
#pragma once
#include "../components/scriptComponent.h"
#include <sol/forward.hpp>

#include "ecsModule/systemManager.h"
#include "utilsModule/log/loggerDefine.h"

namespace IKIGAI::SCRIPTING {
class LuaRuntime;
}

namespace IKIGAI::ECS {
class Object;
}

namespace IKIGAI::ECS {
class ScriptSystem : public IKIGAI::ECS::System {
public:
	ScriptSystem();
	void onAwake(ECS::World& world) override;
	void onStart(ECS::World& world) override;
	void onEnable(ECS::World& world) override;
	void onDisable(ECS::World& world) override;
	void onDestroy(ECS::World& world) override;
	void onUpdate(ECS::World& world, ECS::CommandBuffer& cb, std::chrono::duration<double> dt) override;
	void onFixedUpdate(ECS::World& world, ECS::CommandBuffer& cb, std::chrono::duration<double> dt) override;
	void onLateUpdate(ECS::World& world, ECS::CommandBuffer& cb, std::chrono::duration<double> dt) override;

	bool registerToLuaContext(ScriptComponent& component, SCRIPTING::LuaRuntime& runtime);
	void unregisterFromLuaContext(ScriptComponent& component);
	void invokeOnReload(ScriptComponent& component);

	template <typename... Args> static void luaCall(ScriptComponent& component, const std::string& functionName, Args&&... args) {
		if (functionName != "OnInitialize") {
			component.initializeTable();
		}
		auto& object = component.getTable();
		if (object.valid()) {
			const sol::object callback = object[functionName];
			if (callback.get_type() == sol::type::function) {
				sol::protected_function pfr = callback;
				auto pfrResult = pfr.call(object, std::forward<Args>(args)...);
				if (!pfrResult.valid()) {
					sol::error err = pfrResult;
					LOG_ERROR << (err.what());
				}
			}
		}
	}
};
}
#endif
