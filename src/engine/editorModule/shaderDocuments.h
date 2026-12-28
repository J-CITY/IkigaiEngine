#pragma once
#ifdef USE_EDITOR
#include "resourceDocument.h"
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace IKIGAI::EDITOR {
class ShaderDocuments {
public:
	ShaderDocuments();
	~ShaderDocuments();

	void open(std::string path, int line = 0);
	void draw();
	void poll();
	void dispatch(ResourceAction action);
	bool busy() const;
	bool dirty() const;
	void requestClose(std::function<void()> action);
	std::string activePath() const;
	std::unordered_map<std::string, std::string> buffers() const;
	std::vector<std::string> changedSources() const;
	void applied(const std::unordered_set<std::string>& sources);
	std::function<void(const std::string& path, const std::string& bytes)> beforeSave {};

private:
	struct Tab;
	std::vector<std::unique_ptr<Tab>> mTabs;
	// Save and Apply are independent. Keep track across Undo, Reload and tab closure.
	std::unordered_set<std::string> mOutOfSync {};
	Tab* mActive = nullptr;
	std::function<void()> mContinueClose {};
	bool mSelectActive = false;
	bool mHandledHistoryKey = false;
};
}
#endif
