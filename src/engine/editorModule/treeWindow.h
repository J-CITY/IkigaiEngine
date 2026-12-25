#pragma once
#include "editorWindow.h"
#ifdef USE_EDITOR
#include <cstdint>
#include <memory>
#include <string>

namespace IKIGAI::EDITOR {
class TreeWindow : public EditorWindow {

public:
	virtual ~TreeWindow() override = default;
	void draw() override;
	void drawContents();
	void createRoot();
	std::string query;

private:
	std::string mPreviousQuery;
	int mSearchType = 0;
	std::weak_ptr<void> mLifetime;
	uint64_t mSearchRevision = 0;
};
}
#endif
