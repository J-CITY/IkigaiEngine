#pragma once

#include <cstdint>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace IKIGAI::PROFILER {
enum class ZoneKind { Work, Wait };

// Durations and offsets are in seconds, relative to the start of one frame.
struct ProfilerReport {
	struct Action {
		std::string mName;
		double mDuration = 0.0;
		double mPercentage = 0.0;
		uint64_t mCalls = 0;
		double mSelf = 0.0;
		ZoneKind mKind = ZoneKind::Work;
		std::thread::id mThreadId {};
	};

	struct Node {
		std::string mName;
		double mStart = 0.0;
		double mDuration = 0.0;
		int level = 0;
		double mSelf = 0.0;
		ZoneKind mKind = ZoneKind::Work;
		bool mIncomplete = false;
	};

	struct ThreadSummary {
		double mWaitTime = 0.0;
		double mUninstrumentedTime = 0.0;
	};

	double mTime = 0.0;
	uint32_t mFrames = 0u;
	std::vector<Action> mActions;

	std::unordered_map<std::thread::id, std::vector<ProfilerReport::Node>> mCallsTree;
	uint64_t mFrameId = 0;
	std::thread::id mMainThread {};
	std::unordered_map<std::thread::id, ThreadSummary> mThreads;
};
}
