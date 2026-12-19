#pragma once
#if USE_PHYSICS_3D
#include "component.h"
#include "physicsModule/worldQueries.h"
#include <array>
#include <vector>

namespace IKIGAI::ECS {
class ClimbingComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "ClimbingComponent";
		std::vector<MATH::Vector3f> Holds {};
		float ShoulderHeight = 1.4f;
		float ShoulderOffset = .18f;
		float ArmReach = .72f;
		float PalmOffset = .04f;
		float ReachSeconds = .12f;
		float Speed = 1.f;
		template <class C> static auto serde(C& context, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(context, v)
				.field(&Descriptor::Type, "ClimbingComponentType")
				.field(&Descriptor::Holds, "Holds")
				.field(&Descriptor::ShoulderHeight, "ShoulderHeight", default_ { 1.4f })
				.field(&Descriptor::ShoulderOffset, "ShoulderOffset", default_ { .18f })
				.field(&Descriptor::ArmReach, "ArmReach", default_ { .72f })
				.field(&Descriptor::PalmOffset, "PalmOffset", default_ { .04f })
				.field(&Descriptor::ReachSeconds, "ReachSeconds", default_ { .12f })
				.field(&Descriptor::Speed, "Speed", default_ { 1.f });
		}
	};
	enum class Phase { Free, Reaching, Planted, Releasing };
	struct Hand {
		Phase phase = Phase::Free;
		PHYSICS::Id body = 0;
		size_t hold = 0;
		MATH::Vector3f target {};
		MATH::Vector3f normal {};
		MATH::Vector3f pole {};
		float weight = 0.f;
		float reachRemaining = 0.f;
	};
	explicit ClimbingComponent(UTILS::Ref<Object> owner);
	ClimbingComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	void onDisable() override;
	bool supported() const;
	Descriptor getDescriptor() const {
		return settings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}
	Descriptor settings {};
	std::array<Hand, 2> hands {};
	bool leftRequested = false;
	bool rightRequested = false;
};
template <> inline std::string GetType<ClimbingComponent>() {
	return "class IKIGAI::ECS::ClimbingComponent";
}
template <> inline std::string GetComponentName<ClimbingComponent>() {
	return "ClimbingComponent";
}
}
#endif
