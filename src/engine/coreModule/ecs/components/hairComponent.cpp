#include "hairComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "physicsCommon/forces.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
HairComponent::HairComponent(UTILS::Ref<Object> object)
	: ComponentBase(object) {
	__NAME__ = GetComponentName<HairComponent>();
}
HairComponent::HairComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: HairComponent(object) {
	mDescriptor = static_cast<const Descriptor&>(descriptor);
	const auto& d = mDescriptor;
	using PHYSICS_COMMON::finite;
	const auto valid = [](float x) { return std::isfinite(x) && x >= 0.f; };
	if (d.Guides.size() > 512 || d.Colliders.size() > 64 || !finite(d.Gravity) || !finite(d.Wind) || !valid(d.EnvironmentWind) || !valid(d.Drag)
		|| !valid(d.ShapeCompliance) || !valid(d.BendCompliance) || !valid(d.Radius) || !valid(d.ResetDistance) || d.ResetDistance == 0.f
		|| !valid(d.LodDistance) || !valid(d.FreezeDistance) || d.FreezeDistance <= d.LodDistance || d.Iterations < 1 || d.Iterations > 32) {
		throw std::invalid_argument("HairComponent: invalid simulation or LOD settings");
	}
	for (const auto& g : d.Guides) {
		const bool spring = !g.Tip.empty();
		if ((spring && (g.Root.empty() || !g.Points.empty())) || (!spring && (g.Points.size() < 2 || g.Points.size() > 128 || g.Width == 0))
			|| !valid(g.Width) || !valid(g.TipWidth) || g.TipWidth > 1.f || !finite(g.Across) || g.Across.squareMagnitude() < 1e-10f
			|| (g.Width > 0 && d.Material.empty())) {
			throw std::invalid_argument("Hair guide expects Points or a Root/Tip chain and a valid width axis");
		}
		for (size_t i = 0; i < g.Points.size(); ++i) {
			if (!finite(g.Points[i]) || (i > 0 && (g.Points[i] - g.Points[i - 1]).squareMagnitude() < 1e-12f)) {
				throw std::invalid_argument("Hair guide has invalid points or an empty segment");
			}
		}
	}
	for (const auto& c : d.Colliders) {
		if (!finite(c.Start) || !finite(c.End) || !valid(c.Radius) || c.Radius == 0.f) {
			throw std::invalid_argument("Hair collider needs finite endpoints and a positive radius");
		}
	}
}
HairComponent::Descriptor HairComponent::getDescriptor() const {
	return mDescriptor;
}
void HairComponent::onDisable() {
	mReady = false;
	mOutput.reset();
	for (auto& guide : mGuides) {
		guide.initialized = false;
	}
}
SKELETON::IAnimationPlayable* HairComponent::springPose() const {
	return mReady ? mOutput.get() : nullptr;
}
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<HairComponent>();
}
}
