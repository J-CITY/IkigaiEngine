#include "viewHost.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "utilsModule/log/loggerDefine.h"
#include <set>
#include <stdexcept>
#include <utility>

namespace IKIGAI::UI {
namespace {
	struct WindowScope {
		~WindowScope() {
			ImGui::End();
		}
	};
	struct IdScope {
		explicit IdScope(const char* id) {
			ImGui::PushID(id);
		}
		~IdScope() {
			ImGui::PopID();
		}
	};
}
ViewHost::ViewHost(ListViews listViews, ViewStore::Reader read, ScanExecutor submit)
	: mListViews(std::move(listViews))
	, mRead(std::move(read))
	, mSubmit(std::move(submit)) { }

void ViewHost::registerWidget(const std::string& name, std::function<void(const Node&, Controller&)> draw) {
	if (name.empty() || !draw) {
		throw std::runtime_error("Custom widget needs a name and callback");
	}
	renderer.custom[name] = std::move(draw);
	store.customWidgets.insert(name);
	reload();
}
bool ViewHost::open(const std::string& path) {
	if (mExcludedViews.contains(path)) {
		return false;
	}
	mPending = {};
	store.reload(path, mRead, false);
	auto it = store.windows.find(path);
	if (it == store.windows.end() || !it->second.instance) {
		return false;
	}
	it->second.instance->open = true;
	return true;
}
void ViewHost::scan(const std::vector<std::string>& paths, const ViewStore::Reader& read, bool force) {
	std::set<std::string> discovered;
	for (const auto& path : paths) {
		if (mExcludedViews.contains(path)) {
			continue;
		}
		discovered.insert(path);
		const auto previousError = store.windows[path].error;
		store.reload(path, read, force);
		const auto& error = store.windows.at(path).error;
		if (!error.empty() && error != previousError) {
			LOG_ERROR << error;
			showManager = true;
		}
	}
	for (auto it = store.windows.begin(); it != store.windows.end();) {
		if (discovered.contains(it->first)) {
			++it;
			continue;
		}
		auto& instance = it->second.instance;
		if (instance && !instance->faulted) {
			try {
				instance->finishEdits(instance->definition.children);
			} catch (const std::exception& e) {
				LOG_ERROR << it->first << ": " << e.what();
			}
		}
		it = store.windows.erase(it);
	}
}
void ViewHost::pollSources(std::chrono::steady_clock::time_point now) {
	if (reloadRequested) {
		mPending = {};
	}
	else if (mPending.valid()) {
		if (mPending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
			const auto sources = mPending.get();
			scan(
				sources.paths,
				[&](const std::string& path) {
					const auto cached = sources.files.find(path);
					return cached == sources.files.end() ? mRead(path) : cached->second;
				},
				false);
		}
		return;
	}
	else if (now < nextScan) {
		return;
	}
	nextScan = now + std::chrono::seconds(1);
	if (reloadRequested || !mSubmit) {
		const bool force = std::exchange(reloadRequested, false);
		scan(mListViews(), mRead, force);
		return;
	}
	// Only immutable paths and file contents cross threads. Controllers, parsing
	// and editing transactions stay on the UI thread, including explicit reloads.
	std::set<std::string> scripts {};
	for (const auto& [path, entry] : store.windows) {
		if (!entry.attemptedScriptPath.empty()) {
			scripts.insert(entry.attemptedScriptPath);
		}
	}
	auto task = std::make_shared<std::packaged_task<Sources()>>([list = mListViews, read = mRead, scripts = std::move(scripts)] {
		Sources sources {};
		sources.paths = list();
		const auto cache = [&](const std::string& path) {
			try {
				sources.files.emplace(path, read(path));
			} catch (const std::exception&) {
				// Retry through ViewStore so it can retain the last good window and report the error.
			}
		};
		for (const auto& path : sources.paths) {
			cache(path);
		}
		for (const auto& path : scripts) {
			cache(path);
		}
		return sources;
	});
	auto pending = task->get_future();
	if (mSubmit([task] { (*task)(); })) {
		mPending = std::move(pending);
	}
}
void ViewHost::draw() {
	try {
		pollSources(std::chrono::steady_clock::now());
	} catch (const std::exception& e) {
		LOG_ERROR << "UI scan: " << e.what();
	}
	if (ImGui::IsKeyPressed(ImGuiKey_F8, false)) {
		showManager = !showManager;
	}
	if (showManager) {
		const bool visible = ImGui::Begin("UI Views", &showManager);
		WindowScope window;
		if (visible) {
			if (ImGui::Button("Reload views")) {
				reload();
			}
			for (auto& [path, entry] : store.windows) {
				IdScope id(path.c_str());
				if (entry.instance && mInlineViews.contains(path)) {
					ImGui::TextUnformatted(entry.instance->definition.title.c_str());
				}
				else if (entry.instance) {
					ImGui::Checkbox(entry.instance->definition.title.c_str(), &entry.instance->open);
				}
				else {
					ImGui::TextUnformatted(path.c_str());
				}
				if (!entry.error.empty()) {
					ImGui::TextWrapped("%s", entry.error.c_str());
				}
			}
		}
	}
	for (const auto& [path, entry] : store.windows) {
		if (!mManagedWindows.contains(path)) {
			drawWindow(path);
		}
	}
}

void ViewHost::manageWindow(const std::string& path) {
	mManagedWindows.insert(path);
}

void ViewHost::manageInlineView(const std::string& path) {
	manageWindow(path);
	mInlineViews.insert(path);
}

void ViewHost::excludeView(const std::string& path) {
	mExcludedViews.insert(path);
	reload();
}

bool ViewHost::drawWindow(const std::string& path) {
	const auto found = store.windows.find(path);
	if (found == store.windows.end() || !found->second.instance) {
		return false;
	}
	auto& entry = found->second;
	try {
		renderer.draw(*entry.instance, entry.error);
	} catch (const std::exception& e) {
		entry.error = path + ": " + e.what();
		entry.instance->faulted = true;
		LOG_ERROR << entry.error;
	}
	return true;
}

bool ViewHost::drawContents(const std::string& path) {
	const auto found = store.windows.find(path);
	if (found == store.windows.end() || !found->second.instance || found->second.instance->faulted) {
		return false;
	}
	auto& entry = found->second;
	IdScope id(path.c_str());
	try {
		renderer.drawContents(*entry.instance);
		return true;
	} catch (const std::exception& e) {
		entry.error = path + ": " + e.what();
		entry.instance->faulted = true;
		LOG_ERROR << entry.error;
		return false;
	}
}
}
#endif
