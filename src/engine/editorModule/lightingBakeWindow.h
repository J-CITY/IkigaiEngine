#pragma once
#ifdef USE_EDITOR
#include "editorWindow.h"
#include <memory>

namespace IKIGAI::EDITOR {
class LightingBakeWindow final : public EditorWindow {
public:
	LightingBakeWindow();
	~LightingBakeWindow() override;
	void draw() override;
	void update();
	void beginPreview();
	void endPreview() noexcept;
	void shutdown() noexcept;

private:
	struct State;
	std::unique_ptr<State> mState {};
};
}
#endif
