#include "motionMatchingPlayer.h"
#include "animationCodec.h"
#include "characterAnimation.h"
#include "physicsModule/characterResponse.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::SKELETON::MOTION {
namespace {
	using Vec = MATH::Vector3f;
	constexpr float radians = .01745329252f;
	constexpr float interval = .1f;
	constexpr float blendSeconds = .13f;
	float speed(const Vec& v) {
		return std::hypot(v.x, v.z);
	}
	Vec direction(const Vec& v) {
		return v / std::max(.0001f, speed(v));
	}
	Vec localWish(const Input& input) {
		// Controls are camera-relative. While the motor catches up with a new
		// heading, a forward start should not be interrupted by a lateral one.
		const float yaw = input.desiredDegrees * radians;
		const auto v = direction(input.wish);
		return { v.x * std::cos(yaw) - v.z * std::sin(yaw), 0, v.x * std::sin(yaw) + v.z * std::cos(yaw) };
	}
	constexpr float sprintThreshold = 5.75f;
	bool loops(Role role) {
		return role == Role::Idle || role == Role::Loop;
	}

	std::array<PathPoint, 3> predict(const Input& input) {
		using namespace PHYSICS::CHARACTER;
		std::array<PathPoint, 3> path {};
		Vec velocity = input.velocity;
		velocity.y = 0;
		float heading = input.headingDegrees;
		Vec position {};
		float time = 0;
		const float step = std::clamp(input.fixedDt, 1.f / 1000.f, .1f);
		for (size_t i = 0; i < path.size(); ++i) {
			const float horizon = float(horizons[i]) / sampleRate;
			while (time < horizon) {
				const float dt = std::min(step, horizon - time);
				approachVelocity(velocity, input.wish, true, dt);
				position += velocity * dt;
				heading += headingChange(heading, input.desiredDegrees, velocity, dt);
				time += dt;
			}
			path[i] = { position, heading * radians };
		}
		return path;
	}

	void consider(Decision& decision, Ranked ranked) {
		for (auto& place : decision.best) {
			if (ranked.match.cost < place.match.cost) {
				std::swap(ranked, place);
			}
		}
	}
}

Player::Player(
	std::shared_ptr<Skeleton> skeleton, std::span<const uint8_t> bytes, std::span<const Source> sources, std::array<int, 3> joints, float units)
	: mSkeleton(std::move(skeleton))
	, mJoints(joints)
	, mUnits(units)
	, mBlend(mSkeleton) {
	if (!mSkeleton || mSkeleton->joints().size() > MAXBONES || !std::isfinite(units) || units <= 0) {
		throw std::runtime_error("IKMM: invalid skeleton or scale");
	}
	for (int joint : joints) {
		if (joint < 0 || size_t(joint) >= mSkeleton->joints().size()) {
			throw std::runtime_error("IKMM: missing feature joint");
		}
	}
	std::vector<Dependency> dependencies;
	for (const auto& source : sources) {
		dependencies.push_back({ source.name, fingerprint(source.bytes) });
	}
	mDatabase = Database::decode(bytes, dependencies);
	const auto rows = mDatabase.candidates();
	size_t cursor = 0;
	bool hasIdle = false;
	bool hasLoop = false;
	for (const auto& source : sources) {
		const size_t index = mTracks.size();
		if (cursor == rows.size() || rows[cursor].clip != index || !std::isfinite(source.speed) || source.speed < 0.f
			|| (source.role == Role::Loop && source.speed <= 0.f)) {
			throw std::runtime_error("IKMM: invalid track " + source.name);
		}
		Track track;
		track.name = source.name;
		track.role = source.role;
		track.speed = source.speed;
		track.gait = rows[cursor].gait;
		if (source.role > Role::Turn || ((track.role == Role::Idle || track.role == Role::Turn) != (track.gait == Gait::Stand))) {
			throw std::runtime_error("IKMM: incompatible gait and role for " + source.name);
		}
		track.sample = std::make_unique<AnimSample>(mSkeleton, std::make_shared<Animation>(decodeAnimation(source.bytes, *mSkeleton)));
		if (!std::isfinite(track.sample->duration()) || track.sample->duration() <= 0.f) {
			throw std::runtime_error("IKMM: invalid duration for " + source.name);
		}
		track.sample->setLooping(loops(track.role));
		track.begin = cursor;
		const auto first = loops(track.role) ? 0u : 1u;
		while (cursor < rows.size() && rows[cursor].clip == index) {
			const auto& row = rows[cursor];
			if (row.gait != track.gait || row.frame != first + cursor - track.begin || row.frame > track.sample->duration() * sampleRate + .01f) {
				throw std::runtime_error("IKMM: invalid frame sequence " + source.name);
			}
			++cursor;
		}
		track.end = cursor;
		track.entryDirection = direction(displacement(track.begin));
		track.exitDirection = direction(displacement(track.end - 1));
		track.exitDistance = speed(displacement(track.end - 1));
		hasIdle |= track.role == Role::Idle;
		hasLoop |= track.role == Role::Loop;
		mTracks.push_back(std::move(track));
	}
	if (cursor != rows.size() || !hasIdle || !hasLoop) {
		throw std::runtime_error("IKMM: expected ordered tracks with idle and locomotion loops");
	}
}

void Player::reset() {
	if (mProfile) {
		resetProfile();
	}
	mRelease = 0;
	mActive = false;
	mElapsed = 0;
	mAge = 0;
	mTime = 0;
	mRate = 1;
	mLastQuery = {};
	mDecision = {};
}

void Player::releaseTo(Pose& pose, float dt) {
	// Release from the displayed pose, including stride and foot corrections.
	if (mActive) {
		if (mProfile) {
			mPose = mOutgoing;
		}
		reset();
		mRelease = mReleaseDuration;
	}
	if (mRelease > 0.f) {
		mRelease = std::max(0.f, mRelease - dt);
		pose = *mBlend.blend(&pose, &mPose, CHARACTER::smooth(0.f, mReleaseDuration, mRelease));
	}
}

Frame Player::frame(const Pose& pose) const {
	const auto p = CHARACTER::positions(*mSkeleton, pose);
	Frame result;
	result.leftFoot = p[mJoints[0]] * mUnits;
	result.rightFoot = p[mJoints[1]] * mUnits;
	result.pelvis = p[mJoints[2]] * mUnits;
	return result;
}

Features Player::query(const Input& input, size_t& continuation) const {
	const auto rows = mDatabase.candidates();
	const auto& track = mTracks[mClip];
	// Sample the unmodified continuation on both sides of the playhead. IK and
	// the outgoing crossfade must not feed back into the database query.
	Frame current = mActive ? Frame {} : frame(mPose);
	Frame previous = current;
	Frame next = current;

	constexpr float delta = 1.f / sampleRate;
	if (mActive) {
		auto& sampler = *track.sample;
		float before = mTime - delta * mRate;
		if (before < 0 && loops(track.role)) {
			before += sampler.duration();
		}
		sampler.seek(before);
		previous = frame(*sampler.getPose());
		sampler.seek(mTime + delta * mRate);
		next = frame(*sampler.getPose());
		sampler.seek(mTime);
		current = frame(*sampler.getPose());
		const size_t key = static_cast<size_t>(std::round(mTime * sampleRate));
		const size_t offset = std::max<size_t>(key, rows[track.begin].frame) - rows[track.begin].frame;
		continuation = loops(track.role) ? track.begin + offset % (track.end - track.begin) : std::min(track.end - 1, track.begin + offset);
	}
	const float yaw = input.headingDegrees * radians;
	const float yawStep = std::remainder(mDecision.future[0].yawRadians - yaw, 2.f * MATH::PI) * delta / .2f;
	current.root.yawRadians = yaw;
	previous.root = { input.velocity * (-delta), yaw - yawStep };
	next.root = { input.velocity * delta, yaw + yawStep };
	return extract(previous, current, next, mDecision.future);
}

Vec Player::displacement(size_t row) const {
	// Undo standardization of the farthest XZ horizon in the IKMM v1 schema.
	const auto value = [&](size_t j) {
		const float scale = mDatabase.mInverseDeviation[j];
		return mDatabase.mMean[j] + (scale > 0 ? mDatabase.mRows[row][j] / scale : 0.f);
	};
	return { value(23), 0, value(24) };
}
void Player::rank(const Features& features, const Input& input, size_t continuation, Role role, Gait filter, bool sprint) {
	const auto rows = mDatabase.candidates();
	const float wanted = speed(input.wish);
	const auto before = localWish(mLastQuery);
	const auto after = localWish(input);

	for (const auto& candidate : mTracks) {
		if (candidate.role != role || candidate.gait != filter || (candidate.speed >= sprintThreshold) != sprint) {
			continue;
		}
		if ((role == Role::Stop || role == Role::Pivot) && candidate.entryDirection.dot(before) < .86f) {
			continue;
		}
		if ((role == Role::Start || role == Role::Pivot) && candidate.exitDirection.dot(after) < .86f) {
			continue;
		}
		// A loop sampled faster travels farther per second. Compare its trajectory
		// at the same playback rate that will be used for the selected pose.
		auto adjusted = features;
		if (role == Role::Loop) {
			const float rate = std::clamp(wanted / candidate.speed, .65f, 1.45f);
			for (size_t j = 15; j < adjusted.size(); j += 4) {
				adjusted[j] /= rate;
				adjusted[j + 1] /= rate;
			}
		}
		const auto target = mDatabase.normalized(adjusted);
		for (size_t j = candidate.begin; j < candidate.end; ++j) {
			const auto& row = rows[j];
			if (role == Role::Start && row.frame > sampleRate / 2) {
				break;
			}
			if (role == Role::Stop && displacement(j).dot(candidate.entryDirection) < .015f) {
				continue;
			}
			if (role == Role::Pivot) {
				const float travel = displacement(j).dot(candidate.exitDirection);
				if (travel <= 0.f || travel > .86f * candidate.exitDistance) {
					continue;
				}
			}
			auto errors = mDatabase.errors(j, target);
			errors.velocity *= .45f;
			errors.trajectory *= 7.f;
			if (mActive && (role == Role::Stop || role == Role::Pivot) && rows[continuation].contacts
				&& !(row.contacts & rows[continuation].contacts)) {
				errors.feet += 3.f;
			}
			const float cost = errors.feet + errors.velocity + errors.trajectory;
			if (mActive && j == continuation) {
				mDecision.continuation = cost;
			}
			consider(mDecision, { { row, cost }, errors });
		}
	}
}

void Player::search(const Input& input) {
	mDecision = {};
	mDecision.future = predict(input);

	const float wanted = speed(input.wish);
	const float previousSpeed = speed(mLastQuery.wish);
	const bool moving = wanted > .15f;
	const bool wasMoving = previousSpeed > .15f;
	const auto& track = mTracks[mClip];
	const auto after = localWish(input);
	const auto before = localWish(mLastQuery);
	Role request = moving ? Role::Loop : Role::Idle;
	const Gait desiredGait = moving ? (wanted < 2.65f ? Gait::Walk : Gait::Run) : Gait::Stand;
	Gait gait = desiredGait;
	if (!moving && wasMoving && mActive) {
		request = Role::Stop;
		gait = track.gait;
	}
	else if (moving && !wasMoving && mActive) {
		request = Role::Start;
	}
	else if (moving && wasMoving && after.dot(before) < -.86f) {
		request = Role::Pivot;
	}
	else if (!moving && std::abs(mDecision.future.back().yawRadians - input.headingDegrees * radians) > .55f) {
		request = Role::Turn;
	}
	// Let short actions finish their useful portion even after the motor reaches
	// its target. A new direction or release can interrupt immediately.
	if (mActive && mTime + interval < track.sample->duration()) {
		if (!moving && !wasMoving && (track.role == Role::Stop || track.role == Role::Turn) && mAge < .8f) {
			return;
		}
		if (moving && track.gait == gait && mAge < .48f && track.exitDirection.dot(after) > .86f
			&& (track.role == Role::Start || track.role == Role::Pivot)) {
			return;
		}
	}

	size_t continuation = 0;
	const auto features = query(input, continuation);
	// Sprint is a faster subset of the run gait. A pack without sprint or a
	// direction without a sprint capture can still use the normal run tracks.
	const bool sprint = request == Role::Stop ? previousSpeed >= sprintThreshold && before.z > .5f : wanted >= sprintThreshold && after.z > .5f;
	if (sprint) {
		rank(features, input, continuation, request, gait, true);
	}
	if (!std::isfinite(mDecision.best[0].match.cost)) {
		rank(features, input, continuation, request, gait, false);
	}
	if (!std::isfinite(mDecision.best[0].match.cost)) {
		rank(features, input, continuation, moving ? Role::Loop : Role::Idle, desiredGait, false);
	}
	const auto& best = mDecision.best[0].match;
	if (!std::isfinite(best.cost)) {
		if (mActive && loops(track.role)) {
			return;
		}
		rank(features, input, continuation, Role::Idle, Gait::Stand, false);
	}
	if (mActive
		&& (best.candidate.clip == mClip
			|| (std::isfinite(mDecision.continuation) && (mAge < .16f || best.cost + 1.f >= mDecision.continuation * .85f)))) {
		return;
	}
	mOutgoing = mPose;
	mClip = best.candidate.clip;
	mTime = float(best.candidate.frame) / sampleRate;
	mAge = 0;
	mActive = true;
	mDecision.switched = true;
}

const Pose& Player::update(const Input& input, float dt, const Pose& fallback) {
	if (mProfile) {
		return updateProfile(input, dt, fallback);
	}
	if (!mActive) {
		mPose = fallback;
	}
	else {
		mAge += dt;
		mTime += dt * mRate;
		const auto& track = mTracks[mClip];
		if (loops(track.role)) {
			mTime = std::fmod(mTime, track.sample->duration());
		}
	}
	mElapsed += dt;
	if (!mActive || mElapsed + 1.e-6f >= interval || speed(input.wish - mLastQuery.wish) > .65f
		|| (speed(input.wish) > .15f) != (speed(mLastQuery.wish) > .15f) || mTime >= mTracks[mClip].sample->duration()) {
		search(input);
		mLastQuery = input;
		mElapsed = 0.f;
	}
	auto& track = mTracks[mClip];
	mRate = track.role == Role::Loop ? std::clamp(speed(input.velocity) / track.speed, .65f, 1.45f) : 1.f;
	track.sample->seek(mTime);
	auto* sampled = track.sample->getPose();
	mPose = mAge < blendSeconds ? *mBlend.blend(&mOutgoing, sampled, CHARACTER::smooth(0, blendSeconds, mAge)) : *sampled;
	return mPose;
}
}
