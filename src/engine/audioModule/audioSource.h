#pragma once
#include "mathModule/math.h"
#include "soloud.h"
#include <memory>
#include <optional>
#include <reflectionModule/reflection.h>
#include <serdepp/attribute/default.hpp>
#include <serdepp/attribute/make_optional.hpp>
#include <string>

namespace IKIGAI::AUDIO {
class AudioMixerSource;

enum class SoundType { SOUND, MUSIC, BACKGROUND };

enum class SoundStatus { PLAY, PAUSE, STOP };

enum class AudioBus { Auto, Master, Music, SFX, UI, Dialogue, Ambience };
enum class DistanceModel { Default, None, Linear, Inverse, Exponential };

struct SoundConfig {
	SoundType type = SoundType::SOUND;
	std::string path;

	float volume = -1.0f;
	SoundStatus state = SoundStatus::STOP;
	float pan = 0.0f;
	// float panFadeTime = 0.0f;
	// float fadeTime = 0.0f;
	bool is3D = false;
	bool isLooped = false;
	std::string pathSoundSource;

	AudioBus bus = AudioBus::Auto;
	DistanceModel attenuation = DistanceModel::Default;
	float minDistance = 1.f;
	float maxDistance = 100.f;
	float rolloff = 1.f;
	float doppler = 0.f;
	float initialGain = 1.f;
	bool occlusion = false;
	unsigned maxInstances = 8u;
	float cooldown = 0.f;
	int priority = 0;

	AudioBus route() const;
	void validate() const;

	static auto GetMembers() {
		return std::tuple { IKIGAI::UTILS::MakeMemberInfo("type", &IKIGAI::AUDIO::SoundConfig::type),
			IKIGAI::UTILS::MakeMemberInfo("volume", &IKIGAI::AUDIO::SoundConfig::volume),
			IKIGAI::UTILS::MakeMemberInfo("state", &IKIGAI::AUDIO::SoundConfig::state),
			IKIGAI::UTILS::MakeMemberInfo("pan", &IKIGAI::AUDIO::SoundConfig::pan),
			IKIGAI::UTILS::MakeMemberInfo("is3D", &IKIGAI::AUDIO::SoundConfig::is3D),
			IKIGAI::UTILS::MakeMemberInfo("isLooped", &IKIGAI::AUDIO::SoundConfig::isLooped),
			IKIGAI::UTILS::MakeMemberInfo("pathSoundSource", &IKIGAI::AUDIO::SoundConfig::pathSoundSource),
			IKIGAI::UTILS::MakeMemberInfo("bus", &IKIGAI::AUDIO::SoundConfig::bus),
			IKIGAI::UTILS::MakeMemberInfo("attenuation", &IKIGAI::AUDIO::SoundConfig::attenuation),
			IKIGAI::UTILS::MakeMemberInfo("minDistance", &IKIGAI::AUDIO::SoundConfig::minDistance),
			IKIGAI::UTILS::MakeMemberInfo("maxDistance", &IKIGAI::AUDIO::SoundConfig::maxDistance),
			IKIGAI::UTILS::MakeMemberInfo("rolloff", &IKIGAI::AUDIO::SoundConfig::rolloff),
			IKIGAI::UTILS::MakeMemberInfo("doppler", &IKIGAI::AUDIO::SoundConfig::doppler),
			IKIGAI::UTILS::MakeMemberInfo("initialGain", &IKIGAI::AUDIO::SoundConfig::initialGain),
			IKIGAI::UTILS::MakeMemberInfo("occlusion", &IKIGAI::AUDIO::SoundConfig::occlusion),
			IKIGAI::UTILS::MakeMemberInfo("maxInstances", &IKIGAI::AUDIO::SoundConfig::maxInstances),
			IKIGAI::UTILS::MakeMemberInfo("cooldown", &IKIGAI::AUDIO::SoundConfig::cooldown),
			IKIGAI::UTILS::MakeMemberInfo("priority", &IKIGAI::AUDIO::SoundConfig::priority) };
	}

	template <class Context> constexpr static auto serde(Context& context, SoundConfig& value) {
		using Self = SoundConfig;
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&Self::type, "Type")
			.field(&Self::volume, "Volume")
			.field(&Self::state, "State")
			.field(&Self::pan, "Pan")
			.field(&Self::is3D, "Is3D")
			.field(&Self::isLooped, "IsLooped")
			.field(&Self::pathSoundSource, "PathSoundSource")
			.field(&Self::bus, "Bus", default_ { AudioBus::Auto })
			.field(&Self::attenuation, "Attenuation", default_ { DistanceModel::Default })
			.field(&Self::minDistance, "MinDistance", default_ { 1.f })
			.field(&Self::maxDistance, "MaxDistance", default_ { 100.f })
			.field(&Self::rolloff, "Rolloff", default_ { 1.f })
			.field(&Self::doppler, "Doppler", default_ { 0.f })
			.field(&Self::initialGain, "InitialGain", default_ { 1.f })
			.field(&Self::occlusion, "Occlusion", default_ { false })
			.field(&Self::maxInstances, "MaxInstances", default_ { 8u })
			.field(&Self::cooldown, "Cooldown", default_ { 0.f })
			.field(&Self::priority, "Priority", default_ { 0 });
	}
};

class SoundResource {
public:
	SoundResource(const std::string& path, const SoundConfig& data)
		: path(path)
		, data(data) { }
	SoundResource(SoundResource&& other) noexcept;
	~SoundResource();

	unsigned int getBusId();
	void swapReloadedSource(SoundResource& replacement) noexcept;

	// private:
	std::optional<SoLoud::handle> id;
	std::string path;

public:
	SoundConfig data;
	std::shared_ptr<AudioMixerSource> mixer;
	std::shared_ptr<SoLoud::AudioSource> clip;
	MATH::Vector3f position {};
	MATH::Vector3f previousPosition {};
	float gain = 1.f;
	float pitch = 1.f;
	float obstruction = 0.f;
	bool blocked = false;
	bool hasPosition = false;
	float effectiveVolume() const;
};
}
