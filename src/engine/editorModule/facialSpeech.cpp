#include "facialSpeech.h"
#ifdef USE_EDITOR
#include "audioModule/audioManager.h"
#include "soloud_speech.h"
#include "vectorGraphicsModule/text/fontResource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::EDITOR {
namespace {
	// SoLoud accepts English text and bracketed sequences in its Klatt phone alphabet.
	std::string speechText(const std::string& utf8) {
		constexpr std::array russianPhones { "A", "b", "v", "g", "d", "je", "Z", "z", "i", "j", "k", "l", "m", "n", "O", "p", "rr", "s", "t", "u",
			"f", "x", "ts", "tS", "S", "SS", "", "I", "j", "e", "ju", "jA" };
		std::string result;
		bool inRussian = false;
		bool hasSpeech = false;
		unsigned digits = 0;
		for (auto ch : VECTOR::decodeUtf8(utf8)) {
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

FacialSpeech::FacialSpeech(const std::string& text) {
	const auto input = speechText(text);
	auto speech = std::make_shared<SoLoud::Speech>();
	speech->setParams(1280, 9.f, .45f, KW_TRIANGLE);
	speech->setText(input.c_str());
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
	mVoice.clip = std::move(speech);
	mVoice.data.state = AUDIO::SoundStatus::PLAY;
	AUDIO::AudioManagerAL::GetInstance().play(mVoice);
	if (!mVoice.id) {
		throw std::runtime_error("Audio output is unavailable.");
	}
}

std::optional<MouthPose> FacialSpeech::sample() const {
	const auto time = AUDIO::AudioManagerAL::GetInstance().playbackPosition(mVoice);
	if (!time) {
		return std::nullopt;
	}
	const auto next = std::upper_bound(mCues.begin(), mCues.end(), *time, [](double t, const Cue& cue) { return t < cue.time; });
	if (next == mCues.begin() || next == mCues.end()) {
		return MouthPose {};
	}
	const auto& current = *(next - 1);
	const double transition = std::min(.035, (next->time - current.time) * .5);
	const auto blend = static_cast<float>(std::clamp(1. - (next->time - *time) / transition, 0., 1.));
	return MouthPose { std::lerp(current.pose.jaw, next->pose.jaw, blend), std::lerp(current.pose.round, next->pose.round, blend) };
}
}
#endif
