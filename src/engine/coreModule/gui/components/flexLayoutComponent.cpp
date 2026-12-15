#include "flexLayoutComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<FlexLayoutComponent>(StorageType::Sparse, true);
}
FlexLayoutComponent::FlexLayoutComponent(UTILS::Ref<Object> object)
	: FlexLayoutComponent(object, Descriptor {}) { }
FlexLayoutComponent::FlexLayoutComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(object) {
	__NAME__ = GetComponentName<FlexLayoutComponent>();
	configure(static_cast<const Descriptor&>(descriptor));
}
FlexLayoutComponent::Descriptor FlexLayoutComponent::getDescriptor() const {
	return mSettings;
}
const FlexLayoutComponent::Descriptor& FlexLayoutComponent::settings() const {
	return mSettings;
}
void FlexLayoutComponent::configure(Descriptor settings) {
	settings.Type = GetType<FlexLayoutComponent>();
	settings.Style.validate();
	GUI::FlexSizing { settings.Size }.validate();
	for (float inset : { settings.Insets.x, settings.Insets.y, settings.Insets.z, settings.Insets.w }) {
		if (!std::isfinite(inset) || inset < 0) {
			throw std::invalid_argument("Invalid flex inset");
		}
	}
	float last = -1;
	for (const auto& rule : settings.Breakpoints) {
		if (!std::isfinite(rule.MinWidth) || rule.MinWidth < 0 || rule.MinWidth <= last) {
			throw std::invalid_argument("Flex breakpoints must have increasing nonnegative MinWidth");
		}
		rule.Style.validate();
		last = rule.MinWidth;
	}
	mSettings = std::move(settings);
}
const GUI::FlexStyle& FlexLayoutComponent::styleFor(float width) const {
	const auto& rules = mSettings.Breakpoints;
	auto it = std::upper_bound(rules.begin(), rules.end(), width, [](float value, const FlexBreakpoint& rule) { return value < rule.MinWidth; });
	return it == rules.begin() ? mSettings.Style : std::prev(it)->Style;
}
}
