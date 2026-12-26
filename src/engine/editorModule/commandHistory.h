#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "coreModule/ecs/object.h"
#include "reflectionModule/reflection.h"

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
struct SceneBinding;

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
	bool mWritesBlocked = false;
	std::unordered_map<int, std::weak_ptr<SceneBinding>> mBindings {};

public:
	std::shared_ptr<SceneBinding> bindObject(SCENE_SYSTEM::Scene& scene, const std::shared_ptr<ECS::Object>& object);
	void addCommand(std::unique_ptr<ICommand> cmd);
	void undo();
	void redo();
	void clear();
	void prepareRecord();
	void blockWrites() noexcept {
		mWritesBlocked = true;
	}
	bool writesBlocked() const noexcept {
		return mWritesBlocked;
	}
	void recordApplied(std::unique_ptr<ICommand> command);
	void markSaved();
	bool dirty() const {
		return dirtyAt(mCurrentIndex);
	}
	bool dirtyAt(int index) const {
		// An unverified rollback may have changed the document without moving the cursor.
		return mWritesBlocked || !mSavedIndex || *mSavedIndex != index;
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
