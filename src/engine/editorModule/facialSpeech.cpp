#include "facialSpeech.h"
#ifdef USE_EDITOR
#include "imgui.h"
namespace IKIGAI::EDITOR {
void drawSpeechSettings(AUDIO::SpeechSettings& settings) {
	if (!ImGui::TreeNode("Speech synthesis")) {
		return;
	}
	ImGui::SliderInt("Pitch", &settings.frequency, 600, 2600, "%d / 10 Hz");
	ImGui::SliderFloat("Frame length", &settings.frameMilliseconds, 4.f, 20.f, "%.1f ms");
	ImGui::SliderFloat("Declination", &settings.declination, 0.f, 1.f);
	ImGui::SliderFloat("Lip blend", &settings.transitionSeconds, 0.f, .1f, "%.3f s");
	const char* waves[] = { "Saw", "Triangle", "Sine", "Square", "Pulse", "Noise", "Warble" };
	int wave = static_cast<int>(settings.waveform);
	if (ImGui::Combo("Waveform", &wave, waves, IM_ARRAYSIZE(waves))) {
		settings.waveform = static_cast<AUDIO::SpeechWave>(wave);
	}
	if (ImGui::Button("Reset voice")) {
		settings = {};
	}
	ImGui::TreePop();
}
}
#endif
