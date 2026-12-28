#pragma once
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "viewRenderer.h"
#include "viewStore.h"
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace IKIGAI::UI {
class ViewHost {
public:
	using ListViews = std::function<std::vector<std::string>()>;
	using ScanExecutor = std::function<bool(std::function<void()>)>;

private:
	ListViews mListViews;
	ViewStore::Reader mRead;
	std::chrono::steady_clock::time_point nextScan;
	bool reloadRequested = true;
	bool showManager = false;
	ViewRenderer renderer;
	std::set<std::string> mManagedWindows;
	std::set<std::string> mInlineViews;
	std::set<std::string> mExcludedViews;
	struct Sources {
		std::vector<std::string> paths {};
		std::map<std::string, std::string> files {};
	};
	ScanExecutor mSubmit {};
	std::future<Sources> mPending {};
	void pollSources(std::chrono::steady_clock::time_point now);
	void scan(const std::vector<std::string>& paths, const ViewStore::Reader& read, bool force);

public:
	ViewStore store;
	// Optional worker for periodic IO. The host owns the lifetime of the readers.
	ViewHost(ListViews listViews, ViewStore::Reader read, ScanExecutor submit = {});
	enum class Mode { Default, Runtime };
	void draw(Mode mode = Mode::Default);
	// Managed windows participate in scanning, reload and UI Views, but their owner
	// chooses when to draw them (after scene selection and docking are ready).
	void manageWindow(const std::string& path);
	void manageInlineView(const std::string& path);
	void excludeView(const std::string& path);
	bool drawWindow(const std::string& path);
	// Render managed content inside an existing native toolbar or panel.
	bool drawContents(const std::string& path);
	void reload() {
		reloadRequested = true;
	}
	bool open(const std::string& path);
	void registerWidget(const std::string& name, std::function<void(const Node&, Controller&)> draw, std::string controller = {});
};
}
#endif
