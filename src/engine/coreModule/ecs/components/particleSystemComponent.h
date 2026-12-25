#pragma once
#include "component.h"
#include "particleModule/particles.h"

namespace IKIGAI::RESOURCES {
struct ParticleAsset;
}
namespace IKIGAI::ECS {
// Instance edits are keyed by stable emitter and module IDs, and only replace
// the shape properties explicitly changed in the scene editor.
struct ParticleShapeOverride {
	std::string EmitterId {};
	uint64_t ModuleId = 0;
	PARTICLES::ShapeType Type = PARTICLES::ShapeType::Point;
	std::optional<MATH::Vector3f> Offset {};
	std::optional<MATH::Vector3f> Size {};
	std::optional<float> Radius {};
	std::optional<float> InnerRadius {};
	std::optional<float> Height {};
	template <class C> static void serde(C& context, ParticleShapeOverride& value) {
		using namespace serde::attribute;
		using Self = ParticleShapeOverride;
		serde::serde_struct(context, value)
			.field(&Self::EmitterId, "EmitterId")
			.field(&Self::ModuleId, "ModuleId")
			.field(&Self::Type, "ShapeType")
			.field(&Self::Offset, "Offset", default_ { std::optional<MATH::Vector3f> {} })
			.field(&Self::Size, "Size", default_ { std::optional<MATH::Vector3f> {} })
			.field(&Self::Radius, "Radius", default_ { std::optional<float> {} })
			.field(&Self::InnerRadius, "InnerRadius", default_ { std::optional<float> {} })
			.field(&Self::Height, "Height", default_ { std::optional<float> {} });
	}
};
template <int D> class ParticleSystemComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type, EffectPath;
		bool AutoPlay = true;
		uint64_t Seed = 1;
		PARTICLES::Parameters Parameters;
		std::vector<ParticleShapeOverride> ShapeOverrides {};
		int TimelinePlayerId = 0;
		int StartFrame = 0;
		template <class C> static auto serde(C& context, Descriptor& value) {
			using namespace serde::attribute;
			auto fields = serde::serde_struct(context, value);
			fields.field(&Descriptor::Type, D == 2 ? "ParticleSystem2DComponentType" : "ParticleSystem3DComponentType")
				.field(&Descriptor::EffectPath, "EffectPath")
				.field(&Descriptor::AutoPlay, "AutoPlay", default_ { true })
				.field(&Descriptor::Seed, "Seed", default_ { uint64_t(1) })
				.field(&Descriptor::Parameters, "Parameters", default_ { PARTICLES::Parameters {} })
				.field(&Descriptor::ShapeOverrides, "ShapeOverrides", default_ { std::vector<ParticleShapeOverride> {} });
			if constexpr (D == 3) {
				fields.field(&Descriptor::TimelinePlayerId, "TimelinePlayerId", default_ { 0 })
					.field(&Descriptor::StartFrame, "StartFrame", default_ { 0 });
			}
		}
	};
	ParticleSystemComponent(UTILS::Ref<Object> object, const Descriptor& descriptor);
	ParticleSystemComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	explicit ParticleSystemComponent(UTILS::Ref<Object> object)
		: ComponentBase(object) { }
	~ParticleSystemComponent() override;
	ParticleSystemComponent(const ParticleSystemComponent&);
	ParticleSystemComponent& operator=(const ParticleSystemComponent&);
	Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void tick(double dt);
	void replaceEffect(std::shared_ptr<RESOURCES::ParticleAsset> asset);
	// An override containing only the key removes that emitter's local edits.
	bool setShapeOverride(const ParticleShapeOverride& value);
	std::optional<ParticleShapeOverride> shapeOverride(const std::string& emitterId, uint64_t moduleId) const;
	void play();
	void pause();
	void resume();
	void stop(bool clear = false);
	void restart(uint64_t seed);
	void setParameter(const std::string& name, const std::vector<float>& value);
	void setRuntimeParameter(const std::string& name, const std::vector<float>& value);
	void setEventSpawnsEnabled(bool enabled);
	bool isComplete() const {
		return !mRuntime || mRuntime->isComplete();
	}
	bool isAlive() const {
		return mRuntime && mRuntime->isAlive();
	}
	const auto* runtime() const {
		return mRuntime.get();
	}
	const auto& asset() const {
		return mAsset;
	}

private:
	friend class ParticleSimulationSystem;

	Descriptor mDescriptor;
	double mTimelineSeconds = -1.0;
	std::shared_ptr<RESOURCES::ParticleAsset> mSourceAsset;
	std::shared_ptr<RESOURCES::ParticleAsset> mAsset;
	std::unique_ptr<PARTICLES::Runtime<D>> mRuntime;
};
using ParticleSystem2DComponent = ParticleSystemComponent<2>;
using ParticleSystem3DComponent = ParticleSystemComponent<3>;
template <> inline std::string GetType<ParticleSystem2DComponent>() {
	return "class IKIGAI::ECS::ParticleSystem2DComponent";
}
template <> inline std::string GetType<ParticleSystem3DComponent>() {
	return "class IKIGAI::ECS::ParticleSystem3DComponent";
}
template <> inline std::string GetComponentName<ParticleSystem2DComponent>() {
	return "ParticleSystem2DComponent";
}
template <> inline std::string GetComponentName<ParticleSystem3DComponent>() {
	return "ParticleSystem3DComponent";
}
extern template class ParticleSystemComponent<2>;
extern template class ParticleSystemComponent<3>;
}
