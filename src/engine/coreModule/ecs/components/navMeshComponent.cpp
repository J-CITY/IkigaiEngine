#if USE_AI
#include "navMeshComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<NavMeshComponent>();
}
NavMeshComponent::NavMeshComponent(UTILS::Ref<Object> owner)
	: NavMeshComponent(owner, Descriptor {}) { }
NavMeshComponent::NavMeshComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<NavMeshComponent>();
	const auto& s = mSettings;

	if (!AI::finitePoint(s.Size) || s.Size.x <= 0 || s.Size.z <= 0 || !AI::finitePoint({ s.Height, s.Radius, s.MaxSlope }) || s.Height <= 0
		|| s.Radius < 0 || s.MaxSlope < 0 || s.MaxSlope >= 90 || !std::isfinite(s.Projection) || s.Projection < 0
		|| s.Vertices.empty() != s.Indices.empty() || s.Indices.size() % 3) {
		throw std::invalid_argument("Invalid NavMesh dimensions or triangles");
	}
	for (auto index : s.Indices) {
		if (index < 0 || size_t(index) >= s.Vertices.size() || !AI::finitePoint(s.Vertices[index])) {
			throw std::invalid_argument("Invalid NavMesh geometry");
		}
	}
	if (s.Mode == NavigationMode::Volume) {
		if (!s.Vertices.empty()) {
			throw std::invalid_argument("Volume navigation does not use triangles");
		}
		AI::VoxelGrid check({ {}, s.Size }, s.CellSize, s.Radius);
	}
}

void NavMeshComponent::synchronize(const MATH::Matrix4f& transform, std::span<const AI::Bounds> obstacles) {
	const auto& s = mSettings;
	if (!mQuery || !MATH::Matrix4f::AreEquals(mTransform, transform)) {
		if (s.Mode == NavigationMode::Volume) {
			const auto center = transform * AI::Point {};
			mQuery = std::make_shared<AI::VoxelGrid>(AI::Bounds { center - s.Size * .5f, center + s.Size * .5f }, s.CellSize, s.Radius);
		}
		else {
			auto points = s.Vertices;
			auto indices = s.Indices;
			if (points.empty()) {
				const float x = s.Size.x * .5f;
				const float z = s.Size.z * .5f;
				points = { { -x, 0, -z }, { x, 0, -z }, { x, 0, z }, { -x, 0, z } };
				indices = { 0, 1, 2, 0, 2, 3 };
			}
			for (auto& point : points) {
				auto q = transform * MATH::Vector4f { point.x, point.y, point.z, 1 };
				point = { q.x, q.y, q.z };
			}
			mQuery = std::make_shared<AI::NavMesh>(points, indices, AI::AgentShape { s.Radius, s.Height, s.MaxSlope, s.Projection });
		}
		mTransform = transform;
	}
	if (s.Mode == NavigationMode::Volume) {
		static_cast<AI::VoxelGrid&>(*mQuery).setObstacles(obstacles);
	}
	else {
		static_cast<AI::NavMesh&>(*mQuery).setObstacles(obstacles);
	}
}

}
#endif
