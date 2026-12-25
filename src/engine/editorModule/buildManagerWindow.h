#pragma once

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include <memory>
#include <string>

namespace IKIGAI::UI {
class ViewHost;
}

namespace IKIGAI::EDITOR {
class BuildManagerWindow {
public:
	BuildManagerWindow();
	~BuildManagerWindow();

	void registerView(UI::ViewHost& host);
	void poll();
	void draw();
	void show();
	void inspectAsset(std::string vfsPath);

private:
	struct State;
	std::unique_ptr<State> mState;
};
}
#endif
