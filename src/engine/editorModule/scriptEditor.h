#pragma once
#ifdef USE_EDITOR
#include "resourceDocument.h"
#include <memory>

namespace IKIGAI::EDITOR {
class ScriptEditor final : public ResourceEditor {
public:
	ScriptEditor();
	~ScriptEditor() override;
	void show();
	void open(std::string path);
	void draw();
	bool focused() const;
	bool debugging() const;
	void setPlaying(bool playing);
	bool takeSceneBreakpoint();
	void clearSceneBreakpoint();

private:
	struct State;
	std::unique_ptr<State> mState {};
	void replace(std::string path, std::string text, std::optional<std::string> original);
	void create(bool lua);
	void save(const std::string& path, SaveMode mode) override;
	void restored() override;
	void saved() override;
	std::string suggestedPath() const override;
	void syncBreakpoints();
	void drawToolbar();
	void drawDebugger();
};
}
#endif
