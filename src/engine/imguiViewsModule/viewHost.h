#pragma once
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "viewRenderer.h"
#include "viewStore.h"
#include <chrono>
#include <functional>
#include <future>
#include <map>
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
	void draw();
	void reload() {
		reloadRequested = true;
	}
	bool open(const std::string& path);
	void registerWidget(const std::string& name, std::function<void(const Node&, Controller&)> draw);
};
}
#endif
