#include "guiThemeComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>
#include <unordered_set>
namespace IKIGAI::ECS {
namespace {
	void validateColor(MATH::Vector4f color) {
		for (float value : { color.x, color.y, color.z, color.w }) {
			if (!std::isfinite(value) || value < 0 || value > 1) {
				throw std::invalid_argument("Theme RGBA must be in [0, 1]");
			}
		}
	}
	void validateStates(const GuiStateColors& states) {
		for (auto color : { states.Hover, states.Focus, states.Pressed, states.Selected, states.Disabled }) {
			validateColor(color);
		}
	}
}
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<GuiThemeComponent>(StorageType::Sparse, true);
}
GuiThemeComponent::GuiThemeComponent(UTILS::Ref<Object> object)
	: GuiThemeComponent(object, Descriptor {}) { }
GuiThemeComponent::GuiThemeComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(object)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<GuiThemeComponent>();
	mSettings.Type = GetType<GuiThemeComponent>();
	std::unordered_set<std::string> names;
	validateStates(mSettings.States);
	if (mSettings.ContrastStates) {
		validateStates(*mSettings.ContrastStates);
	}
	for (const auto& rule : mSettings.Styles) {
		if (rule.Name.empty() || !names.insert(rule.Name).second) {
			throw std::invalid_argument("Empty or duplicate GUI style: " + rule.Name);
		}
		validateColor(rule.Color);
		if (rule.Contrast) {
			validateColor(*rule.Contrast);
		}
		if (rule.TextSize && (!std::isfinite(*rule.TextSize) || *rule.TextSize <= 0)) {
			throw std::invalid_argument("Invalid TextSize in " + rule.Name);
		}
		if (rule.Gap && (!std::isfinite(*rule.Gap) || *rule.Gap < 0)) {
			throw std::invalid_argument("Invalid Gap in " + rule.Name);
		}
		if (rule.Padding) {
			const auto& padding = *rule.Padding;
			for (float edge : { padding.x, padding.y, padding.z, padding.w }) {
				if (!std::isfinite(edge) || edge < 0) {
					throw std::invalid_argument("Invalid Padding in " + rule.Name);
				}
			}
		}
	}
}
GuiThemeComponent::Descriptor GuiThemeComponent::getDescriptor() const {
	return mSettings;
}

UTILS::WeakPtr<GuiThemeComponent> nearestGuiTheme(const Object& object) {
	for (auto current = &object; current; current = current->getParent().get()) {
		if (auto theme = current->getComponent<GuiThemeComponent>()) {
			return theme;
		}
	}
	return {};
}
size_t GuiThemeComponent::resolve(const std::string& name) const {
	for (size_t i = 0; i < mSettings.Styles.size(); ++i) {
		if (mSettings.Styles[i].Name == name) {
			return i;
		}
	}
	throw std::invalid_argument("Unknown GUI style: " + name);
}
const GuiStyleRule& GuiThemeComponent::rule(size_t index) const {
	return mSettings.Styles.at(index);
}
const GuiStateColors& GuiThemeComponent::states() const {
	return highContrast() && mSettings.ContrastStates ? *mSettings.ContrastStates : mSettings.States;
}
bool GuiThemeComponent::highContrast() const {
	return mSettings.HighContrast;
}
void GuiThemeComponent::setHighContrast(bool enabled) {
	mSettings.HighContrast = enabled;
}
}
