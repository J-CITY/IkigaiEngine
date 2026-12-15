#pragma once
#include "component.h"
#include "environmentModule/vegetationInteractionTrail.h"

namespace IKIGAI::ECS {
// Explicit visual capsule proxy; attach it to a moving object or bone attachment.
class VegetationInteractorComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor, ENVIRONMENT::VegetationInteractionSettings {
		std::string Type = {};
		bool SurfaceTracks = false;
		bool ContinuousTrack = false;
		float TrackRadius = .06f;
		float FootLength = .16f;
		float TrackStrength = 1.f;
		template <class C> static void serde(C& context, Descriptor& value) {
			using namespace serde::attribute;
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "VegetationInteractorComponentType")
				.field(&Descriptor::Radius, "Radius", default_ { 0.5f })
				.field(&Descriptor::Height, "Height", default_ { 1.8f })
				.field(&Descriptor::Strength, "Strength", default_ { 1.0f })
				.field(&Descriptor::RecoverySeconds, "RecoverySeconds", default_ { 0.5f })
				.field(&Descriptor::SurfaceTracks, "SurfaceTracks", default_ { false })
				.field(&Descriptor::ContinuousTrack, "ContinuousTrack", default_ { false })
				.field(&Descriptor::TrackRadius, "TrackRadius", default_ { .06f })
				.field(&Descriptor::FootLength, "FootLength", default_ { .16f })
				.field(&Descriptor::TrackStrength, "TrackStrength", default_ { 1.f })
				.field(&Descriptor::Offset, "Offset", default_ { MATH::Vector3f {} });
		}
	};
	explicit VegetationInteractorComponent(UTILS::Ref<Object> object);
	VegetationInteractorComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void onUpdate(std::chrono::duration<double> dt) override;
	void onDisable() override;
	const ENVIRONMENT::VegetationInteractionTrail& trail() const;
	Descriptor settings = {};

private:
	ENVIRONMENT::VegetationInteractionTrail mTrail {};
};
template <> inline std::string GetType<VegetationInteractorComponent>() {
	return "class IKIGAI::ECS::VegetationInteractorComponent";
}
template <> inline std::string GetComponentName<VegetationInteractorComponent>() {
	return "VegetationInteractorComponent";
}
}
