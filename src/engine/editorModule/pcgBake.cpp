#include "pcgBake.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/surfaceComponent.h"
#include "editorRender.h"
#include "generated/materialRenderer.generated.h"
#include "generated/modelRenderer.generated.h"
#include "pcgGraph.h"
#include "prefabOverrides.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/gameRenderer.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include "sceneEdits.h"
#include "sceneModule/prefabVariant.h"
#include "sceneModule/sceneManager.h"
#include "sceneModule/sceneObjectDescriptor.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace IKIGAI::EDITOR::PCG {
namespace {
	using SCENE_SYSTEM::Scene;
	using SCENE_SYSTEM::SceneManager;
	namespace Doc = SCENE_SYSTEM::DOCUMENT;
	using Doc::Json;
	using Assets = std::vector<std::shared_ptr<void>>;
	constexpr auto groupTagPrefix = "PCG:";
	constexpr auto deferredMaterialPath = "/materials/render/portable/gbuffer.mat";
	constexpr auto forwardMaterialPath = "/materials/render/portable/startup.mat";

	std::string sceneBlockReason() {
		if (!RESOURCES::ServiceManager::Check<SceneManager>()) {
			return "Open an Edit scene before baking";
		}
		auto& manager = RESOURCES::ServiceManager::Get<SceneManager>();
		if (!manager.hasCurrentScene() || !manager.isAuthoring()) {
			return "Open an Edit scene before baking";
		}
		if (manager.isEditingLocked()) {
			return "Wait for the current scene operation";
		}
		if (manager.getCurrentScene().streaming()) {
			return "Bake requires a scene without streaming";
		}
		for (const auto& object : manager.getCurrentScene().getObjects()) {
			const auto surface = object->getComponent<ECS::SurfaceComponent>();
			if (surface && surface->isPainting()) {
				return "Finish painting the terrain before changing the baked group";
			}
		}
		return {};
	}

	Scene& editableScene() {
		if (auto reason = sceneBlockReason(); !reason.empty()) {
			throw std::runtime_error(reason);
		}
		return RESOURCES::ServiceManager::Get<SceneManager>().getCurrentScene();
	}

	std::string graphKey(std::string_view path) {
		const auto normalized = RESOURCES::FileSystem::normalizePath(std::string(path));
		constexpr std::string_view extension = ".pcg";
		const auto lower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
		if (normalized.size() < extension.size()
			|| !std::ranges::equal(std::string_view(normalized).substr(normalized.size() - extension.size()), extension, {}, lower)) {
			throw std::runtime_error("Save the graph as a .pcg asset before baking");
		}
		return normalized;
	}

	bool hasGroup(const Scene& scene, std::string_view tag) {
		return std::ranges::any_of(scene.getObjects(), [&](const auto& object) { return object->getTag() == tag; });
	}

	void requireNoGroup(const Scene& scene, std::string_view tag) {
		if (hasGroup(scene, tag)) {
			throw std::runtime_error("Undo the previous Bake or remove its generated scene group first");
		}
	}

	int allocateId(std::set<int>& reserved) {
		for (;;) {
			const int id = static_cast<int>(ECS::Entity::create().getUniqueId());
			if (id >= std::numeric_limits<int>::max()) {
				throw std::overflow_error("No free scene IDs");
			}
			if (reserved.insert(id).second) {
				return id;
			}
		}
	}

	class PrefabAssets {
	public:
		const Json& read(const std::string& path) {
			if (auto found = mDocuments.find(path); found != mDocuments.end()) {
				return found->second;
			}
			auto asset = Doc::ReadPrefabAsset(path);
			Doc::ValidatePrefab(asset);
			return mDocuments.emplace(path, std::move(asset)).first->second;
		}

		std::size_t objectCount(const std::string& path) {
			if (auto found = mCounts.find(path); found != mCounts.end()) {
				return found->second;
			}
			if (mActive.size() >= 64 || !mActive.insert(path).second) {
				throw std::runtime_error("Prefab cycle or depth limit at " + path);
			}
			const auto& objects = read(path).at("Objects");
			std::size_t count = 0;
			for (const auto& object : objects) {
				const auto next = Doc::IsPrefabRef(object) ? objectCount(Doc::Path(object.at("Prefab").get<std::string>())) : 1;
				if (next > BakeObjectLimit - count) {
					throw std::runtime_error("Prefab exceeds the Bake object limit: " + path);
				}
				count += next;
			}
			mActive.erase(path);
			return mCounts.emplace(path, count).first->second;
		}

	private:
		std::map<std::string, Json> mDocuments;
		std::map<std::string, std::size_t> mCounts;
		std::set<std::string> mActive;
	};

	void validateOutput(const Evaluation& evaluation, PrefabAssets& prefabs) {
		if (!evaluation.succeeded()) {
			throw std::runtime_error("Evaluate a valid graph before baking");
		}
		std::size_t pointCount = 0;
		std::size_t objectCount = 1;
		for (const auto& output : evaluation.outputs) {
			if (!output.prefabPath.empty() && !output.modelPath.empty()) {
				throw std::runtime_error("Select either a prefab or a model for each output");
			}
			if (output.points.size() > BakePointLimit - pointCount) {
				throw std::runtime_error("Bake exceeds the limit of " + std::to_string(BakePointLimit) + " points");
			}
			if (output.points.empty()) {
				continue;
			}
			const auto objectsPerPoint = output.prefabPath.empty() ? 1 : prefabs.objectCount(Doc::Path(output.prefabPath));
			if (objectsPerPoint == 0) {
				throw std::runtime_error("The prefab produced no objects: " + output.prefabPath);
			}
			if (output.points.size() > (BakeObjectLimit - objectCount) / objectsPerPoint) {
				throw std::runtime_error("Bake exceeds the limit of " + std::to_string(BakeObjectLimit) + " expanded objects");
			}
			pointCount += output.points.size();
			objectCount += output.points.size() * objectsPerPoint;
			for (const auto& point : output.points) {
				if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z) || !std::isfinite(point.yawDegrees)
					|| !std::isfinite(point.scale) || point.scale <= 0.f) {
					throw std::runtime_error("PCG output contains an invalid point transform");
				}
			}
		}
		if (!pointCount) {
			throw std::runtime_error("The graph produced no points to bake");
		}
	}

	const char* bakeMaterialPath() {
		if (!RESOURCES::ServiceManager::Check<RENDER::GameRendererInterface>()) {
			return forwardMaterialPath;
		}
		const auto& renderer = RESOURCES::ServiceManager::Get<RENDER::GameRendererInterface>();
		const auto& pipeline = renderer.getCurrentPipeline();
		const auto deferred = [](const auto& stage) { return stage.Draw == RENDER::DrawContent::DEFERRED; };
		const auto& descriptor = pipeline.mDescriptor;
		return std::ranges::any_of(descriptor.Stages, deferred) || std::ranges::any_of(descriptor.StartStages, deferred) ? deferredMaterialPath
																														 : forwardMaterialPath;
	}

	Json modelComponents(const std::string& path, Assets& retained) {
		const auto model = RESOURCES::ServiceManager::Get<RESOURCES::ModelLoader>().loadResource(
			path, path.ends_with(".model") ? RESOURCES::ELoadingType::RESOURCE : RESOURCES::ELoadingType::FILE);
		if (!model || model->getMeshes().empty()) {
			throw std::runtime_error("Cannot load Bake model: " + path);
		}
		const auto materialPath = bakeMaterialPath();
		auto material = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(materialPath);
		if (!material) {
			throw std::runtime_error("Cannot load the default Bake material: " + std::string(materialPath));
		}
		ECS::ModelRenderer::Descriptor modelDescriptor {};
		modelDescriptor.Type = ECS::GetType<ECS::ModelRenderer>();
		modelDescriptor.Path = path;
		ECS::MaterialRenderer::Descriptor materialDescriptor {};
		materialDescriptor.Type = ECS::GetType<ECS::MaterialRenderer>();
		materialDescriptor.MaterialNames = model->getMaterialsNames();
		for (const auto& mesh : model->getMeshes()) {
			if (!mesh || mesh->getMaterialIndex() >= MAX_MATERIAL_COUNT) {
				throw std::runtime_error("Bake model exceeds the supported material count: " + path);
			}
			if (materialDescriptor.MaterialNames.size() <= mesh->getMaterialIndex()) {
				materialDescriptor.MaterialNames.resize(mesh->getMaterialIndex() + 1);
			}
		}
		if (materialDescriptor.MaterialNames.size() > MAX_MATERIAL_COUNT) {
			throw std::runtime_error("Bake model exceeds the supported material count: " + path);
		}
		materialDescriptor.Materials.assign(materialDescriptor.MaterialNames.size(), materialPath);
		retained.push_back(model);
		retained.push_back(std::move(material));
		return Json::array({ serde::serialize<Json>(modelDescriptor), serde::serialize<Json>(materialDescriptor) });
	}

	Json objectDocument(int id, int parent, std::string name, std::string tag, const Point& point, const Json& renderComponents) {
		SCENE_SYSTEM::SceneObjectDocument document {};
		document.Id = id;
		document.ParentId = parent;
		document.Name = std::move(name);
		document.Tag = std::move(tag);
		document.IsActive = true;
		document.IsVisible = true;
		ECS::TransformComponent::Descriptor transform {};
		transform.Type = ECS::GetType<ECS::TransformComponent>();
		transform.LocalPosition = { point.x, point.y, point.z };
		transform.LocalRotation = { 0.f, point.yawDegrees, 0.f };
		transform.LocalScale = { point.scale, point.scale, point.scale };
		document.Components.push_back(serde::serialize<Json>(transform));
		for (const auto& component : renderComponents) {
			document.Components.push_back(component);
		}
		return serde::serialize<Json>(document);
	}

	void placePrefab(Doc::Expanded& expanded, int rootId, const Point& point) {
		const auto root = std::ranges::find_if(expanded.objects, [rootId](const auto& entry) { return Doc::Id(entry.at("Id")) == rootId; });
		if (root == expanded.objects.end()) {
			throw std::runtime_error("Prefab root was not resolved");
		}
		auto& encoded = Doc::Transform(*root);
		auto transform = DATA::readDescriptor<ECS::TransformComponent::Descriptor>(encoded);
		transform.LocalPosition = { point.x, point.y, point.z };
		if (transform.LocalRotation == MATH::Vector3f {}) {
			transform.LocalRotation.y = point.yawDegrees;
		}
		else if (point.yawDegrees != 0.f) {
			const auto yaw = MATH::QuaternionF(MATH::Vector3f { 0.f, point.yawDegrees, 0.f });
			const auto rotate = MATH::QuaternionF::Normalize(yaw * MATH::QuaternionF(transform.LocalRotation));
			const auto euler = MATH::QuaternionF::ToEulerAngles(rotate);
			transform.LocalRotation = { MATH::TO_DEGREES(euler.x), MATH::TO_DEGREES(euler.y), MATH::TO_DEGREES(euler.z) };
		}
		transform.LocalScale = transform.LocalScale * point.scale;
		if (!std::isfinite(transform.LocalRotation.x) || !std::isfinite(transform.LocalRotation.y) || !std::isfinite(transform.LocalRotation.z)) {
			throw std::runtime_error("Baked prefab rotation is out of range");
		}
		if (!std::isfinite(transform.LocalScale.x) || !std::isfinite(transform.LocalScale.y) || !std::isfinite(transform.LocalScale.z)) {
			throw std::runtime_error("Baked prefab scale is out of range");
		}
		encoded = serde::serialize<Json>(transform);
	}

	struct BakeGroup {
		Doc::Expanded document;
		std::set<int> members;
		std::string tag;
		int rootId = 0;
	};

	BakeGroup prepareGroup(Scene& scene, const Evaluation& evaluation, const std::string& path, PrefabAssets& prefabs, Assets& retained) {
		auto entries = scene.serializeObjects();
		std::set<int> reserved;
		for (auto& object : entries) {
			reserved.insert(Doc::Id(object.at("Id")));
		}
		for (const auto& instance : scene.prefabInstances) {
			// Persisted mappings can still refer to objects removed from their source asset.
			for (const int id : Doc::OwnedIds(instance.entry)) {
				if (reserved.insert(id).second) {
					entries.push_back({ { "Id", id }, { "Components", Json::array() } });
				}
			}
		}
		for (auto& object : entries) {
			Doc::References(object, [&](const Json& target, const char*) {
				if (target != 0 && target != -1) {
					reserved.insert(Doc::Id(target));
				}
			});
		}
		BakeGroup group {};
		group.rootId = allocateId(reserved);
		group.tag = groupTagPrefix + path;
		const auto name = path.substr(path.rfind('/') + 1);
		group.document.objects.push_back(objectDocument(group.rootId, -1, "PCG " + name, group.tag, {}, Json::array()));
		entries.push_back(group.document.objects.front());
		std::vector<std::pair<Json, const Point*>> prefabEntries;
		std::map<std::string, Json> models;
		std::size_t ordinal = 0;
		for (const auto& output : evaluation.outputs) {
			if (output.points.empty()) {
				continue;
			}
			const auto prefab = output.prefabPath.empty() ? std::string {} : Doc::Path(output.prefabPath);
			const Json* renderComponents = nullptr;
			if (!output.modelPath.empty()) {
				const auto model = RESOURCES::FileSystem::normalizePath(output.modelPath);
				auto [entry, inserted] = models.try_emplace(model);
				if (inserted) {
					entry->second = modelComponents(model, retained);
				}
				renderComponents = &entry->second;
			}
			for (const auto& point : output.points) {
				const int id = allocateId(reserved);
				++ordinal;
				if (!prefab.empty()) {
					Json entry { { "Prefab", prefab }, { "Id", id }, { "ParentId", group.rootId } };
					entries.push_back(entry);
					prefabEntries.emplace_back(std::move(entry), &point);
				}
				else {
					group.document.objects.push_back(objectDocument(
						id, group.rootId, "PCG Point " + std::to_string(ordinal), {}, point, renderComponents ? *renderComponents : Json::array()));
					entries.push_back(group.document.objects.back());
				}
			}
		}
		Doc::Resolver resolver(entries);
		for (const auto& [entry, point] : prefabEntries) {
			auto expanded = resolver.Expand(entry, [&](const std::string& path) { return prefabs.read(path); });
			placePrefab(expanded, Doc::Id(entry.at("Id")), *point);
			for (auto& object : expanded.objects) {
				group.document.objects.push_back(std::move(object));
			}
			for (auto& instance : expanded.instances) {
				group.document.instances.push_back(std::move(instance));
			}
		}
		for (const auto& object : group.document.objects) {
			group.members.insert(Doc::Id(object.at("Id")));
		}
		Doc::Validate(group.document.objects, group.rootId);
		return group;
	}

	void validateRemoval(Scene& scene, const BakeGroup& group) {
		const auto root = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(group.rootId)));
		if (!root || root->getTag() != group.tag) {
			throw std::runtime_error("Generated scene group has changed");
		}
		const auto objects = scene.serializeObjects();
		std::set<int> descendants;
		std::vector<ECS::Object::ObjPtr> stack { root };
		while (!stack.empty()) {
			auto object = std::move(stack.back());
			stack.pop_back();
			const auto id = object->getIDInt();
			if (!group.members.contains(id) || !descendants.insert(id).second) {
				throw std::runtime_error("Generated scene group has new or invalid children");
			}
			const auto children = object->getChildren();
			stack.insert(stack.end(), children.begin(), children.end());
		}
		if (descendants != group.members) {
			throw std::runtime_error("Generated objects were moved out of the scene group");
		}
		for (auto entry : objects) {
			if (!group.members.contains(Doc::Id(entry.at("Id")))) {
				Doc::References(entry, [&](const Json& target, const char* field) {
					if (target != 0 && target != -1 && group.members.contains(Doc::Id(target))) {
						throw std::runtime_error("Cannot undo Bake: " + entry.at("Name").get<std::string>() + " refers to the group via " + field);
					}
				});
			}
		}
	}

	class BakeCommand final : public ICommand {
	public:
		BakeCommand(Scene& scene, BakeGroup group)
			: mScene(&scene)
			, mLifetime(scene.lifetime)
			, mGroup(std::move(group))
			, mPreviousSelection(EditorRender::GlobalState.mSelection) { }

		void execute() override {
			auto& scene = requireScene();
			requireNoGroup(scene, mGroup.tag);
			PREFABS::StopTimelinePreview();
			scene.appendDocument(mGroup.document);
			SetSelection({ mGroup.rootId });
		}

		void undo() override {
			auto& scene = requireScene();
			PREFABS::StopTimelinePreview();
			validateRemoval(scene, mGroup);
			scene.destroySubtree(mGroup.rootId);
			SetSelection(mPreviousSelection);
		}

		std::string getName() const override {
			return "Bake Procedural Content";
		}

	private:
		Scene& requireScene() const {
			auto& scene = editableScene();
			if (mLifetime.expired() || mScene != &scene) {
				throw std::runtime_error("The Bake belongs to another scene");
			}
			return scene;
		}

		Scene* mScene;
		std::weak_ptr<void> mLifetime;
		BakeGroup mGroup;
		std::vector<int> mPreviousSelection;
	};
}

std::string BakeBlockReason(std::string_view graphPath) {
	try {
		const auto path = graphKey(graphPath);
		auto& scene = editableScene();
		requireNoGroup(scene, groupTagPrefix + path);
		return {};
	} catch (const std::exception& error) {
		return error.what();
	}
}

int Bake(const Evaluation& evaluation, std::string_view graphPath, const std::function<bool()>& previewCurrent) {
	const auto verifyPreview = [&] {
		if ((evaluation.usesSurface && !previewCurrent) || (previewCurrent && !previewCurrent())) {
			throw std::runtime_error("The PCG preview is stale. Wait for the current result before baking");
		}
	};
	verifyPreview();
	const auto path = graphKey(graphPath);
	auto& scene = editableScene();
	requireNoGroup(scene, groupTagPrefix + path);
	// Resolve all outputs before mutating the scene. Keep loaded models and
	// materials alive so descriptor construction reuses the prepared resources.
	PrefabAssets prefabs;
	validateOutput(evaluation, prefabs);
	Assets retained;
	auto group = prepareGroup(scene, evaluation, path, prefabs, retained);
	const int id = group.rootId;
	// Stopping the Timeline can restore a Surface parent's transform.
	PREFABS::StopTimelinePreview();
	verifyPreview();
	EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<BakeCommand>(scene, std::move(group)));
	return id;
}
}
#endif
