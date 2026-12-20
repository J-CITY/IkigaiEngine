#pragma once

#include "inputControlPath.h"
#include "inputManager.h"
#include "windowModule/haptics/hapticPattern.h"
#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <mathModule/math.h>
#include <reflectionModule/reflection.h>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace IKIGAI::INPUT_SYSTEM {
inline constexpr const char* InputResourceExtension = ".input";

using ActionId = std::uint32_t;
inline constexpr ActionId InvalidActionId = std::numeric_limits<ActionId>::max();

enum class InputPhase { Started, Performed, Canceled };

enum class ActionValueType { Button, Float, Vector2 };

struct InputProcessorDesc {
	std::string type;
	float min = 0.0f;
	float max = 1.0f;
	float scale = 1.0f;
	bool invertX = false;
	bool invertY = false;

	template <class Context> constexpr static auto serde(Context& context, InputProcessorDesc& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&InputProcessorDesc::type, "type", default_ { std::string {} })
			.field(&InputProcessorDesc::min, "min", default_ { 0.0f })
			.field(&InputProcessorDesc::max, "max", default_ { 1.0f })
			.field(&InputProcessorDesc::scale, "scale", default_ { 1.0f })
			.field(&InputProcessorDesc::invertX, "invertX", default_ { false })
			.field(&InputProcessorDesc::invertY, "invertY", default_ { false });
	}

	static auto GetMembers() {
		return std::tuple {
			UTILS::MakeMemberInfo("type", &InputProcessorDesc::type),
			UTILS::MakeMemberInfo("min", &InputProcessorDesc::min),
			UTILS::MakeMemberInfo("max", &InputProcessorDesc::max),
			UTILS::MakeMemberInfo("scale", &InputProcessorDesc::scale),
			UTILS::MakeMemberInfo("invertX", &InputProcessorDesc::invertX),
			UTILS::MakeMemberInfo("invertY", &InputProcessorDesc::invertY),
		};
	}
};

struct InputBindingDesc {
	std::string path;
	std::string composite;
	std::string up;
	std::string down;
	std::string left;
	std::string right;
	std::string positive;
	std::string negative;
	std::string interaction = "Press";
	float duration = 0.4f;
	float maxDuration = 0.2f;
	std::vector<InputProcessorDesc> processors;

	template <class Context> constexpr static auto serde(Context& context, InputBindingDesc& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&InputBindingDesc::path, "path", default_ { std::string {} })
			.field(&InputBindingDesc::composite, "composite", default_ { std::string {} })
			.field(&InputBindingDesc::up, "up", default_ { std::string {} })
			.field(&InputBindingDesc::down, "down", default_ { std::string {} })
			.field(&InputBindingDesc::left, "left", default_ { std::string {} })
			.field(&InputBindingDesc::right, "right", default_ { std::string {} })
			.field(&InputBindingDesc::positive, "positive", default_ { std::string {} })
			.field(&InputBindingDesc::negative, "negative", default_ { std::string {} })
			.field(&InputBindingDesc::interaction, "interaction", default_ { std::string { "Press" } })
			.field(&InputBindingDesc::duration, "duration", default_ { 0.4f })
			.field(&InputBindingDesc::maxDuration, "maxDuration", default_ { 0.2f })
			.field(&InputBindingDesc::processors, "processors", default_ { std::vector<InputProcessorDesc> {} });
	}

	static auto GetMembers() {
		return std::tuple {
			UTILS::MakeMemberInfo("path", &InputBindingDesc::path),
			UTILS::MakeMemberInfo("composite", &InputBindingDesc::composite),
			UTILS::MakeMemberInfo("up", &InputBindingDesc::up),
			UTILS::MakeMemberInfo("down", &InputBindingDesc::down),
			UTILS::MakeMemberInfo("left", &InputBindingDesc::left),
			UTILS::MakeMemberInfo("right", &InputBindingDesc::right),
			UTILS::MakeMemberInfo("positive", &InputBindingDesc::positive),
			UTILS::MakeMemberInfo("negative", &InputBindingDesc::negative),
			UTILS::MakeMemberInfo("interaction", &InputBindingDesc::interaction),
			UTILS::MakeMemberInfo("duration", &InputBindingDesc::duration),
			UTILS::MakeMemberInfo("maxDuration", &InputBindingDesc::maxDuration),
			UTILS::MakeMemberInfo("processors", &InputBindingDesc::processors),
		};
	}
};

struct InputActionDesc {
	std::string name;
	std::string type = "Button";
	std::string valueType;
	std::vector<InputBindingDesc> bindings;
	float hapticStrength = 0.f;
	unsigned hapticDurationMs = 40;
	std::string hapticPattern;

	template <class Context> constexpr static auto serde(Context& context, InputActionDesc& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&InputActionDesc::name, "name", default_ { std::string {} })
			.field(&InputActionDesc::type, "type", default_ { std::string { "Button" } })
			.field(&InputActionDesc::valueType, "valueType", default_ { std::string {} })
			.field(&InputActionDesc::hapticStrength, "hapticStrength", default_ { 0.f })
			.field(&InputActionDesc::hapticDurationMs, "hapticDurationMs", default_ { 40u })
			.field(&InputActionDesc::hapticPattern, "hapticPattern", default_ { std::string {} })
			.field(&InputActionDesc::bindings, "bindings", default_ { std::vector<InputBindingDesc> {} });
	}

	static auto GetMembers() {
		return std::tuple {
			UTILS::MakeMemberInfo("name", &InputActionDesc::name),
			UTILS::MakeMemberInfo("type", &InputActionDesc::type),
			UTILS::MakeMemberInfo("valueType", &InputActionDesc::valueType),
			UTILS::MakeMemberInfo("bindings", &InputActionDesc::bindings),
			UTILS::MakeMemberInfo("hapticStrength", &InputActionDesc::hapticStrength),
			UTILS::MakeMemberInfo("hapticDurationMs", &InputActionDesc::hapticDurationMs),
			UTILS::MakeMemberInfo("hapticPattern", &InputActionDesc::hapticPattern),
		};
	}
};

struct InputMapDesc {
	std::string name;
	bool enabled = true;
	std::vector<InputActionDesc> actions;

	template <class Context> constexpr static auto serde(Context& context, InputMapDesc& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&InputMapDesc::name, "name", default_ { std::string {} })
			.field(&InputMapDesc::enabled, "enabled", default_ { true })
			.field(&InputMapDesc::actions, "actions", default_ { std::vector<InputActionDesc> {} });
	}

	static auto GetMembers() {
		return std::tuple {
			UTILS::MakeMemberInfo("name", &InputMapDesc::name),
			UTILS::MakeMemberInfo("enabled", &InputMapDesc::enabled),
			UTILS::MakeMemberInfo("actions", &InputMapDesc::actions),
		};
	}
};

struct InputConfig {
	std::vector<InputMapDesc> maps;

	template <class Context> constexpr static auto serde(Context& context, InputConfig& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value).field(&InputConfig::maps, "maps", default_ { std::vector<InputMapDesc> {} });
	}

	static auto GetMembers() {
		return std::tuple {
			UTILS::MakeMemberInfo("maps", &InputConfig::maps),
		};
	}
};

struct InputBindingOverrideEntry {
	std::string map;
	std::string action;
	std::size_t bindingIndex = 0;
	InputBindingDesc binding;

	template <class Context> constexpr static auto serde(Context& context, InputBindingOverrideEntry& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&InputBindingOverrideEntry::map, "map")
			.field(&InputBindingOverrideEntry::action, "action")
			.field(&InputBindingOverrideEntry::bindingIndex, "bindingIndex", default_ { std::size_t { 0 } })
			.field(&InputBindingOverrideEntry::binding, "binding");
	}
};

struct InputBindingOverrides {
	std::vector<InputBindingOverrideEntry> overrides;

	template <class Context> constexpr static auto serde(Context& context, InputBindingOverrides& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&InputBindingOverrides::overrides, "overrides", default_ { std::vector<InputBindingOverrideEntry> {} });
	}
};

class InputActions {
public:
	using Callback = std::function<void(ActionId actionId, const std::string& actionName, InputPhase phase)>;

	explicit InputActions(InputManager& inputManager);
	EVENT::Event<HAPTICS::HapticTarget, HAPTICS::HapticPulse> hapticRequested;
	EVENT::Event<HAPTICS::HapticTarget, const HAPTICS::HapticPattern&> hapticPatternRequested;

	using HapticPatterns = std::unordered_map<std::string, HAPTICS::HapticPattern>;
	void setConfig(InputConfig config, HapticPatterns patterns = {});
	void setBindingOverrides(InputBindingOverrides overrides);
	[[nodiscard]] InputBindingOverrides getBindingOverrides() const;
	void enableMap(const std::string& name, bool enabled);
	void prepareMaps(std::span<const std::reference_wrapper<const std::string>> activeMapNames);
	void resolve(std::chrono::duration<double> dt);
	void subscribe(Callback callback);
	std::optional<HAPTICS::HapticTarget> hapticSource(ActionId id) const;

	[[nodiscard]] ActionId findActionId(const std::string& action) const;
	[[nodiscard]] const std::string& getActionName(ActionId id) const;

	[[nodiscard]] bool isPressed(ActionId id) const;
	[[nodiscard]] bool wasPressedThisFrame(ActionId id) const;
	[[nodiscard]] bool wasReleasedThisFrame(ActionId id) const;
	[[nodiscard]] float readValue(ActionId id) const;
	[[nodiscard]] MATH::Vector2f readValue2(ActionId id) const;
	[[nodiscard]] std::vector<InputPhase> getPhasesThisFrame(ActionId id) const;

	[[nodiscard]] bool isPressed(const std::string& action) const;
	[[nodiscard]] bool wasPressedThisFrame(const std::string& action) const;
	[[nodiscard]] bool wasReleasedThisFrame(const std::string& action) const;
	[[nodiscard]] float readValue(const std::string& action) const;
	[[nodiscard]] MATH::Vector2f readValue2(const std::string& action) const;
	[[nodiscard]] std::vector<InputPhase> getPhasesThisFrame(const std::string& action) const;
	[[nodiscard]] std::vector<std::string> getActionNames(const std::string& mapName) const;
	[[nodiscard]] std::vector<ActionId> getActionIds(const std::string& mapName) const;

	[[nodiscard]] const InputBindingDesc* defaultBinding(const std::string& mapName, const std::string& actionName, std::size_t bindingIndex) const;
	bool rebindBinding(const std::string& mapName, const std::string& actionName, std::size_t bindingIndex, InputBindingDesc binding);
	bool resetBinding(const std::string& mapName, const std::string& actionName, std::size_t bindingIndex);
	void clearBindingOverrides();

private:
	struct ActionState {
		ActionValueType valueType = ActionValueType::Button;
		std::string mapName;
		bool isPressed = false;
		bool wasPressedThisFrame = false;
		bool wasReleasedThisFrame = false;
		float value = 0.0f;
		MATH::Vector2f value2;
		std::vector<InputPhase> phases;
		std::vector<float> holdTimes;
		std::vector<std::optional<HAPTICS::HapticTarget>> holdSources;
		std::optional<HAPTICS::HapticTarget> source;
	};

	struct ActionRecord {
		ActionId id = InvalidActionId;
		std::string name;
		std::string mapName;
		const InputActionDesc* desc = nullptr;
		const HAPTICS::HapticPattern* pattern = nullptr;
		ActionValueType valueType = ActionValueType::Button;
		std::vector<ResolvedBinding> bindings;
		std::vector<std::vector<InputProcessorDesc>> bindingProcessors;
	};

	struct MapState {
		InputMapDesc desc;
		bool assetEnabled = true;
		bool activeThisFrame = true;
	};

	struct BindingOverrideKey {
		std::string map;
		std::string action;
		std::size_t bindingIndex = 0;
		bool operator==(const BindingOverrideKey& other) const {
			return map == other.map && action == other.action && bindingIndex == other.bindingIndex;
		}
	};

	struct BindingOverrideKeyHash {
		std::size_t operator()(const BindingOverrideKey& key) const {
			return std::hash<std::string> {}(key.map) ^ (std::hash<std::string> {}(key.action) << 1)
				^ (std::hash<std::size_t> {}(key.bindingIndex) << 2);
		}
	};

	InputManager& mInput;
	HapticPatterns mPatterns;
	std::unordered_map<std::string, MapState> mMaps;
	std::vector<ActionRecord> mActionRecords;
	std::vector<ActionState> mActionStates;
	std::unordered_map<std::string, ActionId> mActionIds;
	std::unordered_map<BindingOverrideKey, InputBindingDesc, BindingOverrideKeyHash> mBindingOverrides;
	std::vector<Callback> mCallbacks;

	void rebuildActions();
	InputBindingDesc bindingFor(const ActionRecord& record, std::size_t bindingIndex) const;
	const ActionState* findActionState(ActionId id) const;
	ActionState* findActionState(ActionId id);
};

}
