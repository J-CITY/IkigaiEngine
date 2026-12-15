#include "frustum.h"

#include <algorithm>

#include "coreModule/ecs/components/transform.h"

namespace IKIGAI::RENDER {
bool Frustum::boundingSphereInFrustum(const BoundingSphere& boundingSphere, const ECS::Transform& transform) const {
	return boundingSphereInFrustum(boundingSphere, transform.getRenderPosition(), transform.getRenderRotation(), transform.getWorldScale());
}

COLLISION::TYPE Frustum::boundingSphereInFrustumCollide(const BoundingSphere& boundingSphere, const ECS::Transform& transform) const {
	const auto& position = transform.getRenderPosition();
	const auto& rotation = transform.getRenderRotation();
	const auto& scale = transform.getWorldScale();
	const float maxScale = std::max(std::max(std::max(scale.x, scale.y), scale.z), 0.0f);
	const auto sphereOffset = MATH::QuaternionF::RotatePoint(boundingSphere.position, rotation) * maxScale;
	const BoundingSphere worldBounds { position + sphereOffset, boundingSphere.radius * maxScale };
	return boundingSphereInFrustumCollide(worldBounds);
}
}
