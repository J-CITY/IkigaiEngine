#pragma once
#if USE_CHEATS
#include "coreModule/core/spineInspector.h"
#include "imgui.h"
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace IKIGAI::SCENE_SYSTEM {
class SceneManager;
}
namespace IKIGAI::UI {
class ViewStore;
}
namespace IKIGAI::CHEATS {
using Scene = SCENE_SYSTEM::Scene;
using Value = std::variant<bool, float, int>;
enum class Kind { Toggle, Strength, Choice };
struct State {
	Value value;
	bool enabled = true;
	std::vector<std::string> choices {};
};
struct Command {
	std::string id;
	std::string category;
	std::string title;
	Kind kind;
	std::function<std::optional<State>(Scene&)> read;
	std::function<void(Scene&, const Value&)> write;
	ImGuiKey shortcut = ImGuiKey_None;
};

class Registry final {
public:
	explicit Registry(SCENE_SYSTEM::SceneManager& scenes);
	Registry(const Registry&) = delete;
	Registry& operator=(const Registry&) = delete;
	void add(Command command);
	[[nodiscard]] const std::vector<Command>& commands() const;
	[[nodiscard]] std::optional<State> read(const Command& command) const;
	void set(const Command& command, const Value& value);
	[[nodiscard]] Scene* scene() const;
	UI::SpineInspector spine {};
#if USE_JSON_VIEWS
	void registerHost(UI::ViewStore& store);
#endif
private:
	SCENE_SYSTEM::SceneManager& mScenes;
	std::vector<Command> mCommands {};
};
void RegisterVehicleCheats(Registry& registry);
}
#endif
