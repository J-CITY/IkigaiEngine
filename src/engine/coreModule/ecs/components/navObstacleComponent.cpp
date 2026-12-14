#if USE_AI
#include "navObstacleComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<NavObstacleComponent>();
}
NavObstacleComponent::NavObstacleComponent(UTILS::Ref<Object> owner)
	: NavObstacleComponent(owner, Descriptor {}) { }
NavObstacleComponent::NavObstacleComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<NavObstacleComponent>();
	const auto& s = mSettings;
	if (!AI::finitePoint(s.Size) || !AI::finitePoint(s.Offset) || s.Size.x <= 0 || s.Size.y <= 0 || s.Size.z <= 0) {
		throw std::invalid_argument("Invalid navigation obstacle");
	}
}

AI::Bounds NavObstacleComponent::bounds(const MATH::Matrix4f& transform) const {
	const auto& s = mSettings;
	auto q = transform * MATH::Vector4f { s.Offset.x, s.Offset.y, s.Offset.z, 1 };
	auto matrix = transform;
	auto axis
		= [&](int i) { return (std::abs(matrix(i, 0)) * s.Size.x + std::abs(matrix(i, 1)) * s.Size.y + std::abs(matrix(i, 2)) * s.Size.z) * .5f; };
	AI::Point half { axis(0), axis(1), axis(2) };
	AI::Point center { q.x, q.y, q.z };
	return { center - half, center + half };
}

}
#endif
