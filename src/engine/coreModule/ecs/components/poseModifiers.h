#pragma once
#include "skeletalModule/poseIK.h"
#include <memory>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serde.hpp>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::SKELETON {
class StateGraphRuntime;
struct StateGraphIR;
}
namespace IKIGAI::ECS {
class VariableContextComponent;
enum class PoseModifierMode { TwoBone, FABRIK, LookAt, FootPlacement, StrideWarp, OrientationWarp, FullBody };

struct PoseModifierDescriptor {
	PoseModifierMode Mode = PoseModifierMode::TwoBone;
	std::string Start {};
	std::string Tip {};
	std::string Target {};
	std::string Pole {};
	std::string Lock {};
	std::string StrideScale {};
	std::string YawParameter {};
	std::string WeightParameter {};
	std::string WeightCurve {};
	float Weight = 1.f;
	float MaxAngle = 180.f;
	MATH::Vector3f Forward { 0, 0, 1 };
	bool PreserveTipRotation = false;
	uint32_t Iterations = 16;
	float ProbeDistance = .35f;
	float SoleOffset = .08f;
	std::string Pelvis {};
	float MaxRootShift = .18f;
	float MaxPelvisDrop = .2f;
	template <class C> static auto serde(C& context, PoseModifierDescriptor& value) {
		using Self = PoseModifierDescriptor;
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&Self::Mode, "Mode")
			.field(&Self::Start, "Start", default_ { std::string {} })
			.field(&Self::Tip, "Tip")
			.field(&Self::Target, "Target", default_ { std::string {} })
			.field(&Self::Pole, "Pole", default_ { std::string {} })
			.field(&Self::Lock, "Lock", default_ { std::string {} })
			.field(&Self::StrideScale, "StrideScale", default_ { std::string {} })
			.field(&Self::YawParameter, "YawParameter", default_ { std::string {} })
			.field(&Self::WeightParameter, "WeightParameter", default_ { std::string {} })
			.field(&Self::WeightCurve, "WeightCurve", default_ { std::string {} })
			.field(&Self::Weight, "Weight", default_ { 1.f })
			.field(&Self::MaxAngle, "MaxAngle", default_ { 180.f })
			.field(&Self::Forward, "Forward", default_ { MATH::Vector3f { 0, 0, 1 } })
			.field(&Self::PreserveTipRotation, "PreserveTipRotation", default_ { false })
			.field(&Self::Iterations, "Iterations", default_ { 16u })
			.field(&Self::ProbeDistance, "ProbeDistance", default_ { .35f })
			.field(&Self::SoleOffset, "SoleOffset", default_ { .08f })
			.field(&Self::Pelvis, "Pelvis", default_ { std::string {} })
			.field(&Self::MaxRootShift, "MaxRootShift", default_ { .18f })
			.field(&Self::MaxPelvisDrop, "MaxPelvisDrop", default_ { .2f });
	}
};

class PoseModifiers {
public:
	PoseModifiers() = default;
	PoseModifiers(const std::vector<PoseModifierDescriptor>& descriptors, const VariableContextComponent& context,
		std::shared_ptr<SKELETON::Skeleton> skeleton, const SKELETON::StateGraphIR& graph);
	void apply(SCENE_SYSTEM::Scene& scene, const VariableContextComponent& context, const SKELETON::StateGraphRuntime& runtime,
		const MATH::Matrix4f& model, SKELETON::Pose& pose);
	bool empty() const {
		return mEntries.empty();
	}

private:
	struct Entry {
		std::vector<int> chain {};
		SKELETON::IK::Goal goal {};
		std::optional<size_t> target {};
		std::optional<size_t> pole {};
		std::optional<size_t> lock {};
		std::optional<size_t> strideScale {};
		std::optional<size_t> yawParameter {};
		std::optional<size_t> weightParameter {};
		std::optional<size_t> weightCurve {};
		std::optional<MATH::Vector3f> anchor {};
		float weight = 1.f;
		float probeDistance = 0.f;
		float soleOffset = 0.f;
		std::vector<int> body {};
		float maxRootShift = 0;
		float maxPelvisDrop = 0.f;
	};
	std::vector<Entry> mEntries {};
	std::shared_ptr<SKELETON::Skeleton> mSkeleton {};
	int mPelvis = -1;
};
}
