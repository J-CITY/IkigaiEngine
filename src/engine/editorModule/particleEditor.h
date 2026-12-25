#pragma once
#ifdef USE_EDITOR
#include "resourceDocument.h"
#include <memory>

namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::RENDER {
class Renderer;
}
namespace IKIGAI::EDITOR {
class ParticleEditor final : public ResourceEditor {
public:
	ParticleEditor();
	~ParticleEditor() override;
	void registerView(UI::ViewHost& host);
	void show();
	void open(std::string path);
	void newEffect(bool spatial);
	void reload();
	void apply();
	void close();
	bool focused() const;
	void beginFrame();
	void draw();
	void drawToolbar();
	void drawProperties();
	void drawPreview();
	void renderPreview(RENDER::Renderer& renderer);

private:
	struct State;
	std::unique_ptr<State> mState;
	void save(const std::string& path, SaveMode mode) override;
	void restored() override;
	void saved() override;
	std::string suggestedPath() const override;
};
}
#endif
