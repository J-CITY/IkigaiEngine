#pragma once
#include "component.h"
#include "renderModule/particles/gpuParticleBurst.h"

namespace IKIGAI::RESOURCES {
struct ParticleAsset;
}
namespace IKIGAI::ECS {
class GpuParticleSystem3DComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = {};
		std::string EffectPath = {};
		bool AutoPlay = true;
		uint64_t Seed = 1;
		PARTICLES::Parameters Parameters = {};
		template <class C> static auto serde(C& context, Descriptor& d) {
			using namespace serde::attribute;
			serde::serde_struct(context, d)
				.field(&Descriptor::Type, "GpuParticleSystem3DComponentType")
				.field(&Descriptor::EffectPath, "EffectPath")
				.field(&Descriptor::AutoPlay, "AutoPlay", default_ { true })
				.field(&Descriptor::Seed, "Seed", default_ { uint64_t(1) })
				.field(&Descriptor::Parameters, "Parameters", default_ { PARTICLES::Parameters {} });
		}
	};
	explicit GpuParticleSystem3DComponent(UTILS::Ref<Object> owner);
	GpuParticleSystem3DComponent(UTILS::Ref<Object> owner, const Descriptor& descriptor);
	GpuParticleSystem3DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void tick(double dt, const PARTICLES::ParticleEnvironment& environment = {});
	void play();
	void pause();
	void resume();
	void stop(bool clear = false);
	void restart(uint64_t seed);
	void setParameter(const std::string& name, const std::vector<float>& value);
	bool isComplete() const;
	bool isAlive() const;
	const auto* runtime() const {
		return mCpu ? &*mCpu : nullptr;
	}
	auto* gpu() {
		return mGpu ? &*mGpu : nullptr;
	}
	const auto& asset() const {
		return mAsset;
	}

private:
	Descriptor mDescriptor = {};
	std::shared_ptr<RESOURCES::ParticleAsset> mAsset = {};
	std::optional<PARTICLES::Runtime<3>> mCpu = {};
	std::optional<RENDER::GpuParticleBurst> mGpu = {};
};
template <> inline std::string GetType<GpuParticleSystem3DComponent>() {
	return "class IKIGAI::ECS::GpuParticleSystem3DComponent";
}
template <> inline std::string GetComponentName<GpuParticleSystem3DComponent>() {
	return "GpuParticleSystem3DComponent";
}
}
