#pragma once

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/view.h"
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
class AnimationGraphEditorBase : public UI::Controller {
public:
	void undo();
	void redo();

protected:
	using Json = nlohmann::json;
	bool hasDocument() const;
	void beginDocument(std::string path, Json document);
	void record(Json next);
	virtual void onDocumentChanged() { }

	std::string mPath;
	std::string mStatus;
	std::vector<Json> mHistory;
	size_t mHistoryIndex = 0;
	Json mSavedDocument;
};
}
#endif
