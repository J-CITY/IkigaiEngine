#pragma once
#include "mathModule/math.h"
#include <memory>

namespace IKIGAI::RENDER {
class Renderer;
class TextureInterface;
}
namespace IKIGAI::UI {
class ViewHost;
}

namespace IKIGAI::CORE {
struct EditorFrame {
	bool viewportMode = false;
	std::shared_ptr<RENDER::TextureInterface> viewportTexture {};
};

struct EditorFrameResult {
	MATH::Vector2i viewportSize {};
	bool toggleMode = false;
	bool confirmClose = false;
};

class EditorFrontend {
public:
	virtual ~EditorFrontend() = default;
	virtual void beginShutdown() noexcept { }
	virtual EditorFrameResult draw(const EditorFrame& frame) = 0;
	virtual bool deferClose() {
		return false;
	}
	virtual void beginFrame(bool) { }
	virtual void renderPreviews(RENDER::Renderer&) { }
	virtual void registerViews(UI::ViewHost&) { }
};
}
