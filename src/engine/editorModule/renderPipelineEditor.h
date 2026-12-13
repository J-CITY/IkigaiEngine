#pragma once

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/view.h"
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
class RenderPipelineEditor final : public UI::Controller {
public:
	RenderPipelineEditor();
	bool openResource(const std::string& path);
	void openPath();
	void reload();
	void save();
	void validate();
	void undo();
	void redo();
	void drawSections();
	void drawDetails();
	void drawSchedule();

private:
	using Json = nlohmann::json;
	[[nodiscard]] bool hasDocument() const;
	[[nodiscard]] const Json& document() const;
	void record(Json next);
	void select(const std::string& section, std::optional<size_t> index = {});
	void syncSelection();
	[[nodiscard]] Json* selectedValue(Json& document) const;
	[[nodiscard]] const Json* selectedValue(const Json& document) const;
	void validateDocument(const Json& document);
	std::string mPath;
	std::filesystem::file_time_type mWriteTime {};
	std::string mPathInput;
	std::string mStatus = "Open a pipeline from File Browser or enter a /renderPipeline/... path";
	std::string mSection;
	std::optional<size_t> mIndex;
	std::string mEditText;
	std::vector<Json> mHistory;
	size_t mHistoryIndex = 0;
	Json mSavedDocument;
	std::vector<std::string> mSchedule;
};
}
#endif
