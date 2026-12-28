#pragma once

#if USE_CHEATS
#include "cheatRegistry.h"
#include <string_view>

namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::INPUT_SYSTEM {
class InputManager;
}
namespace IKIGAI::CHEATS {
class CheatRender final {
public:
	CheatRender(SCENE_SYSTEM::SceneManager& scenes, INPUT_SYSTEM::InputManager& input, UI::ViewHost* views);
	void draw();
	void drawMenu();
	void drawCategory(std::string_view category);
	[[nodiscard]] bool spineOpen() const;

private:
	Registry mRegistry;
	INPUT_SYSTEM::InputManager& mInput;
	UI::ViewHost* mViews = nullptr;
	bool mOpen = false;
	std::string mSearch {};
	std::string mError {};
	void setOpen(bool open);
	void change(const Command& command, Value value);
	void drawControl(const Command& command, State state, bool menu);
	bool drawCommands(bool menu);
	void drawPanel();
};
}
#endif
