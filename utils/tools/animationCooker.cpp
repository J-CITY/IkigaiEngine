#include "resourceModule/parser/assimpAnimation.h"
#include "skeletalModule/animationCodec.h"
#include "skeletalModule/skeleton.h"

#include <algorithm>
#include <array>
#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace {
using namespace IKIGAI::SKELETON;
using IKIGAI::MATH::QuaternionF;
using IKIGAI::MATH::Vector3f;

struct Options {
	std::string source;
	std::string clip;
	std::string output;
	std::string target;
	std::string sourcePrefix;
	std::string targetPrefix;
	std::map<std::string, std::string> mapping;
	std::set<std::string> translated;
	float rootScale = 0;
	float positionError = .0001f;
	float angleError = .05f;
	float scaleError = .0001f;
};

void require(bool valid, const std::string& message) {
	if (!valid) {
		throw std::runtime_error(message);
	}
}

float tolerance(const std::string& text) {
	float value = 0;
	const auto end = text.data() + text.size();
	const auto result = std::from_chars(text.data(), end, value);
	require(result.ec == std::errc() && result.ptr == end && std::isfinite(value) && value >= 0, "Expected a non-negative number: " + text);
	return value;
}

Options parse(int argc, char** argv) {
	require(argc >= 4,
		"Usage: IkigaiAnimationCooker skeleton clip output.ikanim [--target skeleton] [--source-prefix prefix] [--target-prefix prefix] [--map "
		"source=target] [--root-scale ratio] [--translate joint] [--position-error units] [--angle-error degrees] [--scale-error amount]");
	Options options {};
	options.source = argv[1];
	options.clip = argv[2];
	options.output = argv[3];
	require(options.output.ends_with(".ikanim"), "Output must have extension .ikanim");
	for (int index = 4; index < argc; index += 2) {
		const std::string flag = argv[index];
		require(index + 1 < argc, "Missing value for " + flag);
		const std::string value = argv[index + 1];
		if (flag == "--target") {
			options.target = value;
		}
		else if (flag == "--source-prefix") {
			options.sourcePrefix = value;
		}
		else if (flag == "--target-prefix") {
			options.targetPrefix = value;
		}
		else if (flag == "--map") {
			const auto split = value.find('=');
			require(split != std::string::npos && split > 0 && split + 1 < value.size(), "Expected source=target");
			require(options.mapping.emplace(value.substr(0, split), value.substr(split + 1)).second, "Duplicate source mapping: " + value);
		}
		else if (flag == "--translate") {
			options.translated.insert(value);
		}
		else if (flag == "--root-scale") {
			options.rootScale = tolerance(value);
			require(options.rootScale > 0, "Root scale must be positive");
		}
		else if (flag == "--position-error") {
			options.positionError = tolerance(value);
		}
		else if (flag == "--angle-error") {
			options.angleError = tolerance(value);
			require(options.angleError < 180.f, "Angle error must be less than 180 degrees");
		}
		else if (flag == "--scale-error") {
			options.scaleError = tolerance(value);
		}
		else {
			throw std::runtime_error("Unknown option " + flag);
		}
	}
	require(!options.target.empty()
			|| (options.mapping.empty() && options.translated.empty() && options.rootScale == 0 && options.sourcePrefix.empty()
				&& options.targetPrefix.empty()),
		"Retargeting options require --target");
	return options;
}

const aiScene* read(Assimp::Importer& importer, const std::string& path) {
	importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, false);
	auto scene = importer.ReadFile(path, aiProcess_Triangulate | aiProcess_GenSmoothNormals | aiProcess_FlipUVs);
	require(scene, "Cannot import " + path + ": " + importer.GetErrorString());
	return scene;
}

Skeleton loadSkeleton(const std::string& path) {
	Assimp::Importer importer;
	Skeleton result;
	require(IKIGAI::RESOURCES::importAssimpSkeleton(read(importer, path), result), "Cannot read skeleton " + path);
	require(result.getNumJolts() > 0 && result.getNumJolts() <= MAXBONES && result.getNumJolts() == result.joints().size(),
		"Invalid or oversized skin on " + path);
	std::set<std::string> names;
	for (const auto& joint : result.joints()) {
		require(!joint.name.empty() && names.insert(joint.name).second, "Ambiguous joint " + joint.name);
	}
	return result;
}

Animation loadAnimation(const std::string& path, Skeleton& source) {
	Assimp::Importer importer;
	Animation result {};
	require(IKIGAI::RESOURCES::importAssimpAnimation(read(importer, path), source, result), "Cannot read first animation in " + path);
	return result;
}

std::vector<QuaternionF> bindRotations(const Skeleton& skeleton) {
	std::vector<QuaternionF> world;
	for (const auto& joint : skeleton.joints()) {
		const auto parent = joint.parentIndex < 0 ? QuaternionF {} : world.at(size_t(joint.parentIndex));
		world.push_back(QuaternionF::Normalize(parent * joint.bindPose.rotation));
	}
	return world;
}

Animation retarget(Animation animation, const Skeleton& source, const Skeleton& target, const Options& options) {
	const auto& from = source.joints();
	const auto& to = target.joints();
	std::vector<int> mapping(from.size(), -1);
	std::set<int> destinations;
	for (const auto& [name, other] : options.mapping) {
		const auto a = source.findJointIndex(name);
		const auto b = target.findJointIndex(other);
		require(a >= 0 && b >= 0, "Missing joint in mapping " + name + "=" + other);
		require(destinations.insert(b).second, "Multiple sources mapped to " + other);
		mapping[a] = b;
	}
	for (size_t i = 0; i < from.size(); ++i) {
		if (!from[i].name.starts_with(options.sourcePrefix)) {
			continue;
		}
		const int index = target.findJointIndex(options.targetPrefix + from[i].name.substr(options.sourcePrefix.size()));
		if (mapping[i] < 0 && index >= 0 && destinations.insert(index).second) {
			mapping[i] = index;
		}
	}
	require(!destinations.empty(), "No shared joints. Specify --map or joint prefixes");
	for (const auto& name : options.translated) {
		const int index = source.findJointIndex(name);
		require(index >= 0 && mapping[index] >= 0, "No mapped translation joint " + name);
	}
	// Relative motion between mapped parents is only defined for compatible hierarchies.
	// Unmapped helper joints are allowed and keep their target rest pose.
	std::vector<float> ratios;
	for (size_t i = 0; i < mapping.size(); ++i) {
		if (mapping[i] < 0) {
			continue;
		}
		const auto& destination = to[mapping[i]];
		int a = from[i].parentIndex;
		int b = destination.parentIndex;
		while (a >= 0 && mapping[a] < 0) {
			a = from[a].parentIndex;
		}
		while (b >= 0 && !destinations.contains(b)) {
			b = to[b].parentIndex;
		}
		require((a < 0 ? -1 : mapping[a]) == b, "Mismatched ancestry for " + from[i].name + " -> " + destination.name);
		const float length = from[i].bindPose.translation.magnitude();
		const float otherLength = destination.bindPose.translation.magnitude();
		if (a >= 0 && a == from[i].parentIndex && b == destination.parentIndex && length > .00001f && otherLength > .00001f) {
			ratios.push_back(otherLength / length);
		}
	}
	std::sort(ratios.begin(), ratios.end());
	const float ratio = options.rootScale > 0 ? options.rootScale : ratios.empty() ? 1.f : ratios[ratios.size() / 2];
	std::cout << "Retargeting " << destinations.size() << "/" << from.size() << " joints, root scale " << ratio << "\n";
	const auto sourceWorld = bindRotations(source);
	const auto targetWorld = bindRotations(target);
	auto channels = std::move(animation.channels);
	animation.channels.assign(to.size(), {});
	for (size_t i = 0; i < mapping.size(); ++i) {
		const auto index = mapping[i];
		if (index < 0) {
			continue;
		}
		const auto& a = from[i];
		const auto& b = to[index];
		auto& output = animation.channels[index];
		output = std::move(channels[i]);
		output.jointName = b.name;
		const auto sourceParent = a.parentIndex < 0 ? QuaternionF {} : sourceWorld[a.parentIndex];
		const auto targetParent = b.parentIndex < 0 ? QuaternionF {} : targetWorld[b.parentIndex];
		// Express the source local rotation in the destination parent frame, then
		// replace the source rest orientation with the target rest orientation.
		const auto frame = QuaternionF::Conjugate(targetParent) * sourceParent;
		const auto offset = QuaternionF::Conjugate(sourceWorld[i]) * targetWorld[index];
		for (auto& key : output.rotationKeyframes) {
			key.rotation = QuaternionF::Normalize(frame * key.rotation * offset);
		}
		const bool translated = a.parentIndex < 0 || options.translated.contains(a.name);
		for (auto& key : output.translationKeyframes) {
			key.translation
				= translated ? b.bindPose.translation + (frame * (key.translation - a.bindPose.translation)) * ratio : b.bindPose.translation;
		}
		for (auto& key : output.scaleKeyframes) {
			key.scale = b.bindPose.scale * (key.scale / a.bindPose.scale);
		}
	}
	return animation;
}

float error(Vector3f a, Vector3f b) {
	return (a - b).magnitude();
}
float error(QuaternionF a, QuaternionF b) {
	// Chord length is stable for small angles, unlike acos(dot(a, b)).
	if (QuaternionF::Dot(a, b) < 0) {
		b = b * -1.f;
	}
	return QuaternionF::Length(a - b);
}

template <class Key, class Value, class Interpolate> void reduce(std::vector<Key>& keys, Value Key::* field, Interpolate interpolate, float maximum) {
	if (keys.empty()) {
		return;
	}
	float lastTime = -1;
	size_t distinct = 0;
	for (auto& key : keys) {
		const float t = float(key.time);
		require(t >= 0 && std::isfinite(t) && t >= lastTime, "Key times must be non-negative and ordered");
		// FBX can contain multiple keys at one float tick. Keep the last like AnimSample.
		if (t != lastTime) {
			++distinct;
		}
		key.time = t;
		keys[distinct - 1] = key;
		lastTime = t;
	}
	keys.resize(distinct);
	bool constant = true;
	for (const auto& key : keys) {
		const auto distance = error(keys.front().*field, key.*field);
		require(std::isfinite(distance), "Non-finite track value");
		constant = constant && distance <= maximum;
	}
	if (constant) {
		keys.resize(1);
		return;
	}
	// Split where the largest local interpolation error exceeds the threshold.
	std::vector<bool> keep(keys.size(), false);
	keep.front() = true;
	keep.back() = true;
	std::vector<std::pair<size_t, size_t>> ranges { { 0, keys.size() - 1 } };
	while (!ranges.empty()) {
		const auto [first, last] = ranges.back();
		ranges.pop_back();
		float largest = maximum;
		size_t split = first;
		for (size_t i = first + 1; i < last; ++i) {
			const float t = float((keys[i].time - keys[first].time) / (keys[last].time - keys[first].time));
			const auto deviation = error(interpolate(keys[first].*field, keys[last].*field, t), keys[i].*field);
			if (deviation > largest) {
				largest = deviation;
				split = i;
			}
		}
		if (split != first) {
			keep[split] = true;
			ranges.emplace_back(first, split);
			ranges.emplace_back(split, last);
		}
	}
	size_t output = 0;
	for (size_t i = 0; i < keys.size(); ++i) {
		if (keep[i]) {
			keys[output++] = keys[i];
		}
	}
	keys.resize(output);
}

void compress(Animation& animation, const Options& options) {
	for (auto& channel : animation.channels) {
		for (auto& key : channel.rotationKeyframes) {
			require(std::abs(QuaternionF::Length(key.rotation) - 1.f) < .01f, "Invalid rotation for " + channel.jointName);
			key.rotation = QuaternionF::Normalize(key.rotation);
		}
		reduce(channel.translationKeyframes, &TranslationKey::translation, Vector3f::Lerp, options.positionError);
		reduce(channel.rotationKeyframes, &RotationKey::rotation, QuaternionF::Slerp,
			2.f * std::sin(IKIGAI::MATH::TO_RADIANS(options.angleError) * .25f));
		reduce(channel.scaleKeyframes, &ScaleKey::scale, Vector3f::Lerp, options.scaleError);
	}
}
class Writer {
public:
	void byte(uint8_t value) {
		bytes.push_back(value);
	}
	void word(uint16_t value) {
		byte(uint8_t(value));
		byte(uint8_t(value >> 8));
	}
	void integer(uint32_t value) {
		word(uint16_t(value));
		word(uint16_t(value >> 16));
	}
	void number(float value) {
		require(std::isfinite(value), "Cannot encode a non-finite number");
		integer(std::bit_cast<uint32_t>(value));
	}
	void name(const std::string& value) {
		require(value.size() <= std::numeric_limits<uint16_t>::max(), "Name too long");
		word(uint16_t(value.size()));
		bytes.insert(bytes.end(), value.begin(), value.end());
	}
	void vector(Vector3f value) {
		number(value.x);
		number(value.y);
		number(value.z);
	}
	void bindPose(const Keyframe& bind) {
		vector(bind.translation);
		number(bind.rotation.x);
		number(bind.rotation.y);
		number(bind.rotation.z);
		number(bind.rotation.w);
		vector(bind.scale);
	}
	template <class Key> void vectors(const std::vector<Key>& keys, Vector3f Key::* field) {
		integer(uint32_t(keys.size()));
		// A 24-byte range only pays for itself on tracks longer than four keys.
		if (keys.size() <= 4) {
			for (const auto& key : keys) {
				number(float(key.time));
				vector(key.*field);
			}
			return;
		}
		auto lower = keys.front().*field;
		auto upper = lower;
		for (const auto& key : keys) {
			for (unsigned i = 0; i < 3; ++i) {
				lower[i] = std::min(lower[i], (key.*field)[i]);
				upper[i] = std::max(upper[i], (key.*field)[i]);
			}
		}
		vector(lower);
		vector(upper);
		for (const auto& key : keys) {
			number(float(key.time));
			for (unsigned i = 0; i < 3; ++i) {
				const auto width = double(upper[i]) - lower[i];
				word(width == 0 ? 0 : uint16_t(std::lround((double((key.*field)[i]) - lower[i]) * 65535. / width)));
			}
		}
	}
	void rotations(const std::vector<RotationKey>& keys) {
		integer(uint32_t(keys.size()));
		for (const auto& key : keys) {
			number(float(key.time));
			const auto& q = key.rotation;
			const std::array<float, 4> values { q.x, q.y, q.z, q.w };
			const auto largest = std::max_element(values.begin(), values.end(), [](float a, float b) { return std::abs(a) < std::abs(b); });
			byte(uint8_t(largest - values.begin()));
			// q and -q produce the same rotation. Make the omitted component positive.
			const float factor = std::copysign(32767.f * std::sqrt(2.f), *largest);
			for (auto it = values.begin(); it != values.end(); ++it) {
				if (it != largest) {
					word(uint16_t(32767 + std::lround(*it * factor)));
				}
			}
		}
	}
	std::vector<uint8_t> bytes;
};

std::vector<uint8_t> encode(const Animation& clip, const Skeleton& rig) {
	Writer writer;
	writer.integer(0x4e414b49);
	writer.word(1);
	writer.word(uint16_t(rig.joints().size()));
	writer.number(float(clip.durationInTicks));
	writer.number(float(clip.ticksPerSecond));
	writer.name(clip.name);
	for (size_t i = 0; i < rig.joints().size(); ++i) {
		const auto& joint = rig.joints()[i];
		const auto& channel = clip.channels[i];
		writer.name(joint.name);
		writer.word(uint16_t(joint.parentIndex + 1));
		writer.bindPose(joint.bindPose);
		writer.vectors(channel.translationKeyframes, &TranslationKey::translation);
		writer.rotations(channel.rotationKeyframes);
		writer.vectors(channel.scaleKeyframes, &ScaleKey::scale);
	}
	return std::move(writer.bytes);
}

size_t keyCount(const Animation& animation) {
	size_t total = 0;
	for (const auto& channel : animation.channels) {
		total += channel.translationKeyframes.size() + channel.rotationKeyframes.size() + channel.scaleKeyframes.size();
	}
	return total;
}
}

int main(int argc, char** argv) {
	try {
		const auto options = parse(argc, argv);
		auto rig = loadSkeleton(options.source);
		auto clip = loadAnimation(options.clip, rig);
		if (!options.target.empty()) {
			auto target = loadSkeleton(options.target);
			clip = retarget(std::move(clip), rig, target, options);
			rig = std::move(target);
		}
		const auto before = keyCount(clip);
		compress(clip, options);
		const auto data = encode(clip, rig);
		const auto verified = decodeAnimation(data, rig);
		require(keyCount(verified) == keyCount(clip), "Round-trip verification failed");
		std::ofstream output(options.output, std::ios::binary);
		output.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
		output.close();
		require(output.good(), "Could not write " + options.output);
		std::cout << before << " -> " << keyCount(verified) << " keys, " << data.size() << " bytes, " << verified.duration << " seconds\n";
		return 0;
	} catch (const std::exception& error) {
		std::cerr << "Animation cooker: " << error.what() << "\n";
		return 1;
	}
}
