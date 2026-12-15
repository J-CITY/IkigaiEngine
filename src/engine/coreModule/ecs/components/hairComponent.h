#pragma once
#include "component.h"
#include "coreModule/ecs/systems/hairSolver.h"
#include "skeletalModule/iAnimationPlayable.h"

namespace IKIGAI::RENDER {
class HairRenderer;
struct HairRenderData;
}
namespace IKIGAI::ECS {
class HairComponent final : public ComponentBase {
public:
	struct Guide {
		std::string Root = {};
		std::string Tip = {};
		std::vector<HAIR::Vec> Points = {};
		HAIR::Vec Across = { 1, 0, 0 };
		float Width = .04f;
		float TipWidth = .15f;
		template <class C> static void serde(C& context, Guide& g) {
			using namespace serde::attribute;
			serde::serde_struct(context, g)
				.field(&Guide::Root, "Root", default_ { std::string {} })
				.field(&Guide::Tip, "Tip", default_ { std::string {} })
				.field(&Guide::Points, "Points", default_ { std::vector<HAIR::Vec> {} })
				.field(&Guide::Across, "Across", default_ { HAIR::Vec { 1, 0, 0 } })
				.field(&Guide::Width, "Width", default_ { .04f })
				.field(&Guide::TipWidth, "TipWidth", default_ { .15f });
		}
	};
	struct Collider {
		std::string Bone = {};
		HAIR::Vec Start = {};
		HAIR::Vec End = {};
		float Radius = .1f;
		template <class C> static void serde(C& context, Collider& c) {
			using namespace serde::attribute;
			serde::serde_struct(context, c)
				.field(&Collider::Bone, "Bone", default_ { std::string {} })
				.field(&Collider::Start, "Start")
				.field(&Collider::End, "End")
				.field(&Collider::Radius, "Radius");
		}
	};
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "HairComponent";
		std::vector<Guide> Guides = {};
		std::vector<Collider> Colliders = {};
		std::string Material = "/materials/hair/cards.mat";
		HAIR::Vec Gravity = { 0, -9.81f, 0 };
		HAIR::Vec Wind = {};
		float EnvironmentWind = 1.f;
		float Drag = 3.f;
		float ShapeCompliance = .008f;
		float BendCompliance = .001f;
		float Radius = .005f;
		float ResetDistance = 1.f;
		float LodDistance = 12.f;
		float FreezeDistance = 30.f;
		unsigned Iterations = 6;
		bool Debug = false;
		template <class C> static void serde(C& context, Descriptor& d) {
			using namespace serde::attribute;
			serde::serde_struct(context, d)
				.field(&Descriptor::Type, "HairComponentType")
				.field(&Descriptor::Guides, "Guides")
				.field(&Descriptor::Colliders, "Colliders", default_ { std::vector<Collider> {} })
				.field(&Descriptor::Material, "Material", default_ { std::string { "/materials/hair/cards.mat" } })
				.field(&Descriptor::Gravity, "Gravity", default_ { HAIR::Vec { 0, -9.81f, 0 } })
				.field(&Descriptor::Wind, "Wind", default_ { HAIR::Vec {} })
				.field(&Descriptor::EnvironmentWind, "EnvironmentWind", default_ { 1.f })
				.field(&Descriptor::Drag, "Drag", default_ { 3.f })
				.field(&Descriptor::ShapeCompliance, "ShapeCompliance", default_ { .008f })
				.field(&Descriptor::BendCompliance, "BendCompliance", default_ { .001f })
				.field(&Descriptor::Radius, "Radius", default_ { .005f })
				.field(&Descriptor::ResetDistance, "ResetDistance", default_ { 1.f })
				.field(&Descriptor::LodDistance, "LodDistance", default_ { 12.f })
				.field(&Descriptor::FreezeDistance, "FreezeDistance", default_ { 30.f })
				.field(&Descriptor::Iterations, "Iterations", default_ { 6u })
				.field(&Descriptor::Debug, "Debug", default_ { false });
		}
	};
	explicit HairComponent(UTILS::Ref<Object> object);
	HairComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	Descriptor getDescriptor() const;
	void onDisable() override;
	SKELETON::IAnimationPlayable* springPose() const;
	static auto GetMembers() {
		return std::tuple {};
	}

private:
	friend class HairSystem;
	friend class RENDER::HairRenderer;
	struct Binding {
		int root = -1;
		std::vector<int> chain = {};
	};
	Descriptor mDescriptor = {};
	std::vector<Binding> mBindings = {};
	std::vector<int> mColliderBones = {};
	std::shared_ptr<SKELETON::Skeleton> mSkeleton = {};
	std::vector<HAIR::Guide> mGuides = {};
	std::vector<HAIR::Capsule> mColliders = {};
	std::unique_ptr<SKELETON::IAnimationPlayable> mOutput = {};
	std::shared_ptr<RENDER::HairRenderData> mRenderData = {};
	bool mReady = false;
	bool mReduced = false;
};
template <> inline std::string GetType<HairComponent>() {
	return "class IKIGAI::ECS::HairComponent";
}
template <> inline std::string GetComponentName<HairComponent>() {
	return "HairComponent";
}
}
