#include "visualScriptDebug.h"

#if defined(USE_EDITOR) && USE_IKIGAI_SCRIPT
#include "scriptVfsPath.h"
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <utility>

namespace IKIGAI::SCRIPTING::VISUAL_DEBUG {
namespace {
	struct SessionState {
		std::mutex mutex;
		std::atomic<std::uint64_t> session = 0;
		std::uint64_t nextSession = 1;
		std::map<std::string, std::set<int>, std::less<>> breakpoints;
		std::map<std::string, Snapshot, std::less<>> snapshots;
		std::string heldPath;
		std::uint64_t heldRuntime = 0;
		bool pauseRequested = false;
	};

	SessionState& state() {
		static SessionState session;
		return session;
	}
}

bool hasBreakpoint(std::string_view scriptPath, int nodeId) {
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	const auto found = debug.breakpoints.find(IkigaiScriptVfsPath(std::string(scriptPath)));
	return found != debug.breakpoints.end() && found->second.contains(nodeId);
}

void setBreakpoint(std::string_view scriptPath, int nodeId, bool enabled) {
	auto path = IkigaiScriptVfsPath(std::string(scriptPath));
	if (!path.ends_with(".generated.ik") || nodeId <= 0) {
		return;
	}
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	if (enabled) {
		debug.breakpoints[std::move(path)].insert(nodeId);
	}
	else if (const auto found = debug.breakpoints.find(path); found != debug.breakpoints.end()) {
		found->second.erase(nodeId);
		if (found->second.empty()) {
			debug.breakpoints.erase(found);
		}
	}
}

Snapshot readSnapshot(std::string_view scriptPath) {
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	const auto found = debug.snapshots.find(IkigaiScriptVfsPath(std::string(scriptPath)));
	return found == debug.snapshots.end() ? Snapshot {} : found->second;
}

void setSessionActive(bool active) {
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	if (active == (debug.session.load() != 0)) {
		return;
	}
	debug.snapshots.clear();
	debug.heldPath.clear();
	debug.heldRuntime = 0;
	debug.pauseRequested = false;
	debug.session.store(active ? debug.nextSession++ : 0);
}

bool consumePauseRequest() {
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	return std::exchange(debug.pauseRequested, false);
}

std::string breakpointScript() {
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	return debug.heldPath;
}

void resume() {
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	if (debug.pauseRequested) {
		return;
	}
	if (const auto held = debug.snapshots.find(debug.heldPath); held != debug.snapshots.end()) {
		held->second.breakpointHit = false;
	}
	debug.heldPath.clear();
	debug.heldRuntime = 0;
}

std::uint64_t DETAIL::activeSession() noexcept {
	return state().session.load();
}

bool DETAIL::claimBreakpoint(std::uint64_t session, std::string_view path, std::uint64_t runtimeId, int nodeId) {
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	if (session == 0 || session != debug.session.load() || debug.heldRuntime != 0) {
		return false;
	}
	const auto found = debug.breakpoints.find(path);
	if (found == debug.breakpoints.end() || !found->second.contains(nodeId)) {
		return false;
	}
	debug.heldPath = path;
	debug.heldRuntime = runtimeId;
	debug.pauseRequested = true;
	return true;
}

void DETAIL::publish(std::uint64_t session, std::string_view path, Snapshot snapshot) {
	auto& debug = state();
	std::scoped_lock lock(debug.mutex);
	if (session == 0 || session != debug.session.load()) {
		return;
	}
	if (debug.heldRuntime && debug.heldPath == path && !snapshot.breakpointHit) {
		if (snapshot.runtimeId == debug.heldRuntime && !snapshot.diagnostic.empty()) {
			const auto held = debug.snapshots.find(path);
			if (held != debug.snapshots.end()) {
				held->second.diagnostic = std::move(snapshot.diagnostic);
			}
		}
		return;
	}
	debug.snapshots.insert_or_assign(std::string(path), std::move(snapshot));
}
}
#endif
