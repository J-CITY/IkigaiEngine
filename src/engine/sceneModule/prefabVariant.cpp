#include "prefabVariant.h"
#include "resourceModule/jsonInheritance.h"
#include "resourceModule/jsonLoader.h"

namespace IKIGAI::SCENE_SYSTEM::DOCUMENT {
namespace {
	void AppendFields(Json& patch, const Json& before, const Json& after, const std::string& prefix) {
		auto changes = UTILS::JsonDetail::DiffInheritedJson(before, after);
		for (auto& change : changes) {
			change["path"] = prefix + change.at("path").get<std::string>();
			patch.push_back(std::move(change));
		}
	}
}

// Variants retain the parent's local IDs. Scene IDs must never enter a shared asset.
Json MakeVariant(const Json& parent, const Json& reference) {
	ValidatePrefab(parent);
	const auto& objects = parent.at("Objects");
	const auto parentPath = Path(reference.at("Prefab").get<std::string>());
	const auto root = Id(parent.at("RootId"));
	const auto map = ReadMap(reference);
	if (!map.contains(root) || map.at(root) != Id(reference.at("Id"))) {
		throw std::runtime_error("Prefab root changed. Reload the scene before creating a variant.");
	}
	IdMap sceneToLocal;
	for (const auto& [local, runtime] : map) {
		sceneToLocal.emplace(runtime, local);
	}
	Json patch = Json::array({ { { "op", "test" }, { "path", "/RootId" }, { "value", root } } });
	// An array-wide guard would reject unrelated edits to the base prefab. Guard
	// just the identities traversed by positional JSON pointers, then delegate
	// the property diff (including guards for arrays inside fields) to JsonLoader.
	std::set<int> seen;
	for (size_t i = 0; i < objects.size(); ++i) {
		const auto& original = objects.at(i);
		const int local = Id(original.at("Id"));
		seen.insert(local);
		auto overrides = OverridesForLocal(reference, local, root);
		if (overrides.empty()) {
			continue;
		}
		RemapOverride(overrides, sceneToLocal);
		auto edited = original;
		ApplyObjectOverrides(edited, overrides);
		const auto prefix = "/Objects/" + std::to_string(i);
		patch.push_back({ { "op", "test" }, { "path", prefix + "/Id" }, { "value", local } });
		auto before = original;
		auto components = std::move(before.at("Components"));
		auto changed = std::move(edited.at("Components"));
		before.erase("Components");
		edited.erase("Components");
		AppendFields(patch, before, edited, prefix);
		for (size_t j = 0; j < components.size(); ++j) {
			const auto& component = components.at(j);
			if (component == changed.at(j)) {
				continue;
			}
			const auto type = ComponentTypeKey(component);
			const auto target = prefix + "/Components/" + std::to_string(j);
			patch.push_back({ { "op", "test" }, { "path", target + (Json::json_pointer {} / type).to_string() }, { "value", component.at(type) } });
			AppendFields(patch, component, changed.at(j), target);
		}
	}
	for (const auto& [local, runtime] : map) {
		if (!seen.contains(local)) {
			throw std::runtime_error("Prefab member removed. Reload the scene before creating a variant.");
		}
	}
	return { { UTILS::PARENT_KEY, parentPath }, { UTILS::PATCH_KEY, std::move(patch) } };
}

Json ReadPrefabAsset(const std::string& path) {
	auto result = UTILS::JsonDetail::ReadResolvedJson(Path(path), nullptr);
	if (result.isErr()) {
		throw std::runtime_error(path + ": " + result.unwrapErr().text);
	}
	return result.unwrap();
}
}
