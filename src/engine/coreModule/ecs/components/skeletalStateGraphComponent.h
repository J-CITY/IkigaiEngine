#pragma once
#include "component.h"
#include "coreModule/ecs/componentReference.h"
#include "poseModifiers.h"
#include "skeletalModule/motionMatching.h"
#include "skeletalModule/motionWarping.h"
#include "skeletalModule/skeletalStateGraph.h"

namespace IKIGAI::SKELETON::MOTION {
class Player;
}
namespace IKIGAI::ECS {
struct MotionClipDescriptor {
	std::string File {};
	SKELETON::MOTION::Role Role = SKELETON::MOTION::Role::Idle;
	float Speed = 0.f;
	template <class C> static auto serde(C& c, MotionClipDescriptor& v) {
		serde::serde_struct(c, v)
			.field(&MotionClipDescriptor::File, "File")
			.field(&MotionClipDescriptor::Role, "Role")
			.field(&MotionClipDescriptor::Speed, "Speed");
	}
};
struct MotionMatchingDescriptor {
	ComponentReference Motor {};
	std::string Database {};
	std::string LeftFoot {};
	std::string RightFoot {};
	std::string Pelvis {};
	std::vector<MotionClipDescriptor> Clips {};
	template <class C> static auto serde(C& c, MotionMatchingDescriptor& v) {
		using Self = MotionMatchingDescriptor;
		serde::serde_struct(c, v)
			.field(&Self::Motor, "Motor")
			.field(&Self::Database, "Database")
			.field(&Self::LeftFoot, "LeftFoot", serde::attribute::default_ { std::string {} })
			.field(&Self::RightFoot, "RightFoot", serde::attribute::default_ { std::string {} })
			.field(&Self::Pelvis, "Pelvis", serde::attribute::default_ { std::string {} })
			.field(&Self::Clips, "Clips", serde::attribute::default_ { std::vector<MotionClipDescriptor> {} });
	}
};
class VariableContextComponent;
class SkeletalStateGraphComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type;
		std::string Graph;
		ComponentReference Context;
		ComponentReference Animator;
		std::map<std::string, std::string> Bindings;
		std::string PoseOffset;
		std::vector<PoseModifierDescriptor> PoseModifiers {};
		ComponentReference RootMotionMotor;
		MotionMatchingDescriptor MotionMatching {};
		bool ApplyRootMotion = false;
		template <class C> static auto serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "SkeletalStateGraphComponentType")
				.field(&Descriptor::Graph, "Graph")
				.field(&Descriptor::Context, "Context")
				.field(&Descriptor::Animator, "Animator")
				.field(&Descriptor::Bindings, "Bindings")
				.field(&Descriptor::PoseOffset, "PoseOffset", serde::attribute::default_ { std::string {} })
				.field(&Descriptor::PoseModifiers, "PoseModifiers", serde::attribute::default_ { std::vector<PoseModifierDescriptor> {} })
				.field(&Descriptor::RootMotionMotor, "RootMotionMotor", serde::attribute::default_ { ComponentReference {} })
				.field(&Descriptor::MotionMatching, "MotionMatching", serde::attribute::default_ { MotionMatchingDescriptor {} })
				.field(&Descriptor::ApplyRootMotion, "ApplyRootMotion", serde::attribute::default_ { false });
		}
	};
	explicit SkeletalStateGraphComponent(UTILS::Ref<Object>);
	SkeletalStateGraphComponent(UTILS::Ref<Object>, const ComponentBase::Descriptor&);
	void onDisable() override;
	void onDestroy() override;
	Descriptor getDescriptor() const {
		return settings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}
	void update(SCENE_SYSTEM::Scene&, float, bool updatePose = true);
	std::shared_ptr<SKELETON::SkeletalStateGraphInstance> instance;
	Descriptor settings;
	bool paused = false;
	SKELETON::MotionWarping motionWarp {};
	const SKELETON::MOTION::Player* motionPlayer() const {
		return matching.get();
	}

private:
	friend class SkeletalStateGraphSystem;
	std::shared_ptr<SKELETON::MOTION::Player> matching {};
	float matchingElapsed = 0.f;
	float poseElapsed = 0.f;
	float poseInterval = 0.f;
	struct Binding {
		size_t context = 0;
		size_t parameter = 0;
		DATA::ValueType type;
	};
	std::vector<Binding> bindings;
	PoseModifiers modifiers {};
	std::shared_ptr<UTILS::Environment> environment;
	unsigned revision = 0;
	uint64_t lastTick = 0;
	UTILS::WeakPtr<ComponentBase> boundContext;
	UTILS::WeakPtr<ComponentBase> playbackTarget;
};
template <> inline std::string GetType<SkeletalStateGraphComponent>() {
	return "class IKIGAI::ECS::SkeletalStateGraphComponent";
}
template <> inline std::string GetComponentName<SkeletalStateGraphComponent>() {
	return "SkeletalStateGraphComponent";
}

}
