#include "animationGraphEditorBase.h"
#include <utility>

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
namespace IKIGAI::EDITOR {
bool AnimationGraphEditorBase::hasDocument() const {
	return !mHistory.empty();
}

void AnimationGraphEditorBase::beginDocument(std::string path, Json document) {
	mPath = std::move(path);
	mHistory = { document };
	mHistoryIndex = 0;
	mSavedDocument = std::move(document);
	mStatus = "Ready";
	onDocumentChanged();
}

void AnimationGraphEditorBase::record(Json next) {
	if (!hasDocument() || next == mHistory.at(mHistoryIndex)) {
		return;
	}
	mHistory.resize(mHistoryIndex + 1);
	mHistory.push_back(std::move(next));
	++mHistoryIndex;
	mStatus = "Unsaved changes";
	onDocumentChanged();
}

void AnimationGraphEditorBase::undo() {
	if (hasDocument() && mHistoryIndex > 0) {
		--mHistoryIndex;
		mStatus = mHistory.at(mHistoryIndex) == mSavedDocument ? "Ready" : "Unsaved changes";
		onDocumentChanged();
	}
}

void AnimationGraphEditorBase::redo() {
	if (hasDocument() && mHistoryIndex + 1 < mHistory.size()) {
		++mHistoryIndex;
		mStatus = mHistory.at(mHistoryIndex) == mSavedDocument ? "Ready" : "Unsaved changes";
		onDocumentChanged();
	}
}
}
#endif
