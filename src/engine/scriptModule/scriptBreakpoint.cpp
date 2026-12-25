#include "scriptBreakpoint.h"

#if defined(USE_EDITOR) && USE_IKIGAI_SCRIPT
#include "utilsModule/stringUtils.h"
#include <Library/ikigaiScript.h>
#include <cstdio>

namespace IKIGAI::SCRIPTING::SCRIPT_DEBUG {
struct Target {
	std::string path {};
	std::string source {};
	std::unordered_set<int> lines {};
	std::mutex mutex {};
	std::optional<Hit> hit {};
};

namespace {
	std::atomic<std::shared_ptr<Target>> active {};
}

void arm(std::string path, std::string source, std::unordered_set<int> lines) {
	auto target = std::make_shared<Target>();
	target->path = std::move(path);
	target->source = std::move(source);
	target->lines = std::move(lines);
	active.store(std::move(target));
}

void disarm() {
	active.store(nullptr);
}

std::optional<Hit> takeHit() {
	if (auto target = active.load()) {
		std::scoped_lock lock(target->mutex);
		return std::exchange(target->hit, std::nullopt);
	}
	return {};
}

CallbackTrace::CallbackTrace(IkigaiScript::IkigaiScriptInterpreter& vm, const std::string& path, const std::string& source, std::uint64_t runtimeId)
	: mVm(vm)
	, mRuntimeId(runtimeId) {
	auto target = active.load();
	if (!target || target->path != path) {
		return;
	}
	// Loading sees the original bytes. Subsequent callbacks use normalized text.
	if (target->source != source
		&& ((!source.starts_with("\xef\xbb\xbf") && source.find('\r') == std::string::npos) || target->source != UTILS::NormalizeTextInput(source))) {
		return;
	}
	try {
		vm.setDebugObserver(this);
		mTarget = std::move(target);
	} catch (const IkigaiScript::Exception&) {
		// A nested engine callback already has a live interpreter frame.
	}
}

CallbackTrace::~CallbackTrace() {
	if (mTarget) {
		mVm.setDebugObserver(nullptr);
	}
}

bool CallbackTrace::interruptRequested() const {
	return false;
}

bool CallbackTrace::beforeStatement(const IkigaiScript::DebugLocation& location, const std::function<IkigaiScript::DebugSnapshot()>& capture) {
	if (location.interruptOnly || (!location.source.empty() && location.source != mTarget->path) || !mTarget->lines.contains(location.line)) {
		return true;
	}
	// The editor and simulation share the frame loop. Copy values before the
	// statement and finish the callback so the editor can draw the pause.
	try {
		std::scoped_lock lock(mTarget->mutex);
		if (!mTarget->hit) {
			mTarget->hit.emplace(Hit { capture(), location.line, mRuntimeId });
		}
	} catch (...) {
		// Inspection failure must not abort gameplay.
	}
	return true;
}

void CallbackTrace::output(std::string_view text) {
	std::fwrite(text.data(), 1, text.size(), stdout);
}
}
#endif
