#pragma once

#ifdef USE_EDITOR
#include "utilsModule/animation.h"

#include <span>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
struct SkeletalChoice {
	int objectId = -1;
	std::string name;
	std::string animationPath;
	bool canRagdoll = false;
};

struct SkeletalClipEdit {
	bool changed = false;
	bool seek = false;
};

SkeletalClipEdit DrawSkeletalClipTrack(
	std::vector<ANIMATION::SkeletalClipDescriptor>& clips, int frameCount, int& currentFrame, std::span<const SkeletalChoice> actors);
}
#endif
