#pragma once
#ifdef USE_EDITOR
#include "audioModule/speech.h"
namespace IKIGAI::EDITOR {
using MouthPose = AUDIO::MouthPose;
using FacialSpeech = AUDIO::SpeechPlayer;
void drawSpeechSettings(AUDIO::SpeechSettings& settings);
}
#endif
