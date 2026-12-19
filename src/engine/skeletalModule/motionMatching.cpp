#include "motionMatching.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace IKIGAI::SKELETON::MOTION {
namespace {
	using Vec = MATH::Vector3f;
	void check(bool ok, const std::string& message) {
		if (!ok) {
			throw std::runtime_error("IKMM: " + message);
		}
	}
	Vec rotate(const Vec& point, float yaw) {
		const float c = std::cos(yaw);
		const float s = std::sin(yaw);
		return { c * point.x + s * point.z, point.y, c * point.z - s * point.x };
	}
	Vec world(const Frame& frame, Vec Frame::* joint) {
		return frame.root.position + rotate(frame.*joint, frame.root.yawRadians);
	}

	// The last key of a loop repeats the first pose at a new root transform.
	// Continue that transform across the seam, including the previous cycle at t < 0.
	Frame sample(const Clip& clip, int index) {
		const int last = static_cast<int>(clip.frames.size()) - 1;
		if (index >= 0 && index <= last) {
			return clip.frames[index];
		}
		if (clip.ending != Ending::Loop) {
			return clip.frames[std::clamp(index, 0, last)];
		}
		const bool backward = index < 0;
		Frame result = clip.frames[backward ? last + index : index - last];
		const auto& start = clip.frames[backward ? last : 0].root;
		const auto& end = clip.frames[backward ? 0 : last].root;
		const float delta = end.yawRadians - start.yawRadians;
		result.root.position = end.position + rotate(result.root.position - start.position, delta);
		result.root.yawRadians += delta;
		return result;
	}
	Features normalize(Features values, const Features& mean, const Features& inverse) {
		for (size_t i = 0; i < values.size(); ++i) {
			values[i] = (values[i] - mean[i]) * inverse[i];
			if (!std::isfinite(values[i])) {
				throw std::runtime_error("IKMM: non-finite feature");
			}
		}
		return values;
	}
}
Features extract(const Frame& previous, const Frame& current, const Frame& next, const std::array<PathPoint, 3>& future) {
	Features data {};
	size_t index = 0;
	const auto append = [&](const Vec& v) {
		data[index++] = v.x;
		data[index++] = v.y;
		data[index++] = v.z;
	};
	const float inverseYaw = -current.root.yawRadians;
	for (const auto joint : { &Frame::leftFoot, &Frame::rightFoot, &Frame::pelvis }) {
		if (joint != &Frame::pelvis) {
			append(current.*joint);
		}
		append(rotate(world(next, joint) - world(previous, joint), inverseYaw) * (sampleRate * .5f));
	}
	for (const auto& point : future) {
		const auto offset = rotate(point.position - current.root.position, inverseYaw);
		data[index++] = offset.x;
		data[index++] = offset.z;
		data[index++] = std::sin(point.yawRadians + inverseYaw);
		data[index++] = std::cos(point.yawRadians + inverseYaw);
	}
	return data;
}

Database Database::build(std::span<const Clip> clips) {
	Database result;
	std::unordered_set<std::string> names;
	std::array<double, 27> sums {};
	std::array<double, 27> squares {};
	for (const auto& clip : clips) {
		check(!clip.name.empty() && names.insert(clip.name).second, "empty or duplicate clip name");
		check(clip.frames.size() > size_t(horizons.back() + 1) && clip.frames.size() <= 1000000, "invalid clip length: " + clip.name);
		const auto id = static_cast<uint32_t>(result.mDependencies.size());
		result.mDependencies.push_back({ clip.name, clip.fingerprint });
		const int first = clip.ending == Ending::Loop ? 0 : 1;
		const int limit = static_cast<int>(clip.frames.size())
			- (clip.ending == Ending::Loop			 ? 1
					: clip.ending == Ending::Exclude ? horizons.back()
													 : 0);
		for (int i = first; i < limit; ++i) {
			const auto& current = clip.frames[i];
			std::array<PathPoint, 3> future {};
			for (size_t h = 0; h < horizons.size(); ++h) {
				future[h] = sample(clip, i + horizons[h]).root;
			}
			const auto row = extract(sample(clip, i - 1), current, sample(clip, i + 1), future);
			for (size_t j = 0; j < row.size(); ++j) {
				sums[j] += row[j];
				squares[j] += double(row[j]) * row[j];
			}
			check(current.contacts <= 3 && clip.gait <= Gait::Run && clip.ending <= Ending::Loop, "invalid clip metadata");
			result.mRows.push_back(row);
			result.mCandidates.push_back({ id, static_cast<uint32_t>(i), current.contacts, clip.gait });
		}
	}
	const size_t count = result.mRows.size();
	check(count > 0 && count <= std::numeric_limits<uint32_t>::max(), "invalid candidate count");
	for (size_t j = 0; j < sums.size(); ++j) {
		const double mean = sums[j] / count;
		const double variance = std::max(0., squares[j] / count - mean * mean);
		result.mMean[j] = static_cast<float>(mean);
		result.mInverseDeviation[j] = variance > 1.e-10 ? static_cast<float>(1. / std::sqrt(variance)) : 0.f;
	}
	for (auto& row : result.mRows) {
		row = normalize(row, result.mMean, result.mInverseDeviation);
	}
	return result;
}

Features Database::normalized(const Features& query) const {
	return normalize(query, mMean, mInverseDeviation);
}

Weights Database::errors(size_t index, const Features& target) const {
	Weights result { 0.f, 0.f, 0.f };
	for (size_t j = 0; j < target.size(); ++j) {
		const float delta = mRows[index][j] - target[j];
		float& group = j >= 15 ? result.trajectory : (j < 3 || (j >= 6 && j < 9)) ? result.feet : result.velocity;
		group += delta * delta;
	}
	return result;
}

Match Database::nearest(const Features& query, Weights weights) const {
	if (mRows.empty() || weights.feet < 0 || weights.velocity < 0 || weights.trajectory < 0
		|| !std::isfinite(weights.feet + weights.velocity + weights.trajectory)) {
		throw std::invalid_argument("IKMM: invalid database or weights");
	}
	const auto target = normalized(query);
	Match best { {}, std::numeric_limits<float>::infinity() };
	for (size_t row = 0; row < mRows.size(); ++row) {
		const auto e = errors(row, target);
		const float cost = weights.feet * e.feet + weights.velocity * e.velocity + weights.trajectory * e.trajectory;
		// Strict comparison keeps ties stable in clip/frame order.
		if (cost < best.cost) {
			best = { mCandidates[row], cost };
		}
	}
	if (!std::isfinite(best.cost)) {
		throw std::overflow_error("IKMM: query cost overflow");
	}
	return best;
}
std::span<const Candidate> Database::candidates() const {
	return mCandidates;
}
std::span<const Dependency> Database::dependencies() const {
	return mDependencies;
}

uint64_t fingerprint(std::span<const uint8_t> bytes) {
	uint64_t hash = 14695981039346656037ull;
	for (const uint8_t byte : bytes) {
		hash = (hash ^ byte) * 1099511628211ull;
	}
	return hash;
}

// IKMM v1: little-endian header, ordered IKAN dependencies, standardization
// parameters, then fixed-size rows with identifiers and normalized features.
namespace {
	constexpr uint32_t magic = 0x4d4d4b49;
	constexpr uint32_t version = 1;
}
std::vector<uint8_t> Database::encode() const {
	check(!mRows.empty(), "empty database");
	std::vector<uint8_t> output;
	const auto write = [&](uint32_t value) {
		for (int shift = 0; shift < 32; shift += 8) {
			output.push_back(static_cast<uint8_t>(value >> shift));
		}
	};
	const auto floats = [&](const Features& values) {
		for (float value : values) {
			write(std::bit_cast<uint32_t>(value));
		}
	};
	write(magic);
	write(version);
	write(sampleRate);
	write(static_cast<uint32_t>(mDependencies.size()));
	write(static_cast<uint32_t>(mRows.size()));
	for (const auto& dependency : mDependencies) {
		write(static_cast<uint32_t>(dependency.name.size()));
		output.insert(output.end(), dependency.name.begin(), dependency.name.end());
		write(static_cast<uint32_t>(dependency.fingerprint));
		write(static_cast<uint32_t>(dependency.fingerprint >> 32));
	}
	floats(mMean);
	floats(mInverseDeviation);
	for (size_t i = 0; i < mRows.size(); ++i) {
		const auto& candidate = mCandidates[i];
		write(candidate.clip);
		write(candidate.frame);
		write(candidate.contacts);
		write(static_cast<uint32_t>(candidate.gait));
		floats(mRows[i]);
	}
	return output;
}

Database Database::decode(std::span<const uint8_t> bytes, std::span<const Dependency> dependencies) {
	const auto read = [&]() {
		if (bytes.size() < 4) {
			throw std::runtime_error("IKMM: truncated database");
		}
		uint32_t value = 0;
		for (int i = 0; i < 4; ++i) {
			value |= uint32_t(bytes[i]) << (8 * i);
		}
		bytes = bytes.subspan(4);
		return value;
	};
	const auto floats = [&](Features& values) {
		for (auto& value : values) {
			value = std::bit_cast<float>(read());
			if (!std::isfinite(value)) {
				throw std::runtime_error("IKMM: non-finite value");
			}
		}
	};
	check(read() == magic && read() == version && read() == sampleRate, "unsupported format or sample rate");
	check(read() == dependencies.size() && !dependencies.empty(), "clip count changed");
	const uint32_t count = read();
	Database result;
	for (const auto& dependency : dependencies) {
		const auto length = read();
		check(length > 0 && length <= bytes.size(), "invalid dependency name");
		const std::string name(reinterpret_cast<const char*>(bytes.data()), length);
		bytes = bytes.subspan(length);
		const uint64_t low = read();
		const uint64_t hash = low | (uint64_t(read()) << 32);
		check(name == dependency.name && hash == dependency.fingerprint, "stale dependency: " + name);
		result.mDependencies.push_back(dependency);
	}
	floats(result.mMean);
	floats(result.mInverseDeviation);
	for (float value : result.mInverseDeviation) {
		check(value >= 0, "invalid standardization");
	}
	check(count > 0 && bytes.size() == uint64_t(count) * (4 + Features {}.size()) * 4, "invalid row count");
	result.mRows.resize(count);
	result.mCandidates.reserve(count);
	for (auto& row : result.mRows) {
		const auto clip = read();
		const auto frame = read();
		const auto contacts = read();
		const auto gait = read();
		check(clip < dependencies.size() && frame < 1000000 && contacts <= 3 && gait <= static_cast<uint32_t>(Gait::Run), "invalid candidate");
		result.mCandidates.push_back({ clip, frame, static_cast<uint8_t>(contacts), static_cast<Gait>(gait) });
		floats(row);
	}
	return result;
}
}
