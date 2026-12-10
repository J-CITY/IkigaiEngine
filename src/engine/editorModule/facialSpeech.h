#pragma once
#ifdef USE_EDITOR
#include "audioModule/audioSource.h"
#include <vector>

namespace IKIGAI::EDITOR {
struct MouthPose {
	float jaw = 0.f;
	float round = 0.f;
};
class FacialSpeech {
public:
	explicit FacialSpeech(const std::string& text);
	std::optional<MouthPose> sample() const;

private:
	struct Cue {
		double time = 0.;
		MouthPose pose {};
	};
	AUDIO::SoundResource mVoice { "Facial Expressions", {} };
	std::vector<Cue> mCues {};
};
}
#endif
