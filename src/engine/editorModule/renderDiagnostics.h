#pragma once
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include <memory>
namespace IKIGAI::UI {
class Controller;
class ViewHost;
}
namespace IKIGAI::EDITOR {
class RenderDiagnostics {
public:
	void registerViews(UI::ViewHost& host);
	void draw();
	void showPassInspector();
	void showFrameDebugger();

private:
	UI::ViewHost* mHost = nullptr;
	std::shared_ptr<UI::Controller> mController;
};
}
#endif
