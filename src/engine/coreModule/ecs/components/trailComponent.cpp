#include "trailComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "resourceModule/particleManager.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
TrailComponent::TrailComponent(UTILS::Ref<Object> object)
	: ComponentBase(object) {
	__NAME__ = GetComponentName<TrailComponent>();
}
TrailComponent::TrailComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: TrailComponent(object) {
	mDescriptor = static_cast<const Descriptor&>(descriptor);
	const auto& d = mDescriptor;
	if (!std::isfinite(d.Lifetime) || d.Lifetime <= 0 || !std::isfinite(d.MinDistance) || d.MinDistance < 0 || !std::isfinite(d.BreakDistance)
		|| d.BreakDistance < 0 || (d.BreakDistance > 0 && d.BreakDistance <= d.MinDistance) || !std::isfinite(d.Width) || d.Width <= 0
		|| !std::isfinite(d.TileLength) || d.TileLength < 0 || d.MaxPoints < 2 || d.MaxPoints > 65536 || d.Profile.size() > 256) {
		throw std::invalid_argument("TrailComponent: invalid lifetime, distances, width, point or profile limit");
	}
	float previous = -1.f;
	for (const auto& key : d.Profile) {
		const auto& color = key.Color;
		if (!std::isfinite(key.Time) || key.Time <= previous || key.Time < 0 || key.Time > 1 || !std::isfinite(key.Width) || key.Width < 0
			|| !std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) || !std::isfinite(color.w) || color.w < 0
			|| color.w > 1) {
			throw std::invalid_argument("TrailComponent: profile needs ordered keys in [0,1], finite colors, unit alpha and nonnegative widths");
		}
		previous = key.Time;
	}
}
TrailComponent::Descriptor TrailComponent::getDescriptor() const {
	return mDescriptor;
}
const TrailComponent::Descriptor& TrailComponent::settings() const {
	return mDescriptor;
}
bool TrailComponent::isEnabled() const {
	return mDescriptor.Enabled;
}
void TrailComponent::setEnabled(bool enabled) {
	mDescriptor.Enabled = enabled;
	if (!enabled) {
		clear();
		mAsset.reset();
	}
}
float TrailComponent::width() const {
	return mDescriptor.Width;
}
void TrailComponent::setWidth(float width) {
	if (std::isfinite(width) && width > 0) {
		mDescriptor.Width = width;
	}
}
void TrailComponent::onDisable() {
	clear();
}
void TrailComponent::clear() {
	mSamples.clear();
	mProvisionalHead = false;
	mClock = 0;
}
const std::deque<TrailComponent::Sample>& TrailComponent::history() const {
	return mSamples;
}
TrailComponent::Key TrailComponent::evaluate(const Sample& sample) const {
	const auto age = std::clamp(float((mClock - sample.timestamp) / mDescriptor.Lifetime), 0.f, 1.f);
	const auto& keys = mDescriptor.Profile;
	if (keys.empty()) {
		return { age, 1.f - age, { 1, 1, 1, 1.f - age } };
	}
	const auto right = std::lower_bound(keys.begin(), keys.end(), age, [](const Key& key, float time) { return key.Time < time; });
	if (right == keys.end()) {
		return keys.back();
	}
	if (right == keys.begin()) {
		return keys.front();
	}
	const auto& left = *(right - 1);
	const float t = (age - left.Time) / (right->Time - left.Time);
	return { age, std::lerp(left.Width, right->Width, t), left.Color * (1 - t) + right->Color * t };
}
const RESOURCES::ParticleAsset& TrailComponent::renderAsset() {
	if (!mAsset) {
		auto definition = std::make_shared<PARTICLES::Definition>();
		definition->dimension = 3;
		auto& renderer = definition->emitters.emplace_back().renderer;
		renderer.screen = false;
		renderer.texture = mDescriptor.Texture;
		renderer.blend = mDescriptor.Additive ? PARTICLES::Blend::Additive : PARTICLES::Blend::Alpha;
		renderer.depthTest = mDescriptor.DepthTest;
		renderer.ribbon = { true, 1.f, mDescriptor.TileLength, mDescriptor.BreakDistance, mDescriptor.WorldUp, mDescriptor.MaxPoints };
		mAsset = RESOURCES::ServiceManager::Get<RESOURCES::ParticleLoader>().createInline(std::move(definition));
	}
	return *mAsset;
}
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<TrailComponent>();
}
}
