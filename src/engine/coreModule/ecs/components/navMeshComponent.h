#pragma once
#if USE_AI
#include "aiModule/navigation/voxelGrid.h"
#include "component.h"
namespace IKIGAI::ECS {
enum class NavigationMode { Surface, Volume };
class NavMeshComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "NavMeshComponent";
		NavigationMode Mode = NavigationMode::Surface;
		MATH::Vector3f Size = MATH::Vector3f { 20, 10, 20 };
		float CellSize = 1.f;
		float Radius = .3f;
		float Height = 1.8f;
		float MaxSlope = 45.f;
		float Projection = .6f;
		std::vector<MATH::Vector3f> Vertices = std::vector<MATH::Vector3f> {};
		std::vector<int> Indices = std::vector<int> {};
		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "NavMeshComponentType")
				.field(&Descriptor::Mode, "Mode", default_ { NavigationMode::Surface })
				.field(&Descriptor::Size, "Size", default_ { MATH::Vector3f { 20, 10, 20 } })
				.field(&Descriptor::CellSize, "CellSize", default_ { 1.f })
				.field(&Descriptor::Radius, "Radius", default_ { .3f })
				.field(&Descriptor::Height, "Height", default_ { 1.8f })
				.field(&Descriptor::MaxSlope, "MaxSlope", default_ { 45.f })
				.field(&Descriptor::Projection, "Projection", default_ { .6f })
				.field(&Descriptor::Vertices, "Vertices", default_ { std::vector<MATH::Vector3f> {} })
				.field(&Descriptor::Indices, "Indices", default_ { std::vector<int> {} });
		}
	};
	explicit NavMeshComponent(UTILS::Ref<Object> owner);
	NavMeshComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	Descriptor getDescriptor() const {
		return mSettings;
	}
	const Descriptor& settings() const {
		return mSettings;
	}

	void synchronize(const MATH::Matrix4f& transform, std::span<const AI::Bounds> obstacles);
	std::shared_ptr<const AI::PathQuery> query() const {
		return mQuery;
	}

private:
	std::shared_ptr<AI::PathQuery> mQuery {};
	MATH::Matrix4f mTransform {};

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<NavMeshComponent>() {
	return "class IKIGAI::ECS::NavMeshComponent";
}
template <> inline std::string GetComponentName<NavMeshComponent>() {
	return "NavMeshComponent";
}
}
#endif
