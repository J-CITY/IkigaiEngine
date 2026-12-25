#include "editorDispatcher.h"
#include <algorithm>

namespace IKIGAI::EDITOR {
EditorDispatcher::Handle EditorDispatcher::submit(EditorQuery query, Completion completion) {
	auto ticket = std::make_shared<Ticket>();
	EditorError rejection = EditorError::QueueFull;
	{
		std::lock_guard lock(mMutex);
		if (mClosed) {
			rejection = EditorError::ShuttingDown;
		}
		else if (mPending.size() < 32) {
			mPending.push_back({ std::move(query), std::move(completion), ticket, Clock::now() + std::chrono::seconds(3) });
			return ticket;
		}
	}
	completion(UTILS::Err(rejection));
	return ticket;
}

void EditorDispatcher::pump(EditorApi& api, const EditorFrameState& frame) {
	const auto until = Clock::now() + std::chrono::milliseconds(1);
	std::size_t count = 0;
	{
		std::lock_guard lock(mMutex);
		count = std::min<std::size_t>(8, mPending.size());
	}
	while (count-- && Clock::now() < until) {
		Pending request;
		{
			std::lock_guard lock(mMutex);
			if (mPending.empty()) {
				return;
			}
			request = std::move(mPending.front());
			mPending.pop_front();
		}
		const auto run = [&]() -> EditorResult {
			if (request.ticket->cancelled.load()) {
				return UTILS::Err(EditorError::Cancelled);
			}
			if (Clock::now() >= request.deadline) {
				return UTILS::Err(EditorError::Timeout);
			}
			try {
				return api.query(request.query, frame);
			} catch (const std::exception&) {
				return UTILS::Err(EditorError::Internal);
			}
		};
		request.completion(run());
	}
}

void EditorDispatcher::shutdown() noexcept {
	std::deque<Pending> remaining;
	{
		std::lock_guard lock(mMutex);
		mClosed = true;
		remaining.swap(mPending);
	}
	for (auto& request : remaining) {
		try {
			request.completion(UTILS::Err(EditorError::ShuttingDown));
		} catch (...) { /* A disconnect must not prevent shutdown. */
		}
	}
}
}
