#include "lightingBakeApply.h"

#ifdef USE_EDITOR
#include "api/sceneCommands.h"
#include "commandHistory.h"
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/reflectionProbeComponent.h"
#include "lightingBakeTypes.h"
#include "renderModule/backends/driverFactory.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderModule/gameRenderer.h"
#include "renderModule/render.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/modelManager.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/textureManager.h"
#include "sceneModule/sceneManager.h"
#include "sceneModule/sceneStreaming.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

namespace IKIGAI::EDITOR {
namespace {
	using RESOURCES::ServiceManager;
	using SCENE_SYSTEM::Scene;
	using Model = std::shared_ptr<RENDER::ModelInterface>;
	using Texture = std::shared_ptr<RENDER::TextureInterface>;

	void requireEditable(Scene& scene) {
		auto& manager = ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
		if (!manager.isAuthoring() || manager.isEditingLocked() || !manager.hasCurrentScene() || &manager.getCurrentScene() != &scene) {
			throw std::runtime_error("Lighting Bake requires the current editable scene");
		}
	}

	void requireTarget(Scene& scene, const std::shared_ptr<ECS::Object>& object, int id) {
		if (!object || !object->isAlive() || object->getIDInt() != id || !scene.getObjectIndex(*object)) {
			throw std::runtime_error("Missing lighting target #" + std::to_string(id));
		}
		if (scene.prefabFor(id) || (scene.streaming() && scene.streaming()->owns(*object))) {
			throw std::runtime_error("Cannot save lighting on prefab or streamed object #" + std::to_string(id));
		}
	}

	void checkReflections(const RENDER::RenderGraphPipeline& graph) {
		if (std::ranges::none_of(
				graph.mStages, [](const auto& stage) { return stage->mDescriptor.Enabled && stage->mResolved.LocalLightingBinding.has_value(); })) {
			throw std::runtime_error("The pipeline has no local reflection probe bindings. Choose a pipeline with local lighting.");
		}
	}

	void validatePipeline(const std::string& path, bool needsMaps, bool needsReflections) {
		auto& renderer = ServiceManager::Get<RENDER::Renderer>();
		const auto& active = ServiceManager::Get<RENDER::GameRendererInterface>().getCurrentPipeline();
		if (renderer.hasActiveFrame()) {
			throw std::logic_error("Prepare baked lighting between frames");
		}
		renderer.flush();
		renderer.waitForPendingPresent();
		auto* driver = renderer.getDriver();
		driver->requireOwnerThread();
		driver->waitForCompletion(driver->completion().lastSubmitted());
		if (driver->mFrameGeneration) {
			driver->mFrameGeneration->waitForPresents();
		}
		if (path.empty()) {
			checkReflections(active);
			return;
		}
		if (RENDER::HasCliRenderPipelineOverride()) {
			throw std::runtime_error("Remove the command-line pipeline override to use baked lighting");
		}
		auto descriptor = UTILS::FromJson<RENDER::RenderGraphPipeline::Descriptor>(path);
		if (descriptor.isErr()) {
			throw std::runtime_error(descriptor.unwrapErr().text);
		}
		// Exercise the same allocation and binding path as the renderer before changing the scene.
		RENDER::RenderGraphPipeline candidate(descriptor.unwrap(), renderer, path);
		const auto size = active.mSize;
		if (size.x <= 0 || size.y <= 0) {
			throw std::runtime_error("Restore the viewport before applying baked lighting");
		}
		candidate.prepareUpscaler(renderer, size.x, size.y);
		candidate.resize(renderer, size.x, size.y);
		if (needsReflections) {
			checkReflections(candidate);
		}
		for (const auto& texture : candidate.mDescriptor.Textures) {
			if (texture.Name != "BakedLightmap" && texture.Name != "ProbeAtlas") {
				continue;
			}
			const auto& image = candidate.mTextures.at(texture.Name);
			if (texture.Path.empty() || image->getWidth() != static_cast<size_t>(texture.Resource.width)
				|| image->getHeight() != static_cast<size_t>(texture.Resource.height)) {
				throw std::runtime_error("Invalid baked texture " + texture.Name);
			}
		}
		if (needsMaps && !candidate.mTextures.contains("BakedLightmap")) {
			throw std::runtime_error("Missing lightmap atlas in " + path);
		}
	}

	Model loadModel(const std::string& path, const Model& original) {
		if (path.empty()) {
			return original;
		}
		if (!path.ends_with(".glb")) {
			throw std::runtime_error("Expected a baked GLB model: " + path);
		}
		auto model = ServiceManager::Get<RESOURCES::ModelLoader>().loadResource(path, RESOURCES::ELoadingType::FILE);
		if (!model || model->getMeshes().empty() || model->getBoneCounter() != 0) {
			throw std::runtime_error("Invalid baked model: " + path);
		}
		const auto slots = [](const Model& source) {
			std::set<size_t> result;
			for (const auto& mesh : source->getMeshes()) {
				result.insert(mesh->getMaterialIndex());
			}
			return result;
		};
		if (slots(model) != slots(original)) {
			throw std::runtime_error("Baked model changed material slots: " + path);
		}
		return model;
	}

	Texture loadAtlas(const std::string& path) {
		if (!path.ends_with(".texture")) {
			throw std::runtime_error("Expected a baked reflection texture: " + path);
		}
		auto atlas = ServiceManager::Get<RESOURCES::TextureLoader>().createFromResource(path);
		if (!atlas || atlas->getType() != RENDER::TextureType::TEXTURE_2D || atlas->getWidth() < 6 || atlas->getWidth() % 2 != 0
			|| atlas->getHeight() != 3 * (atlas->getWidth() - 2)) {
			throw std::runtime_error("Invalid reflection atlas: " + path);
		}
		return atlas;
	}

	struct Surface {
		Model model {};
		MATH::Vector4f uv {};

		bool matches(const ECS::ModelRenderer& component) const {
			return component.getModel() == model && component.getLightmapScaleOffset() == uv;
		}
		void set(ECS::ModelRenderer& component) const {
			if (component.getModel() != model) {
				component.setModel(model);
			}
			component.setLightmapScaleOffset(uv);
		}
	};

	struct Reflection {
		std::string path {};
		Texture atlas {};

		bool matches(const ECS::ReflectionProbeComponent& component) const {
			return component.getDescriptor().Atlas == path && component.atlas() == atlas;
		}
		void set(ECS::ReflectionProbeComponent& component) const {
			component.setAtlas(path);
		}
	};

	template <class Component, class Value> struct Change {
		int id = 0;
		std::weak_ptr<ECS::Object> object {};
		BoundObject binding {};
		Value before {};
		Value after {};
		UTILS::WeakPtr<Component> preview {};

		std::shared_ptr<ECS::Object> target(Scene& scene) const {
			auto current = binding ? binding->object.lock() : object.lock();
			requireTarget(scene, current, id);
			return current;
		}

		UTILS::WeakPtr<Component> resolve(Scene& scene, bool undo) const {
			auto component = target(scene)->template getComponent<Component>();
			if (!component || !(undo ? after : before).matches(*component)) {
				throw std::runtime_error("Lighting target changed: #" + std::to_string(id));
			}
			return component;
		}

		void set(Scene& scene, bool undo) {
			auto component = target(scene)->template getComponent<Component>();
			if (!component) {
				throw std::runtime_error("Missing lighting component");
			}
			const auto& value = undo ? before : after;
			value.set(*component);
			if (!value.matches(*component)) {
				throw std::runtime_error("Could not update lighting target");
			}
		}
	};

	using ModelChange = Change<ECS::ModelRenderer, Surface>;
	using AtlasChange = Change<ECS::ReflectionProbeComponent, Reflection>;
	using Binding = std::variant<ModelChange, AtlasChange>;

	struct Batch {
		Scene* scene = nullptr;
		std::weak_ptr<void> lifetime {};
		std::string original {};
		std::string pipeline {};
		std::vector<Binding> bindings {};

		Scene& requireScene(bool undo = false) const {
			if (lifetime.expired()) {
				throw std::runtime_error("Lighting Bake belongs to another scene");
			}
			requireEditable(*scene);
			if (scene->renderPipelineAsset != (undo ? pipeline : original)) {
				throw std::runtime_error("Scene pipeline changed since Lighting Bake");
			}
			return *scene;
		}
	};

	class BakeCommand final : public ICommand {
	public:
		BakeCommand(const Batch& batch, CommandHistory& history)
			: mBatch(batch)
			, mHistory(history) {
			auto& scene = mBatch.requireScene();
			for (auto& target : mBatch.bindings) {
				std::visit([&](auto& change) { change.binding = history.bindObject(scene, change.target(scene)); }, target);
			}
		}
		void execute() override {
			apply(false);
		}
		void undo() override {
			apply(true);
		}
		std::string getName() const override {
			return "Apply baked lighting";
		}

	private:
		Batch mBatch;
		CommandHistory& mHistory;

		void apply(bool undo) {
			auto& scene = mBatch.requireScene(undo);
			auto path = undo ? mBatch.original : mBatch.pipeline;
			for (const auto& target : mBatch.bindings) {
				std::visit([&](const auto& change) { change.resolve(scene, undo); }, target);
			}
			size_t count = 0;
			try {
				for (auto& target : mBatch.bindings) {
					++count;
					std::visit([&](auto& change) { change.set(scene, undo); }, target);
				}
			} catch (...) {
				while (count) {
					try {
						std::visit([&](auto& change) { change.set(scene, !undo); }, mBatch.bindings[--count]);
					} catch (...) {
						mHistory.blockWrites();
					}
				}
				throw;
			}
			scene.renderPipelineAsset.swap(path);
			if (mBatch.original == mBatch.pipeline) {
				if (auto* renderer = dynamic_cast<RENDER::GameRenderer*>(&ServiceManager::Get<RENDER::GameRendererInterface>())) {
					renderer->resetTemporalHistory(RENDER::HistoryReason::ResourceUpdate);
				}
			}
		}
	};
}

struct LightingBakeApply::State {
	Batch batch {};
	std::string previewPath {};
	bool previewing = false;
};

void LightingBakeApply::checkActiveReflections() {
	checkReflections(ServiceManager::Get<RENDER::GameRendererInterface>().getCurrentPipeline());
}

LightingBakeApply::LightingBakeApply(Scene& scene, const LightingBakeResult& result, const std::string& pipeline)
	: mState(std::make_unique<State>()) {
	requireEditable(scene);
	if (pipeline.empty() && (!result.Lightmaps.empty() || result.Reflections.empty())) {
		throw std::runtime_error("Missing baked pipeline or reflection atlas");
	}
	validatePipeline(pipeline, !result.Lightmaps.empty(), !result.Reflections.empty());
	auto& batch = mState->batch;
	batch.scene = &scene;
	batch.lifetime = scene.lifetime;
	batch.original = scene.renderPipelineAsset;
	batch.pipeline = pipeline.empty() ? batch.original : pipeline;
	mState->previewPath = batch.pipeline;
	std::map<int, const LightingBakeLightmap*> lightmaps;
	for (const auto& map : result.Lightmaps) {
		const auto& uv = map.ScaleOffset;
		if (!lightmaps.emplace(map.Id, &map).second || !std::isfinite(uv.x) || !std::isfinite(uv.y) || !std::isfinite(uv.z) || !std::isfinite(uv.w)
			|| uv.x <= 0 || uv.y <= 0 || uv.z < 0 || uv.w < 0 || uv.z + uv.x > 1 || uv.w + uv.y > 1) {
			throw std::runtime_error("Invalid lightmap mapping for #" + std::to_string(map.Id));
		}
	}
	if (!pipeline.empty()) {
		for (const auto& object : scene.getObjects()) {
			const auto id = object->getIDInt();
			auto component = object->getComponent<ECS::ModelRenderer>();
			const auto entry = lightmaps.find(id);
			if (!component || (entry == lightmaps.end() && component->getLightmapScaleOffset() == MATH::Vector4f {})) {
				continue;
			}
			requireTarget(scene, object, id);
			Surface before { component->getModel(), component->getLightmapScaleOffset() };
			// A new atlas invalidates every old rectangle, including deselected objects.
			Surface after { before.model, {} };
			if (entry != lightmaps.end()) {
				if (!before.model || !object->getComponent<ECS::MaterialRenderer>()) {
					throw std::runtime_error("Missing model or material for #" + std::to_string(id));
				}
				after.model = loadModel(entry->second->Model, before.model);
				after.uv = entry->second->ScaleOffset;
				lightmaps.erase(entry);
			}
			batch.bindings.emplace_back(ModelChange { id, object, {}, std::move(before), std::move(after) });
		}
	}
	if (!lightmaps.empty()) {
		throw std::runtime_error("Missing lightmap target #" + std::to_string(lightmaps.begin()->first));
	}
	std::set<int> reflections;
	for (const auto& resultAtlas : result.Reflections) {
		const auto id = resultAtlas.Id;
		auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
		requireTarget(scene, object, id);
		auto component = object->getComponent<ECS::ReflectionProbeComponent>();
		if (!component || !reflections.insert(id).second || resultAtlas.Clipped < 0) {
			throw std::runtime_error("Invalid reflection probe #" + std::to_string(id));
		}
		batch.bindings.emplace_back(AtlasChange {
			id, object, {}, { component->getDescriptor().Atlas, component->atlas() }, { resultAtlas.Atlas, loadAtlas(resultAtlas.Atlas) } });
	}
}

LightingBakeApply::~LightingBakeApply() {
	restore();
}

void LightingBakeApply::commit(CommandHistory& history) {
	restore();
	if (history.writesBlocked()) {
		throw std::runtime_error("Scene edits are blocked after an earlier rollback failure");
	}
	history.addCommand(std::make_unique<BakeCommand>(mState->batch, history));
}

void LightingBakeApply::preview(Scene& scene, const std::string& pipeline) {
	auto& state = *mState;
	if (state.previewing || &scene != &state.batch.requireScene() || (!pipeline.empty() && pipeline != state.batch.pipeline)) {
		throw std::runtime_error("Invalid Lighting Bake preview");
	}
	for (auto& target : state.batch.bindings) {
		std::visit([&](auto& change) { change.preview = change.resolve(scene, false); }, target);
	}
	// Only the renderer observes the temporary overrides. No scene events, edits or resource loads.
	for (auto& target : state.batch.bindings) {
		std::visit(
			[](auto& change) {
				if constexpr (std::is_same_v<std::decay_t<decltype(change)>, ModelChange>) {
					change.preview->setLightingPreview(change.after.model, change.after.uv);
				}
				else {
					change.preview->setLightingPreview(change.after.atlas);
				}
			},
			target);
	}
	scene.renderPipelineAsset.swap(state.previewPath);
	state.previewing = true;
}

void LightingBakeApply::restore() noexcept {
	auto& state = *mState;
	if (!std::exchange(state.previewing, false)) {
		return;
	}
	if (!state.batch.lifetime.expired()) {
		state.batch.scene->renderPipelineAsset.swap(state.previewPath);
	}
	for (auto& target : state.batch.bindings) {
		std::visit(
			[](auto& change) {
				if (!change.preview) {
					return;
				}
				if constexpr (std::is_same_v<std::decay_t<decltype(change)>, ModelChange>) {
					change.preview->clearLightingPreview();
				}
				else {
					change.preview->setLightingPreview(nullptr);
				}
				change.preview = nullptr;
			},
			target);
	}
}
}
#endif
