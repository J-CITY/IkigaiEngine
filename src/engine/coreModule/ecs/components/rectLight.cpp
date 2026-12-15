#include "rectLight.h"

#include "coreModule/ecs/componentCatalog.h"

#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool kRegisterRectLight = ComponentCatalog::enroll<RectLight>();

	float positiveDimension(float value) {
		if (!std::isfinite(value) || value <= 0.f) {
			throw std::invalid_argument("RectLight dimensions and range must be positive and finite");
		}
		return value;
	}
}

RectLight::RectLight(UTILS::Ref<Object> object)
	: RectLight(object, Descriptor {}) { }

RectLight::RectLight(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: RectLight(object, static_cast<const Descriptor&>(descriptor)) { }

RectLight::RectLight(UTILS::Ref<Object> object, const Descriptor& descriptor)
	: LightComponent(object) {
	__NAME__ = GetComponentName<RectLight>();
	data.type = RENDER::Light::Type::RECTANGLE;
	const auto& color = descriptor.Color;
	if (!std::isfinite(descriptor.Intensity) || descriptor.Intensity < 0.f || !std::isfinite(color.x) || !std::isfinite(color.y)
		|| !std::isfinite(color.z) || color.x < 0.f || color.y < 0.f || color.z < 0.f) {
		throw std::invalid_argument("RectLight intensity and color must be nonnegative and finite");
	}
	setColor(color);
	setIntensity(descriptor.Intensity);
	setWidth(descriptor.Width);
	setHeight(descriptor.Height);
	setRange(descriptor.Range);
	setCastShadows(descriptor.CastShadows);
}

RectLight::Descriptor RectLight::getDescriptor() const {
	Descriptor descriptor;
	descriptor.Color = getColor();
	descriptor.Intensity = getIntensity();
	descriptor.Width = getWidth();
	descriptor.Height = getHeight();
	descriptor.Range = getRange();
	descriptor.CastShadows = getCastShadows();
	return descriptor;
}

float RectLight::getWidth() const {
	return data.rectangleWidth;
}
float RectLight::getHeight() const {
	return data.rectangleHeight;
}
float RectLight::getRange() const {
	return data.rectangleRange;
}
void RectLight::setWidth(float width) {
	data.rectangleWidth = positiveDimension(width);
}
void RectLight::setHeight(float height) {
	data.rectangleHeight = positiveDimension(height);
}
void RectLight::setRange(float range) {
	data.rectangleRange = positiveDimension(range);
}
}
