#pragma once

#ifdef USE_EDITOR
#include "utilsModule/animation.h"

#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
struct AudioClipEdit {
	bool changed = false;
	bool seek = false;
	std::optional<std::size_t> volumeChanged;
};

class AudioClipTrack {
	std::string mPath;
	int mSelectedStart = -1;
	bool mInvalidPath = false;

public:
	AudioClipEdit draw(std::vector<ANIMATION::AudioClipDescriptor>& clips, int frameCount, int& currentFrame);
};
}
#endif
