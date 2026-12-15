#include "animation.h"

namespace IKIGAI::SKELETON {
void makeAdditive(Animation& animation, const Animation* reference) {
	if (reference && reference->channels.size() != animation.channels.size()) {
		throw std::runtime_error("Incompatible additive animation channel count");
	}
	for (size_t i = 0; i < animation.channels.size(); ++i) {
		auto& channel = animation.channels[i];
		const auto* base = reference ? &reference->channels[i] : nullptr;
		if (base && !base->jointName.empty() && !channel.jointName.empty() && base->jointName != channel.jointName) {
			throw std::runtime_error("Incompatible additive animation joint " + channel.jointName);
		}
		if (!channel.translationKeyframes.empty()) {
			const auto origin = base && !base->translationKeyframes.empty() ? base->translationKeyframes.front().translation
																			: channel.translationKeyframes.front().translation;
			for (auto& key : channel.translationKeyframes) {
				key.translation = translationDelta(origin, key.translation);
			}
		}
		if (!channel.rotationKeyframes.empty()) {
			const auto origin
				= base && !base->rotationKeyframes.empty() ? base->rotationKeyframes.front().rotation : channel.rotationKeyframes.front().rotation;
			for (auto& key : channel.rotationKeyframes) {
				key.rotation = rotationDelta(origin, key.rotation);
			}
		}
		if (!channel.scaleKeyframes.empty()) {
			const auto origin = base && !base->scaleKeyframes.empty() ? base->scaleKeyframes.front().scale : channel.scaleKeyframes.front().scale;
			for (auto& key : channel.scaleKeyframes) {
				key.scale = scaleDelta(origin, key.scale);
			}
		}
	}
}

MATH::Vector3f translationDelta(const MATH::Vector3f& reference, MATH::Vector3f additive) {
	return additive - reference;
}

MATH::Vector3f scaleDelta(const MATH::Vector3f& reference, MATH::Vector3f additive) {
	return additive / reference;
}

MATH::QuaternionF rotationDelta(const MATH::QuaternionF& reference, MATH::QuaternionF additive) {
	return MATH::QuaternionF::Conjugate(reference) * additive;
}

std::string trimmedName(const std::string& name) {
	size_t pos = name.find_first_of(':');
	if (pos != std::string::npos) {
		return name.substr(pos + 1);
	}
	return name;
}
}
