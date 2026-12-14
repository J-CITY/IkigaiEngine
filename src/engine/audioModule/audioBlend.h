#pragma once
#include "mathModule/math.h"
#include <optional>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace IKIGAI::AUDIO {
enum class ModulationTarget { Gain, Pitch };
struct AudioParameter {
	std::string name {};
	float initial = 0.f;
	float smoothing = 0.f;
	template <class C> static void serde(C& c, AudioParameter& v) {
		serde::serde_struct(c, v)
			.field(&AudioParameter::name, "Name")
			.field(&AudioParameter::initial, "Initial", serde::attribute::default_ { 0.f })
			.field(&AudioParameter::smoothing, "SmoothingSeconds", serde::attribute::default_ { 0.f });
	}
};
struct AudioCurve {
	std::string parameter {};
	ModulationTarget target = ModulationTarget::Gain;
	std::vector<MATH::Vector2f> keys {};
	template <class C> static void serde(C& c, AudioCurve& v) {
		serde::serde_struct(c, v).field(&AudioCurve::parameter, "Parameter").field(&AudioCurve::target, "Target").field(&AudioCurve::keys, "Keys");
	}
};
struct AudioLayer {
	std::string source {};
	std::vector<AudioCurve> curves {};
	template <class C> static void serde(C& c, AudioLayer& v) {
		serde::serde_struct(c, v).field(&AudioLayer::source, "Source").field(&AudioLayer::curves, "Curves");
	}
};
struct VoiceMix {
	float gain = 1.f;
	float pitch = 1.f;
};

class AudioBlend {
public:
	using ParameterId = std::size_t;
	AudioBlend(const std::vector<AudioParameter>& parameters, const std::vector<AudioLayer>& layers);
	std::optional<ParameterId> resolve(std::string_view name) const;
	void set(ParameterId id, float value);
	void advance(double seconds);
	VoiceMix mix(std::size_t layer) const;

private:
	struct Parameter {
		std::string name;
		float current = 0.f;
		float desired = 0.f;
		float smoothing = 0.f;
	};
	struct Curve {
		ParameterId parameter = 0;
		ModulationTarget target = ModulationTarget::Gain;
		std::vector<MATH::Vector2f> keys {};
	};
	std::vector<Parameter> mParameters {};
	std::vector<std::vector<Curve>> mLayers {};
};
}
