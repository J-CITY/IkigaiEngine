#include "scriptApiDomains.h"

#include "coreModule/ecs/components/transform.h"
#include "coreModule/ecs/object.h"
#include "sceneModule/prefabVariant.h"
#include "sceneModule/scene.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace IKIGAI::SCRIPTING {
namespace {
	using ObjectRef = std::shared_ptr<ECS::Object>;
	using SCENE_SYSTEM::Scene;
	namespace Doc = SCENE_SYSTEM::DOCUMENT;

	Scene& requireTargetScene(const ObjectRef& target) {
		auto& object = RequireScriptTarget(target);
		auto* scene = object.getScene();
		if (!scene || !scene->getObjectIndex(object)) {
			throw std::invalid_argument("Target object does not belong to a scene");
		}
		return *scene;
	}

	template <typename Predicate> ObjectRef findSceneObject(const ObjectRef& target, Predicate predicate) {
		const auto objects = requireTargetScene(target).getObjects();
		const auto found = std::ranges::find_if(objects, [&](const ObjectRef& object) { return object->isAlive() && predicate(*object); });
		return found == objects.end() ? nullptr : *found;
	}

	ObjectRef findByName(ObjectRef target, const std::string& name) {
		return findSceneObject(target, [&](const ECS::Object& object) { return object.getName() == name; });
	}

	ObjectRef findByTag(ObjectRef target, const std::string& tag) {
		return findSceneObject(target, [&](const ECS::Object& object) { return object.getTag() == tag; });
	}

	ObjectRef findById(ObjectRef target, int id) {
		return findSceneObject(target, [&](const ECS::Object& object) { return object.getIDInt() == id; });
	}

	int objectId(ObjectRef target) {
		return RequireScriptTarget(target).getIDInt();
	}

	bool isValid(ObjectRef target) {
		return target && target->isAlive();
	}

	int nextSceneId() {
		const int id = static_cast<int>(ECS::Entity::create().getUniqueId());
		if (id == std::numeric_limits<int>::max()) {
			throw std::overflow_error("No free scene IDs");
		}
		return id;
	}

	ObjectRef instantiatePrefab(Scene& scene, const std::string& path, const MATH::Vector3f& position) {
		const int rootId = nextSceneId();
		const Doc::Json entry { { "Prefab", path }, { "Id", rootId }, { "ParentId", -1 } };
		Doc::Resolver resolver(Doc::Json::array({ entry }));
		auto expanded = resolver.Expand(entry, Doc::ReadPrefabAsset);

		// The resolver's temporary child IDs are local to this expansion. Allocate runtime
		// IDs from the same sequence used for normal entities and pending streamed cells.
		Doc::IdMap runtimeIds;
		for (const auto& object : expanded.objects) {
			const int id = Doc::Id(object.at("Id"));
			runtimeIds.emplace(id, id == rootId ? rootId : nextSceneId());
		}
		for (auto& object : expanded.objects) {
			Doc::Remap(object, runtimeIds);
			if (Doc::Id(object.at("Id")) == rootId) {
				auto& encoded = Doc::Transform(object);
				auto transform = DATA::readDescriptor<ECS::TransformComponent::Descriptor>(encoded);
				transform.LocalPosition = position;
				encoded = serde::serialize<Doc::Json>(transform);
			}
		}
		for (auto& instance : expanded.instances) {
			Doc::RemapInstance(instance, runtimeIds);
		}
		return scene.appendDocument(expanded);
	}

	bool spawnPrefab(ObjectRef target, const std::string& path, double x, double y, double z) {
		auto& scene = requireTargetScene(target);
		const auto coordinate = [](double value) {
			constexpr double limit = std::numeric_limits<float>::max();
			if (!std::isfinite(value) || value < -limit || value > limit) {
				throw std::invalid_argument("Prefab position must be finite and fit in a float");
			}
			return static_cast<float>(value);
		};
		const MATH::Vector3f position { coordinate(x), coordinate(y), coordinate(z) };
		scene.enqueueScriptCommand([requester = std::weak_ptr<ECS::Object>(target), path = Doc::Path(path), position](Scene& destination) {
			try {
				if (const auto root = instantiatePrefab(destination, path, position); root && root->isAlive()) {
					if (const auto object = requester.lock(); object && object->isAlive() && object->getScene() == &destination) {
						DispatchPrefabSpawned(*object, root->getIDInt());
					}
				}
			} catch (const std::exception& error) {
				throw std::runtime_error("SceneSpawnPrefab " + path + ": " + error.what());
			}
		});
		return true;
	}
}

void RegisterSceneScriptApi(UTILS::ReflectionManager& reflection) {
	RegisterScriptFunction(reflection, "SceneFindByName", &findByName, { "target", "name" }, true);
	RegisterScriptFunction(reflection, "SceneFindByTag", &findByTag, { "target", "tag" }, true);
	RegisterScriptFunction(reflection, "SceneFindById", &findById, { "target", "id" }, true);
	RegisterScriptFunction(reflection, "ObjectGetId", &objectId, { "target" }, true);
	RegisterScriptFunction(reflection, "ObjectIsValid", &isValid, { "target" }, true);
	RegisterScriptFunction(reflection, "SceneSpawnPrefab", &spawnPrefab, { "target", "path", "x", "y", "z" });
}
}
