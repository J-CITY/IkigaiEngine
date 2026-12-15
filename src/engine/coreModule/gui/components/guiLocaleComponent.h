#pragma once
#include "coreModule/ecs/components/component.h"
#include <map>
#include <vector>
namespace IKIGAI::ECS {
struct GuiLanguage {
	std::string Id {};
	std::map<std::string, std::string> Messages {};
	template <class C> static auto serde(C& c, GuiLanguage& v) {
		serde::serde_struct(c, v).field(&GuiLanguage::Id, "Id").field(&GuiLanguage::Messages, "Messages");
	}
};
struct GuiCatalog {
	std::vector<GuiLanguage> Languages {};
	template <class C> static auto serde(C& c, GuiCatalog& v) {
		serde::serde_struct(c, v).field(&GuiCatalog::Languages, "Languages");
	}
};
class GuiLocaleComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::string Catalog {};
		std::string Language = "ru";
		std::string Fallback = "en";
		template <class C> static auto serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "GuiLocaleComponentType")
				.field(&Descriptor::Catalog, "Catalog")
				.field(&Descriptor::Language, "Language", serde::attribute::default_ { std::string { "ru" } })
				.field(&Descriptor::Fallback, "Fallback", serde::attribute::default_ { std::string { "en" } });
		}
	};
	explicit GuiLocaleComponent(UTILS::Ref<Object> object);
	GuiLocaleComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void setLanguage(const std::string& id);
	void nextLanguage();
	const std::string& language() const;
	size_t index() const;
	size_t count() const;
	std::string message(size_t index, const std::string& key, const std::string& original) const;

private:
	Descriptor mSettings {};
	size_t findLanguage(const std::string& id) const;
	GuiCatalog mCatalog {};
	size_t mLanguage = 0;
	size_t mFallback = 0;
};
template <> inline std::string GetType<GuiLocaleComponent>() {
	return "class IKIGAI::ECS::GuiLocaleComponent";
}
template <> inline std::string GetComponentName<GuiLocaleComponent>() {
	return "GuiLocaleComponent";
}

UTILS::WeakPtr<GuiLocaleComponent> nearestGuiLocale(const Object& object);
}
