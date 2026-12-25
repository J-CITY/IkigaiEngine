#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "coreModule/ecs/object.h"
#include "reflectionModule/reflection.h"

namespace IKIGAI::EDITOR {

class ICommand {
public:
	virtual ~ICommand() = default;
	virtual void execute() = 0;
	virtual void undo() = 0;
	virtual std::string getName() const = 0;
};

class CommandHistory {
	std::vector<std::unique_ptr<ICommand>> mCommands;
	int mCurrentIndex = -1;
	std::optional<int> mSavedIndex = -1;
	uint64_t mRevision = 0;

public:
	void addCommand(std::unique_ptr<ICommand> cmd);
	void undo();
	void redo();
	void clear();
	void recordApplied(std::unique_ptr<ICommand> command);
	void markSaved();
	bool dirty() const {
		return !mSavedIndex || *mSavedIndex != mCurrentIndex;
	}
	uint64_t revision() const {
		return mRevision;
	}
	const std::vector<std::unique_ptr<ICommand>>& getCommands() const {
		return mCommands;
	}
	int getCurrentIndex() const {
		return mCurrentIndex;
	}
};

class ReflectionChangePropertyCommand : public ICommand {

	std::string mComponentTypeName;
	std::string mFieldName;
	UTILS::Any mOldValue;
	UTILS::Any mNewValue;
	std::weak_ptr<void> mSceneLifetime;
	int mObjectId = 0;

public:
	ReflectionChangePropertyCommand(
		std::shared_ptr<ECS::Object> obj, const std::string& compType, const std::string& fieldName, UTILS::Any oldVal, UTILS::Any newVal);
	void setFinalValue(UTILS::Any value) {
		mNewValue = std::move(value);
	}
	void execute() override;
	void undo() override;
	std::string getName() const override;

private:
	void applyValue(const UTILS::Any& val);
};

}
