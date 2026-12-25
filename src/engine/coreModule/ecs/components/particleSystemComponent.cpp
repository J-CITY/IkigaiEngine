#include "particleSystemComponent.h"
#include "coreModule/ecs/object.h"
#include "resourceModule/particleManager.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::ECS {
namespace {
	using PARTICLES::ShapeType;
	bool empty(const ParticleShapeOverride& value) {
		return !value.Offset && !value.Size && !value.Radius && !value.InnerRadius && !value.Height;
	}
	bool sameTarget(const ParticleShapeOverride& lhs, const ParticleShapeOverride& rhs) {
		return lhs.EmitterId == rhs.EmitterId && lhs.ModuleId == rhs.ModuleId;
	}
	PARTICLES::Shape* findShape(PARTICLES::Definition& definition, const ParticleShapeOverride& value) {
		for (auto& emitter : definition.emitters) {
			if (emitter.id != value.EmitterId) {
				continue;
			}
			for (auto& module : emitter.spawn) {
				if (module.id == value.ModuleId && module.type == PARTICLES::ModuleType::Shape && module.shape.type == value.Type) {
					return &module.shape;
				}
			}
		}
		return nullptr;
	}
	bool applyOverride(PARTICLES::Shape& target, const ParticleShapeOverride& value, int dimension) {
		auto shape = target;
		if (value.Size && shape.type != ShapeType::Segment && shape.type != ShapeType::Rectangle && shape.type != ShapeType::Box) {
			return false;
		}
		if (value.Radius && shape.type != ShapeType::Circle && shape.type != ShapeType::Ring && shape.type != ShapeType::Sphere
			&& shape.type != ShapeType::Cone && shape.type != ShapeType::Cylinder) {
			return false;
		}
		if ((value.InnerRadius && shape.type != ShapeType::Ring)
			|| (value.Height && shape.type != ShapeType::Cone && shape.type != ShapeType::Cylinder)) {
			return false;
		}
		for (int axis = 0; axis < dimension; ++axis) {
			if (value.Offset) {
				shape.offset[axis] = (*value.Offset)[axis];
			}
			if (value.Size) {
				shape.size[axis] = (*value.Size)[axis];
			}
			if (!std::isfinite(shape.offset[axis]) || !std::isfinite(shape.size[axis]) || shape.size[axis] < 0) {
				return false;
			}
		}
		shape.radius = value.Radius.value_or(shape.radius);
		shape.innerRadius = value.InnerRadius.value_or(shape.innerRadius);
		shape.height = value.Height.value_or(shape.height);
		if (!std::isfinite(shape.radius) || !std::isfinite(shape.innerRadius) || !std::isfinite(shape.height) || shape.radius < 0
			|| shape.innerRadius < 0 || shape.innerRadius > shape.radius || shape.height < 0) {
			return false;
		}
		target = shape;
		return true;
	}
	std::shared_ptr<RESOURCES::ParticleAsset> withShapeOverrides(
		const std::shared_ptr<RESOURCES::ParticleAsset>& source, std::vector<ParticleShapeOverride>& overrides) {
		if (overrides.empty()) {
			return source;
		}
		auto definition = std::make_shared<PARTICLES::Definition>(*source->definition);
		std::vector<ParticleShapeOverride> accepted;
		for (const auto& value : overrides) {
			if (empty(value) || std::ranges::any_of(accepted, [&](const auto& other) { return sameTarget(value, other); })) {
				continue;
			}
			if (auto* shape = findShape(*definition, value); shape && applyOverride(*shape, value, definition->dimension)) {
				accepted.push_back(value);
			}
		}
		overrides = std::move(accepted);
		if (overrides.empty()) {
			return source;
		}
		// Renderer dependencies are identical. Copy their handles without
		// reopening textures, materials or meshes through the resource cache.
		auto asset = std::make_shared<RESOURCES::ParticleAsset>(*source);
		asset->definition = std::move(definition);
		return asset;
	}
}
template <int D>
ParticleSystemComponent<D>::ParticleSystemComponent(UTILS::Ref<Object> object, const Descriptor& descriptor)
	: ComponentBase(object)
	, mDescriptor(descriptor) {
	if (descriptor.TimelinePlayerId < 0 || descriptor.StartFrame < 0 || (!descriptor.TimelinePlayerId && descriptor.StartFrame)) {
		throw std::invalid_argument("Particle timeline requires a positive player ID and a nonnegative start frame");
	}
	mDescriptor.Type = GetType<ParticleSystemComponent<D>>();
	mSourceAsset = RESOURCES::ServiceManager::Get<RESOURCES::ParticleLoader>().loadResource(descriptor.EffectPath);
	mAsset = withShapeOverrides(mSourceAsset, mDescriptor.ShapeOverrides);
	mRuntime = std::make_unique<PARTICLES::Runtime<D>>(mAsset->definition, descriptor.Seed);
	for (const auto& [name, value] : descriptor.Parameters) {
		mRuntime->setParameter(name, value);
	}
	if (descriptor.TimelinePlayerId) {
		mRuntime->stop(true);
	}
	else if (!descriptor.AutoPlay) {
		mRuntime->pause();
	}
}
template <int D>
ParticleSystemComponent<D>::ParticleSystemComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ParticleSystemComponent(object, static_cast<const Descriptor&>(descriptor)) { }
template <int D> ParticleSystemComponent<D>::~ParticleSystemComponent() = default;
template <int D>
ParticleSystemComponent<D>::ParticleSystemComponent(const ParticleSystemComponent& other)
	: ComponentBase(other)
	, mDescriptor(other.mDescriptor)
	, mTimelineSeconds(other.mTimelineSeconds)
	, mSourceAsset(other.mSourceAsset)
	, mAsset(other.mAsset)
	, mRuntime(other.mRuntime ? std::make_unique<PARTICLES::Runtime<D>>(*other.mRuntime) : nullptr) { }
template <int D> auto ParticleSystemComponent<D>::operator=(const ParticleSystemComponent& other) -> ParticleSystemComponent& {
	if (this != &other) {
		auto runtime = other.mRuntime ? std::make_unique<PARTICLES::Runtime<D>>(*other.mRuntime) : nullptr;
		ComponentBase::operator=(other);
		mDescriptor = other.mDescriptor;
		mTimelineSeconds = other.mTimelineSeconds;
		mSourceAsset = other.mSourceAsset;
		mAsset = other.mAsset;
		mRuntime = std::move(runtime);
	}
	return *this;
}
template <int D> auto ParticleSystemComponent<D>::getDescriptor() const -> Descriptor {
	auto d = mDescriptor;
	d.Type = GetType<ParticleSystemComponent<D>>();
	return d;
}
template <int D> void ParticleSystemComponent<D>::replaceEffect(std::shared_ptr<RESOURCES::ParticleAsset> asset) {
	if (!asset || !asset->definition || asset->renderers.size() != asset->definition->emitters.size()) {
		throw std::invalid_argument("Incomplete particle asset");
	}
	auto overrides = mDescriptor.ShapeOverrides;
	auto resolved = withShapeOverrides(asset, overrides);
	// Validate all instance overrides before replacing a running effect.
	auto runtime = std::make_unique<PARTICLES::Runtime<D>>(resolved->definition, mDescriptor.Seed);
	for (const auto& [name, value] : mDescriptor.Parameters) {
		runtime->setParameter(name, value);
	}
	if (mDescriptor.TimelinePlayerId) {
		runtime->stop(true);
	}
	mTimelineSeconds = -1.0;
	mSourceAsset = std::move(asset);
	mAsset = std::move(resolved);
	mDescriptor.ShapeOverrides = std::move(overrides);
	mRuntime = std::move(runtime);
}
template <int D>
std::optional<ParticleShapeOverride> ParticleSystemComponent<D>::shapeOverride(const std::string& emitterId, uint64_t moduleId) const {
	for (const auto& value : mDescriptor.ShapeOverrides) {
		if (value.EmitterId == emitterId && value.ModuleId == moduleId) {
			return value;
		}
	}
	return std::nullopt;
}
template <int D> bool ParticleSystemComponent<D>::setShapeOverride(const ParticleShapeOverride& value) {
	if (!mSourceAsset || !mSourceAsset->definition) {
		return false;
	}
	auto overrides = mDescriptor.ShapeOverrides;
	const auto previous = std::ranges::find_if(overrides, [&](const auto& other) { return sameTarget(value, other); });
	if (empty(value)) {
		if (previous == overrides.end()) {
			return true;
		}
		if (previous->Type != value.Type) {
			return false;
		}
		overrides.erase(previous);
	}
	else if (previous == overrides.end()) {
		overrides.push_back(value);
	}
	else {
		*previous = value;
	}
	const auto expectedSize = overrides.size();
	auto asset = withShapeOverrides(mSourceAsset, overrides);
	if (overrides.size() != expectedSize) {
		return false;
	}
	auto runtime = std::make_unique<PARTICLES::Runtime<D>>(asset->definition, mDescriptor.Seed);
	for (const auto& [name, parameter] : mDescriptor.Parameters) {
		runtime->setParameter(name, parameter);
	}
	if (mRuntime) {
		runtime->setEventSpawnsEnabled(mRuntime->eventSpawnsEnabled());
	}
	if (mDescriptor.TimelinePlayerId) {
		runtime->stop(true);
	}
	else if (mRuntime && mRuntime->state() == PARTICLES::State::Paused) {
		runtime->pause();
	}
	mTimelineSeconds = -1.0;
	mDescriptor.ShapeOverrides = std::move(overrides);
	mAsset = std::move(asset);
	mRuntime = std::move(runtime);
	return true;
}
template <int D> void ParticleSystemComponent<D>::tick(double dt) {
	if (mRuntime) {
		mRuntime->update(dt, obj->getTransform()->getTransform().getWorldMatrix());
	}
}
template <int D> void ParticleSystemComponent<D>::play() {
	if (mRuntime) {
		mRuntime->play();
	}
}
template <int D> void ParticleSystemComponent<D>::pause() {
	if (mRuntime) {
		mRuntime->pause();
	}
}
template <int D> void ParticleSystemComponent<D>::resume() {
	if (mRuntime) {
		mRuntime->resume();
	}
}
template <int D> void ParticleSystemComponent<D>::stop(bool clear) {
	if (mRuntime) {
		mRuntime->stop(clear);
	}
}
template <int D> void ParticleSystemComponent<D>::restart(uint64_t seed) {
	mDescriptor.Seed = seed;
	if (mRuntime) {
		mRuntime->restart(seed);
	}
}
template <int D> void ParticleSystemComponent<D>::setRuntimeParameter(const std::string& name, const std::vector<float>& value) {
	if (mRuntime) {
		mRuntime->setParameter(name, value);
	}
}
template <int D> void ParticleSystemComponent<D>::setEventSpawnsEnabled(bool enabled) {
	if (mRuntime) {
		mRuntime->setEventSpawnsEnabled(enabled);
	}
}

template <int D> void ParticleSystemComponent<D>::setParameter(const std::string& name, const std::vector<float>& value) {
	if (!mRuntime) {
		throw std::logic_error("Particle effect not loaded");
	}
	mRuntime->setParameter(name, value);
	mDescriptor.Parameters[name] = value;
}
template class ParticleSystemComponent<2>;
template class ParticleSystemComponent<3>;
}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::ParticleSystem2DComponent>();
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::ParticleSystem3DComponent>();
	return true;
}();
}
