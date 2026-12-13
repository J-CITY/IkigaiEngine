#pragma once
#if USE_PHYSICS_3D
#include "ecsModule/entityManager.h"
#include "impactKind.h"
#include "mathModule/math.h"
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}

namespace IKIGAI::ECS {
enum class VehiclePart { None, Panel, Wheel };
struct SurfaceHit {
	Entity entity {};
	MATH::Vector3f point {};
	MATH::Vector3f normal {};
	float distance = 0;
	bool road = false;
	VehiclePart part = VehiclePart::None;
	Entity group {};
};

// Unit-scale surfaces. Call from the render owner before picking or applying damage.
class SurfaceDamageSystem {
public:
	static constexpr std::uint32_t proxyLayer = 1u << 30;
	SurfaceDamageSystem();
	~SurfaceDamageSystem();
	SurfaceDamageSystem(SurfaceDamageSystem&&) noexcept;
	SurfaceDamageSystem& operator=(SurfaceDamageSystem&&) noexcept;

	void prepare(SCENE_SYSTEM::Scene& scene, std::string_view roadTag, std::string_view carTag, const std::string& vehiclePath = {});
	size_t detachedCount() const;
	const std::string& lastError() const;
	std::optional<SurfaceHit> raycast(SCENE_SYSTEM::Scene& scene, MATH::Vector3f origin, MATH::Vector3f direction, float maxDistance) const;
	bool apply(SCENE_SYSTEM::Scene& scene, const SurfaceHit& hit, float strength, ImpactKind mode);
	unsigned blast(SCENE_SYSTEM::Scene& scene, MATH::Vector3f point, float radius, float strength);
	void reset(SCENE_SYSTEM::Scene& scene, std::optional<Entity> entity = std::nullopt);

private:
	struct Target;
	std::vector<Target> mTargets;
	std::weak_ptr<void> mScene {};
	std::string mError {};
};
}
#endif
