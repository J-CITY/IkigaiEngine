#pragma once
#include "fileBrowser.h"
#ifdef USE_EDITOR
#include "coreModule/core/editorFrontend.h"
#include <functional>
#include <map>
#include <vector>

#include "commandHistory.h"
#include "editorWindow.h"
#include <memory>
#include <string>

struct ImGuiViewport;

namespace IKIGAI {
namespace RENDER {
	class TextureInterface;
	class MaterialInterface;
}
}

namespace IKIGAI {
namespace ECS {
	class Object;
}
}

namespace IKIGAI::EDITOR {
class EditorRender : public CORE::EditorFrontend {
public:
	struct GlobalState {
		// The last selected object remains the primary target for single-object tools.
		std::shared_ptr<ECS::Object> mSelectObject;
		std::vector<int> mSelection;
		int mSelectionAnchor = -1;
		bool mSceneEditing = false;
		bool mViewportMode = false;
		bool mViewportHovered = false;
		bool mViewportFocused = false;
		MATH::Vector2f mViewportOrigin {};
		MATH::Vector2f mViewportExtent {};
		MATH::Vector2i mViewportPixels {};
		ImGuiViewport* mViewportPlatform = nullptr;
		std::shared_ptr<RENDER::MaterialInterface> mSelectMaterial;

		std::string mDndStringPayload;

		std::map<std::string, bool> mPopupStates;
		std::function<void(std::string)> mFileChooserCb;
		std::function<std::string()> mFileFormatsCb;

		std::unordered_map<std::string, std::shared_ptr<RENDER::TextureInterface>> mTextureCache;

		std::string mResPath;
		File::FileType mResType;
		CommandHistory mCommandHistory;
	};
	static GlobalState GlobalState;

	struct Internal;

	EditorRender();

	std::unique_ptr<Internal> mData;

	~EditorRender() override;
	void beginShutdown() noexcept override;
	bool deferClose() override;
	void beginFrame(bool viewportMode) override;
	void applyShaderEdits(RENDER::Renderer& renderer, RENDER::GameRendererInterface& game) override;
	void renderPreviews(RENDER::Renderer& renderer) override;
	void endScenePreview() noexcept override;
	void registerViews(UI::ViewHost& host) override;
	CORE::EditorFrameResult draw(const CORE::EditorFrame& frame) override;
	void drawGameViewport(const CORE::EditorFrame& frame, CORE::EditorFrameResult& result);
	void drawToolbar(bool viewportMode, CORE::EditorFrameResult& result);
	void drawPlayControls();
	void openSurfaceBrushes();
	void drawPopup();
};

inline struct EditorRender::GlobalState EditorRender::GlobalState;
}
#endif
