#pragma once
#include "mathModule/math.h"
#include <memory>

namespace IKIGAI::RENDER {
class Renderer;
class GameRendererInterface;
class TextureInterface;
}
namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::CHEATS {
class CheatRender;
}

namespace IKIGAI::CORE {
struct EditorFrame {
	bool viewportMode = false;
	std::shared_ptr<RENDER::TextureInterface> viewportTexture {};
	CHEATS::CheatRender* cheats = nullptr;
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
	virtual void applyShaderEdits(RENDER::Renderer&, RENDER::GameRendererInterface&) { }
	virtual void renderPreviews(RENDER::Renderer&) { }
	virtual void endScenePreview() noexcept { }
	virtual void registerViews(UI::ViewHost&) { }
};
}
