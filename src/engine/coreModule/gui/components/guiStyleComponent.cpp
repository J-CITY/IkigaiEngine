#include "guiStyleComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "guiWidgetComponents.h"
#include "spriteComponent.h"
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<GuiStyleComponent>(StorageType::Sparse, true);
}
GuiStyleComponent::GuiStyleComponent(UTILS::Ref<Object> object)
	: GuiStyleComponent(object, Descriptor {}) { }
GuiStyleComponent::GuiStyleComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(object)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<GuiStyleComponent>();
	mSettings.Type = GetType<GuiStyleComponent>();
}
GuiStyleComponent::Descriptor GuiStyleComponent::getDescriptor() const {
	return mSettings;
}

void GuiStyleComponent::resolve() {
	auto theme = nearestGuiTheme(obj.get());
	if (!theme) {
		throw std::invalid_argument(obj->getName() + " requires a GUI theme for " + mSettings.Style);
	}
	mIndex = theme->resolve(mSettings.Style);
	mTheme = theme;
}
const GuiStyleRule* GuiStyleComponent::rule() const {
	return mTheme ? &mTheme->rule(mIndex) : nullptr;
}
float GuiStyleComponent::textSize(const Object& object, float fallback) {
	auto style = object.getComponent<GuiStyleComponent>();
	auto resolved = style ? style->rule() : nullptr;
	return resolved ? resolved->TextSize.value_or(fallback) : fallback;
}
MATH::Vector4f GuiStyleComponent::color(MATH::Vector4f original) const {
	const auto* style = rule();
	if (!style) {
		return original;
	}
	auto color = mTheme->highContrast() ? style->Contrast.value_or(style->Color) : style->Color;
	if (auto interaction = obj.get().getComponent<InteractionComponent>(); interaction && interaction->mFocusable) {
		const auto& states = mTheme->states();
		if (!interaction->mEnabled) {
			color = states.Disabled;
		}
		else if (interaction->mPressed) {
			color = states.Pressed;
		}
		else if (interaction->mFocused) {
			color = states.Focus;
		}
		else if (interaction->mHovered) {
			color = states.Hover;
		}
		else if (auto checkbox = obj.get().getComponent<CheckboxComponent>(); checkbox && checkbox->isChecked()) {
			color = states.Selected;
		}
	}
	// Opacity animation still owns the component alpha.
	color.w *= original.w;
	return color;
}
}
