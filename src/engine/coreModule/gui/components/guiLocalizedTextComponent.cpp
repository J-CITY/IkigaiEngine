#include "guiLocalizedTextComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "guiBindingComponent.h"
#include "vectorComponents.h"
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<GuiLocalizedTextComponent>(StorageType::Sparse, true);
}
GuiLocalizedTextComponent::GuiLocalizedTextComponent(UTILS::Ref<Object> object)
	: GuiLocalizedTextComponent(object, Descriptor {}) { }
GuiLocalizedTextComponent::GuiLocalizedTextComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(object)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<GuiLocalizedTextComponent>();
	mSettings.Type = GetType<GuiLocalizedTextComponent>();
}
GuiLocalizedTextComponent::Descriptor GuiLocalizedTextComponent::getDescriptor() const {
	return mSettings;
}

GuiLocalizedTextComponent::Message GuiLocalizedTextComponent::compile(const std::string& text) const {
	Message result;
	std::string* out = &result.before;
	for (size_t i = 0; i < text.size();) {
		if (text[i] != '{' && text[i] != '}') {
			out->push_back(text[i++]);
			continue;
		}
		if (i + 1 < text.size() && text[i] == text[i + 1]) {
			out->push_back(text[i]);
			i += 2;
			continue;
		}
		auto end = text.find('}', i + 1);
		if (text[i] != '{' || end == std::string::npos) {
			throw std::invalid_argument("Unbalanced braces in " + mSettings.Key);
		}
		const auto name = text.substr(i + 1, end - i - 1);
		if (name == "value") {
			if (result.hasValue) {
				throw std::invalid_argument("Repeated {value} in " + mSettings.Key);
			}
			result.hasValue = true;
			out = &result.after;
		}
		else {
			auto arg = mSettings.Arguments.find(name);
			if (arg == mSettings.Arguments.end()) {
				throw std::invalid_argument("Unknown argument " + name + " in " + mSettings.Key);
			}
			*out += arg->second;
		}
		i = end + 1;
	}
	return result;
}
void GuiLocalizedTextComponent::resolve() {
	auto locale = nearestGuiLocale(obj.get());
	auto text = obj->getComponent<SdfTextComponent>();
	if (!text || !locale || !locale->count() || mSettings.Key.empty()) {
		throw std::invalid_argument(obj->getName() + " needs SDF text, a message key and a UI catalog");
	}
	auto binding = obj->getComponent<GuiBindingComponent>();
	std::vector<Message> messages;
	for (size_t i = 0; i < locale->count(); ++i) {
		auto compiled = compile(locale->message(i, mSettings.Key, text->Text));
		if (compiled.hasValue && (!binding || binding->target() != GuiTarget::Percent)) {
			throw std::invalid_argument(mSettings.Key + " needs a Percent binding");
		}
		messages.push_back(std::move(compiled));
	}
	mMessages = std::move(messages);
	mLocale = locale;
	mApplied.reset();
	refresh();
}
void GuiLocalizedTextComponent::setArgument(const std::string& name, std::string value) {
	auto& argument = mSettings.Arguments.at(name);
	if (argument == value) {
		return;
	}
	auto previous = std::exchange(argument, std::move(value));
	try {
		resolve();
	} catch (...) {
		argument = std::move(previous);
		throw;
	}
}
void GuiLocalizedTextComponent::setPercent(std::optional<int> value) {
	if (value != mPercent) {
		mPercent = value;
		mApplied.reset();
	}
}
void GuiLocalizedTextComponent::refresh() {
	if (mLocale && mApplied == mLocale->index()) {
		return;
	}
	auto text = obj->getComponent<SdfTextComponent>();
	if (!text) {
		return;
	}
	if (!mLocale) {
		if (mApplied) {
			text->clearRuntimeText();
		}
		mApplied.reset();
		return;
	}
	const auto& message = mMessages.at(mLocale->index());
	auto rendered = message.before;
	if (mPercent) {
		if (!message.hasValue) {
			rendered += " ";
		}
		rendered += std::to_string(*mPercent) + "%";
	}
	else if (message.hasValue) {
		rendered += "—";
	}
	rendered += message.after;
	text->setRuntimeText(std::move(rendered));
	mApplied = mLocale->index();
}
void GuiLocalizedTextComponent::onDestroy() {
	if (auto text = obj->getComponent<SdfTextComponent>()) {
		text->clearRuntimeText();
	}
}
}
