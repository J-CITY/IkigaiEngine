#pragma once
#ifdef USE_EDITOR
#include "utilsModule/animation.h"
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
class TimelineKeys {
public:
	using Descriptor = ANIMATION::TimelineAnimationDescriptor;
	using Frame = ANIMATION::TimelineAnimationFrameDescriptor;
	using Key = std::pair<std::string, int>;
	struct Result {
		bool changed = false;
		bool seek = false;
	};
	static void validate(Descriptor& animation);
	void select(const Key& key, bool toggle = false, bool range = false);
	bool move(Descriptor& animation, int delta, std::string& status);
	void copy(const Descriptor& animation, std::string& status);
	bool paste(Descriptor& animation, int frame, std::string& status);
	bool erase(Descriptor& animation);
	void clearSelection();
	Result draw(Descriptor& animation, int& frame, std::string& status, const ANIMATION::TimelineRangeDescriptor* playbackRange = nullptr);

private:
	struct Entry {
		std::string track {};
		Frame key {};
	};
	std::set<Key> mSelection {};
	std::optional<Key> mActive {};
	std::vector<Entry> mClipboard {};
	std::string mTrack {};
	int mChannel = 0;
	bool mCurves = false;
	bool mDragging = false;
	int mDragDelta = 0;
	float mFrameWidth = 12.f;
	float mDragScale = 1.f;
	float mDragValue = 0.f;
	bool mDraggingValue = false;
	std::vector<Entry> selected(const Descriptor& animation) const;
	bool place(Descriptor& animation, const std::vector<Entry>& entries, int delta, bool moving, std::string& status);
	void drawRuler(Descriptor& animation, int& frame, Result& result, std::string& status, const ANIMATION::TimelineRangeDescriptor* playbackRange);
	bool drawInspector(Descriptor& animation, std::string& status);
	bool drawCurve(Descriptor& animation);
};
}
#endif
