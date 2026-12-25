#include "foliageComponent.h"
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/surface/foliageImpostor.h"
#include "coreModule/ecs/surface/surfaceJob.h"
#include "coreModule/ecs/surface/surfaceRuntime.h"
#include "renderModule/backends/interface/modelInterface.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include "utilsModule/log/logger.h"
#include <algorithm>
#include <unordered_set>

namespace IKIGAI::ECS {
FoliageComponent::FoliageComponent(UTILS::Ref<Object> object)
	: ComponentBase(object) {
	__NAME__ = "FoliageComponent";
	mDescriptor.Type = GetType<FoliageComponent>();
}
FoliageComponent::FoliageComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: FoliageComponent(object) {
	apply(static_cast<const Descriptor&>(descriptor));
}
FoliageComponent::Descriptor FoliageComponent::getDescriptor() const {
	return mDescriptor;
}
void FoliageComponent::apply(const Descriptor& descriptor) {
	if (descriptor.Species.size() > 32 || (!descriptor.Surface.empty() && descriptor.Surface.Component != GetComponentName<SurfaceComponent>())) {
		throw std::invalid_argument("Foliage requires a SurfaceComponent reference and at most 32 species");
	}
	std::unordered_set<std::string> names;
	unsigned instanceBudget = 0;
	std::vector<SpeciesRuntime> runtime;
	for (const auto& species : descriptor.Species) {
		species.validate();
		instanceBudget += species.MaxInstances;
		if (instanceBudget > 20000 || !names.insert(species.Name).second) {
			throw std::invalid_argument("Foliage requires unique species names and at most 20000 instances");
		}
		SpeciesRuntime current;
		for (const auto& lod : species.Lods) {
			current.Models.push_back(RESOURCES::ServiceManager::Get<RESOURCES::ModelLoader>().loadResource(
				lod.Model, lod.Model.ends_with(".model") ? RESOURCES::ELoadingType::RESOURCE : RESOURCES::ELoadingType::FILE));
			if (!current.Models.back()) {
				throw std::runtime_error("Cannot load foliage model: " + lod.Model);
			}
			current.Impostors.push_back(
				lod.ImpostorAtlas.empty() ? nullptr : loadFoliageImpostor(lod.ImpostorAtlas, current.Models.back()->getBoundingSphere().position));
			const bool useDefaultProxy = !lod.ImpostorAtlas.empty() && lod.Material.empty() && lod.MaterialBindings.empty();
			const auto material = useDefaultProxy ? ImpostorShadowMaterial : lod.Material;
			current.LodMaterials.push_back(
				material.empty() ? nullptr : RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(material));
			if (!material.empty() && !current.LodMaterials.back()) {
				throw std::runtime_error("Cannot load foliage LOD material: " + material);
			}
		}
		for (const auto& material : species.Materials) {
			current.Materials.push_back(
				material.empty() ? nullptr : RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(material));
			if (!material.empty() && !current.Materials.back()) {
				throw std::runtime_error("Cannot load foliage material: " + material);
			}
		}
		for (size_t index = 0; index < current.Models.size(); ++index) {
			const auto& model = current.Models[index];
			const auto& lod = species.Lods[index];
			// A material override covers every mesh, including legacy shadow proxies.
			if (current.LodMaterials[index]) {
				current.ModelMaterials.emplace_back();
				continue;
			}
			auto materials = current.Impostors[index] ? std::vector<std::shared_ptr<RENDER::MaterialInterface>> {} : current.Materials;
			const auto& materialNames = model->getMaterialsNames();
			materials.resize(std::max(materials.size(), materialNames.size()));
			const auto& bindings = lod.MaterialBindings.empty() ? species.MaterialBindings : lod.MaterialBindings;
			for (const auto& binding : bindings) {
				const auto found = std::find(materialNames.begin(), materialNames.end(), binding.Slot);
				if (found == materialNames.end() || std::count(materialNames.begin(), materialNames.end(), binding.Slot) != 1) {
					throw std::invalid_argument("Missing or ambiguous foliage material slot: " + binding.Slot);
				}
				auto material = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(binding.Material);
				if (!material) {
					throw std::runtime_error("Cannot load foliage material: " + binding.Material);
				}
				materials[size_t(found - materialNames.begin())] = std::move(material);
			}
			current.ModelMaterials.push_back(std::move(materials));
		}
		runtime.push_back(std::move(current));
	}
	for (size_t index = 0; index < descriptor.Species.size(); ++index) {
		for (size_t previous = 0; previous < mDescriptor.Species.size(); ++previous) {
			if (descriptor.Species[index].Name == mDescriptor.Species[previous].Name) {
				runtime[index].Placements = mRuntime[previous].Placements;
				break;
			}
		}
	}
	mDescriptor = descriptor;
	mDescriptor.Type = GetType<FoliageComponent>();
	mRuntime = std::move(runtime);
	mSurface = {};
	mSurfaceRevision = 0;
	mRequestedSurfaceRevision = 0;
	mPlacementJob.reset();
	mPreparedPlacements.reset();
	mUpdateError.clear();
}
void FoliageComponent::bind(SCENE_SYSTEM::Scene& scene) {
	bool changed = false;
	if (!mSurface) {
		mSurface = mDescriptor.Surface.empty() ? obj->getComponent<SurfaceComponent>() : Resolve<SurfaceComponent>(scene, mDescriptor.Surface);
		changed = true;
	}
	if (!mSurface) {
		if (mDescriptor.Species.empty() && mDescriptor.Surface.empty()) {
			return;
		}
		constexpr auto message = "Foliage.Surface must reference an existing SurfaceComponent";
		if (!scene.isAuthoring()) {
			throw std::runtime_error(message);
		}
		if (mUpdateError != message) {
			mUpdateError = message;
			LOG_WARNING << mUpdateError << " (object " << obj->getID().getUniqueId().value() << ")";
		}
		return;
	}
	const bool updating = mSurface->updatePending();
	const auto revision = updating ? mSurface->requestedRevision() : mSurface->revision();
	if (!changed && mRequestedSurfaceRevision > revision && mSurfaceRevision == revision) {
		mPlacementJob.reset();
		mPreparedPlacements.reset();
		return;
	}
	if (changed || mRequestedSurfaceRevision != revision) {
		const auto& settings = updating ? mSurface->settings() : mSurface->terrain().settings();
		try {
			for (const auto& species : mDescriptor.Species) {
				SURFACE::validateScatter(settings, species);
			}
		} catch (const std::exception& error) {
			if (!scene.isAuthoring()) {
				throw;
			}
			mPlacementJob.reset();
			mPreparedPlacements.reset();
			mRequestedSurfaceRevision = revision;
			mUpdateError = error.what();
			LOG_WARNING << "Foliage: " << mUpdateError << " (object " << obj->getID().getUniqueId().value() << ")";
			return;
		}
		mPreparedPlacements.reset();
		auto work = [settings, species = mDescriptor.Species](const auto& cancellation) -> std::any {
			std::vector<std::vector<SURFACE::Placement>> placements;
			for (const auto& type : species) {
				placements.push_back(SURFACE::scatter(settings, type, &cancellation));
			}
			return placements;
		};
		mPlacementJob.reset();
		if (settings.BackgroundUpdates) {
			mPlacementJob = std::make_shared<SURFACE::BackgroundJob>(std::move(work));
		}
		else {
			const std::atomic_bool cancellation = false;
			mPreparedPlacements = std::any_cast<std::vector<std::vector<SURFACE::Placement>>>(work(cancellation));
		}
		mRequestedSurfaceRevision = revision;
		mUpdateError.clear();
	}
	if (mPlacementJob && mPlacementJob->ready()) {
		try {
			mPreparedPlacements = std::any_cast<std::vector<std::vector<SURFACE::Placement>>>(mPlacementJob->take());
		} catch (const std::exception& error) {
			mUpdateError = error.what();
		}
		mPlacementJob.reset();
	}
	if (mPreparedPlacements && mRequestedSurfaceRevision == mSurface->revision()) {
		for (size_t index = 0; index < mRuntime.size(); ++index) {
			mRuntime[index].Placements = std::move((*mPreparedPlacements)[index]);
		}
		mSurfaceRevision = mRequestedSurfaceRevision;
		mPreparedPlacements.reset();
	}
}
bool FoliageComponent::preparedFor(uint64_t revision) const {
	return mSurfaceRevision == revision || (mRequestedSurfaceRevision == revision && mPreparedPlacements.has_value());
}
const std::string& FoliageComponent::updateError() const {
	return mUpdateError;
}
UTILS::WeakPtr<SurfaceComponent> FoliageComponent::surface() const {
	return mSurface;
}
const std::vector<FoliageComponent::SpeciesRuntime>& FoliageComponent::instances() const {
	return mRuntime;
}
const std::vector<SURFACE::FoliageSpecies>& FoliageComponent::species() const {
	return mDescriptor.Species;
}
}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::FoliageComponent>();
	return true;
}();
}
