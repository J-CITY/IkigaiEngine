#include "guiSelectionComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "guiBindingComponent.h"
#include "guiWidgetComponents.h"
#include <stdexcept>
#include <unordered_set>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<GuiSelectionComponent>(StorageType::Sparse, true);
}
GuiSelectionComponent::GuiSelectionComponent(UTILS::Ref<Object> object)
	: GuiSelectionComponent(object, Descriptor {}) { }
GuiSelectionComponent::GuiSelectionComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(object)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<GuiSelectionComponent>();
	mSettings.Type = GetType<GuiSelectionComponent>();
}
GuiSelectionComponent::Descriptor GuiSelectionComponent::getDescriptor() const {
	return mSettings;
}

void GuiSelectionComponent::resolve() {
	std::unordered_set<std::string> names;
	auto current = mSettings.Selected.empty() ? nullptr : obj->findUniqueChild(mSettings.Selected);
	if (!current && !mSettings.Selected.empty()) {
		throw std::invalid_argument("Unknown selected UI child: " + mSettings.Selected);
	}
	for (const auto& child : obj->getChildren()) {
		if (auto box = child->getComponent<CheckboxComponent>()) {
			if (child->getName().empty() || !names.insert(child->getName()).second) {
				throw std::invalid_argument("Selection group requires unique nonempty checkbox names");
			}
			if (auto binding = child->getComponent<GuiBindingComponent>(); binding && binding->target() == GuiTarget::Checkbox) {
				throw std::invalid_argument("Group selection conflicts with bound checkbox");
			}
			box->setChecked(child == current);
		}
	}
	if (current) {
		select(*current);
	}
}
void GuiSelectionComponent::select(Object& child) {
	auto box = child.getComponent<CheckboxComponent>();
	if (!box || child.getParent().get() != &obj.get() || child.getName().empty()) {
		throw std::invalid_argument("Expected a uniquely named checkbox child");
	}
	if (auto old = selected(); old && old.get() != &child) {
		if (auto previous = old->getComponent<CheckboxComponent>()) {
			previous->setChecked(false);
		}
	}
	box->setChecked(true);
	mSettings.Selected = child.getName();
	mSelected = child.weak_from_this();
}
std::shared_ptr<Object> GuiSelectionComponent::selected() const {
	auto current = mSelected.lock();
	return current && current->isAlive() && current->getParent().get() == &obj.get() ? current : nullptr;
}
}
