#include "audioBlend.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace IKIGAI::AUDIO {
AudioBlend::AudioBlend(const std::vector<AudioParameter>& parameters, const std::vector<AudioLayer>& layers) {
	for (const auto& p : parameters) {
		if (p.name.empty() || resolve(p.name) || !std::isfinite(p.initial) || !std::isfinite(p.smoothing) || p.smoothing < 0.f) {
			throw std::invalid_argument("Invalid or duplicate audio parameter: " + p.name);
		}
		mParameters.push_back({ p.name, p.initial, p.initial, p.smoothing });
	}
	std::unordered_set<std::string> sources;
	for (const auto& layer : layers) {
		if (!sources.insert(layer.source).second) {
			throw std::invalid_argument("Duplicate audio layer: " + layer.source);
		}
		auto& curves = mLayers.emplace_back();
		for (const auto& curve : layer.curves) {
			auto id = resolve(curve.parameter);
			if (!id || curve.keys.empty()) {
				throw std::invalid_argument("Missing audio parameter or keys: " + curve.parameter);
			}
			float previous = -std::numeric_limits<float>::infinity();
			for (const auto& key : curve.keys) {
				if (!std::isfinite(key.x) || key.x <= previous || !std::isfinite(key.y) || key.y < 0.f
					|| (curve.target == ModulationTarget::Pitch && key.y == 0.f)) {
					throw std::invalid_argument("Invalid audio curve: " + curve.parameter);
				}
				previous = key.x;
			}
			curves.push_back({ *id, curve.target, curve.keys });
		}
	}
}
std::optional<AudioBlend::ParameterId> AudioBlend::resolve(std::string_view name) const {
	for (size_t i = 0; i < mParameters.size(); ++i) {
		if (mParameters[i].name == name) {
			return i;
		}
	}
	return {};
}
void AudioBlend::set(ParameterId id, float value) {
	if (!std::isfinite(value)) {
		throw std::invalid_argument("Non-finite audio parameter");
	}
	auto& p = mParameters.at(id);
	p.desired = value;
	if (p.smoothing == 0.f) {
		p.current = value;
	}
}
void AudioBlend::advance(double seconds) {
	if (!(seconds > 0.)) {
		return;
	}
	for (auto& p : mParameters) {
		if (p.smoothing > 0.f) {
			p.current = std::lerp(p.current, p.desired, static_cast<float>(-std::expm1(-seconds / p.smoothing)));
		}
	}
}
VoiceMix AudioBlend::mix(std::size_t layer) const {
	VoiceMix output;
	for (const auto& curve : mLayers.at(layer)) {
		const float x = mParameters[curve.parameter].current;
		const auto& keys = curve.keys;
		const auto upper = std::upper_bound(keys.begin(), keys.end(), x, [](float v, const auto& key) { return v < key.x; });
		float value = keys.front().y;
		if (upper == keys.end()) {
			value = keys.back().y;
		}
		else if (upper != keys.begin()) {
			const auto& left = *(upper - 1);
			value = std::lerp(left.y, upper->y, (x - left.x) / (upper->x - left.x));
		}
		if (curve.target == ModulationTarget::Gain) {
			output.gain *= value;
		}
		else {
			output.pitch *= value;
		}
	}
	return output;
}
}
