#include "profiler.h"

#if USE_PROFILER
#include "profilerSpy.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>

using namespace IKIGAI::PROFILER;

namespace {
using Clock = std::chrono::steady_clock;
using Seconds = std::chrono::duration<double>;

constexpr std::size_t kHistoryCapacity = 256;
std::mutex profilerMutex;
std::atomic<bool> requestedRecording { false };
std::atomic<uint64_t> activeFrameId { 0 };
thread_local std::optional<uint64_t> taskFrameId;

// All mutable frame and history data is protected by profilerMutex.
uint64_t lastFrameId = 0;
Clock::time_point frameStart {};
ProfilerReport frame;
std::vector<ProfilerReport> history;
std::vector<float> durations;
std::size_t nextReport = 0;

struct OpenZone {
	std::size_t index = 0;
	double childTime = 0.0;
};

struct ThreadState {
	std::vector<OpenZone> stack;
	std::size_t waitDepth = 0;
	double coveredTime = 0.0;
	int manualDepth = 0;
};

std::unordered_map<std::thread::id, ThreadState> threads;

void closeZone(std::thread::id threadId, ThreadState& thread, double end, bool incomplete) {
	const auto zone = thread.stack.back();
	thread.stack.pop_back();
	auto& node = frame.mCallsTree.at(threadId)[zone.index];
	node.mDuration = std::max(0.0, end - node.mStart);
	node.mSelf = std::max(0.0, node.mDuration - zone.childTime);
	node.mIncomplete = incomplete;

	if (thread.stack.empty()) {
		thread.coveredTime += node.mDuration;
	}
	else {
		thread.stack.back().childTime += node.mDuration;
	}
	if (node.mKind == ZoneKind::Wait && --thread.waitDepth == 0) {
		frame.mThreads.at(threadId).mWaitTime += node.mDuration;
	}
}

void summarizeThread(std::thread::id threadId, const ThreadState& thread) {
	frame.mThreads.at(threadId).mUninstrumentedTime = std::max(0.0, frame.mTime - thread.coveredTime);

	std::map<std::pair<std::string_view, ZoneKind>, std::size_t> actionIndices;
	for (const auto& node : frame.mCallsTree.at(threadId)) {
		const auto [position, inserted] = actionIndices.try_emplace({ node.mName, node.mKind }, frame.mActions.size());
		if (inserted) {
			auto& action = frame.mActions.emplace_back();
			action.mName = node.mName;
			action.mKind = node.mKind;
			action.mThreadId = threadId;
		}
		auto& action = frame.mActions[position->second];
		action.mDuration += node.mDuration;
		action.mSelf += node.mSelf;
		++action.mCalls;
	}
}

void publishReport() {
	for (auto& [threadId, thread] : threads) {
		while (!thread.stack.empty()) {
			closeZone(threadId, thread, frame.mTime, true);
		}
		summarizeThread(threadId, thread);
	}
	for (auto& action : frame.mActions) {
		action.mPercentage = frame.mTime > 0.0 ? 100.0 * action.mDuration / frame.mTime : 0.0;
	}
	std::sort(frame.mActions.begin(), frame.mActions.end(), [](const auto& left, const auto& right) { return left.mDuration > right.mDuration; });

	const auto duration = static_cast<float>(frame.mTime);
	if (history.size() < kHistoryCapacity) {
		history.push_back(std::move(frame));
		durations.push_back(duration);
		return;
	}
	history[nextReport] = std::move(frame);
	durations[nextReport] = duration;
	nextReport = (nextReport + 1) % kHistoryCapacity;
}

void resetFrame() noexcept {
	activeFrameId.store(0, std::memory_order_relaxed);
	threads.clear();
	frame.mCallsTree.clear();
	frame.mThreads.clear();
	frame.mActions.clear();
}

void finishFrame() noexcept {
	if (activeFrameId.exchange(0) == 0) {
		return;
	}
	frame.mTime = Seconds(Clock::now() - frameStart).count();
	try {
		publishReport();
	} catch (const std::bad_alloc&) {
		// Drop the frame if the report cannot be allocated during stack unwinding.
	}
	resetFrame();
}

void startFrame(uint64_t frameId) {
	if (frameId <= lastFrameId) {
		return;
	}
	finishFrame();
	lastFrameId = frameId;
	if (!requestedRecording.load()) {
		return;
	}
	try {
		history.reserve(kHistoryCapacity);
		durations.reserve(kHistoryCapacity);
		frame.mMainThread = std::this_thread::get_id();
		frame.mThreads.try_emplace(frame.mMainThread);
		frame.mCallsTree.try_emplace(frame.mMainThread);
		threads.try_emplace(frame.mMainThread);
	} catch (const std::bad_alloc&) {
		resetFrame();
		return;
	}
	frame.mFrameId = frameId;
	frame.mTime = 0.0;
	frame.mFrames = 1;
	frameStart = Clock::now();
	activeFrameId.store(frameId);
}

template <class T> std::vector<T> copyHistory(const std::vector<T>& source) {
	std::vector<T> ordered;
	ordered.reserve(source.size());
	for (std::size_t i = 0; i < source.size(); ++i) {
		ordered.push_back(source[(nextReport + i) % kHistoryCapacity]);
	}
	return ordered;
}
}

ProfilerTaskScope::ProfilerTaskScope(uint64_t frameId)
	: mPreviousFrame(taskFrameId.value_or(0))
	, mHadContext(taskFrameId.has_value()) {
	taskFrameId = frameId;
}

ProfilerTaskScope::~ProfilerTaskScope() {
	if (mHadContext) {
		taskFrameId = mPreviousFrame;
	}
	else {
		taskFrameId.reset();
	}
}

ProfilerReport Profiler::GenerateReport() {
	std::lock_guard lock(profilerMutex);
	if (history.empty()) {
		return {};
	}
	return history[nextReport ? nextReport - 1 : history.size() - 1];
}

void Profiler::ClearHistory() {
	std::lock_guard lock(profilerMutex);
	history.clear();
	durations.clear();
	nextReport = 0;
}

void Profiler::Update(float) {
	std::lock_guard lock(profilerMutex);
	startFrame(lastFrameId + 1);
}

void Profiler::UpdateEnd() {
	EndFrame();
}

void Profiler::BeginFrame(uint64_t frameId) {
	std::lock_guard lock(profilerMutex);
	startFrame(frameId);
}

void Profiler::EndFrame() noexcept {
	std::lock_guard lock(profilerMutex);
	finishFrame();
}

uint64_t Profiler::CurrentFrameId() {
	const auto frameId = activeFrameId.load(std::memory_order_relaxed);
	return frameId && taskFrameId.value_or(frameId) == frameId ? frameId : 0;
}

bool Profiler::IsRecording() {
	return CurrentFrameId() != 0;
}

void Profiler::BeginZone(ProfilerSpy& spy, uint64_t frameId, ZoneKind kind) {
	std::lock_guard lock(profilerMutex);
	if (frameId != CurrentFrameId()) {
		return;
	}

	try {
		const auto threadId = std::this_thread::get_id();
		auto& nodes = frame.mCallsTree[threadId];
		frame.mThreads.try_emplace(threadId);
		auto& thread = threads[threadId];
		const auto index = nodes.size();
		const auto level = static_cast<int>(thread.stack.size()) + thread.manualDepth;
		const auto start = Seconds(spy.mStart - frameStart).count();
		nodes.push_back({ spy.mName, start, 0.0, level, 0.0, kind });
		thread.stack.push_back({ index });
		if (kind == ZoneKind::Wait) {
			++thread.waitDepth;
		}
		spy.mFrameId = frameId;
		spy.mOwner = threadId;
		spy.mIndex = index;
	} catch (const std::bad_alloc&) {
		// The tree and stack may have been updated only partially.
		resetFrame();
	}
}

void Profiler::Save(ProfilerSpy& spy) {
	std::lock_guard lock(profilerMutex);
	const auto frameId = std::exchange(spy.mFrameId, 0);
	if (!frameId || frameId != activeFrameId.load()) {
		return;
	}
	auto& thread = threads.at(spy.mOwner);
	const auto end = Seconds(spy.mEnd - frameStart).count();
	// A scope destroyed out of order closes its remaining children at the same boundary.
	while (!thread.stack.empty() && thread.stack.back().index > spy.mIndex) {
		closeZone(spy.mOwner, thread, end, true);
	}
	if (!thread.stack.empty() && thread.stack.back().index == spy.mIndex) {
		closeZone(spy.mOwner, thread, end, false);
	}
}

bool Profiler::IsEnabled() {
	return requestedRecording.load();
}

void Profiler::ToggleEnable() {
	auto enabled = requestedRecording.load();
	while (!requestedRecording.compare_exchange_weak(enabled, !enabled)) { }
}

void Profiler::Enable() {
	requestedRecording.store(true);
}

void Profiler::Disable() {
	requestedRecording.store(false);
}

void Profiler::IncreaseLevel() {
	std::lock_guard lock(profilerMutex);
	if (!IsRecording()) {
		return;
	}
	try {
		const auto threadId = std::this_thread::get_id();
		frame.mThreads.try_emplace(threadId);
		frame.mCallsTree.try_emplace(threadId);
		++threads[threadId].manualDepth;
	} catch (const std::bad_alloc&) {
		resetFrame();
	}
}

void Profiler::DecreaseLevel() {
	std::lock_guard lock(profilerMutex);
	if (!IsRecording()) {
		return;
	}
	const auto thread = threads.find(std::this_thread::get_id());
	if (thread == threads.end() || !thread->second.manualDepth) {
		throw std::logic_error("Profiler::DecreaseLevel called without a matching IncreaseLevel");
	}
	--thread->second.manualDepth;
}

std::vector<ProfilerReport> Profiler::getReportHistory() {
	std::lock_guard lock(profilerMutex);
	return copyHistory(history);
}

ProfilerReport Profiler::getCompletedFrame(uint64_t id) {
	std::lock_guard lock(profilerMutex);
	const ProfilerReport* latest = nullptr;
	for (const auto& report : history) {
		if (id && report.mFrameId == id) {
			return report;
		}
		if (!id && (!latest || latest->mFrameId < report.mFrameId)) {
			latest = &report;
		}
	}
	return latest ? *latest : ProfilerReport {};
}
ProfilerReport Profiler::getReportAt(std::size_t index) {
	std::lock_guard lock(profilerMutex);
	if (index >= history.size()) {
		return {};
	}
	return history[(nextReport + index) % kHistoryCapacity];
}

std::vector<float> Profiler::getReportHistoryDurations() {
	std::lock_guard lock(profilerMutex);
	return copyHistory(durations);
}
#endif
