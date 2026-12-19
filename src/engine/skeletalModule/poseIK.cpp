#include "poseIK.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace IKIGAI::SKELETON::IK {
namespace {
	using Vec = MATH::Vector3f;
	using Quat = MATH::QuaternionF;
	using Mat = MATH::Matrix4f;
	constexpr float epsilon = 1.e-6f;

	Vec normalized(Vec v, Vec fallback) {
		const float length = Vec::Length(v);
		return length > epsilon && std::isfinite(length) ? v * (1.f / length) : fallback;
	}
	Vec perpendicular(Vec direction) {
		const Vec axis = std::abs(direction.x) < .9f ? Vec { 1, 0, 0 } : Vec { 0, 1, 0 };
		return normalized(Vec::Cross(direction, axis), { 0, 0, 1 });
	}
	Quat arc(Vec from, Vec to, float maxDegrees) {
		from = normalized(from, {});
		to = normalized(to, from);
		const float dot = std::clamp(Vec::Dot(from, to), -1.f, 1.f);
		if (dot >= 1.f || Vec::Dot(from, from) < epsilon) {
			return Quat::Identity;
		}
		const Vec axis = normalized(Vec::Cross(from, to), perpendicular(from));
		const float half = .5f * std::min(std::acos(dot), MATH::TO_RADIANS(std::clamp(maxDegrees, 0.f, 180.f)));
		const Vec imaginary = axis * std::sin(half);
		return { imaginary.x, imaginary.y, imaginary.z, std::cos(half) };
	}
	Vec direction(const Mat& frame, Vec v) {
		const auto result = frame * MATH::Vector4f(v, 0.f);
		return { result.x, result.y, result.z };
	}
	void twoBone(std::span<Vec> points, float first, float second, const Goal& goal) {
		const Vec origin = points[0];
		const Vec target = goal.target - origin;
		const Vec forward = normalized(target, normalized(points[2] - origin, { 0, 0, 1 }));
		const float distance = std::clamp(Vec::Length(target), std::max(epsilon, std::abs(first - second)), first + second);
		const auto projected = [&](Vec point) {
			const Vec offset = point - origin;
			return offset - forward * Vec::Dot(offset, forward);
		};
		const Vec bend = normalized(projected(goal.pole.value_or(points[1])), normalized(projected(points[1]), perpendicular(forward)));
		const float along = (first * first - second * second + distance * distance) / (2.f * distance);
		points[1] = origin + forward * along + bend * std::sqrt(std::max(0.f, first * first - along * along));
		points[2] = origin + forward * distance;
	}
	void fabrik(std::span<Vec> points, std::span<const float> lengths, float reach, const Goal& goal) {
		const Vec origin = points.front();
		const Vec forward = normalized(goal.target - origin, { 0, 0, 1 });
		if (Vec::Length(goal.target - origin) >= reach) {
			for (size_t i = 1; i < points.size(); ++i) {
				points[i] = points[i - 1] + forward * lengths[i - 1];
			}
			return;
		}
		// A straight chain cannot fold onto a collinear target without a bend seed.
		if (points.size() > 2 && Vec::Length(Vec::Cross(points[1] - origin, forward)) < epsilon * reach) {
			points[1] += perpendicular(forward) * (.01f * reach);
		}
		for (uint32_t step = 0; step < std::min(goal.iterations, 64u); ++step) {
			points.back() = goal.target;
			for (size_t i = points.size() - 1; i > 0; --i) {
				points[i - 1] = points[i] - normalized(points[i] - points[i - 1], forward) * lengths[i - 1];
			}
			points.front() = origin;
			for (size_t i = 1; i < points.size(); ++i) {
				points[i] = points[i - 1] + normalized(points[i] - points[i - 1], forward) * lengths[i - 1];
			}
			if (Vec::Length(points.back() - goal.target) <= reach * .0001f) {
				break;
			}
		}
	}
}

std::vector<int> resolveChain(const Skeleton& skeleton, int start, int tip) {
	const auto& joints = skeleton.joints();
	if (joints.size() > MAXBONES || start < 0 || tip < start || static_cast<size_t>(tip) >= joints.size()) {
		return {};
	}
	std::vector<int> chain;
	for (int i = tip; i >= start; i = joints[i].parentIndex) {
		chain.push_back(i);
		if (i == start) {
			std::reverse(chain.begin(), chain.end());
			return chain;
		}
		if (joints[i].parentIndex >= i) {
			break;
		}
	}
	return {};
}

void warpOrientation(const Skeleton& skeleton, Pose& pose, std::span<const int> pelvisToSpine, float yawDegrees) {
	if (pelvisToSpine.size() < 2 || !std::isfinite(yawDegrees) || yawDegrees == 0.f) {
		return;
	}
	// Turn the legs about model up and distribute the inverse yaw along the spine.
	// The last spine joint retains its authored model orientation, including pitch and roll.
	Quat parent = Quat::Identity;
	for (int i = skeleton.joints()[pelvisToSpine.front()].parentIndex; i >= 0; i = skeleton.joints()[i].parentIndex) {
		parent = pose.keyframes[i].rotation * parent;
	}
	const Quat yaw(Vec { 0, yawDegrees, 0 });
	const Quat compensation(Vec { 0, -yawDegrees / static_cast<float>(pelvisToSpine.size() - 1), 0 });
	for (int joint : pelvisToSpine) {
		auto& rotation = pose.keyframes[joint].rotation;
		const auto& correction = joint == pelvisToSpine.front() ? yaw : compensation;
		rotation = Quat::Normalize(Quat::Conjugate(parent) * correction * parent * rotation);
		parent = Quat::Normalize(parent * rotation);
	}
}

Vec warpStride(Vec hip, Vec foot, Vec forward, float scale) {
	forward.y = 0;
	const auto axis = normalized(forward, {});
	return foot + axis * (Vec::Dot(foot - hip, axis) * (std::clamp(scale, 0.f, 2.f) - 1.f));
}

void solve(const Skeleton& skeleton, std::span<const int> chain, const Goal& goal, PoseTransforms& local, PoseTransforms& global, Pose* pose) {
	const bool aim = goal.solver == Solver::LookAt;
	const auto& joints = skeleton.joints();
	if (joints.size() > MAXBONES || chain.size() > joints.size() || !(goal.weight > 0.f) || (aim ? chain.size() != 1 : chain.size() < 2)
		|| (goal.solver == Solver::TwoBone && chain.size() != 3) || (pose && pose->numKeyframes != joints.size())) {
		return;
	}
	std::array<Vec, MAXBONES> positions;
	std::array<float, MAXBONES> lengths;
	float reach = 0.f;
	for (size_t i = 0; i < chain.size(); ++i) {
		const int index = chain[i];
		if (index < 0 || static_cast<size_t>(index) >= joints.size() || (i && joints[index].parentIndex != chain[i - 1])) {
			return;
		}
		positions[i] = global.transforms[index] * Vec {};
		if (i) {
			lengths[i - 1] = Vec::Length(positions[i] - positions[i - 1]);
			if (!(lengths[i - 1] > epsilon)) {
				return;
			}
			reach += lengths[i - 1];
		}
	}
	auto points = std::span(positions).first(chain.size());
	if (goal.solver == Solver::TwoBone) {
		twoBone(points, lengths[0], lengths[1], goal);
	}
	else if (goal.solver == Solver::Fabrik) {
		fabrik(points, lengths, reach, goal);
	}

	// Solve at full strength in parent space, then blend the local rotations.
	// Blending inside the solve would make each child overcorrect its parent's weight.
	const int parent = joints[chain.front()].parentIndex;
	if (parent >= chain.front()) {
		return;
	}
	Mat frame = parent < 0 ? Mat::Identity : global.transforms[parent];
	Quat original = Quat::Identity;
	Quat modified = Quat::Identity;
	const size_t count = aim ? 1 : chain.size() - 1;
	for (size_t i = 0; i < count; ++i) {
		const int index = chain[i];
		auto& transform = local.transforms[index];
		const Vec pivot = transform * Vec {};
		const Vec source = direction(transform, aim ? goal.axis : local.transforms[chain[i + 1]] * Vec {});
		const Vec target = aim ? goal.target - points[i] : points[i + 1] - points[i];
		if (Mat::Determinant(frame) == 0.f) {
			break;
		}
		const auto delta = arc(source, direction(Mat::Inverse(frame), target), goal.maxAngle);
		const auto rotate
			= [&](const Quat& rotation) { return Mat::Translation(pivot) * Quat::ToMatrix4(rotation) * Mat::Translation(pivot * -1.f) * transform; };
		frame = frame * rotate(delta);
		const auto weighted = Quat::Normalize(Quat::Slerp(Quat::Identity, delta, std::min(goal.weight, 1.f)));
		transform = rotate(weighted);
		if (pose) {
			auto& rotation = pose->keyframes[index].rotation;
			original = original * rotation;
			rotation = Quat::Normalize(weighted * rotation);
			modified = modified * rotation;
		}
	}
	if (pose && !aim && goal.preserveTipRotation) {
		auto& tip = pose->keyframes[chain.back()];
		tip.rotation = Quat::Normalize(Quat::Conjugate(modified) * original * tip.rotation);
		local.transforms[chain.back()] = Mat::Translation(tip.translation) * Quat::ToMatrix4(tip.rotation) * Mat::Scaling(tip.scale);
	}
	// Siblings of the chain and descendants of the effector follow their actual parent.
	std::array<bool, MAXBONES> affected {};
	affected[chain.front()] = true;
	for (size_t i = chain.front(); i < joints.size(); ++i) {
		const int p = joints[i].parentIndex;
		if (affected[i] || (p >= 0 && p < static_cast<int>(i) && affected[p])) {
			affected[i] = true;
			global.transforms[i] = p < 0 ? local.transforms[i] : global.transforms[p] * local.transforms[i];
		}
	}
}
}
