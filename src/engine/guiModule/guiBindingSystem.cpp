#include "guiBindingSystem.h"
#include "coreModule/ecs/object.h"
#include "coreModule/gui/components/guiBindingComponent.h"
#include "coreModule/gui/components/guiLocalizedTextComponent.h"
#include "coreModule/gui/components/guiWidgetComponents.h"
#include "coreModule/gui/components/vectorComponents.h"
#include "resourceModule/serviceManager.h"
#include <algorithm>
#include <cmath>
namespace IKIGAI::ECS {
GuiBindingSystem::GuiBindingSystem() {
	mName = "GuiBindingSystem";
	setPhases({ SystemPhase::Update });
	mPriority = 4;
	mExclusiveBatch = true;
	runBefore("GuiLayoutSystem");
	auto* components = RESOURCES::ServiceManager::Get<World>().getComponentManager();
	mReads = { components->getComponentType<GuiLocaleComponent>() };
	mWrites = { components->getComponentType<GuiBindingComponent>(), components->getComponentType<GuiLocalizedTextComponent>(),
		components->getComponentType<SliderComponent>(), components->getComponentType<CheckboxComponent>(),
		components->getComponentType<ProgressBarComponent>(), components->getComponentType<SdfTextComponent>() };
}
void GuiBindingSystem::onUpdate(World& world, CommandBuffer&, std::chrono::duration<double>) {
	auto& bindings = world.getComponentManager()->getComponentsArray<GuiBindingComponent>();
	// Reflected labels can read a bound control even when they precede it in the scene.
	for (bool controls : { true, false }) {
		for (auto& binding : bindings) {
			const bool control = binding.target() == GuiTarget::Slider || binding.target() == GuiTarget::Checkbox;
			if (control != controls) {
				continue;
			}
			auto& object = binding.obj.get();
			if (!object.isAlive() || !object.getIsActive()) {
				continue;
			}
			auto value = binding.read();
			if (value && std::holds_alternative<float>(*value) && !std::isfinite(std::get<float>(*value))) {
				value.reset();
			}
			// A pull is not an edit. Keep the last control value if the source was removed.
			switch (binding.target()) {
			case GuiTarget::Slider:
				if (auto slider = object.getComponent<SliderComponent>(); slider && value) {
					slider->setValue(std::get<float>(*value));
					slider->mValueChanged = false;
				}
				break;
			case GuiTarget::Checkbox:
				if (auto checkbox = object.getComponent<CheckboxComponent>(); checkbox && value) {
					checkbox->setChecked(std::get<bool>(*value));
					checkbox->mValueChanged = false;
				}
				break;
			case GuiTarget::Progress:
				if (auto progress = object.getComponent<ProgressBarComponent>()) {
					progress->setValue(value ? std::get<float>(*value) : 0.f);
					progress->mValueChanged = false;
				}
				break;
			case GuiTarget::Percent:
				if (auto localized = object.getComponent<GuiLocalizedTextComponent>()) {
					std::optional<int> percent;
					if (value) {
						percent = static_cast<int>(std::lround(std::clamp(std::get<float>(*value), 0.f, 1.f) * 100));
					}
					localized->setPercent(percent);
					break;
				}
				if (auto text = object.getComponent<SdfTextComponent>()) {
					if (!value) {
						text->clearRuntimeText();
					}
					else {
						auto label = text->Text + " " + std::to_string(std::lround(std::clamp(std::get<float>(*value), 0.f, 1.f) * 100)) + "%";
						if (label != text->displayText()) {
							text->setRuntimeText(std::move(label));
						}
					}
				}
				break;
			case GuiTarget::Visible:
				object.setRuntimeHidden(!value || !std::get<bool>(*value));
				break;
			case GuiTarget::Activate:
				break;
			}
		}
	}
	for (auto& label : world.getComponentManager()->getComponentsArray<GuiLocalizedTextComponent>()) {
		if (label.obj->isAlive() && label.obj->getIsActive()) {
			label.refresh();
		}
	}
}
}
