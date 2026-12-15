#include "poseModifiers.h"
#include "skeletalModule/animationTransform.h"
#include "skeletalModule/stateGraphRuntime.h"
#include "variableContextComponent.h"
#if USE_PHYSICS_3D
#include "physicsModule/worldQueries.h"
#include "sceneModule/scene.h"
#endif
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	using Vec = MATH::Vector3f;
	using Mat = MATH::Matrix4f;
	bool finitePoint(const Vec& value) {
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	}
}

PoseModifiers::PoseModifiers(const std::vector<PoseModifierDescriptor>& descriptors, const VariableContextComponent& context,
	std::shared_ptr<SKELETON::Skeleton> skeleton, const SKELETON::StateGraphIR& graph)
	: mSkeleton(std::move(skeleton)) {
	if (descriptors.empty()) {
		return;
	}
	if (!mSkeleton || mSkeleton->joints().size() > MAXBONES || mSkeleton->joints().size() != mSkeleton->getNumJolts()) {
		throw std::runtime_error("Invalid pose modifier skeleton");
	}
	for (int i = 0; i < mSkeleton->getNumJolts(); ++i) {
		const int parent = mSkeleton->joints()[i].parentIndex;
		if (parent < -1 || parent >= i) {
			throw std::runtime_error("Pose modifiers require parent-first joint order");
		}
	}
	const auto slot = [&](const std::string& name, DATA::ValueType expected) -> std::optional<size_t> {
		if (name.empty()) {
			return {};
		}
		const size_t index = context.slot(name);
		if (context.type(index) != expected) {
			throw std::runtime_error("Pose modifier parameter type mismatch: " + name);
		}
		return index;
	};
	bool hasOrientation = false;
	for (const auto& descriptor : descriptors) {
		auto& entry = mEntries.emplace_back();
		auto& goal = entry.goal;
		const bool foot = descriptor.Mode == PoseModifierMode::FootPlacement;
		const bool aim = descriptor.Mode == PoseModifierMode::LookAt;
		const bool stride = descriptor.Mode == PoseModifierMode::StrideWarp;
		const bool orientation = descriptor.Mode == PoseModifierMode::OrientationWarp;
		const int tip = mSkeleton->findJointIndex(descriptor.Tip);
		const int start = aim ? tip : mSkeleton->findJointIndex(descriptor.Start);
		entry.chain = SKELETON::IK::resolveChain(*mSkeleton, start, tip);
		goal.solver = aim								  ? SKELETON::IK::Solver::LookAt
			: descriptor.Mode == PoseModifierMode::FABRIK ? SKELETON::IK::Solver::Fabrik
														  : SKELETON::IK::Solver::TwoBone;
		if (entry.chain.empty() || (!aim && entry.chain.size() < 2)
			|| (!orientation && goal.solver == SKELETON::IK::Solver::TwoBone && entry.chain.size() != 3)) {
			throw std::runtime_error("Invalid pose modifier chain: " + descriptor.Start + " -> " + descriptor.Tip);
		}
		if (!(descriptor.Weight >= 0 && descriptor.Weight <= 1) || !(descriptor.MaxAngle >= 0 && descriptor.MaxAngle <= 180)
			|| !finitePoint(descriptor.Forward) || Vec::Length(descriptor.Forward) < .0001f || descriptor.Iterations == 0
			|| descriptor.Iterations > 64 || !std::isfinite(descriptor.ProbeDistance) || descriptor.ProbeDistance <= 0
			|| !std::isfinite(descriptor.SoleOffset) || !std::isfinite(descriptor.MaxPelvisDrop) || descriptor.MaxPelvisDrop < 0) {
			throw std::runtime_error("Invalid pose modifier settings: " + descriptor.Tip);
		}
		goal.maxAngle = descriptor.MaxAngle;
		goal.axis = descriptor.Forward;
		goal.iterations = descriptor.Iterations;
		goal.preserveTipRotation = foot || stride || descriptor.PreserveTipRotation;
		entry.weight = descriptor.Weight;
		entry.target = slot(descriptor.Target, DATA::ValueType::Vector3);
		entry.pole = slot(descriptor.Pole, DATA::ValueType::Vector3);
		entry.lock = slot(descriptor.Lock, DATA::ValueType::Bool);
		entry.strideScale = slot(descriptor.StrideScale, DATA::ValueType::Float);
		entry.yawParameter = slot(descriptor.YawParameter, DATA::ValueType::Float);
		if (orientation != entry.yawParameter.has_value() || (orientation && (hasOrientation || entry.target || entry.pole || entry.lock))
			|| (stride && !entry.strideScale)
			|| (entry.strideScale && ((!stride && !foot) || entry.target || std::hypot(goal.axis.x, goal.axis.z) < .0001f))) {
			throw std::runtime_error("Invalid orientation or stride warp bindings: " + descriptor.Tip);
		}
		hasOrientation |= orientation;
		entry.weightParameter = slot(descriptor.WeightParameter, DATA::ValueType::Float);
		if (!descriptor.WeightCurve.empty()) {
			const auto curve = graph.curveSlots.find(descriptor.WeightCurve);
			if (curve == graph.curveSlots.end()) {
				throw std::runtime_error("Unknown pose modifier weight curve: " + descriptor.WeightCurve);
			}
			entry.weightCurve = curve->second;
		}
		if (!entry.target && !stride && !orientation) {
			if (!foot) {
				throw std::runtime_error("Pose modifier requires a world-space Target: " + descriptor.Tip);
			}
#if USE_PHYSICS_3D
			entry.probeDistance = descriptor.ProbeDistance;
			entry.soleOffset = descriptor.SoleOffset;
#else
			throw std::runtime_error("FootPlacement requires an explicit Target when 3D physics is disabled");
#endif
		}
		if (!descriptor.Pelvis.empty()) {
			const int pelvis = mSkeleton->findJointIndex(descriptor.Pelvis);
			if (!foot || (mPelvis >= 0 && mPelvis != pelvis) || SKELETON::IK::resolveChain(*mSkeleton, pelvis, start).size() < 2) {
				throw std::runtime_error("Foot placement requires a shared pelvis above the leg: " + descriptor.Pelvis);
			}
			mPelvis = pelvis;
			entry.maxPelvisDrop = descriptor.MaxPelvisDrop;
		}
	}
}

void PoseModifiers::apply(SCENE_SYSTEM::Scene& scene, const VariableContextComponent& context, const SKELETON::StateGraphRuntime& runtime,
	const Mat& model, SKELETON::Pose& pose) {
	if (empty() || pose.numKeyframes != mSkeleton->joints().size() || Mat::Determinant(model) == 0.f) {
		return;
	}
	const auto inverseModel = Mat::Inverse(model);
	const auto weightOf = [&](const Entry& entry) {
		float weight = entry.weight;
		if (entry.weightParameter) {
			weight *= std::get<float>(context.read(*entry.weightParameter));
		}
		if (entry.weightCurve) {
			weight *= runtime.curve(*entry.weightCurve);
		}
		return std::isfinite(weight) ? std::clamp(weight, 0.f, 1.f) : 0.f;
	};
	auto heading = MATH::QuaternionF::Identity;
	for (const auto& entry : mEntries) {
		if (entry.yawParameter) {
			const float yaw = std::get<float>(context.read(*entry.yawParameter));
			if (std::isfinite(yaw)) {
				const float angle = std::clamp(std::remainder(yaw, 360.f), -entry.goal.maxAngle, entry.goal.maxAngle) * weightOf(entry);
				SKELETON::IK::warpOrientation(*mSkeleton, pose, entry.chain, angle);
				heading = MATH::QuaternionF(Vec { 0, angle, 0 });
			}
			break;
		}
	}
	SKELETON::AnimLocalTransform locals(mSkeleton.get());
	SKELETON::AnimGlobalTransform globals(mSkeleton.get());
	auto* local = locals.generateTransforms(&pose);
	auto* global = globals.generateTransforms(local);
	float pelvisDrop = 0.f;
	// Gather contacts against the same unmodified pose before moving the shared pelvis.
	for (auto& entry : mEntries) {
		auto& goal = entry.goal;
		goal.weight = 0;
		if (entry.yawParameter) {
			continue;
		}
		const float weight = weightOf(entry);
		if (weight <= 0) {
			entry.anchor.reset();
			continue;
		}
		const bool locked = entry.lock && std::get<bool>(context.read(*entry.lock));
		if (!locked) {
			entry.anchor.reset();
		}
		Vec sample = global->transforms[entry.chain.back()] * Vec {};
		if (entry.strideScale && !entry.anchor) {
			const float scale = std::get<float>(context.read(*entry.strideScale));
			if (!std::isfinite(scale)) {
				continue;
			}
			const Vec hip = global->transforms[entry.chain.front()] * Vec {};
			sample = SKELETON::IK::warpStride(hip, sample, heading * goal.axis, scale);
		}
		const Vec tip = model * sample;
		Vec target {};
		if (entry.anchor) {
			target = *entry.anchor;
		}
		else if (entry.target) {
			target = std::get<Vec>(context.read(*entry.target));
		}
		else if (entry.probeDistance == 0.f) {
			target = tip;
		}
#if USE_PHYSICS_3D
		else {
			const Vec up { 0, entry.probeDistance, 0 };
			const auto hit = PHYSICS::QUERY::raycast(scene.physics3d(), tip + up, up * -2.f);
			if (!hit || hit.normal.y < .7f) {
				continue;
			}
			target = hit.point + Vec { 0, entry.soleOffset, 0 };
		}
#endif
		goal.target = inverseModel * target;
		if (entry.pole) {
			goal.pole = inverseModel * std::get<Vec>(context.read(*entry.pole));
		}
		if (!finitePoint(goal.target) || (goal.pole && !finitePoint(*goal.pole))) {
			continue;
		}
		if (locked) {
			entry.anchor = target;
		}
		goal.weight = weight;
		pelvisDrop = std::max(pelvisDrop, std::min(entry.maxPelvisDrop, tip.y - target.y) * goal.weight);
	}
	if (pelvisDrop > 0 && mPelvis >= 0) {
		const int parent = mSkeleton->joints()[mPelvis].parentIndex;
		const Mat frame = parent < 0 ? model : model * global->transforms[parent];
		if (Mat::Determinant(frame) != 0.f) {
			const auto offset = Mat::Inverse(frame) * MATH::Vector4f(0, -pelvisDrop, 0, 0);
			pose.keyframes[mPelvis].translation += Vec { offset.x, offset.y, offset.z };
			local = locals.generateTransforms(&pose);
			global = globals.generateTransforms(local);
		}
	}
	for (const auto& entry : mEntries) {
		SKELETON::IK::solve(*mSkeleton, entry.chain, entry.goal, *local, *global, &pose);
	}
}
}
