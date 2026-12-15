#pragma once
#include "guiLocaleComponent.h"
#include <optional>
namespace IKIGAI::ECS {
class GuiLocalizedTextComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::string Key {};
		std::map<std::string, std::string> Arguments {};
		template <class C> static auto serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "GuiLocalizedTextComponentType")
				.field(&Descriptor::Key, "Key")
				.field(&Descriptor::Arguments, "Arguments", serde::attribute::default_ { std::map<std::string, std::string> {} });
		}
	};
	explicit GuiLocalizedTextComponent(UTILS::Ref<Object> object);
	GuiLocalizedTextComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void resolve();
	void setArgument(const std::string& name, std::string value);
	void setPercent(std::optional<int> value);
	void refresh();
	void onDestroy() override;

private:
	Descriptor mSettings {};
	struct Message {
		std::string before {};
		std::string after {};
		bool hasValue = false;
	};
	Message compile(const std::string& message) const;
	std::vector<Message> mMessages {};
	UTILS::WeakPtr<GuiLocaleComponent> mLocale {};
	std::optional<size_t> mApplied {};
	std::optional<int> mPercent {};
};
template <> inline std::string GetType<GuiLocalizedTextComponent>() {
	return "class IKIGAI::ECS::GuiLocalizedTextComponent";
}
template <> inline std::string GetComponentName<GuiLocalizedTextComponent>() {
	return "GuiLocalizedTextComponent";
}

}
