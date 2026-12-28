#pragma once
#ifdef USE_EDITOR
#include "renderModule/backends/interface/resourceStruct.h"
#include "resourceDocument.h"
#include <functional>
#include <memory>

namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::RENDER {
class MaterialInterface;
class Renderer;
}
namespace IKIGAI::EDITOR {
class MaterialEditor final : public ResourceEditor {
public:
	std::function<void(std::string)> openShader {};
	const RENDER::MaterialResource& draft() const;
	void registerView(UI::ViewHost& host);
	void draw();
	void show();
	void open(std::string path, std::shared_ptr<RENDER::MaterialInterface> material = {});
	void newMaterial();
	void apply();
	void reload();
	void saveChild();
	void close();
	void drawProperties();
	void drawPreview();
	void beginFrame();
	void renderPreview(RENDER::Renderer& renderer);
	bool focused() const;
	void drawToolbar();

private:
	friend class ShaderPreview;
	void save(const std::string& path, SaveMode mode) override;
	std::string suggestedPath() const override;
	void restored() override;
	void saved() override;
	void load(const std::string& path, std::shared_ptr<RENDER::MaterialInterface> material);
	void checkParent() const;
	void checkShader();
	void publish(const std::shared_ptr<RENDER::MaterialInterface>& replacement);
	std::string title() const;
	UI::ViewHost* mHost = nullptr;
	bool mVisible = false;
	std::shared_ptr<RENDER::MaterialInterface> mLive {};
	std::shared_ptr<RENDER::MaterialInterface> mReplacement {};
	RENDER::MaterialResource mDraft {};
	RENDER::MaterialResource mParent {};
	std::string mInput {};
	std::string mCheckedShader {};
	std::string mShaderError {};
	bool mLayers = false;
	struct Preview;
	std::shared_ptr<Preview> mPreview {};
	bool mPreviewRequested = false;
	int mShape = 0;
	float mYaw = 0.45f;
	float mPitch = 0.25f;
	float mZoom = 1.f;
};
}
#endif
