#include "hairSystem.h"
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/hairComponent.h"
#include "coreModule/ecs/components/skeletalAnimationComponent.h"
#include "coreModule/ecs/components/skeletalComponent.h"
#include "environmentSystem.h"
#include "sceneModule/scene.h"
#include "skeletalModule/poseIK.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	using Vec = MATH::Vector3f;
	using Mat = MATH::Matrix4f;
	// Keep the source animation pristine even when pose LOD reuses a frame.
	class SpringPose final : public SKELETON::IAnimationPlayable {
	public:
		void update(float) override { }
		SKELETON::Pose* getPose() override {
			return &pose;
		}
		std::unique_ptr<SKELETON::IAnimationPlayable> clone() const override {
			return std::make_unique<SpringPose>(*this);
		}

	private:
		SKELETON::Pose pose = {};
	};
	float scaleOf(const Mat& frame) {
		return std::max({ frame.getAxisVector(0).magnitude(), frame.getAxisVector(1).magnitude(), frame.getAxisVector(2).magnitude() });
	}
}

void HairSystem::bind(HairComponent& hair) {
	const auto component = hair.obj->getComponent<SkeletalComponent>();
	auto skeleton = component ? component->getSkeleton() : nullptr;
	const auto& d = hair.mDescriptor;
	if (hair.mSkeleton == skeleton && hair.mBindings.size() == d.Guides.size() && hair.mColliderBones.size() == d.Colliders.size()) {
		return;
	}
	if (skeleton && (skeleton->joints().size() > MAXBONES || skeleton->getNumJolts() != skeleton->joints().size())) {
		throw std::invalid_argument("HairComponent: invalid skeleton size");
	}
	const auto resolve = [&](const std::string& name) {
		if (name.empty()) {
			return -1;
		}
		const int index = skeleton ? skeleton->findJointIndex(name) : -1;
		if (index < 0) {
			throw std::invalid_argument("HairComponent: missing bone " + name);
		}
		return index;
	};
	std::vector<HairComponent::Binding> bindings;
	std::vector<int> bones;
	std::array<bool, MAXBONES> used = {};
	for (const auto& g : d.Guides) {
		auto& binding = bindings.emplace_back();
		binding.root = resolve(g.Root);
		if (!g.Tip.empty()) {
			binding.chain = SKELETON::IK::resolveChain(*skeleton, binding.root, resolve(g.Tip));
			if (binding.chain.size() < 2) {
				throw std::invalid_argument("HairComponent: Tip must descend from Root");
			}
			for (int index : binding.chain) {
				if (used[index]) {
					throw std::invalid_argument("HairComponent: spring chains overlap");
				}
				used[index] = true;
			}
		}
	}
	for (const auto& collider : d.Colliders) {
		bones.push_back(resolve(collider.Bone));
	}
	hair.onDisable();
	hair.mSkeleton = std::move(skeleton);
	hair.mBindings = std::move(bindings);
	hair.mColliderBones = std::move(bones);
	hair.mGuides.resize(d.Guides.size());
	hair.mColliders.resize(d.Colliders.size());
	hair.mRenderData.reset();
}

void HairSystem::update(SCENE_SYSTEM::Scene& scene, float dt) {
	Vec wind = {};
	float gustStrength = 0.f;
	float windTime = 0.f;
	std::optional<Vec> eye;
	bool sampled = false;
	scene.getWorld().getComponentManager()->forEach<HairComponent>([&](Entity, HairComponent& hair) {
		if (!scene.getObjectIndex(hair.obj.get())) {
			return;
		}
		const auto& d = hair.mDescriptor;
		if (!hair.obj->getIsActive() || d.Guides.empty()) {
			hair.onDisable();
			return;
		}
		bind(hair);
		if (!sampled) {
			if (auto* environment = EnvironmentSystem::active(scene)) {
				const auto& state = environment->runtime().gpu();
				const auto flow = state.Wind;
				wind = { flow.x, 0, flow.y };
				gustStrength = flow.z;
				windTime = state.Timing.x;
			}
			if (auto camera = scene.findMainCamera()) {
				eye = camera->obj->getTransform()->getWorldPosition();
			}
			sampled = true;
		}
		const Mat model = hair.obj->getTransform()->getRenderMatrix();
		const float determinant = Mat::Determinant(model);
		if (!std::isfinite(determinant) || determinant == 0.f) {
			hair.onDisable();
			return;
		}
		const Vec position = model * Vec {};
		const float distance = eye ? (*eye - position).magnitude() : 0.f;
		hair.mReduced = distance > d.LodDistance;
		const bool frozen = distance > d.FreezeDistance;
		// Match the spatial phase of vegetation gusts in deformation.glsl.
		const float gust = 1.f + gustStrength * std::sin(windTime * 1.7f + position.x * .13f + position.z * .17f);
		HAIR::Parameters parameters { d.Gravity, d.Wind + wind * (d.EnvironmentWind * gust), d.Drag, d.ShapeCompliance, d.BendCompliance, d.Radius,
			d.ResetDistance, hair.mReduced ? std::max(1u, d.Iterations / 2) : d.Iterations };
		SKELETON::PoseTransforms* local = nullptr;
		SKELETON::PoseTransforms* global = nullptr;
		SKELETON::Pose pose = {};
		bool overrideActive = false;
		if (hair.mSkeleton) {
			auto skeleton = hair.obj->getComponent<SkeletalComponent>();
			auto animator = hair.obj->getComponent<SkeletalAnimationComponent>();
			auto* source = skeleton->sourcePlayable(animator ? animator->getPlayable() : nullptr);
			overrideActive = skeleton->sourcePlayable(nullptr) != nullptr;
			auto* input = source ? source->getPose() : nullptr;
			const auto& joints = hair.mSkeleton->joints();
			if (input && input->numKeyframes == joints.size()) {
				pose = *input;
			}
			else {
				pose.numKeyframes = static_cast<uint32_t>(joints.size());
				for (size_t i = 0; i < joints.size(); ++i) {
					pose.keyframes[i] = joints[i].bindPose;
				}
			}
			local = skeleton->mAnimLocalTransform->generateTransforms(&pose);
			global = skeleton->mAnimGlobalTransform->generateTransforms(local);
		}
		const auto frame = [&](int index) { return index < 0 ? model : model * global->transforms[index]; };
		for (size_t i = 0; i < d.Colliders.size(); ++i) {
			const auto& collider = d.Colliders[i];
			const auto transform = frame(hair.mColliderBones[i]);
			hair.mColliders[i] = { transform * collider.Start, transform * collider.End, collider.Radius * scaleOf(transform) };
		}
		bool springs = false;
		for (size_t i = 0; i < d.Guides.size(); ++i) {
			const auto& g = d.Guides[i];
			const auto& binding = hair.mBindings[i];
			auto& guide = hair.mGuides[i];
			const Mat root = frame(binding.root);
			const auto axis = root * MATH::Vector4f(g.Across, 0.f);
			guide.widthAxis = Vec { axis.x, axis.y, axis.z } / g.Across.magnitude();
			guide.rest.clear();
			if (binding.chain.empty()) {
				for (const auto& p : g.Points) {
					guide.rest.push_back(root * p);
				}
			}
			else {
				springs = true;
				for (int joint : binding.chain) {
					guide.rest.push_back(frame(joint) * Vec {});
				}
			}
			HAIR::step(guide, parameters, hair.mColliders, frozen ? 0.f : dt);
		}
		if (springs && !overrideActive && !frozen) {
			const Mat inverse = Mat::Inverse(model);
			for (size_t i = 0; i < hair.mBindings.size(); ++i) {
				const auto& chain = hair.mBindings[i].chain;
				const auto& particles = hair.mGuides[i].particles;
				for (size_t j = 1; j < chain.size(); ++j) {
					SKELETON::IK::Goal goal;
					goal.solver = SKELETON::IK::Solver::LookAt;
					goal.axis = pose.keyframes[chain[j]].translation;
					goal.target = inverse * particles[j].position;
					SKELETON::IK::solve(*hair.mSkeleton, std::span(&chain[j - 1], 1), goal, *local, *global, &pose);
				}
			}
			if (!hair.mOutput) {
				hair.mOutput = std::make_unique<SpringPose>();
			}
			*hair.mOutput->getPose() = pose;
		}
		else {
			hair.mOutput.reset();
		}
		hair.mReady = true;
	});
}
}
