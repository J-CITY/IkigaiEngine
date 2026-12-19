#pragma once
#include "component.h"
#include "coreModule/ecs/componentReference.h"
#include "skeletalModule/bodyDynamics.h"
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class SkeletalDynamicsComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		ComponentReference Motor {};
		SKELETON::IK::BodySettings Body {};
		template <class C> static auto serde(C& context, Descriptor& v) {
			serde::serde_struct(context, v)
				.field(&Descriptor::Type, "SkeletalDynamicsComponentType")
				.field(&Descriptor::Motor, "Motor", serde::attribute::default_ { ComponentReference {} })
				.field(&Descriptor::Body, "Body");
		}
	};
	explicit SkeletalDynamicsComponent(UTILS::Ref<Object>);
	SkeletalDynamicsComponent(UTILS::Ref<Object>, const ComponentBase::Descriptor&);
	Descriptor getDescriptor() const {
		return mSettings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}
	void onDisable() override;
	void update(SCENE_SYSTEM::Scene&, SKELETON::Pose&, float units, float dt, std::optional<uint8_t> contacts, bool reset);
	SKELETON::IK::BodyDynamics* solver() const {
		return mSolver.get();
	}

private:
	Descriptor mSettings {};
	std::shared_ptr<SKELETON::Skeleton> mSkeleton {};
	std::unique_ptr<SKELETON::IK::BodyDynamics> mSolver {};
	float mUnits = 0;
	MATH::Vector3f mLastPosition {};
	float mHeading = 0;
	bool mHistory = false;
};
template <> inline std::string GetType<SkeletalDynamicsComponent>() {
	return "class IKIGAI::ECS::SkeletalDynamicsComponent";
}
template <> inline std::string GetComponentName<SkeletalDynamicsComponent>() {
	return "SkeletalDynamicsComponent";
}
}
