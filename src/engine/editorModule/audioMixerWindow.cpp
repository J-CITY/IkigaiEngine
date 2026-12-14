#ifdef USE_EDITOR
#include "audioMixerWindow.h"
#include "audioModule/audioEvents.h"
#include "audioModule/audioManager.h"
#include "coreModule/scripting/audioBindings.h"
#include "imgui.h"
namespace IKIGAI::EDITOR {
void AudioMixerWindow::draw() {
	if (!open) {
		return;
	}
	if (ImGui::Begin("Audio mixer", &open)) {
		using namespace AUDIO;
		auto& manager = AudioManagerAL::GetInstance();
		auto& events = AudioEvents::instance();
		if (!manager.isReady()) {
			ImGui::TextDisabled("Audio device unavailable");
		}
		ImGui::Text("Voices %u active / %u total (including buses)", manager.activeVoiceCount(), manager.voiceCount());
		ImGui::Text("Events rejected %zu   Stolen %zu", events.rejected(), events.stolen());
		bool pause = manager.gamePaused();
		if (ImGui::Checkbox("Pause game buses (keep UI)", &pause)) {
			manager.pauseGame(pause);
		}
		const auto drawBus = [&](AudioBus bus, const char* name) {
			ImGui::PushID(name);
			bool muted = manager.busMuted(bus);
			if (ImGui::Checkbox("Mute", &muted)) {
				manager.muteBus(bus, muted);
			}
			ImGui::SameLine();
			float volume = manager.busVolume(bus);
			ImGui::SetNextItemWidth(150.f);
			if (ImGui::SliderFloat(name, &volume, 0.f, 1.f, "%.2f")) {
				manager.setBusVolume(bus, volume);
			}
			ImGui::PopID();
		};
		drawBus(AudioBus::Master, "Master");
		drawBus(AudioBus::Music, "Music");
		drawBus(AudioBus::SFX, "SFX");
		drawBus(AudioBus::UI, "UI");
		drawBus(AudioBus::Dialogue, "Dialogue");
		drawBus(AudioBus::Ambience, "Ambience");
		ImGui::Separator();
		ImGui::InputTextWithHint("##path", "/sounds/example.sound", mPath, sizeof(mPath));
		ImGui::SameLine();
		if (ImGui::Button("Preview") && mPath[0]) {
			try {
				mError = SCRIPTING::Audio::play(mPath) ? "" : "Event rejected";
			} catch (const std::exception& ex) {
				mError = ex.what();
			}
		}
		if (!mError.empty()) {
			ImGui::TextWrapped("%s", mError.c_str());
		}
		AudioEvents::Id stop = 0;
		for (const auto& event : events.events()) {
			ImGui::PushID(static_cast<int>(event.id));
			if (ImGui::SmallButton("Stop")) {
				stop = event.id;
			}
			ImGui::SameLine();
			ImGui::Text("%u  %s", event.id, event.voice->path.c_str());
			ImGui::PopID();
		}
		if (stop) {
			events.stop(stop);
		}
	}
	ImGui::End();
}
}
#endif
