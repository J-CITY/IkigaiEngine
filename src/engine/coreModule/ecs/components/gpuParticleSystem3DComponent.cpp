#include "gpuParticleSystem3DComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "resourceModule/particleManager.h"
#include <iostream>

namespace IKIGAI::ECS {
GpuParticleSystem3DComponent::GpuParticleSystem3DComponent(UTILS::Ref<Object> owner)
	: ComponentBase(owner) { }
GpuParticleSystem3DComponent::GpuParticleSystem3DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: GpuParticleSystem3DComponent(owner, static_cast<const Descriptor&>(descriptor)) { }
GpuParticleSystem3DComponent::GpuParticleSystem3DComponent(UTILS::Ref<Object> owner, const Descriptor& descriptor)
	: ComponentBase(owner)
	, mDescriptor(descriptor) {
	if (descriptor.EffectPath.empty()) {
		return;
	}
	mAsset = RESOURCES::ServiceManager::Get<RESOURCES::ParticleLoader>().loadResource(descriptor.EffectPath);
	std::string reason;
	mGpu = RENDER::GpuParticleBurst::create(*mAsset->definition, descriptor.Seed, reason);
	if (!mGpu) {
		std::clog << "GPU_PARTICLE_FALLBACK " << descriptor.EffectPath << " (" << reason << ")\n";
		mCpu.emplace(mAsset->definition, descriptor.Seed);
	}
	for (const auto& [name, value] : descriptor.Parameters) {
		setParameter(name, value);
	}
	if (!descriptor.AutoPlay) {
		pause();
	}
}
GpuParticleSystem3DComponent::Descriptor GpuParticleSystem3DComponent::getDescriptor() const {
	auto result = mDescriptor;
	result.Type = GetType<GpuParticleSystem3DComponent>();
	return result;
}
void GpuParticleSystem3DComponent::tick(double dt, const PARTICLES::ParticleEnvironment& environment) {
	auto transform = obj->getTransform()->getWorldMatrix();
	if (mGpu) {
		mGpu->tick(dt, transform);
	}
	else if (mCpu) {
		mCpu->update(dt, transform, environment);
	}
}
void GpuParticleSystem3DComponent::play() {
	if (mGpu) {
		mGpu->play();
	}
	else if (mCpu) {
		mCpu->play();
	}
}
void GpuParticleSystem3DComponent::pause() {
	if (mGpu) {
		mGpu->pause();
	}
	else if (mCpu) {
		mCpu->pause();
	}
}
void GpuParticleSystem3DComponent::resume() {
	if (mGpu) {
		mGpu->resume();
	}
	else if (mCpu) {
		mCpu->resume();
	}
}
void GpuParticleSystem3DComponent::stop(bool clear) {
	if (mGpu) {
		mGpu->stop(clear);
	}
	else if (mCpu) {
		mCpu->stop(clear);
	}
}
void GpuParticleSystem3DComponent::restart(uint64_t seed) {
	mDescriptor.Seed = seed;
	if (mGpu) {
		mGpu->restart(seed);
	}
	else if (mCpu) {
		mCpu->restart(seed);
	}
}
void GpuParticleSystem3DComponent::setParameter(const std::string& name, const std::vector<float>& value) {
	if (!mCpu) {
		throw std::invalid_argument("Unknown particle parameter: " + name);
	}
	mCpu->setParameter(name, value);
	mDescriptor.Parameters[name] = value;
}
bool GpuParticleSystem3DComponent::isAlive() const {
	return mGpu ? mGpu->isAlive() : mCpu && mCpu->isAlive();
}
bool GpuParticleSystem3DComponent::isComplete() const {
	return mGpu ? mGpu->isComplete() : !mCpu || mCpu->isComplete();
}
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<GpuParticleSystem3DComponent>();
}
}
