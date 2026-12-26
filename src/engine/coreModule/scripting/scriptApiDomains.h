#pragma once

#include "reflectionModule/reflection.h"
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace IKIGAI::ECS {
class Object;
}

namespace IKIGAI::SCRIPTING {
// Use the same metadata as generated IKI_FUNCTION declarations for engine services.
template <class R, class... Args>
void RegisterScriptFunction(
	UTILS::ReflectionManager& reflection, std::string name, R (*function)(Args...), std::vector<std::string> arguments, bool pure = false) {
	reflection.registerGlobalFunction(
		name, function, UTILS::Metadata { { "ScriptName", name }, { "ScriptArgs", std::move(arguments) }, { "ScriptPure", pure } });
}

ECS::Object& RequireScriptTarget(const std::shared_ptr<ECS::Object>& target);
void RegisterTransformScriptApi(UTILS::ReflectionManager& reflection);
void RegisterComponentScriptApi(UTILS::ReflectionManager& reflection);
void RegisterSceneScriptApi(UTILS::ReflectionManager& reflection);
void RegisterInputScriptApi(UTILS::ReflectionManager& reflection);
void RegisterNetworkScriptApi(UTILS::ReflectionManager& reflection);
void RegisterPhysicsScriptApi(UTILS::ReflectionManager& reflection);
void DispatchPrefabSpawned(ECS::Object& requester, int id);
}
