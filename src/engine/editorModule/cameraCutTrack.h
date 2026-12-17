#pragma once

#ifdef USE_EDITOR
#include "utilsModule/animation.h"

#include <span>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
struct CameraChoice {
	int objectId = -1;
	std::string name;
};

struct CameraCutEdit {
	bool changed = false;
	bool seek = false;
};

// Cuts are ordered by start frame. The playhead selects the shot to edit.
CameraCutEdit DrawCameraCutTrack(
	std::vector<ANIMATION::CameraCutDescriptor>& cuts, int frameCount, int& currentFrame, std::span<const CameraChoice> cameras);
}
#endif
