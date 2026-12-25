#pragma once
#include "editorApi.h"
#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <mutex>

namespace IKIGAI::EDITOR {
class EditorDispatcher {
public:
	using Completion = std::function<void(EditorResult)>;
	using Clock = std::chrono::steady_clock;
	struct Ticket {
		std::atomic<bool> cancelled { false };
	};
	using Handle = std::shared_ptr<Ticket>;
	Handle submit(EditorQuery query, Completion completion);
	void pump(EditorApi& api, const EditorFrameState& frame);
	void shutdown() noexcept;

private:
	struct Pending {
		EditorQuery query;
		Completion completion;
		Handle ticket;
		Clock::time_point deadline;
	};
	std::mutex mMutex;
	std::deque<Pending> mPending;
	bool mClosed = false;
};
}
