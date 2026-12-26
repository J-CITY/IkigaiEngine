#include "commandHistory.h"
#include "sceneModule/sceneManager.h"

namespace IKIGAI::EDITOR {

void CommandHistory::addCommand(std::unique_ptr<ICommand> cmd) {
	prepareRecord();
	cmd->execute();
	recordApplied(std::move(cmd));
}

void CommandHistory::clear() {
	mCommands.clear();
	mBindings.clear();
	mWritesBlocked = false;
	mCurrentIndex = -1;
	markSaved();
}

void CommandHistory::markSaved() {
	mSavedIndex = mCurrentIndex;
	++mRevision;
}

void CommandHistory::prepareRecord() {
	// Reserve before a setter can mutate the world. Keep Redo intact until commit.
	if (static_cast<std::size_t>(mCurrentIndex + 1) == mCommands.capacity()) {
		mCommands.reserve(mCommands.capacity() * 2 + 1);
	}
}

void CommandHistory::recordApplied(std::unique_ptr<ICommand> cmd) {
	prepareRecord();
	if (mSavedIndex && *mSavedIndex > mCurrentIndex) {
		mSavedIndex.reset();
	}
	++mRevision;
	if (mCurrentIndex < static_cast<int>(mCommands.size()) - 1) {
		mCommands.erase(mCommands.begin() + (mCurrentIndex + 1), mCommands.end());
	}
	mCommands.push_back(std::move(cmd));
	mCurrentIndex++;
}

void CommandHistory::undo() {
	if (mCurrentIndex >= 0) {
		mCommands[mCurrentIndex]->undo();
		mCurrentIndex--;
		++mRevision;
	}
}

void CommandHistory::redo() {
	if (mCurrentIndex < static_cast<int>(mCommands.size()) - 1) {
		mCommands[mCurrentIndex + 1]->execute();
		++mRevision;
		mCurrentIndex++;
	}
}

ReflectionChangePropertyCommand::ReflectionChangePropertyCommand(
	std::shared_ptr<ECS::Object> obj, const std::string& compType, const std::string& fieldName, UTILS::Any oldVal, UTILS::Any newVal)
	: mComponentTypeName(compType)
	, mFieldName(fieldName)
	, mOldValue(std::move(oldVal))
	, mNewValue(std::move(newVal)) {
	auto& scene = RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>().getCurrentScene();
	mSceneLifetime = scene.lifetime;
	mObjectId = obj->getIDInt();
}

void ReflectionChangePropertyCommand::execute() {
	applyValue(mNewValue);
}

void ReflectionChangePropertyCommand::undo() {
	applyValue(mOldValue);
}

std::string ReflectionChangePropertyCommand::getName() const {
	return "Change " + mComponentTypeName + "::" + mFieldName;
}

void ReflectionChangePropertyCommand::applyValue(const UTILS::Any& val) {
	if (mSceneLifetime.expired()) {
		return;
	}
	auto& scene = RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>().getCurrentScene();
	auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(mObjectId)));
	if (!object) {
		return;
	}
	auto components = object->getComponents();
	for (auto& [typeIdx, comp] : components) {
		if (comp && comp->getTypeidName() == mComponentTypeName) {
			auto* typeInfo = UTILS::ReflectionManager::Instance().getType(mComponentTypeName);
			if (typeInfo && typeInfo->mFields.contains(mFieldName)) {
				auto& field = typeInfo->mFields.at(mFieldName);
				if (field.setter) {
					field.setter(comp.get(), val);
				}
			}
			break;
		}
	}
}

}
