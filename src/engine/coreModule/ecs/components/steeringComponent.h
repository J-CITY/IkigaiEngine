#pragma once
#if USE_AI
#include "aiModule/steering.h"
#include "component.h"
namespace IKIGAI::ECS {
enum class SteeringDrive { Transform, Motor, Manual };
class SteeringComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "SteeringComponent";
		AI::SteeringMode Mode = AI::SteeringMode::Arrive;
		SteeringDrive Drive = SteeringDrive::Transform;
		MATH::Vector3f Target = MATH::Vector3f {};
		int TargetId = 0;
		bool UsePerception = false;
		float Speed = 3.f;
		float Acceleration = 12.f;
		float SlowRadius = 2.f;
		float Separation = 0.f;
		float Tolerance = .1f;
		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "SteeringComponentType")
				.field(&Descriptor::Mode, "Mode", default_ { AI::SteeringMode::Arrive })
				.field(&Descriptor::Drive, "Drive", default_ { SteeringDrive::Transform })
				.field(&Descriptor::Target, "Target", default_ { MATH::Vector3f {} })
				.field(&Descriptor::TargetId, "TargetId", default_ { 0 })
				.field(&Descriptor::UsePerception, "UsePerception", default_ { false })
				.field(&Descriptor::Speed, "Speed", default_ { 3.f })
				.field(&Descriptor::Acceleration, "Acceleration", default_ { 12.f })
				.field(&Descriptor::SlowRadius, "SlowRadius", default_ { 2.f })
				.field(&Descriptor::Separation, "Separation", default_ { 0.f })
				.field(&Descriptor::Tolerance, "Tolerance", default_ { .1f });
		}
	};
	explicit SteeringComponent(UTILS::Ref<Object> owner);
	SteeringComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	Descriptor getDescriptor() const {
		return mSettings;
	}
	const Descriptor& settings() const {
		return mSettings;
	}

	void setGoal(AI::Point point);
	void stop();
	void onDisable() override;
	bool active = true;
	bool reached = false;
	AI::Point goal {};
	AI::Point velocity {};
	AI::Point previousTarget {};
	int tracked = 0;
	bool overrideTarget = false;
	AI::PathFollower follower {};
	std::weak_ptr<const AI::PathQuery> navigation {};

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<SteeringComponent>() {
	return "class IKIGAI::ECS::SteeringComponent";
}
template <> inline std::string GetComponentName<SteeringComponent>() {
	return "SteeringComponent";
}
}
#endif
