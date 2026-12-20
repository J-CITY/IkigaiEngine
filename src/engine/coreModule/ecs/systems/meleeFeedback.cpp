#include "meleeFeedback.h"
#if USE_PHYSICS_3D
#if (!defined(USE_AUDIO) || USE_AUDIO) && __has_include(<soloud.h>)
#include "audioModule/audioEvents.h"
#include "audioModule/audioManager.h"
#include "utilsModule/log/loggerDefine.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace IKIGAI::ECS {
namespace {
	constexpr std::string_view audioRoot = "/third-person/game-animation-sample/mannequin/knockdown/audio/";
	struct CueSettings {
		const char* name;
		float cooldown;
		float gain;
		int priority;
		bool material;
	};
	// In MeleeCue order. Leave room for a break or parry over an ongoing saw.
	constexpr CueSettings cues[] = {
		{ "swing", .11f, .29f, 1, true },
		{ "flesh", .065f, .59f, 3, true },
		{ "clash", .085f, .41f, 2, true },
		{ "parry", .12f, .48f, 5, true },
		{ "disarm", .15f, .44f, 4, true },
		{ "crack", .10f, .43f, 2, true },
		{ "broken", .15f, .59f, 5, true },
		{ "shove", .13f, .42f, 2, false },
		{ "saw", .155f, .27f, 1, false },
		{ "pickup", .12f, .29f, 1, true },
	};
	static_assert(std::size(cues) == static_cast<size_t>(MeleeCue::Pickup) + 1);

	void reportAudioFailure(const std::exception& error) {
		if (UTILS::ServiceManager::Check<UTILS::LOGG::Logger>()) {
			LOG_WARNING << "Knockdown sound unavailable: " << error.what();
		}
	}
}

struct MeleeFeedback::Bank {
	struct Sound {
		std::array<std::array<std::optional<AUDIO::SoundResource>, 3>, 2> takes {};
		size_t next = 0;
		float remaining = 0.f;
	};
	std::array<Sound, std::size(cues)> sounds {};

	void prepare() {
		if (!UTILS::ServiceManager::Check<const AUDIO::ClipByteSource>() || !AUDIO::AudioManagerAL::GetInstance().isReady()) {
			return;
		}
		bool warned = false;
		for (size_t i = 0; i < sounds.size(); ++i) {
			const auto& cue = cues[i];
			const std::string group = std::string(audioRoot) + cue.name;
			AUDIO::SoundConfig config;
			config.bus = AUDIO::AudioBus::SFX;
			config.is3D = true;
			config.attenuation = AUDIO::DistanceModel::Inverse;
			config.minDistance = 1.7f;
			config.maxDistance = 28.f;
			config.rolloff = .8f;
			config.maxInstances = 2;
			config.priority = cue.priority;
			for (size_t material = 0; material < (cue.material ? 2u : 1u); ++material) {
				auto& takes = sounds[i].takes[material];
				for (size_t take = 0; take < takes.size(); ++take) {
					config.pathSoundSource = group + (material ? "_metal_" : "_") + std::to_string(take) + ".wav";
					try {
						// All takes share an event key so the mixer caps the whole group.
						auto& clip = takes[take].emplace(group, config);
						AUDIO::AudioManagerAL::GetInstance().prepareClip(clip);
					} catch (const std::exception& error) {
						takes[take].reset();
						if (!warned) {
							reportAudioFailure(error);
							warned = true;
						}
					}
				}
			}
		}
	}
};

void MeleeFeedback::advance(float dt) {
	if (!mBank) {
		mBank = std::make_shared<Bank>();
		mBank->prepare();
	}
	for (auto& sound : mBank->sounds) {
		sound.remaining = std::max(0.f, sound.remaining - dt);
	}
}

void MeleeFeedback::play(MeleeCue cue, MATH::Vector3f point, float strength, bool metal) {
	const size_t index = static_cast<size_t>(cue);
	if (index >= std::size(cues) || !std::isfinite(strength)) {
		return;
	}
	if (!mBank) {
		advance(0.f);
	}
	const auto& settings = cues[index];
	auto& sound = mBank->sounds[index];
	if (sound.remaining > 0.f) {
		return;
	}
	sound.remaining = settings.cooldown;
	auto& takes = sound.takes[settings.material && metal ? 1 : 0];
	auto& clip = takes[sound.next];
	sound.next = (sound.next + 1) % takes.size();
	if (!clip) {
		return;
	}
	auto& events = AUDIO::AudioEvents::instance();
	const auto live = std::count_if(events.events().begin(), events.events().end(),
		[](const AUDIO::AudioEvents::Event& event) { return event.voice->path.starts_with(audioRoot); });
	if (live >= (settings.priority >= 4 ? 6 : 4)) {
		return;
	}
	clip->data.volume = settings.gain * (.4f + .6f * std::sqrt(std::clamp(strength, 0.f, 1.7f)));
	try {
		events.playOneShot(*clip, point);
	} catch (const std::runtime_error& error) {
		reportAudioFailure(error);
	}
}
}
#else
namespace IKIGAI::ECS {
void MeleeFeedback::advance(float) { }
void MeleeFeedback::play(MeleeCue, MATH::Vector3f, float, bool) { }
}
#endif
#endif
