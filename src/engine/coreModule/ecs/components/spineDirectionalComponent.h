#pragma once
#include "component.h"
#include "mathModule/math.h"
#include "reflectionModule/reflection_macros.h"
#include <memory>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace IKIGAI::RENDER::SPINE {
class SpineController;
class SkeletonDrawable;
}
namespace IKIGAI::ECS {
struct SpineDirection {
	std::string bone;
	float yaw = 0.f;
	float elevation = 0.f;
	float rotation = 0.f;
	float selectedYaw = 0.f;
	float selectedElevation = 0.f;
};
struct SpineProjection;
struct SpineSlotBlend {
	float amount = 1.f;
	float authored = 1.f;
	bool mapped = false;
};
IKI_CLASS(Groups = [Component])
class SpineDirectionalComponent : public ComponentBase {
	IKI_GENERATED_BODY(SpineDirectionalComponent)
public:
	IKI_CLASS(Name = SpineDirectionalComponent::Descriptor)
	struct Descriptor : public ComponentBase::Descriptor {
		IKI_GENERATED_BODY(SpineDirectionalComponent::Descriptor)
		IKI_PROPERTY(SEREALIZE(name = "SpineDirectionalComponentType"))
		std::string Type;
		IKI_PROPERTY(SEREALIZE(name = "Manifest"))
		std::string Manifest = {};
		IKI_PROPERTY(SEREALIZE(name = "Yaw"))
		float Yaw = 0.f;
		IKI_PROPERTY(SEREALIZE(name = "Elevation"))
		float Elevation = 0.f;
		IKI_PROPERTY(SEREALIZE(name = "FollowCamera", default = false))
		bool FollowCamera = false;
		IKI_PROPERTY(SEREALIZE(name = "SmoothViews", default = false))
		bool SmoothViews = false;
	};
	SpineDirectionalComponent(UTILS::Ref<ECS::Object> obj);
	SpineDirectionalComponent(UTILS::Ref<ECS::Object> obj, const Descriptor& descriptor);
	SpineDirectionalComponent(UTILS::Ref<ECS::Object> obj, const ComponentBase::Descriptor& descriptor)
		: SpineDirectionalComponent(obj, static_cast<const Descriptor&>(descriptor)) { }
	static std::tuple<> GetMembers() {
		return {};
	}
	[[nodiscard]] Descriptor getDescriptor() const;
	bool bind(const std::shared_ptr<RENDER::SPINE::SpineController>& controller);
	RENDER::SPINE::SkeletonDrawable* project(const std::shared_ptr<RENDER::SPINE::SpineController>& controller);
	std::span<SpineDirection> directions();
	std::span<SpineSlotBlend> slotTextureBlends();
	MATH::Matrix4f prepareView(const MATH::Matrix4f& view, bool orthographic, bool worldSpace, const MATH::Matrix4f& model);
	float viewYaw() const;
	float viewElevation() const;
	bool followCamera = false;
	bool smoothViews = false;
	float yaw = 0.f;
	float elevation = 0.f;
	bool enabled = true;

private:
	float mCameraYaw = 0.f;
	float mCameraElevation = 0.f;
	Descriptor mSettings;
	std::shared_ptr<SpineProjection> mProjection;
	std::vector<SpineDirection> mDirections;
};
template <> inline std::string GetType<SpineDirectionalComponent>() {
	return "class IKIGAI::ECS::SpineDirectionalComponent";
}
template <> inline std::string GetComponentName<SpineDirectionalComponent>() {
	return "SpineDirectionalComponent";
}
}
#include "generated/spineDirectionalComponent.generated.h"
