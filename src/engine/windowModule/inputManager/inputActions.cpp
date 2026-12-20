#include "inputActions.h"

#include "inputControlPath.h"
#include <algorithm>
#include <cctype>
#include <optional>
#include <stdexcept>

namespace IKIGAI::INPUT_SYSTEM {
namespace {
	std::string ToLower(std::string value) {
		std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return value;
	}

	ControlSample SampleResolvedBinding(
		const InputManager& input, const ResolvedBinding& binding, const std::vector<InputProcessorDesc>& processors) {
		ControlSample sample;
		auto component = [&](const ResolvedControlPath& path) {
			const auto part = SampleResolvedPath(input, path);
			if (part.down || part.pressedThisFrame) {
				sample.source = part.source;
			}
			return part.value;
		};
		if (binding.shape == BindingShape::Vector2) {
			const float up = component(binding.up);
			const float down = component(binding.down);
			const float left = component(binding.left);
			const float right = component(binding.right);
			sample.value2 = { right - left, up - down };
			sample.hasVec2 = true;
			sample.value = std::max(std::abs(sample.value2.x), std::abs(sample.value2.y));
			sample.down = sample.value > 0.0f;
		}
		else if (binding.shape == BindingShape::Axis1) {
			const float positive = component(binding.positive);
			const float negative = component(binding.negative);
			sample.value = positive - negative;
			sample.down = std::abs(sample.value) > 0.0f;
		}
		else {
			sample = SampleResolvedPath(input, binding.path);
		}

		for (const auto& processor : processors) {
			const auto type = ToLower(processor.type);
			if (type == "deadzone") {
				if (sample.hasVec2) {
					const float len = std::sqrt(sample.value2.x * sample.value2.x + sample.value2.y * sample.value2.y);
					if (len < processor.min) {
						sample.value2 = {};
						sample.value = 0.0f;
						sample.down = false;
					}
				}
				else if (std::abs(sample.value) < processor.min) {
					sample.value = 0.0f;
					sample.down = false;
				}
			}
			else if (type == "invert") {
				sample.value = -sample.value;
				if (processor.invertX || !processor.invertY) {
					sample.value2.x = -sample.value2.x;
				}
				if (processor.invertY) {
					sample.value2.y = -sample.value2.y;
				}
			}
			else if (type == "scale") {
				sample.value *= processor.scale;
				sample.value2.x *= processor.scale;
				sample.value2.y *= processor.scale;
			}
			else if (type == "normalize" && sample.hasVec2) {
				const float len = std::sqrt(sample.value2.x * sample.value2.x + sample.value2.y * sample.value2.y);
				if (len > 0.0f) {
					sample.value2.x /= len;
					sample.value2.y /= len;
					sample.value = 1.0f;
				}
			}
			else if (type == "clamp") {
				sample.value = std::clamp(sample.value, processor.min, processor.max);
				sample.value2.x = std::clamp(sample.value2.x, processor.min, processor.max);
				sample.value2.y = std::clamp(sample.value2.y, processor.min, processor.max);
			}
		}
		return sample;
	}
}

InputActions::InputActions(InputManager& inputManager)
	: mInput(inputManager) { }

void InputActions::setConfig(InputConfig config, HapticPatterns patterns) {
	for (const auto& map : config.maps) {
		for (const auto& action : map.actions) {
			if (!action.hapticPattern.empty()) {
				const auto found = patterns.find(action.hapticPattern);
				if (found == patterns.end() || !found->second.durationMs() || action.hapticStrength != 0.f) {
					throw std::invalid_argument("Invalid or conflicting haptic pattern for " + map.name + "/" + action.name);
				}
			}
			if (!(action.hapticStrength >= 0 && action.hapticStrength <= 1) || !action.hapticDurationMs || action.hapticDurationMs > 60000) {
				throw std::invalid_argument("Invalid haptic settings for " + map.name + "/" + action.name);
			}
		}
	}
	mPatterns = std::move(patterns);
	mMaps.clear();
	for (auto& map : config.maps) {
		MapState state;
		state.desc = std::move(map);
		state.assetEnabled = state.desc.enabled;
		state.activeThisFrame = state.desc.enabled;
		mMaps[state.desc.name] = std::move(state);
	}
	rebuildActions();
}

void InputActions::setBindingOverrides(InputBindingOverrides overrides) {
	mBindingOverrides.clear();
	for (auto& entry : overrides.overrides) {
		mBindingOverrides[{ entry.map, entry.action, entry.bindingIndex }] = std::move(entry.binding);
	}
	rebuildActions();
}

InputBindingOverrides InputActions::getBindingOverrides() const {
	InputBindingOverrides payload;
	for (const auto& [key, binding] : mBindingOverrides) {
		payload.overrides.push_back({ key.map, key.action, key.bindingIndex, binding });
	}
	return payload;
}

void InputActions::enableMap(const std::string& name, bool enabled) {
	auto it = mMaps.find(name);
	if (it != mMaps.end()) {
		it->second.assetEnabled = enabled;
	}
}

void InputActions::prepareMaps(std::span<const std::reference_wrapper<const std::string>> activeMapNames) {
	for (auto& [name, map] : mMaps) {
		map.activeThisFrame = map.assetEnabled;
	}
	for (const auto activeMapName : activeMapNames) {
		if (auto it = mMaps.find(activeMapName.get()); it != mMaps.end()) {
			it->second.activeThisFrame = true;
		}
	}
}

void InputActions::resolve(std::chrono::duration<double> dt) {
	const float delta = static_cast<float>(dt.count());
	for (std::size_t actionIndex = 0; actionIndex < mActionRecords.size(); ++actionIndex) {
		auto& record = mActionRecords[actionIndex];
		auto& action = mActionStates[actionIndex];
		action.wasPressedThisFrame = false;
		action.wasReleasedThisFrame = false;
		action.phases.clear();
		action.source.reset();
		action.value = 0.0f;
		action.value2 = {};

		const auto mapIt = mMaps.find(record.mapName);
		if (
#ifdef OCULUS
			mInput.window().blocksActions() ||
#endif
			mapIt == mMaps.end() || !mapIt->second.activeThisFrame || record.desc == nullptr) {
			std::fill(action.holdTimes.begin(), action.holdTimes.end(), 0.f);
			if (action.isPressed) {
				action.isPressed = false;
				action.wasReleasedThisFrame = true;
				action.phases.push_back(InputPhase::Canceled);
			}
			continue;
		}

		if (action.holdTimes.size() != record.bindings.size()) {
			action.holdTimes.assign(record.bindings.size(), 0.0f);
			action.holdSources.resize(record.bindings.size());
		}

		bool anyDown = false;
		bool performed = false;
		bool canceled = false;
		float bestMag = -1.0f;
		for (std::size_t i = 0; i < record.bindings.size(); ++i) {
			const auto& binding = record.bindings[i];
			const auto& processors = i < record.bindingProcessors.size() ? record.bindingProcessors[i] : std::vector<InputProcessorDesc> {};
			const auto sample = SampleResolvedBinding(mInput, binding, processors);
			if (action.holdSources[i] != sample.source) {
				action.holdTimes[i] = 0;
				action.holdSources[i] = sample.source;
			}
			const auto interaction = ToLower(binding.interaction.empty() ? "press" : binding.interaction);
			if (sample.hasVec2 && sample.value > bestMag) {
				bestMag = sample.value;
				action.value2 = sample.value2;
				action.value = sample.value;
			}
			else if (!sample.hasVec2 && std::abs(sample.value) > bestMag) {
				bestMag = std::abs(sample.value);
				action.value = sample.value;
			}

			if (!performed && (sample.down || sample.pressedThisFrame)) {
				action.source = sample.source;
			}
			if (interaction == "hold") {
				if (sample.down) {
					action.holdTimes[i] += delta;
					anyDown = anyDown || action.holdTimes[i] >= binding.duration;
					if (action.holdTimes[i] >= binding.duration && action.holdTimes[i] - delta < binding.duration) {
						action.source = sample.source;
						performed = true;
					}
				}
				else {
					if (action.holdTimes[i] > 0.0f && action.holdTimes[i] < binding.duration) {
						canceled = true;
					}
					action.holdTimes[i] = 0.0f;
				}
			}
			else if (interaction == "tap") {
				if (sample.down) {
					action.holdTimes[i] += delta;
					if (action.holdTimes[i] > binding.maxDuration) {
						canceled = true;
					}
				}
				else if (sample.releasedThisFrame && action.holdTimes[i] > 0.0f && action.holdTimes[i] <= binding.maxDuration) {
					action.source = sample.source;
					performed = true;
					action.holdTimes[i] = 0.0f;
				}
				else {
					action.holdTimes[i] = 0.0f;
				}
			}
			else {
				anyDown = anyDown || sample.down;
				performed = performed || sample.pressedThisFrame;
				canceled = canceled || sample.releasedThisFrame;
			}
		}

		const bool wasPressed = action.isPressed;
		if (action.valueType == ActionValueType::Button) {
			action.isPressed = anyDown;
		}
		else {
			action.isPressed = std::abs(action.value) > 0.1f || (action.value2.x * action.value2.x + action.value2.y * action.value2.y) > 0.01f;
		}
		action.wasPressedThisFrame = performed || (!wasPressed && action.isPressed);
		action.wasReleasedThisFrame = canceled || (wasPressed && !action.isPressed);

		if (!wasPressed && action.isPressed) {
			action.phases.push_back(InputPhase::Started);
		}
		if (action.wasPressedThisFrame) {
			action.phases.push_back(InputPhase::Performed);
			if (action.source && record.pattern) {
				hapticPatternRequested.run(*action.source, *record.pattern);
			}
			else if (action.source && record.desc->hapticStrength > 0) {
				const auto strength = record.desc->hapticStrength;
				hapticRequested.run(*action.source, { strength, strength, record.desc->hapticDurationMs });
			}
		}
		if (action.wasReleasedThisFrame) {
			action.phases.push_back(InputPhase::Canceled);
		}

		for (auto phase : action.phases) {
			for (auto& callback : mCallbacks) {
				callback(record.id, record.name, phase);
			}
		}
	}
}

std::optional<HAPTICS::HapticTarget> InputActions::hapticSource(ActionId id) const {
	const auto* state = findActionState(id);
	return state ? state->source : std::nullopt;
}

void InputActions::subscribe(Callback callback) {
	mCallbacks.push_back(std::move(callback));
}

ActionId InputActions::findActionId(const std::string& action) const {
	const auto it = mActionIds.find(action);
	return it == mActionIds.end() ? InvalidActionId : it->second;
}

const std::string& InputActions::getActionName(ActionId id) const {
	if (id < mActionRecords.size()) {
		return mActionRecords[id].name;
	}
	static const std::string kEmpty;
	return kEmpty;
}

bool InputActions::isPressed(ActionId id) const {
	const auto* state = findActionState(id);
	return state && state->isPressed;
}

bool InputActions::wasPressedThisFrame(ActionId id) const {
	const auto* state = findActionState(id);
	return state && state->wasPressedThisFrame;
}

bool InputActions::wasReleasedThisFrame(ActionId id) const {
	const auto* state = findActionState(id);
	return state && state->wasReleasedThisFrame;
}

float InputActions::readValue(ActionId id) const {
	const auto* state = findActionState(id);
	return state ? state->value : 0.0f;
}

MATH::Vector2f InputActions::readValue2(ActionId id) const {
	const auto* state = findActionState(id);
	return state ? state->value2 : MATH::Vector2f {};
}

std::vector<InputPhase> InputActions::getPhasesThisFrame(ActionId id) const {
	const auto* state = findActionState(id);
	return state ? state->phases : std::vector<InputPhase> {};
}

bool InputActions::isPressed(const std::string& action) const {
	return isPressed(findActionId(action));
}

bool InputActions::wasPressedThisFrame(const std::string& action) const {
	return wasPressedThisFrame(findActionId(action));
}

bool InputActions::wasReleasedThisFrame(const std::string& action) const {
	return wasReleasedThisFrame(findActionId(action));
}

float InputActions::readValue(const std::string& action) const {
	return readValue(findActionId(action));
}

MATH::Vector2f InputActions::readValue2(const std::string& action) const {
	return readValue2(findActionId(action));
}

std::vector<InputPhase> InputActions::getPhasesThisFrame(const std::string& action) const {
	return getPhasesThisFrame(findActionId(action));
}

std::vector<std::string> InputActions::getActionNames(const std::string& mapName) const {
	std::vector<std::string> names;
	const auto it = mMaps.find(mapName);
	if (it == mMaps.end()) {
		return names;
	}
	for (const auto& action : it->second.desc.actions) {
		names.push_back(action.name);
	}
	return names;
}

std::vector<ActionId> InputActions::getActionIds(const std::string& mapName) const {
	std::vector<ActionId> ids;
	for (const auto& record : mActionRecords) {
		if (record.mapName == mapName) {
			ids.push_back(record.id);
		}
	}
	return ids;
}

const InputBindingDesc* InputActions::defaultBinding(const std::string& mapName, const std::string& actionName, std::size_t bindingIndex) const {
	const auto map = mMaps.find(mapName);
	if (map == mMaps.end()) {
		return nullptr;
	}
	for (const auto& action : map->second.desc.actions) {
		if (action.name == actionName && bindingIndex < action.bindings.size()) {
			return &action.bindings[bindingIndex];
		}
	}
	return nullptr;
}

bool InputActions::rebindBinding(const std::string& mapName, const std::string& actionName, std::size_t bindingIndex, InputBindingDesc binding) {
	mBindingOverrides[{ mapName, actionName, bindingIndex }] = std::move(binding);
	rebuildActions();
	return true;
}

bool InputActions::resetBinding(const std::string& mapName, const std::string& actionName, std::size_t bindingIndex) {
	mBindingOverrides.erase({ mapName, actionName, bindingIndex });
	rebuildActions();
	return true;
}

void InputActions::clearBindingOverrides() {
	mBindingOverrides.clear();
	rebuildActions();
}

void InputActions::rebuildActions() {
	std::vector<ActionState> previousStates;
	previousStates.swap(mActionStates);

	mActionRecords.clear();
	mActionStates.clear();
	mActionIds.clear();

	ActionId nextId = 0;
	for (const auto& [mapName, map] : mMaps) {
		for (const auto& action : map.desc.actions) {
			ActionRecord record;
			record.id = nextId++;
			record.name = action.name;
			record.mapName = mapName;
			record.desc = &action;
			if (!action.hapticPattern.empty()) {
				record.pattern = &mPatterns.at(action.hapticPattern);
			}

			const auto type = ToLower(action.type);
			const auto valueType = ToLower(action.valueType);
			if (type == "value" && (valueType == "vector2" || valueType == "vec2")) {
				record.valueType = ActionValueType::Vector2;
			}
			else if (type == "value") {
				record.valueType = ActionValueType::Float;
			}

			record.bindings.reserve(action.bindings.size());
			record.bindingProcessors.reserve(action.bindings.size());
			for (std::size_t bindingIndex = 0; bindingIndex < action.bindings.size(); ++bindingIndex) {
				const auto bindingDesc = bindingFor(record, bindingIndex);
				ResolvedBinding resolved;
				if (ResolveBinding(bindingDesc, resolved)) {
					record.bindings.push_back(resolved);
					record.bindingProcessors.push_back(bindingDesc.processors);
				}
			}

			const ActionId assignedId = record.id;
			mActionIds[record.name] = assignedId;
			mActionRecords.push_back(std::move(record));

			ActionState state;
			state.mapName = mapName;
			state.valueType = mActionRecords.back().valueType;
			if (assignedId < previousStates.size() && previousStates[assignedId].mapName == mapName) {
				state = previousStates[assignedId];
				state.valueType = mActionRecords.back().valueType;
			}
			state.holdTimes.assign(mActionRecords.back().bindings.size(), 0.0f);
			state.holdSources.assign(state.holdTimes.size(), std::nullopt);
			mActionStates.push_back(std::move(state));
		}
	}
}

InputBindingDesc InputActions::bindingFor(const ActionRecord& record, std::size_t bindingIndex) const {
	if (record.desc == nullptr || bindingIndex >= record.desc->bindings.size()) {
		return {};
	}
	const BindingOverrideKey key { record.mapName, record.name, bindingIndex };
	if (const auto it = mBindingOverrides.find(key); it != mBindingOverrides.end()) {
		return it->second;
	}
	return record.desc->bindings[bindingIndex];
}

const InputActions::ActionState* InputActions::findActionState(ActionId id) const {
	return id < mActionStates.size() ? &mActionStates[id] : nullptr;
}

InputActions::ActionState* InputActions::findActionState(ActionId id) {
	return id < mActionStates.size() ? &mActionStates[id] : nullptr;
}
}
