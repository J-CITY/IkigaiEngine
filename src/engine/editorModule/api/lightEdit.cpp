#include "lightEdit.h"
#include "../commandHistory.h"
#include "coreModule/ecs/components/pointLight.h"
#include "ecsModule/world.h"
#include "sceneCommands.h"
#include "sceneModule/sceneManager.h"
#include "sceneModule/sceneStreaming.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::EDITOR {
namespace {
	struct Target {
		int id = 0;
		float before = 0;
		float after = 0;
		BoundObject binding {};
	};

	class LightFailure final : public std::runtime_error {
	public:
		EditorError code;
		explicit LightFailure(EditorError error)
			: std::runtime_error(error == EditorError::RollbackFailed
					  ? "Cannot verify rollback. Check and reload the scene before editing."
					  : "Cannot restore light intensity. Check the object, component and current value.")
			, code(error) { }
	};

	// A gesture, a single remote edit and a batch share the same reversible path.
	// Local commands have no principal. A ticket from the network cannot claim them.
	class IntensityCommand final : public RemoteCommand {
		SCENE_SYSTEM::SceneManager& mManager;
		CommandHistory& mHistory;
		std::weak_ptr<void> mDocument;
		std::vector<Target> mTargets {};

		ECS::PointLight* resolve(const Target& target) const {
			auto object = target.binding->object.lock();
			if (!object || !object->isAlive() || object->getIDInt() != target.id || !mManager.hasCurrentScene()) {
				return nullptr;
			}
			auto& scene = mManager.getCurrentScene();
			if (scene.lifetime != mDocument.lock() || !scene.getObjectIndex(*object)) {
				return nullptr;
			}
			if (mOwner && lightWriteAccess(mManager, *object) != WriteAccess::Allowed) {
				return nullptr;
			}
			return scene.getWorld().getComponentManager()->resolveComponent(target.binding->light);
		}

		// The failing setter may already have modified its target. Always read back,
		// even when a compensating setter reports failure.
		bool restore(const Target& target, float value) const noexcept {
			try {
				auto* light = resolve(target);
				if (!light) {
					return false;
				}
				if (light->getIntensity() != value) {
					try {
						light->setIntensity(value);
					} catch (...) { }
				}
				return light->getIntensity() == value;
			} catch (...) {
				return false;
			}
		}

		void step(bool undo) {
			const auto failure = apply(mTargets, undo);
			if (failure) {
				throw LightFailure(*failure);
			}
		}

		std::optional<EditorError> apply(std::span<const Target> targets, bool undo) {
			if (mHistory.writesBlocked()) {
				return EditorError::RollbackFailed;
			}
			if (mManager.isPlaying() || mManager.isEditingLocked()) {
				return EditorError::SceneBusy;
			}
			const auto at = [&](std::size_t i) -> const Target& { return targets[undo ? targets.size() - 1 - i : i]; };
			const auto initial = [&](const Target& target) { return undo ? target.after : target.before; };
			// Validate the entire history entry before the first mutation.
			for (const auto& target : targets) {
				const auto* light = resolve(target);
				if (!light) {
					return EditorError::StaleRef;
				}
				if (light->getIntensity() != initial(target)) {
					return EditorError::EditConflict;
				}
			}
			for (std::size_t i = 0; i < targets.size(); ++i) {
				const auto& target = at(i);
				const float value = undo ? target.before : target.after;
				bool attempted = false;
				try {
					auto* light = resolve(target);
					if (light && light->getIntensity() == initial(target)) {
						attempted = true;
						light->setIntensity(value);
						if (light->getIntensity() == value) {
							continue;
						}
					}
				} catch (...) { }
				// Compensate in the opposite order, including the partially applied step.
				// Keep trying earlier entries even if one restoration failed.
				bool restored = true;
				for (std::size_t count = i + (attempted ? 1 : 0); count > 0; --count) {
					const auto& previous = at(count - 1);
					if (!restore(previous, initial(previous))) {
						restored = false;
					}
				}
				if (!restored) {
					mHistory.blockWrites();
					return EditorError::RollbackFailed;
				}
				return EditorError::ApplyFailed;
			}
			return {};
		}

	public:
		IntensityCommand(
			SCENE_SYSTEM::SceneManager& manager, CommandHistory& history, std::span<const LightEdit> edits, EditorOwner owner, std::string entryId)
			: RemoteCommand(std::move(owner), std::move(entryId))
			, mManager(manager)
			, mHistory(history)
			, mDocument(manager.getCurrentScene().lifetime) {
			auto& scene = manager.getCurrentScene();
			mTargets.reserve(edits.size());
			for (const auto& edit : edits) {
				mTargets.push_back({ edit.object->getIDInt(), edit.before, edit.value, history.bindObject(scene, edit.object) });
			}
		}
		std::string getName() const override {
			return mTargets.size() == 1 ? "Change PointLight::Intensity" : "Change light intensities (" + std::to_string(mTargets.size()) + ")";
		}
		void execute() override {
			step(false);
		}
		void undo() override {
			step(true);
		}
		std::optional<EditorError> commit() {
			return apply(mTargets, false);
		}
		bool continues(const LightEdit& edit) const {
			return !mOwner && mTargets.size() == 1 && mTargets.front().binding->object.lock() == edit.object && mTargets.front().after == edit.before;
		}
		std::optional<EditorError> extend(const LightEdit& edit) {
			auto target = mTargets.front();
			target.before = edit.before;
			target.after = edit.value;
			if (auto error = apply(std::span { &target, 1 }, false)) {
				return error;
			}
			mTargets.front().after = edit.value;
			return {};
		}
	};

	std::optional<EditorError> record(SCENE_SYSTEM::SceneManager& manager, CommandHistory& history, std::span<const LightEdit> edits,
		const EditorOwner& owner, const std::string& entryId, bool continueGesture) {
		if (edits.empty() || edits.size() > MaxPropertyEdits) {
			return EditorError::InvalidArgument;
		}
		if (!manager.hasCurrentScene() || manager.isPlaying() || manager.isEditingLocked()) {
			return EditorError::SceneBusy;
		}
		for (const auto& edit : edits) {
			if (!edit.object || !edit.object->isAlive()) {
				return EditorError::StaleRef;
			}
			if (!std::isfinite(edit.before) || !std::isfinite(edit.value)) {
				return EditorError::InvalidArgument;
			}
		}
		if (continueGesture && history.getCurrentIndex() >= 0
			&& static_cast<std::size_t>(history.getCurrentIndex() + 1) == history.getCommands().size()) {
			auto* previous = dynamic_cast<IntensityCommand*>(history.getCommands().back().get());
			if (previous && previous->continues(edits.front())) {
				return previous->extend(edits.front());
			}
		}
		auto command = std::make_unique<IntensityCommand>(manager, history, edits, owner, entryId);
		history.prepareRecord();
		if (auto error = command->commit()) {
			return error;
		}
		history.recordApplied(std::move(command));
		return {};
	}
}

WriteAccess lightWriteAccess(SCENE_SYSTEM::SceneManager& manager, const ECS::Object& object) {
	if (!manager.isAuthoring()) {
		return WriteAccess::NotAuthoring;
	}
	auto& scene = manager.getCurrentScene();
	if (scene.streaming() && scene.streaming()->owns(object)) {
		return WriteAccess::Streamed;
	}
	if (scene.prefabFor(object.getIDInt())) {
		return WriteAccess::Prefab;
	}
	return WriteAccess::Allowed;
}

std::optional<EditorError> changeIntensity(SCENE_SYSTEM::SceneManager& manager, CommandHistory& history, const std::shared_ptr<ECS::Object>& object,
	float before, float value, bool continueGesture) {
	if (before == value) {
		return {};
	}
	const LightEdit edit { object, before, value };
	return record(manager, history, std::span { &edit, 1 }, {}, {}, continueGesture);
}
std::optional<EditorError> applyLightEdits(SCENE_SYSTEM::SceneManager& manager, CommandHistory& history, std::span<const LightEdit> edits,
	const EditorOwner& owner, const std::string& entryId) {
	if (!owner || entryId.empty()) {
		return EditorError::Forbidden;
	}
	return record(manager, history, edits, owner, entryId, false);
}
std::optional<EditorError> stepEditorHistory(
	CommandHistory& history, HistoryDirection direction, const EditorOwner& owner, const std::string& entryId) {
	const bool undo = direction == HistoryDirection::Undo;
	const int index = history.getCurrentIndex() + (undo ? 0 : 1);
	if (index < 0 || static_cast<std::size_t>(index) >= history.getCommands().size()) {
		return EditorError::HistoryConflict;
	}
	const auto* command = dynamic_cast<const RemoteCommand*>(history.getCommands()[index].get());
	if (!command || !command->ownedBy(owner)) {
		return EditorError::Forbidden;
	}
	if (command->entryId() != entryId) {
		return EditorError::HistoryConflict;
	}
	try {
		if (undo) {
			history.undo();
		}
		else {
			history.redo();
		}
	} catch (const LightFailure& error) {
		return error.code;
	} catch (const std::exception&) {
		return history.writesBlocked() ? EditorError::RollbackFailed : EditorError::HistoryConflict;
	}
	return {};
}
}
