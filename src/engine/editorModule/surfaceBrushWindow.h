#pragma once
#include "editorWindow.h"
#ifdef USE_EDITOR
#include <memory>
namespace IKIGAI::EDITOR {
class MenuBar;
class SurfaceBrushWindow : public EditorWindow {
public:
	explicit SurfaceBrushWindow(MenuBar& menu);
	~SurfaceBrushWindow() override;
	void draw() override;
	bool isPainting() const;

private:
	MenuBar& mMenu;
	struct State;
	std::unique_ptr<State> mState;
};
}
#endif
