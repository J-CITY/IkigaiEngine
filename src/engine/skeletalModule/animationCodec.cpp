#include "animationCodec.h"
#include "skeleton.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::SKELETON {
namespace {
	using MATH::QuaternionF;
	using MATH::Vector3f;

	void require(bool condition, const char* message) {
		if (!condition) {
			throw std::runtime_error(std::string("IKAN: ") + message);
		}
	}

	class Reader {
	public:
		explicit Reader(std::span<const uint8_t> input)
			: bytes(input) { }

		uint8_t byte() {
			require(!bytes.empty(), "truncated data");
			const auto result = bytes.front();
			bytes = bytes.subspan(1);
			return result;
		}
		uint16_t word() {
			const uint16_t lo = byte();
			return static_cast<uint16_t>(lo | (uint16_t(byte()) << 8));
		}
		uint32_t integer() {
			const uint32_t lo = word();
			return lo | (uint32_t(word()) << 16);
		}
		float number() {
			const auto result = std::bit_cast<float>(integer());
			require(std::isfinite(result), "non-finite value");
			return result;
		}
		std::string name() {
			const auto length = word();
			require(length <= bytes.size(), "truncated string");
			std::string result(reinterpret_cast<const char*>(bytes.data()), length);
			bytes = bytes.subspan(length);
			return result;
		}
		Vector3f vector() {
			return { number(), number(), number() };
		}
		void checkBindPose(const Keyframe& bind) {
			const auto position = vector();
			const QuaternionF rotation { number(), number(), number(), number() };
			const auto scale = vector();
			require((bind.translation - position).magnitude() < .001f && (bind.scale - scale).magnitude() < .001f
					&& std::abs(QuaternionF::Length(rotation) - 1.f) < .001f
					&& std::abs(std::abs(QuaternionF::Dot(bind.rotation, rotation)) - 1.f) < .00001f,
				"different bind pose, recook for this skeleton");
		}
		template <class Key> void vectors(std::vector<Key>& keys, Vector3f Key::* field) {
			const auto count = keyCount();
			const bool quantized = count > 4;
			Vector3f lower {};
			Vector3f upper {};
			if (quantized) {
				lower = vector();
				upper = vector();
				for (unsigned axis = 0; axis < 3; ++axis) {
					require(lower[axis] <= upper[axis], "invalid vector range");
				}
			}
			keys.resize(count);
			for (auto& key : keys) {
				key.time = time();
				if (quantized) {
					for (unsigned axis = 0; axis < 3; ++axis) {
						(key.*field)[axis] = std::lerp(lower[axis], upper[axis], float(word()) / 65535.f);
					}
				}
				else {
					key.*field = vector();
				}
			}
		}
		void rotations(std::vector<RotationKey>& keys) {
			keys.resize(keyCount());
			for (auto& key : keys) {
				key.time = time();
				const auto largest = byte();
				require(largest < 4, "invalid quaternion component");
				std::array<float, 4> value {};
				float squared = 0;
				for (size_t axis = 0; axis < 4; ++axis) {
					if (axis == largest) {
						continue;
					}
					value[axis] = (float(word()) - 32767.f) / (32767.f * std::sqrt(2.f));
					squared += value[axis] * value[axis];
				}
				require(squared <= .751f, "invalid smallest-three quaternion");
				value[largest] = std::sqrt(1.f - squared);
				key.rotation = { value[0], value[1], value[2], value[3] };
			}
		}
		bool finished() const {
			return bytes.empty();
		}

	private:
		uint32_t keyCount() {
			const auto count = integer();
			require(count <= keysRemaining && count <= bytes.size() / 10, "invalid key count");
			keysRemaining -= count;
			previousTime = -1.f;
			return count;
		}
		float time() {
			const auto tick = number();
			require(tick >= 0 && tick > previousTime, "unordered key times");
			previousTime = tick;
			return tick;
		}
		std::span<const uint8_t> bytes;
		uint32_t keysRemaining = 4'000'000;
		float previousTime = -1.f;
	};
}

Animation decodeAnimation(std::span<const uint8_t> bytes, const Skeleton& skeleton) {
	Reader reader(bytes);
	require(reader.integer() == 0x4e414b49 && reader.word() == 1, "unsupported format");
	const auto count = reader.word();
	require(count > 0 && count <= MAXBONES && count == skeleton.getNumJolts() && count == skeleton.joints().size(), "skeleton size mismatch");
	Animation result {};
	result.durationInTicks = reader.number();
	result.ticksPerSecond = reader.number();
	require(result.durationInTicks > 0 && result.ticksPerSecond > 0, "invalid clock");
	result.duration = result.durationInTicks / result.ticksPerSecond;
	require(std::isfinite(float(result.duration)) && float(result.duration) > 0, "invalid duration");
	result.name = reader.name();
	result.channels.resize(count);
	for (size_t i = 0; i < count; ++i) {
		auto& channel = result.channels[i];
		const auto& joint = skeleton.joints()[i];
		channel.jointName = reader.name();
		require(channel.jointName == joint.name && int(reader.word()) - 1 == joint.parentIndex, "different skeleton hierarchy");
		reader.checkBindPose(joint.bindPose);
		reader.vectors(channel.translationKeyframes, &TranslationKey::translation);
		reader.rotations(channel.rotationKeyframes);
		reader.vectors(channel.scaleKeyframes, &ScaleKey::scale);
		result.keyframeCount = std::max({ result.keyframeCount, uint32_t(channel.translationKeyframes.size()),
			uint32_t(channel.rotationKeyframes.size()), uint32_t(channel.scaleKeyframes.size()) });
	}
	require(result.keyframeCount > 0 && reader.finished(), "empty animation or unexpected trailing data");
	return result;
}
}
