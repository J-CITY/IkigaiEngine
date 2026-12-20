#include "guiBindingComponent.h"
#include "audioModule/audioManager.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/variableContextComponent.h"
#include "guiLocalizedTextComponent.h"
#include "guiThemeComponent.h"
#include "guiWidgetComponents.h"
#include "resourceModule/serviceManager.h"
#include "spriteComponent.h"
#include "vectorComponents.h"
#include "windowModule/haptics/hapticSystem.h"
#include "windowModule/window/window.h"
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = [] {
		// Editor members alone do not export runtime getters in a player build.
		PropertyRegistry::add(GetComponentName<SliderComponent>(), "Value",
			{ DATA::ValueType::Float, [](ComponentBase& component) -> DATA::Value { return static_cast<SliderComponent&>(component).value(); } });
		PropertyRegistry::add(GetComponentName<CheckboxComponent>(), "Checked", { DATA::ValueType::Bool, [](ComponentBase& component) -> DATA::Value {
																					 return static_cast<CheckboxComponent&>(component).isChecked();
																				 } });
		PropertyRegistry::add(GetComponentName<ProgressBarComponent>(), "Value",
			{ DATA::ValueType::Float,
			[](ComponentBase& component) -> DATA::Value { return static_cast<ProgressBarComponent&>(component).value(); } });
		return ComponentCatalog::enroll<GuiBindingComponent>(StorageType::Sparse, true);
	}();
}
GuiBindingComponent::GuiBindingComponent(UTILS::Ref<Object> object)
	: GuiBindingComponent(object, Descriptor {}) { }
GuiBindingComponent::GuiBindingComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(object)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<GuiBindingComponent>();
	mSettings.Type = GetType<GuiBindingComponent>();
}
GuiBindingComponent::Descriptor GuiBindingComponent::getDescriptor() const {
	return mSettings;
}

GuiTarget GuiBindingComponent::target() const {
	return mSettings.Target;
}
void GuiBindingComponent::resolve(SCENE_SYSTEM::Scene& scene) {
	const auto source = mSettings.Source;
	const auto bus = mSettings.Bus;
	const auto& reference = mSettings.Reference;
	const bool interactive = target() == GuiTarget::Checkbox || target() == GuiTarget::Slider;
	const bool number = target() == GuiTarget::Slider || target() == GuiTarget::Progress || target() == GuiTarget::Percent;
	const auto expected = number ? DATA::ValueType::Float : DATA::ValueType::Bool;
	auto require = [&](bool condition, const char* reason) {
		if (!condition) {
			throw std::invalid_argument(obj->getName() + " GUI binding: " + reason);
		}
	};
	require(target() >= GuiTarget::Slider && target() <= GuiTarget::Activate, "invalid target");
	require((target() == GuiTarget::Activate) == (source == GuiSource::NextLanguage), "language changes require an Activate target");
	require((!interactive && target() != GuiTarget::Activate) || obj->getComponent<InteractionComponent>(),
		"interactive target needs InteractionComponent");
	if (target() == GuiTarget::Checkbox) {
		require(bool(obj->getComponent<CheckboxComponent>()), "missing CheckboxComponent");
	}
	if (target() == GuiTarget::Slider) {
		require(bool(obj->getComponent<SliderComponent>()), "missing SliderComponent");
	}
	if (target() == GuiTarget::Percent) {
		require(bool(obj->getComponent<SdfTextComponent>()), "missing SdfTextComponent");
	}
	if (target() == GuiTarget::Progress) {
		auto progress = obj->getComponent<ProgressBarComponent>();
		require(progress && progress->getDescriptor().HoldSource == GuiHoldSource::None, "requires a progress bar without HoldSource");
	}
	require((source == GuiSource::Property || source == GuiSource::Variable) == reference.has_value(), "invalid or missing Reference");
	require((source == GuiSource::BusVolume || source == GuiSource::BusMuted) ? bus >= AUDIO::AudioBus::Master && bus <= AUDIO::AudioBus::Ambience
																			  : bus == AUDIO::AudioBus::Auto,
		"invalid Bus");
	mWrite = {};
	switch (source) {
	case GuiSource::NextLanguage: {
		auto locale = nearestGuiLocale(obj.get());
		require(locale && locale->count() > 1, "language button needs a multilingual catalog");
		mWrite = [locale](const DATA::Value&) {
			if (locale) {
				locale->nextLanguage();
			}
		};
		break;
	}
	case GuiSource::Property: {
		require(!interactive, "reflected properties are read-only");
		auto binding = PropertyRegistry::bind(scene, *reference, expected);
		mRead = [binding = std::move(binding)]() -> std::optional<DATA::Value> {
			if (!binding.handle) {
				return {};
			}
			return binding.getter(*binding.handle.get());
		};
		break;
	}
	case GuiSource::Variable: {
		auto context = Resolve<VariableContextComponent>(scene, reference->Target);
		require(bool(context), "missing variable context");
		if (!context->runtime()) {
			context->prepare(scene);
		}
		const auto slot = context->slot(reference->Property);
		const auto& key = context->runtime()->schema().keys.at(slot);
		require(key.Type == expected, "wrong variable type");
		require(!interactive || (key.Access == DATA::VariableAccess::Local && !key.Event), "only local non-event variables are editable");
		// Never reuse a stale slot after a context is replaced.
		std::weak_ptr<DATA::VariableContext> runtime = context->runtime();
		mRead = [runtime, context, slot]() -> std::optional<DATA::Value> {
			if (!context || runtime.expired() || context->runtime() != runtime.lock()) {
				return {};
			}
			return context->readCurrent(slot);
		};
		if (interactive) {
			mWrite = [runtime, context, slot](const DATA::Value& value) {
				if (context && !runtime.expired() && context->runtime() == runtime.lock()) {
					context->write(slot, value);
				}
			};
		}
		break;
	}
	case GuiSource::HapticStrength:
		require(number, "haptic strength requires a numeric target");
		if (interactive) {
			const auto slider = obj->getComponent<SliderComponent>()->getDescriptor();
			require(slider.Min >= 0 && slider.Max <= 1, "haptic strength range must be within [0,1]");
			mWrite = [](const DATA::Value& value) { RESOURCES::ServiceManager::Get<HAPTICS::HapticSystem>().setStrength(std::get<float>(value)); };
		}
		mRead = []() { return DATA::Value { RESOURCES::ServiceManager::Get<HAPTICS::HapticSystem>().strength() }; };
		break;
	case GuiSource::PassthroughSupported:
		require(target() == GuiTarget::Visible, "passthrough support controls visibility");
		mRead = []() {
#ifdef OCULUS
			return DATA::Value { RESOURCES::ServiceManager::Get<WINDOW::Window>().passthroughSupported() };
#else
			return DATA::Value { false };
#endif
		};
		break;
	case GuiSource::Passthrough:
		require(target() == GuiTarget::Checkbox, "passthrough requires a checkbox");
#ifdef OCULUS
		mRead = []() { return DATA::Value { RESOURCES::ServiceManager::Get<WINDOW::Window>().passthroughActive() }; };
		mWrite = [](const DATA::Value& value) { RESOURCES::ServiceManager::Get<WINDOW::Window>().setPassthrough(std::get<bool>(value)); };
#else
		mRead = []() { return DATA::Value { false }; };
#endif
		break;
	case GuiSource::BusVolume:
		require(number, "volume requires a numeric target");
		if (interactive) {
			require(obj->getComponent<SliderComponent>()->getDescriptor().Min >= 0, "negative volume range");
		}
		mRead = [bus]() { return DATA::Value { AUDIO::AudioManagerAL::GetInstance().busVolume(bus) }; };
		if (interactive) {
			mWrite = [bus](const DATA::Value& value) { AUDIO::AudioManagerAL::GetInstance().setBusVolume(bus, std::get<float>(value)); };
		}
		break;
	case GuiSource::BusMuted:
		require(!number, "mute requires a boolean target");
		mRead = [bus]() { return DATA::Value { AUDIO::AudioManagerAL::GetInstance().busMuted(bus) }; };
		if (interactive) {
			mWrite = [bus](const DATA::Value& value) { AUDIO::AudioManagerAL::GetInstance().muteBus(bus, std::get<bool>(value)); };
		}
		break;
	case GuiSource::HighContrast: {
		require(!number, "contrast requires a boolean target");
		auto theme = nearestGuiTheme(obj.get());
		require(bool(theme), "missing theme");
		mRead = [theme]() -> std::optional<DATA::Value> {
			if (!theme) {
				return {};
			}
			return DATA::Value { theme->highContrast() };
		};
		if (interactive) {
			mWrite = [theme](const DATA::Value& value) {
				if (theme) {
					theme->setHighContrast(std::get<bool>(value));
				}
			};
		}
		break;
	}
	default:
		throw std::invalid_argument("Unknown GUI binding source");
	}
}
std::optional<DATA::Value> GuiBindingComponent::read() const {
	if (!mRead) {
		return {};
	}
	return mRead();
}
void GuiBindingComponent::commit(GuiTarget destination, const DATA::Value& value) const {
	if (mWrite && destination == target()) {
		mWrite(value);
	}
}
void GuiBindingComponent::onDestroy() {
	if (target() == GuiTarget::Visible) {
		obj->setRuntimeHidden(false);
	}
	if (target() == GuiTarget::Percent) {
		if (auto localized = obj->getComponent<GuiLocalizedTextComponent>()) {
			localized->setPercent(std::nullopt);
		}
		if (auto label = obj->getComponent<SdfTextComponent>()) {
			label->clearRuntimeText();
		}
	}
}
}
