#include "resourceModule/parser/assimpAnimation.h"
#include "skeletalModule/animationCodec.h"
#include "skeletalModule/animationInstance.h"
#include "skeletalModule/characterAnimation.h"
#include "skeletalModule/motionMatching.h"
#include "skeletalModule/skeleton.h"

#include <algorithm>
#include <array>
#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <bit>
#include <charconv>
#include <cmath>
#include <filesystem>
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
	std::string sourceRoot;
	std::string sourcePrefix;
	std::string targetPrefix;
	std::map<std::string, std::string> mapping;
	std::set<std::string> translated;
	std::set<std::string> alignChildren;
	std::string motionRoot;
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
		"Usage: IkigaiAnimationCooker skeleton clip output.ikanim [--source-root node] [--target skeleton] [--source-prefix prefix] [--target-prefix "
		"prefix] [--map "
		"source=target] [--root-scale ratio] [--translate joint] [--in-place-root joint] [--align-child joint] "
		"[--position-error units] [--angle-error degrees] [--scale-error amount]");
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
		else if (flag == "--source-root") {
			require(!value.empty(), "Missing source root node");
			options.sourceRoot = value;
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
		else if (flag == "--in-place-root") {
			require(!value.empty(), "Missing motion root");
			options.motionRoot = value;
		}
		else if (flag == "--align-child") {
			options.alignChildren.insert(value);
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
	require(options.alignChildren.empty() || (!options.motionRoot.empty() && !options.target.empty()),
		"--align-child requires --in-place-root and --target");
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

// Animation-only glTFs have a node hierarchy but no skin weights. Preserve
// unweighted motion roots and IK targets in the explicitly selected subtree.
void appendJoint(Skeleton& skeleton, const aiNode& node, int parent) {
	auto& joints = skeleton.joints();
	require(joints.size() < MAXBONES, "Source hierarchy exceeds the joint limit");
	const int index = static_cast<int>(joints.size());
	Joint joint {};
	joint.name = trimmedName(node.mName.C_Str());
	joint.parentIndex = parent;
	aiVector3D scale {};
	aiVector3D position {};
	aiQuaternion rotation {};
	node.mTransformation.Decompose(scale, rotation, position);
	joint.bindPose.translation = { position.x, position.y, position.z };
	joint.bindPose.rotation = { rotation.x, rotation.y, rotation.z, rotation.w };
	joint.bindPose.scale = { scale.x, scale.y, scale.z };
	joints.push_back(std::move(joint));
	for (unsigned int i = 0; i < node.mNumChildren; ++i) {
		appendJoint(skeleton, *node.mChildren[i], index);
	}
}

Skeleton loadSkeleton(const std::string& path, const std::string& sourceRoot = {}) {
	Assimp::Importer importer;
	Skeleton result;
	const auto* scene = read(importer, path);
	if (sourceRoot.empty()) {
		require(IKIGAI::RESOURCES::importAssimpSkeleton(scene, result), "Cannot read skeleton " + path);
	}
	else {
		const auto* node = scene->mRootNode ? scene->mRootNode->FindNode(sourceRoot.c_str()) : nullptr;
		require(node, "Missing source root node " + sourceRoot);
		appendJoint(result, *node, -1);
		result.setNumJoints(static_cast<uint32_t>(result.joints().size()));
	}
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

// Retarget a locomotion clip in model space, keeping the animated motion root
// separate from the pelvis. Intermediate unmapped spine and neck joints still
// contribute their rotations to the next mapped descendant.
Animation inPlace(
	Animation clip, const Skeleton& source, const Skeleton& target, const Options& options, const std::vector<int>& mapping, float scale) {
	const auto& from = source.joints();
	const auto& to = target.joints();
	const int root = source.findJointIndex(options.motionRoot);
	require(root == 0 && mapping[root] < 0 && from[root].parentIndex == -1, "Expected an unmapped top-level motion root");
	const auto sourceBind = bindRotations(source);
	auto targetBind = bindRotations(target);
	std::vector<int> inverse(to.size(), -1);
	for (size_t i = 0; i < from.size(); ++i) {
		if (mapping[i] >= 0) {
			inverse[mapping[i]] = static_cast<int>(i);
		}
	}
	// Rotate the destination reference axes from a T-pose into the source
	// A-pose. Keep the destination bone lengths and the original skin bind.
	std::set<int> aligned;
	for (const auto& name : options.alignChildren) {
		const int child = source.findJointIndex(name);
		require(child > 0 && mapping[child] >= 0, "Missing mapped child " + name);
		int parent = from[child].parentIndex;
		auto direction = from[child].bindPose.translation;
		// Some hands have metacarpals between the wrist and the first
		// mapped phalanx. Accumulate their rest transforms as well.
		while (parent >= 0 && mapping[parent] < 0) {
			const auto& bind = from[parent].bindPose;
			direction = bind.translation + bind.rotation * (bind.scale * direction);
			parent = from[parent].parentIndex;
		}
		const int dest = to[mapping[child]].parentIndex;
		require(parent >= 0 && dest >= 0 && mapping[parent] == dest && aligned.insert(dest).second, "Invalid alignment chain for " + name);
		const auto a = targetBind[dest] * to[mapping[child]].bindPose.translation;
		const auto b = sourceBind[parent] * direction;
		const auto axis = Vector3f::Cross(a, b);
		const float scalar = a.magnitude() * b.magnitude() + Vector3f::Dot(a, b);
		require(scalar > 1.e-8f, "Degenerate alignment for " + name);
		const auto correction = QuaternionF::Normalize({ axis.x, axis.y, axis.z, scalar });
		targetBind[dest] = QuaternionF::Normalize(correction * targetBind[dest]);
	}
	// Inherit the corrected reference orientation down to the fingertips.
	// An independently aligned descendant starts its own reference frame.
	for (size_t j = 0; j < to.size(); ++j) {
		const int parent = to[j].parentIndex;
		if (parent >= 0 && !aligned.contains(static_cast<int>(j))) {
			targetBind[j] = QuaternionF::Normalize(targetBind[parent] * to[j].bindPose.rotation);
		}
	}
	constexpr int sampleRate = 30;
	const double intervals = clip.duration * sampleRate;
	require(intervals >= 1 && intervals <= 1000000 && std::abs(intervals - std::round(intervals)) < .001,
		"Expected a locomotion clip on the 30 Hz sample grid");
	Animation result {};
	result.name = clip.name;
	result.duration = clip.duration;
	result.ticksPerSecond = sampleRate;
	result.durationInTicks = std::round(intervals);
	result.keyframeCount = static_cast<uint32_t>(result.durationInTicks) + 1;
	result.channels.resize(to.size());
	AnimSample sampler(std::make_shared<Skeleton>(source), std::make_shared<Animation>(std::move(clip)));
	sampler.setLooping(false);
	std::vector<QuaternionF> sourceWorld(from.size());
	std::vector<QuaternionF> targetWorld(to.size());
	for (uint32_t frame = 0; frame < result.keyframeCount; ++frame) {
		sampler.seek(static_cast<float>(frame) / sampleRate);
		const auto& pose = *sampler.getPose();
		sourceWorld[root] = sourceBind[root];
		for (size_t i = 1; i < from.size(); ++i) {
			const int parent = from[i].parentIndex;
			require(parent >= 0, "Expected a single motion root");
			sourceWorld[i] = QuaternionF::Normalize(sourceWorld[parent] * pose.keyframes[i].rotation);
		}
		for (size_t j = 0; j < to.size(); ++j) {
			const int i = inverse[j];
			const int parent = to[j].parentIndex;
			const auto parentRotation = parent < 0 ? QuaternionF {} : targetWorld[parent];
			if (i < 0) {
				targetWorld[j] = parentRotation * to[j].bindPose.rotation;
				continue;
			}
			auto& channel = result.channels[j];
			channel.jointName = to[j].name;
			targetWorld[j] = QuaternionF::Normalize(sourceWorld[i] * QuaternionF::Conjugate(sourceBind[i]) * targetBind[j]);
			const double tick = frame;
			channel.rotationKeyframes.push_back({ tick, QuaternionF::Conjugate(parentRotation) * targetWorld[j] });
			if (options.translated.contains(from[i].name)) {
				const auto delta = pose.keyframes[i].translation - from[i].bindPose.translation;
				const auto rotation = QuaternionF::Conjugate(parentRotation) * sourceWorld[from[i].parentIndex];
				channel.translationKeyframes.push_back({ tick, to[j].bindPose.translation + (rotation * delta) * scale });
			}
		}
	}
	return result;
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
	if (!options.motionRoot.empty()) {
		return inPlace(std::move(animation), source, target, options, mapping, ratio);
	}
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

// Emit model-space positions and local orientations from the compressed target
// clips. The profile builder joins these samples with authored root trajectories.
void sampleMotion(int argc, char** argv) {
	require(argc >= 5, "Usage: --motion-samples rig output.samples joint ...");
	auto rig = std::make_shared<Skeleton>(loadSkeleton(argv[2]));
	std::vector<int> joints;
	for (int i = 4; i < argc; ++i) {
		int joint = rig->findJointIndex(argv[i]);
		require(joint >= 0, "Unknown feature joint " + std::string(argv[i]));
		joints.push_back(joint);
	}
	std::ofstream output(argv[3], std::ios::binary);
	std::string path;
	while (std::getline(std::cin, path)) {
		if (path.empty()) {
			continue;
		}
		std::ifstream input(path, std::ios::binary);
		require(input.good(), "Missing IKAN " + path);
		std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(input), {});
		const auto hash = IKIGAI::SKELETON::MOTION::fingerprint(bytes);
		auto clip = std::make_shared<Animation>(decodeAnimation(bytes, *rig));
		AnimSample sample(rig, clip);
		sample.setLooping(false);
		auto count = uint32_t(std::round(clip->duration * IKIGAI::SKELETON::MOTION::sampleRate)) + 1;
		require(count > 1 && count < 1000000, "Invalid duration " + path);
		output.write(reinterpret_cast<const char*>(&hash), sizeof(hash));
		output.write(reinterpret_cast<const char*>(&count), sizeof(count));
		for (uint32_t frame = 0; frame < count; ++frame) {
			sample.seek(float(frame) / IKIGAI::SKELETON::MOTION::sampleRate);
			const auto& pose = *sample.getPose();
			const auto points = CHARACTER::positions(*rig, pose);
			for (int joint : joints) {
				const auto& p = points[joint];
				const auto& q = pose.keyframes[joint].rotation;
				const float values[] = { p.x, p.y, p.z, q.x, q.y, q.z, q.w };
				output.write(reinterpret_cast<const char*>(values), sizeof(values));
			}
		}
	}
	output.close();
	require(output.good(), "Cannot write motion samples");
}
void cookMotionIndex(int argc, char** argv) {
	namespace MM = IKIGAI::SKELETON::MOTION;
	require(argc == 8, "Usage: IkigaiAnimationCooker --motion-index skeleton output.ikmm pelvis leftFoot rightFoot unitsToMeters");
	const auto rig = std::make_shared<Skeleton>(loadSkeleton(argv[2]));
	const std::filesystem::path destination = argv[3];
	require(destination.extension() == ".ikmm", "Expected an .ikmm output");
	const int pelvis = rig->findJointIndex(argv[4]);
	const int left = rig->findJointIndex(argv[5]);
	const int right = rig->findJointIndex(argv[6]);
	const float units = tolerance(argv[7]);
	require(pelvis >= 0 && left >= 0 && right >= 0 && left != right && left != pelvis && right != pelvis && units > 0, "Invalid motion rig");
	// The batch tool streams sampled UE trajectories and contact masks. Only
	// the target pose comes from the decoded, compressed, in-place animation.
	std::vector<MM::Clip> clips;
	std::string name;
	while (std::cin >> name) {
		require(std::filesystem::path(name).filename() == name && name.ends_with(".ikanim"), "Expected a local IKAN clip name");
		std::ifstream input(destination.parent_path() / name, std::ios::binary);
		require(input.good(), "Missing motion clip " + name);
		std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(input), {});
		auto animation = std::make_shared<Animation>(decodeAnimation(bytes, *rig));
		MM::Clip clip {};
		clip.name = name;
		clip.fingerprint = MM::fingerprint(bytes);
		std::string gait;
		std::string ending;
		size_t count = 0;
		require(bool(std::cin >> gait >> ending >> count) && count > 1 && count <= 1000000
				&& std::abs(animation->duration * MM::sampleRate - double(count - 1)) < .001,
			"Invalid sample count for " + name);
		if (gait == "walk") {
			clip.gait = MM::Gait::Walk;
		}
		else if (gait == "run") {
			clip.gait = MM::Gait::Run;
		}
		else {
			require(gait == "stand", "Unknown gait " + gait);
		}
		if (ending == "loop") {
			clip.ending = MM::Ending::Loop;
		}
		else if (ending == "hold") {
			clip.ending = MM::Ending::Hold;
		}
		else {
			require(ending == "exclude", "Unknown ending " + ending);
		}
		AnimSample sampler(rig, animation);
		sampler.setLooping(false);
		clip.frames.resize(count);
		for (size_t i = 0; i < count; ++i) {
			auto& frame = clip.frames[i];
			unsigned contacts = 0;
			require(bool(std::cin >> frame.root.position.x >> frame.root.position.z >> frame.root.yawRadians >> contacts) && contacts <= 3,
				"Invalid trajectory for " + name);
			frame.contacts = static_cast<uint8_t>(contacts);
			sampler.seek(static_cast<float>(i) / MM::sampleRate);
			const auto points = CHARACTER::positions(*rig, *sampler.getPose());
			frame.pelvis = points[pelvis] * units;
			frame.leftFoot = points[left] * units;
			frame.rightFoot = points[right] * units;
		}
		clips.push_back(std::move(clip));
	}
	const auto database = MM::Database::build(clips);
	const auto data = database.encode();
	const auto restored = MM::Database::decode(data, database.dependencies());
	require(restored.encode() == data, "Motion database round-trip failed");
	std::ofstream output(destination, std::ios::binary);
	output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
	output.close();
	require(output.good(), "Cannot write motion database");
	std::cout << clips.size() << " clips, " << restored.candidates().size() << " candidates, " << data.size() << " bytes\n";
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
		if (argc > 1 && std::string_view(argv[1]) == "--motion-samples") {
			sampleMotion(argc, argv);
			return 0;
		}
		if (argc > 1 && std::string_view(argv[1]) == "--motion-index") {
			cookMotionIndex(argc, argv);
			return 0;
		}
		const auto options = parse(argc, argv);
		auto rig = loadSkeleton(options.source, options.sourceRoot);
		auto clip = loadAnimation(options.clip, rig);
		if (!options.target.empty()) {
			auto target = loadSkeleton(options.target);
			clip = retarget(std::move(clip), rig, target, options);
			rig = std::move(target);
		}
		else if (!options.motionRoot.empty()) {
			// With a native rig, only remove the dedicated trajectory channel.
			// The sampler falls back to its bind transform and keeps pelvis sway.
			const int root = rig.findJointIndex(options.motionRoot);
			require(root >= 0 && rig.joints()[root].parentIndex < 0, "Expected a top-level motion root");
			clip.channels.at(root) = AnimationChannel {};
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
