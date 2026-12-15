#include "guiLocaleComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include "utilsModule/serviceManager.h"
#include <stdexcept>
#include <unordered_set>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<GuiLocaleComponent>(StorageType::Sparse, true);
}
GuiLocaleComponent::GuiLocaleComponent(UTILS::Ref<Object> object)
	: GuiLocaleComponent(object, Descriptor {}) { }
GuiLocaleComponent::GuiLocaleComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(object)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<GuiLocaleComponent>();
	mSettings.Type = GetType<GuiLocaleComponent>();
	if (mSettings.Catalog.empty()) {
		return;
	}
	auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(mSettings.Catalog);
	if (!file || !file->isValid()) {
		throw std::invalid_argument("Missing UI catalog: " + mSettings.Catalog);
	}
	mCatalog = DATA::readDescriptor<GuiCatalog>(nlohmann::json::parse(file->readStr()));
	std::unordered_set<std::string> ids;
	for (const auto& language : mCatalog.Languages) {
		if (language.Id.empty() || !ids.insert(language.Id).second) {
			throw std::invalid_argument("Empty or duplicate language in " + mSettings.Catalog);
		}
	}
	mFallback = findLanguage(mSettings.Fallback);
	setLanguage(mSettings.Language);
}
GuiLocaleComponent::Descriptor GuiLocaleComponent::getDescriptor() const {
	return mSettings;
}

size_t GuiLocaleComponent::findLanguage(const std::string& id) const {
	for (size_t i = 0; i < count(); ++i) {
		if (mCatalog.Languages[i].Id == id) {
			return i;
		}
	}
	throw std::invalid_argument("Unknown language " + id + " in " + mSettings.Catalog);
}
size_t GuiLocaleComponent::index() const {
	return mLanguage;
}
size_t GuiLocaleComponent::count() const {
	return mCatalog.Languages.size();
}
const std::string& GuiLocaleComponent::language() const {
	return mSettings.Language;
}
void GuiLocaleComponent::setLanguage(const std::string& id) {
	mLanguage = findLanguage(id);
	mSettings.Language = id;
}
void GuiLocaleComponent::nextLanguage() {
	if (!count()) {
		return;
	}
	mLanguage = (mLanguage + 1) % count();
	mSettings.Language = mCatalog.Languages[mLanguage].Id;
}
std::string GuiLocaleComponent::message(size_t index, const std::string& key, const std::string& original) const {
	const auto& locale = mCatalog.Languages.at(index);
	if (auto it = locale.Messages.find(key); it != locale.Messages.end()) {
		return it->second;
	}
	LOG_WARNING << "Missing UI message " << locale.Id << "/" << key << " in " << mSettings.Catalog;
	const auto& fallback = mCatalog.Languages.at(mFallback);
	if (auto it = fallback.Messages.find(key); it != fallback.Messages.end()) {
		return it->second;
	}
	return original.empty() ? "[" + key + "]" : original;
}
UTILS::WeakPtr<GuiLocaleComponent> nearestGuiLocale(const Object& object) {
	for (auto current = &object; current; current = current->getParent().get()) {
		if (auto locale = current->getComponent<GuiLocaleComponent>()) {
			return locale;
		}
	}
	return {};
}
}
