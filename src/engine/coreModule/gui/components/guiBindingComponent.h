#pragma once
#include "audioModule/audioSource.h"
#include "coreModule/ecs/componentReference.h"
#include <optional>
namespace IKIGAI::ECS {
enum class GuiSource { Property, Variable, BusVolume, BusMuted, HighContrast, NextLanguage, HapticStrength, Passthrough, PassthroughSupported };
enum class GuiTarget { Slider, Checkbox, Progress, Percent, Visible, Activate };
class GuiBindingComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		GuiSource Source = GuiSource::Property;
		GuiTarget Target = GuiTarget::Progress;
		std::optional<PropertyReference> Reference {};
		AUDIO::AudioBus Bus = AUDIO::AudioBus::Auto;
		template <class C> static auto serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "GuiBindingComponentType")
				.field(&Descriptor::Source, "Source")
				.field(&Descriptor::Target, "Target")
				.field(&Descriptor::Reference, "Reference")
				.field(&Descriptor::Bus, "Bus", serde::attribute::default_ { AUDIO::AudioBus::Auto });
		}
	};
	explicit GuiBindingComponent(UTILS::Ref<Object> object);
	GuiBindingComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void resolve(SCENE_SYSTEM::Scene& scene);
	void onDestroy() override;
	[[nodiscard]] GuiTarget target() const;
	[[nodiscard]] std::optional<DATA::Value> read() const;
	void commit(GuiTarget target, const DATA::Value& value) const;

private:
	Descriptor mSettings {};
	std::function<std::optional<DATA::Value>()> mRead {};
	std::function<void(const DATA::Value&)> mWrite {};
};
template <> inline std::string GetType<GuiBindingComponent>() {
	return "class IKIGAI::ECS::GuiBindingComponent";
}
template <> inline std::string GetComponentName<GuiBindingComponent>() {
	return "GuiBindingComponent";
}

}
