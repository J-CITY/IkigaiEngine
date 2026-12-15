#include "coreModule/ecs/components/capsuleShadowComponent.h"
#include "coreModule/ecs/components/reflectionProbeComponent.h"
#include "coreModule/ecs/components/skeletalAnimationComponent.h"
#include "coreModule/ecs/components/skeletalComponent.h"
#include "gameRenderer.h"
#include "render.h"
#include "sceneModule/scene.h"
#include "skeletalModule/iAnimationPlayable.h"
#include <algorithm>
#include <cmath>
#include <vector>
namespace IKIGAI::RENDER {
namespace {
	using MATH::Vector3f;
	using MATH::Vector4f;
	struct LocalLightingData {
		Vector4f Counts {};
		std::array<Vector4f, 4> Centers {};
		std::array<Vector4f, 4> Bounds {};
		std::array<Vector4f, 4> Parameters {};
		std::array<Vector4f, 16> Starts {};
		std::array<Vector4f, 16> Ends {};
	};
	static_assert(sizeof(LocalLightingData) == 45 * 16);

	struct Candidate {
		const ECS::ReflectionProbeComponent* Probe = nullptr;
		Vector3f Position {};
		float Distance = 0.f;
	};

	void gatherCapsules(SCENE_SYSTEM::Scene& scene, LocalLightingData& data, const Vector3f& eye) {
		struct Pair {
			Vector4f Start {};
			Vector4f End {};
			float Distance = 0.f;
		};
		std::vector<Pair> pairs;
		for (auto& actor : scene.getWorld().getComponentManager()->getComponentsArray<ECS::CapsuleShadowComponent>()) {
			auto& object = actor.obj.get();
			if (!object.getIsActive() || !object.getIsVisible() || !scene.getObjectIndex(object) || !object.tryGetTransform()) {
				continue;
			}
			const auto& capsules = actor.getDescriptor().Capsules;
			const auto& world = object.tryGetTransform()->getWorldMatrix();
			const SKELETON::PoseTransforms* pose = nullptr;
			size_t joints = 0;
			if (std::ranges::any_of(capsules, [](const auto& c) { return c.Joint >= 0; })) {
				auto skeleton = object.getComponent<ECS::SkeletalComponent>();
				auto animation = object.getComponent<ECS::SkeletalAnimationComponent>();
				if (skeleton && skeleton->getSkeleton() && skeleton->mAnimGlobalTransform && skeleton->mAnimLocalTransform) {
					auto* playable = skeleton->finalPlayable(animation ? animation->getPlayable() : nullptr);
					joints = skeleton->getSkeleton()->getNumJolts();
					if (playable && joints <= 128) {
						if (auto* current = playable->getPose()) {
							pose = skeleton->mAnimGlobalTransform->generateTransforms(skeleton->mAnimLocalTransform->generateTransforms(current));
						}
					}
				}
			}
			for (const auto& capsule : capsules) {
				if (capsule.Joint >= 0 && (!pose || static_cast<size_t>(capsule.Joint) >= joints)) {
					continue;
				}
				auto matrix = capsule.Joint < 0 ? world : world * pose->transforms[capsule.Joint];
				auto a = matrix * Vector4f { capsule.Start.x, capsule.Start.y, capsule.Start.z, 1 };
				auto b = matrix * Vector4f { capsule.End.x, capsule.End.y, capsule.End.z, 1 };
				auto axisLength = [&](int column) { return std::hypot(matrix(0, column), matrix(1, column), matrix(2, column)); };
				a.w = capsule.Radius * std::max({ axisLength(0), axisLength(1), axisLength(2) });
				b.w = capsule.Strength;
				if (a.w > 0 && b.w > 0) {
					pairs.push_back({ a, b, Vector3f::Distance(eye, { a.x, a.y, a.z }) });
				}
			}
		}
		const auto count = std::min(pairs.size(), data.Starts.size());
		std::partial_sort(pairs.begin(), pairs.begin() + count, pairs.end(), [](const auto& a, const auto& b) { return a.Distance < b.Distance; });
		for (size_t i = 0; i < count; i++) {
			data.Starts[i] = pairs[i].Start;
			data.Ends[i] = pairs[i].End;
		}
		data.Counts.y = static_cast<float>(count);
	}
}
void GameRenderer::updateLocalLighting(SCENE_SYSTEM::Scene& scene) {
	if (!std::ranges::any_of(mRenderPipeline->mStages, [](const auto& stage) { return stage->mResolved.LocalLightingBinding.has_value(); })) {
		mReflectionAtlases.fill(nullptr);
		return;
	}
	LocalLightingData data {};
	mReflectionAtlases.fill(mEmptyTexture);
	std::vector<Candidate> candidates;
	for (auto& probe : scene.getWorld().getComponentManager()->getComponentsArray<ECS::ReflectionProbeComponent>()) {
		const auto& object = probe.obj.get();
		if (!probe.atlas() || !object.getIsActive() || !object.getIsVisible() || !scene.getObjectIndex(object) || !object.tryGetTransform()) {
			continue;
		}
		auto center = object.tryGetTransform()->getWorldPosition();
		candidates.push_back({ &probe, center, Vector3f::Distance(center, uboData.ViewPos) });
	}
	const auto count = std::min(candidates.size(), mReflectionAtlases.size());
	std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
		const auto pa = a.Probe->getDescriptor().Priority;
		const auto pb = b.Probe->getDescriptor().Priority;
		return pa != pb ? pa > pb : a.Distance < b.Distance;
	});
	data.Counts.x = static_cast<float>(count);
	for (size_t i = 0; i < count; i++) {
		const auto& p = candidates[i].Position;
		const auto& settings = candidates[i].Probe->getDescriptor();
		const auto& size = settings.HalfExtent;
		data.Centers[i] = { p.x, p.y, p.z, settings.Intensity };
		data.Bounds[i] = { size.x, size.y, size.z, settings.BlendDistance };
		data.Parameters[i] = { settings.Sphere ? 1.f : 0.f, static_cast<float>(settings.Priority), 0, 0 };
		mReflectionAtlases[i] = candidates[i].Probe->atlas();
	}
	gatherCapsules(scene, data, uboData.ViewPos);
	if (!mLocalLightingUbo) {
		mLocalLightingUbo = mContext.render->createUniformBuffer<LocalLightingData>(data);
	}
	else {
		mContext.render->updateUniformBuffer(mLocalLightingUbo, data);
	}
}
void GameRenderer::bindLocalLighting(Renderer& renderer, const PipelineStage::ResolvedBindings& bindings) {
	if (!bindings.LocalLightingBinding) {
		return;
	}
	renderer.setUniformBuffer(*bindings.LocalLightingBinding, mLocalLightingUbo);
	for (size_t i = 0; i < mReflectionAtlases.size(); ++i) {
		renderer.setTexture(bindings.ReflectionBindings[i], mReflectionAtlases[i]);
	}
}
}
