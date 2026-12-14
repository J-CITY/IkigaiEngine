#include "speech.h"
#include "audioModule/audioManager.h"
#include "soloud_speech.h"
#include <mutex>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::AUDIO {
namespace {
	// SoLoud accepts English text and bracketed sequences in its Klatt phone alphabet.
	std::string speechText(const std::string& utf8) {
		constexpr std::array russianPhones { "A", "b", "v", "g", "d", "je", "Z", "z", "i", "j", "k", "l", "m", "n", "O", "p", "rr", "s", "t", "u",
			"f", "x", "ts", "tS", "S", "SS", "", "I", "j", "e", "ju", "jA" };
		std::string result;
		bool inRussian = false;
		bool hasSpeech = false;
		unsigned digits = 0;
		// Only ASCII and the two-byte Cyrillic block have pronunciations here.
		for (size_t i = 0; i < utf8.size(); ++i) {
			char32_t ch = static_cast<unsigned char>(utf8[i]);
			if ((ch == 0xd0 || ch == 0xd1) && i + 1 < utf8.size() && (utf8[i + 1] & 0xc0) == 0x80) {
				ch = ((ch & 31) << 6) | (utf8[++i] & 63);
			}
			if (ch >= U'\u0410' && ch <= U'\u042f') {
				ch += U'\u0430' - U'\u0410';
			}
			const bool yo = ch == U'\u0451' || ch == U'\u0401';
			const bool russian = yo || (ch >= U'\u0430' && ch <= U'\u044f');
			if (russian != inRussian) {
				result += russian ? " [" : "] ";
				inRussian = russian;
			}
			if (russian) {
				const auto* phone = yo ? "jO" : russianPhones[ch - U'\u0430'];
				result += phone;
				hasSpeech |= *phone != '\0';
			}
			else {
				const bool digit = ch >= '0' && ch <= '9';
				// The synthesizer's cardinal-number parser uses a signed 32-bit integer.
				if (digit && digits == 9) {
					result += ' ';
					digits = 0;
				}
				digits = digit ? digits + 1 : 0;
				hasSpeech |= digit || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
				result += ch >= 32 && ch < 127 && ch != '[' && ch != ']' ? static_cast<char>(ch) : ' ';
			}
		}
		if (!hasSpeech) {
			throw std::invalid_argument("Enter a phrase in Russian or English.");
		}
		if (inRussian) {
			result += ']';
		}
		return result;
	}

	// Resolve the synth's element identifiers from its phoneme alphabet once.
	// Some consonants expand to several attack, hold and release elements.
	auto makeMouthShapes() {
		std::array<MouthPose, 256> shapes;
		shapes.fill({ .24f, 0.f });
		const auto assign = [&](std::string_view phones, MouthPose pose) {
			for (char phone : phones) {
				char token[] { phone, '\0' };
				darray elements;
				klatt::phone_to_elm(token, 1, &elements);
				for (int i = 0; i < elements.getSize(); i += 3) {
					shapes[static_cast<unsigned char>(elements.getData()[i])] = pose;
				}
			}
		};
		assign("eIi", { .36f, 0.f });
		assign("A&V@", { .87f, 0.f });
		assign("oO0", { .67f, .88f });
		assign("uwU", { .31f, 1.f });
		assign("fvsSzZ", { .14f, .06f });
		assign(" .pbm", {});
		return shapes;
	}
}

void SpeechSettings::validate() const {
	if (!(frequency >= 400 && frequency <= 4000 && frameMilliseconds >= 3.f && frameMilliseconds <= 30.f && declination >= 0.f && declination <= 1.f
			&& transitionSeconds >= 0.f && transitionSeconds <= 1.f && waveform >= SpeechWave::Saw && waveform <= SpeechWave::Warble)) {
		throw std::invalid_argument("Invalid speech settings");
	}
}
SpeechClip::SpeechClip(const std::string& text, const SpeechSettings& settings)
	: mTransition(settings.transitionSeconds) {
	settings.validate();
	// The Klatt translator initializes shared phoneme tables.
	static std::mutex translator;
	std::lock_guard lock(translator);
	const auto input = speechText(text);
	auto speech = std::make_shared<SoLoud::Speech>();
	speech->setParams(settings.frequency, settings.frameMilliseconds, settings.declination, static_cast<int>(settings.waveform));
	if (speech->setText(input.c_str()) != SoLoud::SO_NO_ERROR || !speech->mElement.getSize()) {
		throw std::invalid_argument("The phrase has no pronounceable sounds");
	}
	static const auto shapes = makeMouthShapes();
	double time = 0.;
	const double frameSeconds = std::floor(speech->mBaseSamplerate * speech->mBaseSpeed / 1000.) / speech->mBaseSamplerate;
	const auto* elements = reinterpret_cast<const unsigned char*>(speech->mElement.getData());
	for (int i = 0; i + 2 < speech->mElement.getSize(); i += 3) {
		const auto duration = elements[i + 1];
		if (duration > 0) {
			mCues.push_back({ time, shapes[elements[i]] });
			time += duration * frameSeconds;
		}
	}
	mCues.push_back({ time, {} });
	mSource = std::move(speech);
}

double SpeechClip::duration() const {
	return mCues.back().time;
}
std::shared_ptr<SoLoud::AudioSource> SpeechClip::source() const {
	return mSource;
}

SpeechPlayer::SpeechPlayer(const std::string& text, const SpeechSettings& settings)
	: mClip(text, settings) {
	mVoice.clip = mClip.source();
	mVoice.data.bus = AudioBus::Dialogue;
	mVoice.data.state = AUDIO::SoundStatus::PLAY;
	AUDIO::AudioManagerAL::GetInstance().play(mVoice);
	if (!mVoice.id) {
		throw std::runtime_error("Audio output is unavailable.");
	}
}

void SpeechPlayer::pause(bool paused) {
	auto& manager = AudioManagerAL::GetInstance();
	if (paused) {
		manager.pause(mVoice);
	}
	else {
		manager.unpause(mVoice);
	}
}
void SpeechPlayer::stop() {
	AudioManagerAL::GetInstance().stop(mVoice);
}
std::optional<MouthPose> SpeechPlayer::sample() const {
	const auto time = AUDIO::AudioManagerAL::GetInstance().playbackPosition(mVoice);
	if (!time) {
		return std::nullopt;
	}
	return mClip.sample(*time);
}
MouthPose SpeechClip::sample(double seconds) const {
	const auto next = std::upper_bound(mCues.begin(), mCues.end(), seconds, [](double t, const Cue& cue) { return t < cue.time; });
	if (next == mCues.begin() || next == mCues.end()) {
		return MouthPose {};
	}
	const auto& current = *(next - 1);
	const double transition = std::min(static_cast<double>(mTransition), (next->time - current.time) * .5);
	if (transition <= 0.) {
		return current.pose;
	}
	const auto blend = static_cast<float>(std::clamp(1. - (next->time - seconds) / transition, 0., 1.));
	return MouthPose { std::lerp(current.pose.jaw, next->pose.jaw, blend), std::lerp(current.pose.round, next->pose.round, blend) };
}
}
