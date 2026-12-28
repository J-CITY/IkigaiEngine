#include "viewHost.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "utilsModule/log/loggerDefine.h"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace IKIGAI::UI {
namespace {
	void placeScriptWindow(const ViewDefinition& definition, int index) {
		// Start at the right edge, away from the default camera tools. ImGui owns subsequent moves.
		const auto& viewport = *ImGui::GetMainViewport();
		const auto [width, height] = definition.initialSize;
		constexpr float gap = 12.f;
		const float top = std::clamp(viewport.WorkSize.y - height, 0.f, 60.f);
		const int rows = std::max(1, int((viewport.WorkSize.y - top) / (height + gap)));
		const float x = std::max(0.f, viewport.WorkSize.x - (index / rows + 1) * (width + gap));
		const float y = top + (index % rows) * (height + gap);
		ImGui::SetNextWindowPos({ viewport.WorkPos.x + x, viewport.WorkPos.y + y }, ImGuiCond_FirstUseEver);
	}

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
	void reportDrawFailure(ViewStore::Entry& entry, const std::string& path, const std::exception& error) {
		entry.error = path + ": " + error.what();
		if (entry.previous) {
			entry.instance = std::move(entry.previous);
		}
		else {
			entry.instance->faulted = true;
		}
		LOG_ERROR << entry.error;
	}
}
ViewHost::ViewHost(ListViews listViews, ViewStore::Reader read, ScanExecutor submit)
	: mListViews(std::move(listViews))
	, mRead(std::move(read))
	, mSubmit(std::move(submit)) { }

void ViewHost::registerWidget(const std::string& name, std::function<void(const Node&, Controller&)> draw, std::string controller) {
	if (name.empty() || !draw) {
		throw std::runtime_error("Custom widget needs a name and callback");
	}
	renderer.custom[name] = std::move(draw);
	store.customWidgets[name].controller = std::move(controller);
	reload();
}
bool ViewHost::open(const std::string& path) {
	if (mExcludedViews.contains(path)) {
		return false;
	}
	mPending = {};
	store.reload(path, mRead, false);
	auto it = store.windows.find(path);
	if (it == store.windows.end() || !it->second.instance || it->second.instance->definition.cheatPanel) {
		return false;
	}
	it->second.instance->open = true;
	return true;
}
void ViewHost::scan(const std::vector<std::string>& paths, const ViewStore::Reader& read, bool force) {
	// Release removed windows first so a renamed file can reclaim its stable ID in this scan.
	std::set<std::string> discovered(paths.begin(), paths.end());
	for (const auto& path : mExcludedViews) {
		discovered.erase(path);
	}
	bool removed = false;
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
		removed = true;
	}
	for (const auto& path : discovered) {
		const auto previousError = store.windows[path].error;
		store.reload(path, read, force || (removed && !previousError.empty()));
		const auto& error = store.windows.at(path).error;
		if (!error.empty() && error != previousError) {
			LOG_ERROR << error;
			showManager = true;
		}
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
	struct Dependency {
		std::string descriptor;
		std::string script;
	};
	std::map<std::string, Dependency> scripts;
	for (const auto& [path, entry] : store.windows) {
		if (!entry.attemptedScriptPath.empty()) {
			scripts.emplace(path, Dependency { entry.attemptedSource, entry.attemptedScriptPath });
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
			// A new descriptor may change its scope. Have the UI thread check it before reading dependencies.
			const auto descriptor = sources.files.find(path);
			const auto previous = scripts.find(path);
			if (descriptor != sources.files.end() && previous != scripts.end() && descriptor->second == previous->second.descriptor
				&& !sources.files.contains(previous->second.script)) {
				cache(previous->second.script);
			}
		}
		return sources;
	});
	auto pending = task->get_future();
	if (mSubmit([task] { (*task)(); })) {
		mPending = std::move(pending);
	}
}
void ViewHost::draw(Mode mode) {
	try {
		pollSources(std::chrono::steady_clock::now());
	} catch (const std::exception& e) {
		LOG_ERROR << "UI scan: " << e.what();
	}
	const auto visibleInMode = [mode](const ViewStore::Entry& entry) {
		if (entry.unavailable || !entry.instance || mode == Mode::Default) {
			return !entry.unavailable;
		}
		const auto scope = entry.instance->definition.scope;
		return scope == ViewScope::Cheats || (scope == ViewScope::Shared && entry.instance->scripted);
	};
	// Keep F8 available to the arena in both standalone and Play.
	const auto managerKey = store.editorAvailable && mode == Mode::Default ? ImGuiKey_F8 : ImGuiKey_F6;
	if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(managerKey, false)) {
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
				if (!visibleInMode(entry)) {
					continue;
				}
				if (entry.instance && entry.instance->definition.cheatPanel) {
					if (!entry.error.empty()) {
						ImGui::TextWrapped("%s", entry.error.c_str());
					}
					continue;
				}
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
	int scriptIndex = 0;
	for (const auto& [path, entry] : store.windows) {
		if (entry.instance && !entry.instance->definition.cheatPanel && visibleInMode(entry) && !mManagedWindows.contains(path)) {
			if (entry.instance->open && entry.instance->controller->window) {
				placeScriptWindow(entry.instance->definition, scriptIndex++);
			}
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
	if (found == store.windows.end() || !found->second.instance || found->second.instance->definition.cheatPanel) {
		return false;
	}
	auto& entry = found->second;
	try {
		renderer.draw(*entry.instance, entry.error);
		if (entry.instance->rendered || !entry.instance->open) {
			entry.previous.reset();
		}
	} catch (const std::exception& e) {
		reportDrawFailure(entry, path, e);
	}
	return true;
}

bool ViewHost::drawContents(const std::string& path) {
	const auto found = store.windows.find(path);
	if (found == store.windows.end() || !found->second.instance || found->second.instance->faulted) {
		return false;
	}
	auto& entry = found->second;
	if (entry.instance->definition.cheatPanel && !entry.instance->open) {
		return false;
	}
	IdScope id(path.c_str());
	try {
		renderer.drawContents(*entry.instance);
		entry.previous.reset();
		return true;
	} catch (const std::exception& e) {
		reportDrawFailure(entry, path, e);
		return false;
	}
}
}
#endif
