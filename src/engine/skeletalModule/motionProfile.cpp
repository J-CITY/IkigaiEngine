#include "animationCodec.h"
#include "animationTransform.h"
#include "characterAnimation.h"
#include "motionMatchingPlayer.h"
#include "physicsModule/characterResponse.h"
#include "poseIK.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <serdepp/serde.hpp>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace IKIGAI::SKELETON::MOTION {
namespace {
	using Strings = std::vector<std::string>;
	using Vec = MATH::Vector3f;
	using Quat = MATH::QuaternionF;
	constexpr float radians = .01745329252f;
	struct FeatureDesc {
		std::string Kind {};
		std::string Bone {};
		int Frame {};
		float Weight {};
		template <class C> static auto serde(C& context, FeatureDesc& value) {
			serde::serde_struct(context, value)
				.field(&FeatureDesc::Kind, "Kind")
				.field(&FeatureDesc::Bone, "Bone")
				.field(&FeatureDesc::Frame, "Frame")
				.field(&FeatureDesc::Weight, "Weight");
		}
	};
	struct TrackDesc {
		std::string File {};
		Strings Tags {};
		bool Loop {};
		float Speed {};
		float EntryMinSpeed {};
		float MinSpeed {};
		float MaxSpeed {};
		float Rate {};
		float Hold {};
		float Bias {};
		int First {};
		int Last {};
		template <class C> static auto serde(C& context, TrackDesc& value) {
			serde::serde_struct(context, value)
				.field(&TrackDesc::File, "File")
				.field(&TrackDesc::Tags, "Tags")
				.field(&TrackDesc::Loop, "Loop")
				.field(&TrackDesc::Speed, "Speed")
				.field(&TrackDesc::EntryMinSpeed, "EntryMinSpeed", serde::attribute::default_ { 0.f })
				.field(&TrackDesc::MinSpeed, "MinSpeed")
				.field(&TrackDesc::MaxSpeed, "MaxSpeed")
				.field(&TrackDesc::Rate, "Rate")
				.field(&TrackDesc::Hold, "Hold")
				.field(&TrackDesc::Bias, "Bias")
				.field(&TrackDesc::First, "First")
				.field(&TrackDesc::Last, "Last");
		}
	};
	struct IndexDesc {
		std::string Index {};
		std::vector<TrackDesc> Clips {};
		template <class C> static auto serde(C& context, IndexDesc& value) {
			serde::serde_struct(context, value).field(&IndexDesc::Index, "Index").field(&IndexDesc::Clips, "Clips");
		}
	};
	struct GroupDesc {
		std::string Name {};
		Strings Tags {};
		bool Warp {};
		float Gravity {};
		template <class C> static auto serde(C& context, GroupDesc& value) {
			serde::serde_struct(context, value)
				.field(&GroupDesc::Name, "Name")
				.field(&GroupDesc::Tags, "Tags")
				.field(&GroupDesc::Warp, "Warp")
				.field(&GroupDesc::Gravity, "Gravity");
		}
	};
	struct LegDesc {
		std::string Start {};
		std::string Tip {};
		int Bit {};
		template <class C> static auto serde(C& context, LegDesc& value) {
			serde::serde_struct(context, value).field(&LegDesc::Start, "Start").field(&LegDesc::Tip, "Tip").field(&LegDesc::Bit, "Bit");
		}
	};
	struct ProfileDesc {
		float Units {};
		float Interval {};
		float Blend {};
		float Release {};
		float MinAge {};
		float Improvement {};
		float InputThreshold {};
		float MinRate {};
		float MaxRate {};
		float MaxYaw {};
		float MaxStride {};
		float MaxLock {};
		float WarpHalfLife {};
		int Stride {};
		Strings Spine {};
		std::vector<FeatureDesc> Channels {};
		std::vector<GroupDesc> Filters {};
		std::vector<LegDesc> Legs {};
		std::vector<IndexDesc> Databases {};
		template <class C> static auto serde(C& context, ProfileDesc& value) {
			serde::serde_struct(context, value)
				.field(&ProfileDesc::Units, "Units")
				.field(&ProfileDesc::Interval, "Interval")
				.field(&ProfileDesc::Blend, "Blend")
				.field(&ProfileDesc::Release, "Release")
				.field(&ProfileDesc::MinAge, "MinAge")
				.field(&ProfileDesc::Improvement, "Improvement")
				.field(&ProfileDesc::InputThreshold, "InputThreshold")
				.field(&ProfileDesc::MinRate, "MinRate")
				.field(&ProfileDesc::MaxRate, "MaxRate")
				.field(&ProfileDesc::MaxYaw, "MaxYaw")
				.field(&ProfileDesc::MaxStride, "MaxStride")
				.field(&ProfileDesc::MaxLock, "MaxLock")
				.field(&ProfileDesc::WarpHalfLife, "WarpHalfLife", serde::attribute::default_ { 0.f })
				.field(&ProfileDesc::Stride, "Stride")
				.field(&ProfileDesc::Spine, "Spine")
				.field(&ProfileDesc::Channels, "Channels")
				.field(&ProfileDesc::Filters, "Filters")
				.field(&ProfileDesc::Legs, "Legs")
				.field(&ProfileDesc::Databases, "Databases");
		}
	};

	enum class Kind { Position, Velocity, Rotation, Trajectory, Contact };
	struct Channel {
		Kind kind {};
		int joint = -1;
		int frame = 0;
		size_t start = 0;
		size_t width = 0;
		float weight = 0;
	};
	struct Group {
		std::vector<size_t> tracks {};
		size_t restClip = SIZE_MAX;
		bool warp = false;
		float gravity = 0;
	};
	struct Leg {
		std::vector<int> chain {};
		unsigned mask = 0;
		std::optional<Vec> anchor {};
		Vec residual {};
	};
	struct Bounds {
		std::array<float, 5> low {};
		std::array<float, 5> high {};
	};
	struct CachedTrack {
		std::weak_ptr<Skeleton> rig {};
		std::weak_ptr<Animation> clip {};
	};
	struct Residual {
		Vec translation {};
		Vec angle {};
		Vec velocity {};
		Vec spin {};
	};
	void check(bool test, const std::string& what) {
		if (!test) {
			throw std::runtime_error("Motion profile: " + what);
		}
	}
	struct Reader {
		std::span<const uint8_t> bytes;
		void take(void* dst, size_t count) {
			check(bytes.size() >= count, "truncated index");
			std::memcpy(dst, bytes.data(), count);
			bytes = bytes.subspan(count);
		}
		template <class T> T get() {
			T v {};
			take(&v, sizeof(v));
			return v;
		}
		void expect(std::string_view text) {
			check(bytes.size() >= text.size() && !std::memcmp(bytes.data(), text.data(), text.size()), "wrong format or stale channel layout");
			bytes = bytes.subspan(text.size());
		}
	};
	float speed(Vec v) {
		return std::hypot(v.x, v.z);
	}
	Vec rotate(Vec v, float angle) {
		return { v.x * std::cos(angle) + v.z * std::sin(angle), v.y, v.z * std::cos(angle) - v.x * std::sin(angle) };
	}
	Vec angular(Quat a, Quat b) {
		const auto q = Quat::Normalize(a * Quat::Conjugate(b));
		const Vec axis = Vec { q.x, q.y, q.z } * (q.w < 0 ? -1.f : 1.f);
		const float length = axis.magnitude();
		return axis * (length < 1.e-6f ? 2.f : 2.f * std::atan2(length, std::abs(q.w)) / length);
	}
	Quat rotation(Vec angle) {
		float length = angle.magnitude();
		auto axis = angle * (length < 1.e-6f ? .5f : std::sin(length * .5f) / length);
		return { axis.x, axis.y, axis.z, std::cos(length * .5f) };
	}
}
struct Player::Profile {
	ProfileDesc config {};
	std::vector<Channel> channels {};
	std::vector<TrackDesc> clips {};
	std::vector<Group> groups {};
	std::vector<float> data {};
	std::vector<float> target {};
	std::vector<int> spine {};
	std::vector<Leg> legs {};
	std::vector<Bounds> bounds {};
	float travelWeight = 0;
	float travelSeconds = 0;
	float warpYaw = 0;
	float warpScale = 1;
	std::vector<Residual> inertia {};
	Pose previous {};
	float lastDt = 0;
	size_t width = 1;
	size_t travel = 0;
	size_t group = SIZE_MAX;
	const float* row(size_t index) const {
		return data.data() + index * width;
	}
	void predict(const Input&, Decision&);
	void applyWarp(Skeleton&, Pose&, const Input&, const float*, float, float);
};
Player::Player(std::shared_ptr<Skeleton> skeleton, const std::string& path, const Read& read, std::span<const std::string> filters, float units)
	: mProfile(std::make_shared<Profile>())
	, mSkeleton(std::move(skeleton))
	, mUnits(units)
	, mBlend(mSkeleton) {
	auto& p = *mProfile;
	const auto json = read(path);
	auto parsed = nlohmann::json::parse(json.begin(), json.end());
	auto& cfg = p.config;
	cfg = DATA::readDescriptor<ProfileDesc>(parsed);
	mReleaseDuration = cfg.Release;
	check(mSkeleton && mSkeleton->joints().size() <= MAXBONES && units > 0 && units == cfg.Units, "rig or unit mismatch");
	check(cfg.Interval > 0 && cfg.Interval <= 2 && cfg.Blend >= 0 && cfg.Blend <= 2 && cfg.Release > 0 && cfg.Release <= 2 && cfg.MinAge >= 0
			&& cfg.Improvement >= 0 && cfg.Improvement < 1 && cfg.InputThreshold > 0 && cfg.Stride > 0 && cfg.Stride <= 30 && cfg.MinRate > 0
			&& cfg.MinRate <= cfg.MaxRate && cfg.MaxRate <= 8 && cfg.MaxYaw >= 0 && cfg.MaxYaw <= 180 && cfg.MaxStride >= 0 && cfg.MaxStride <= 1
			&& cfg.MaxLock >= 0 && cfg.WarpHalfLife >= 0 && cfg.WarpHalfLife <= 2,
		"invalid search or warp limits");
	auto chain = [&](const std::string& a, const std::string& b) {
		auto result = IK::resolveChain(*mSkeleton, mSkeleton->findJointIndex(a), mSkeleton->findJointIndex(b));
		check(result.size() >= 2, "invalid chain " + a + " to " + b);
		return result;
	};
	if (!cfg.Spine.empty()) {
		check(cfg.Spine.size() == 2, "expected two spine endpoints");
		p.spine = chain(cfg.Spine[0], cfg.Spine[1]);
	}
	for (const auto& leg : cfg.Legs) {
		auto bones = chain(leg.Start, leg.Tip);
		check(bones.size() == 3 && leg.Bit >= 0 && leg.Bit < 8, "invalid leg or contact bit");
		p.legs.push_back({ std::move(bones), 1u << leg.Bit });
	}
	std::string schema;
	int lastHorizon = 0;
	for (const auto& desc : cfg.Channels) {
		schema += desc.Kind + ":" + desc.Bone + ":" + std::to_string(desc.Frame) + "\n";
		Channel channel;
		channel.start = p.width;
		channel.frame = desc.Frame;
		channel.weight = desc.Weight;
		check(desc.Weight >= 0 && desc.Weight <= 10000, "invalid channel weight");
		if (desc.Kind == "Trajectory") {
			check(desc.Bone.empty() && desc.Frame > lastHorizon && desc.Frame <= 120, "expected increasing trajectory frames");
			lastHorizon = desc.Frame;
			channel.kind = Kind::Trajectory;
			channel.width = 5;
			p.travel = p.width;
			p.travelSeconds = float(desc.Frame) / sampleRate;
		}
		else if (desc.Kind == "Contact") {
			check(desc.Bone.empty() && desc.Frame >= 0 && desc.Frame < 8, "invalid contact bit");
			channel.kind = Kind::Contact;
			channel.width = 1;
		}
		else {
			channel.joint = mSkeleton->findJointIndex(desc.Bone);
			check(channel.joint >= 0 && desc.Frame == 0, "unknown joint " + desc.Bone);
			channel.width = 3;
			if (desc.Kind == "Position") {
				channel.kind = Kind::Position;
			}
			else if (desc.Kind == "Velocity") {
				channel.kind = Kind::Velocity;
			}
			else if (desc.Kind == "Rotation") {
				channel.kind = Kind::Rotation;
				channel.width = 6;
			}
			else {
				check(false, "unknown channel " + desc.Kind);
			}
		}
		p.width += channel.width;
		p.channels.push_back(channel);
	}
	check(p.width > 1 && p.width <= 1024 && std::ranges::any_of(p.channels, [](const auto& c) { return c.weight > 0; }), "empty or oversized query");
	const std::string directory = path.substr(0, path.find_last_of('/') + 1);
	auto load = [&](const std::string& name, std::string_view extension) {
		check(name.ends_with(extension) && name.find_first_of("/\\:") == std::string::npos, "bad filename " + name);
		return read(directory + name);
	};
	// Share decoded tracks, never playback clocks. The weak cache is local to
	// the loading thread so parallel scene loads cannot race each other.
	static thread_local std::unordered_map<uint64_t, CachedTrack> cache;
	std::erase_if(cache, [](const auto& e) { return e.second.clip.expired() || e.second.rig.expired(); });
	for (auto& db : cfg.Databases) {
		const auto bytes = load(db.Index, ".ikmm");
		Reader reader { bytes };
		reader.expect("IKM2");
		check(reader.get<uint32_t>() == db.Clips.size() && reader.get<uint32_t>() == schema.size(), "index layout mismatch");
		reader.expect(schema);
		for (auto& clip : db.Clips) {
			auto contents = load(clip.File, ".ikanim");
			const auto key = fingerprint(contents);
			check(reader.get<uint64_t>() == key, "stale clip " + clip.File);
			const auto count = reader.get<uint32_t>();
			check(reader.get<uint32_t>() == unsigned(clip.Loop) && count >= 2 && count <= 1000000, "stale loop mode or invalid frame count");
			check(clip.First >= 0 && clip.First < int(count) && (clip.Last == -1 || (clip.Last >= clip.First && clip.Last < int(count)))
					&& clip.Hold >= 0 && clip.Speed >= 0 && clip.Rate > 0 && clip.Rate <= 8 && clip.EntryMinSpeed >= 0 && clip.MinSpeed >= 0
					&& clip.MaxSpeed >= clip.MinSpeed && std::isfinite(clip.Bias),
				"invalid clip parameters " + clip.File);
			Track track;
			track.name = clip.File;
			track.speed = clip.Speed;
			auto& entry = cache[key];
			auto decoded = entry.rig.lock() == mSkeleton ? entry.clip.lock() : nullptr;
			if (!decoded) {
				decoded = std::make_shared<Animation>(decodeAnimation(contents, *mSkeleton));
				entry = { mSkeleton, decoded };
			}
			track.sample = std::make_unique<AnimSample>(mSkeleton, decoded);
			check(std::abs(track.sample->duration() * sampleRate - float(count - 1)) <= .501f, "duration mismatch " + clip.File);
			track.sample->setLooping(clip.Loop);
			track.begin = p.data.size() / p.width;
			track.end = track.begin + count;
			check(count * p.width <= reader.bytes.size() / sizeof(float), "invalid sample block");
			p.data.resize(track.end * p.width);
			reader.take(p.data.data() + track.begin * p.width, count * p.width * sizeof(float));
			for (size_t i = track.begin; i < track.end; ++i) {
				float mask = p.row(i)[0];
				check(mask >= 0 && mask <= 255 && std::floor(mask) == mask, "bad contact mask");
			}
			mTracks.push_back(std::move(track));
			p.clips.push_back(std::move(clip));
		}
		check(reader.bytes.empty(), "trailing bytes");
	}
	check(!filters.empty() && !mTracks.empty(), "no graph nodes or no clips");
	std::set<std::string> names;
	for (const auto& desc : cfg.Filters) {
		check(!desc.Name.empty() && names.insert(desc.Name).second && desc.Gravity >= 0 && desc.Gravity <= 1000, "invalid filter " + desc.Name);
	}
	for (const auto& name : filters) {
		auto it = std::ranges::find(cfg.Filters, name, &GroupDesc::Name);
		check(it != cfg.Filters.end(), "missing filter " + name);
		Group group;
		group.warp = it->Warp;
		group.gravity = it->Gravity;
		size_t restCandidates = 0;
		for (size_t i = 0; i < p.clips.size(); ++i) {
			auto& tags = p.clips[i].Tags;
			if (std::ranges::all_of(it->Tags, [&](const auto& tag) { return std::ranges::find(tags, tag) != tags.end(); })) {
				group.tracks.push_back(i);
				const auto& clip = p.clips[i];
				if (clip.MinSpeed == 0 && clip.EntryMinSpeed == 0) {
					++restCandidates;
					if (clip.Loop && clip.Speed == 0) {
						group.restClip = i;
					}
				}
			}
		}
		if (restCandidates != 1 || group.gravity != 0) {
			group.restClip = SIZE_MAX;
		}
		check(!group.tracks.empty(), "no matches for filter " + name);
		p.groups.push_back(std::move(group));
	}
	// One variance per channel keeps spatial axes comparable. Mean subtraction
	// cancels out in a squared distance, so raw rows also serve as pose history.
	const size_t rows = p.data.size() / p.width;
	for (auto& channel : p.channels) {
		double variance = 0;
		for (size_t j = channel.start; j < channel.start + channel.width; ++j) {
			double sum = 0, square = 0;
			for (size_t i = 0; i < rows; ++i) {
				double v = p.row(i)[j];
				sum += v;
				square += v * v;
			}
			variance += square / rows - (sum / rows) * (sum / rows);
		}
		check(std::isfinite(variance), "invalid samples");
		channel.weight /= float(std::max(.0001, variance));
	}
	// Bound the last trajectory channel for each clip, over exactly the rows
	// eligible for search. All other channel penalties are nonnegative.
	if (p.travel) {
		p.travelWeight = std::ranges::find(p.channels, p.travel, &Channel::start)->weight;
		for (size_t i = 0; i < mTracks.size(); ++i) {
			auto& bounds = p.bounds.emplace_back();
			bounds.low.fill(std::numeric_limits<float>::infinity());
			bounds.high.fill(-std::numeric_limits<float>::infinity());
			const auto& track = mTracks[i];
			const auto& clip = p.clips[i];
			const size_t last = clip.Last < 0 ? track.end - 1 : track.begin + clip.Last;
			for (size_t at = track.begin + clip.First; at <= last; at += cfg.Stride) {
				const float* v = p.row(at) + p.travel;
				for (size_t j = 0; j < bounds.low.size(); ++j) {
					bounds.low[j] = std::min(bounds.low[j], v[j]);
					bounds.high[j] = std::max(bounds.high[j], v[j]);
				}
			}
		}
	}
	p.target.resize(p.width);
	p.inertia.resize(mSkeleton->joints().size());
}
std::vector<MATH::Vector3f> Player::previewJoints(const Candidate& candidate) const {
	std::vector<Vec> segments;
	if (candidate.clip >= mTracks.size()) {
		return segments;
	}
	const auto& track = mTracks[candidate.clip];
	auto copy = track.sample->clone();
	auto& sampler = static_cast<AnimSample&>(*copy);
	sampler.seek(float(candidate.frame) / sampleRate);
	const auto pose = CHARACTER::positions(*mSkeleton, *sampler.getPose());
	for (size_t i = 0; i < mSkeleton->joints().size(); ++i) {
		auto parent = mSkeleton->joints()[i].parentIndex;
		if (parent < 0) {
			continue;
		}
		segments.push_back(pose[parent] * mUnits);
		segments.push_back(pose[i] * mUnits);
	}
	return segments;
}
std::optional<uint8_t> Player::contactMask() const {
	if (!mActive || !mProfile) {
		return {};
	}
	const auto& track = mTracks[mClip];
	const auto index = std::min(track.end - 1, track.begin + size_t(std::round(mTime * sampleRate)));
	return uint8_t(mProfile->row(index)[0]);
}
void Player::resetProfile() {
	mProfile->group = SIZE_MAX;
	mProfile->lastDt = 0;
	mProfile->warpYaw = 0;
	mProfile->warpScale = 1;
	for (auto& leg : mProfile->legs) {
		leg.anchor.reset();
		leg.residual = {};
	}
}
void Player::Profile::predict(const Input& input, Decision& decision) {
	using namespace PHYSICS::CHARACTER;
	float yaw = input.headingDegrees, time = 0;
	Vec position {};
	Vec velocity = input.velocity;
	float gravity = groups[input.filter].gravity;
	if (gravity == 0) {
		velocity.y = 0;
	}
	size_t plotted = 0;
	for (const auto& channel : channels) {
		if (channel.kind != Kind::Trajectory) {
			continue;
		}
		const float horizon = float(channel.frame) / sampleRate;
		Vec start = position;
		while (time < horizon) {
			const float dt = std::min(std::clamp(input.fixedDt, .001f, .1f), horizon - time);
			approachVelocity(velocity, input.wish, gravity == 0, dt);
			velocity.y -= gravity * dt;
			position += velocity * dt;
			yaw += headingChange(yaw, input.desiredDegrees, velocity, dt);
			time += dt;
		}
		const Vec delta = position - start;
		if (input.sweep && delta.squareMagnitude() > 1.e-9f) {
			float fraction = std::clamp(input.sweep(start, delta), 0.f, 1.f);
			position = start + delta * fraction;
			if (fraction < 1) {
				velocity = {};
			}
		}
		decision.future[std::min(plotted++, decision.future.size() - 1)] = { position, yaw * radians };
		auto v = rotate(position, -input.headingDegrees * radians);
		auto* dst = target.data() + channel.start;
		dst[0] = v.x;
		dst[1] = v.y;
		dst[2] = v.z;
		dst[3] = std::sin((yaw - input.headingDegrees) * radians);
		dst[4] = std::cos((yaw - input.headingDegrees) * radians);
	}
}
void Player::Profile::applyWarp(Skeleton& rig, Pose& pose, const Input& input, const float* values, float playback, float dt) {
	if (!groups[group].warp) {
		warpYaw = 0;
		warpScale = 1;
		for (auto& leg : legs) {
			leg.anchor.reset();
			leg.residual = {};
		}
		return;
	}
	const auto v = rotate(input.velocity, -input.headingDegrees * radians);
	float stride = 1;
	float yaw = 0;
	if (travel) {
		const Vec authored { values[travel], 0, values[travel + 2] };
		const float distance = speed(authored);
		const float velocity = speed(v);
		if (distance > .001f && velocity > .001f) {
			const float angle = std::remainder(std::atan2(v.x, v.z) - std::atan2(authored.x, authored.z), 2.f * MATH::PI);
			yaw = std::clamp(angle / radians, -config.MaxYaw, config.MaxYaw);
			stride = std::clamp(velocity * travelSeconds / (playback * distance), 1 - config.MaxStride, 1 + config.MaxStride);
		}
	}
	// The authored trajectory can jump at a clip boundary even when the
	// underlying pose is inertialized. Filter only the visual correction.
	const float gain = config.WarpHalfLife > 0 ? 1.f - std::exp2(-dt / config.WarpHalfLife) : 1.f;
	warpYaw += (yaw - warpYaw) * gain;
	warpScale += (stride - warpScale) * gain;
	IK::warpOrientation(rig, pose, spine, warpYaw);
	if (legs.empty()) {
		return;
	}
	AnimLocalTransform locals(&rig);
	AnimGlobalTransform globals(&rig);
	auto local = locals.generateTransforms(&pose);
	auto global = globals.generateTransforms(local);
	for (auto& leg : legs) {
		const auto hip = global->transforms[leg.chain.front()] * Vec {};
		const auto foot = global->transforms[leg.chain.back()] * Vec {};
		IK::Goal goal;
		goal.preserveTipRotation = true;
		goal.target = IK::warpStride(hip, foot, v, warpScale);
		if ((unsigned(values[0]) & leg.mask) && config.MaxLock > 0) {
			auto world = input.origin + rotate(goal.target * config.Units, input.headingDegrees * radians);
			// Clamp drift at the edge of the allowed reach. Reset only on a
			// teleport. A short release preserves continuity across noisy contacts.
			if (!leg.anchor) {
				leg.anchor = world + leg.residual;
			}
			auto offset = *leg.anchor - world;
			const float error = offset.magnitude();
			if (error > std::max(1.f, config.MaxLock * 4.f)) {
				offset = {};
			}
			else if (error > config.MaxLock) {
				offset = offset * (config.MaxLock / error);
			}
			leg.residual = offset;
			leg.anchor = world + offset;
		}
		else {
			leg.anchor.reset();
			leg.residual = leg.residual * std::exp(-std::min(dt, .2f) * 32.f);
		}
		goal.target += rotate(leg.residual, -input.headingDegrees * radians) / config.Units;
		if ((goal.target - foot).squareMagnitude() > 1.e-10f) {
			IK::solve(rig, leg.chain, goal, *local, *global, &pose);
		}
	}
}
const Pose& Player::updateProfile(const Input& input, float dt, const Pose& fallback) {
	auto& p = *mProfile;
	const auto& cfg = p.config;
	const auto& group = p.groups.at(input.filter);
	const bool changed = input.filter != p.group;
	const float wanted = speed(input.wish);
	if (!mActive) {
		mPose = fallback;
	}
	else {
		mTime += dt * mRate;
		mAge += dt;
		if (p.clips[mClip].Loop) {
			mTime = std::fmod(mTime, mTracks[mClip].sample->duration());
		}
	}
	mElapsed += dt;
	auto currentRow = [&]() {
		const auto& t = mTracks[mClip];
		return std::min(t.end - 1, t.begin + size_t(std::round(mTime * sampleRate)));
	};
	const auto allowed = [&](const TrackDesc& clip) { return wanted >= clip.MinSpeed && wanted <= clip.MaxSpeed; };
	bool expired = mActive && !p.clips[mClip].Loop && mTime >= mTracks[mClip].sample->duration();
	bool forced = !mActive || changed || expired || !allowed(p.clips[mClip]);
	// A unique stationary loop needs no periodic search. Keep sampling it,
	// and resume searching immediately when the motor starts or turns.
	const bool atRest = !forced && mClip == group.restClip && wanted == 0 && mLastQuery.wish.squareMagnitude() == 0
		&& input.velocity.squareMagnitude() < 1.e-8f && std::abs(std::remainder(input.desiredDegrees - input.headingDegrees, 360.f)) < .001f;
	const bool search = forced
		|| (!atRest && mAge >= p.clips[mClip].Hold && (mElapsed >= cfg.Interval || speed(input.wish - mLastQuery.wish) > cfg.InputThreshold));
	mDecision.switched = false;
	if (search) {
		mDecision = {};
		const auto continuation = mActive ? currentRow() : SIZE_MAX;
		if (mActive) {
			std::copy_n(p.row(continuation), p.width, p.target.data());
		}
		else {
			std::fill(p.target.begin(), p.target.end(), 0.f);
			auto positions = CHARACTER::positions(*mSkeleton, fallback);
			for (const auto& channel : p.channels) {
				if (channel.joint < 0) {
					continue;
				}
				auto* dst = p.target.data() + channel.start;
				if (channel.kind == Kind::Position) {
					auto v = positions[channel.joint] * mUnits;
					dst[0] = v.x;
					dst[1] = v.y;
					dst[2] = v.z;
				}
				if (channel.kind == Kind::Rotation) {
					const auto q = fallback.keyframes[channel.joint].rotation;
					const auto x = q * Vec { 1, 0, 0 }, y = q * Vec { 0, 1, 0 };
					dst[0] = x.x;
					dst[1] = x.y;
					dst[2] = x.z;
					dst[3] = y.x;
					dst[4] = y.y;
					dst[5] = y.z;
				}
			}
		}
		p.predict(input, mDecision);
		const float previousSpeed = speed(mLastQuery.wish);
		for (size_t index : group.tracks) {
			const auto& clip = p.clips[index];
			if (!allowed(clip)) {
				++mDecision.skippedClips;
				continue;
			}
			const auto& track = mTracks[index];
			const size_t last = clip.Last < 0 ? track.end - 1 : track.begin + clip.Last;
			const float rate = clip.Speed > 0 ? std::clamp(wanted / clip.Speed, cfg.MinRate, cfg.MaxRate) : clip.Rate;
			const float inverseRate = 1.f / rate;
			auto score = [&](size_t at, bool continuing) {
				const float* row = p.row(at);
				const float* target = p.target.data();
				Weights parts { 0, 0, 0 };
				float cost = clip.Bias;
				for (const auto& channel : p.channels) {
					float distance = 0;
					const size_t offset = channel.start;
					for (size_t j = 0; j < channel.width; ++j) {
						const float factor = channel.kind == Kind::Trajectory && j < 3 ? inverseRate : 1.f;
						const float error = row[offset + j] - target[offset + j] * factor;
						distance += error * error;
					}
					const float part = distance * channel.weight;
					if (channel.kind == Kind::Trajectory) {
						parts.trajectory += part;
					}
					else if (channel.kind == Kind::Velocity) {
						parts.velocity += part;
					}
					else {
						parts.feet += part;
					}
					cost += part;
					if (!continuing && cost >= mDecision.best.back().match.cost) {
						return;
					}
				}
				if (continuing) {
					mDecision.continuation = cost;
					return;
				}
				Ranked result { { { uint32_t(index), uint32_t(at - track.begin), uint8_t(row[0]) }, cost }, parts };
				for (auto& slot : mDecision.best) {
					if (result.match.cost < slot.match.cost) {
						std::swap(slot, result);
					}
				}
			};
			if (!forced && index == mClip) {
				score(continuation, true);
			}
			if (previousSpeed < clip.EntryMinSpeed) {
				continue;
			}
			const size_t first = track.begin + clip.First;
			const float threshold = mDecision.best.back().match.cost;
			if (p.travelWeight > 0 && std::isfinite(threshold)) {
				const auto& bounds = p.bounds[index];
				float squared = 0.f;
				for (size_t j = 0; j < bounds.low.size(); ++j) {
					const float value = p.target[p.travel + j] * (j < 3 ? inverseRate : 1.f);
					const float error = value - std::clamp(value, bounds.low[j], bounds.high[j]);
					squared += error * error;
				}
				// Leave room for rounding when adding very small penalties.
				if (clip.Bias + squared * p.travelWeight > threshold + 1.e-5f * std::max(1.f, std::abs(threshold))) {
					mDecision.pruned += 1 + (last - first) / cfg.Stride;
					continue;
				}
			}
			for (size_t row = first; row <= last; row += cfg.Stride) {
				++mDecision.tested;
				score(row, false);
			}
		}
		const auto& best = mDecision.best.front().match;
		if (!std::isfinite(best.cost)) {
			mOutgoing = fallback;
			releaseTo(mOutgoing, dt);
			return mOutgoing;
		}
		if (forced || (mAge >= cfg.MinAge && best.cost < mDecision.continuation - std::abs(mDecision.continuation) * cfg.Improvement)) {
			mClip = best.candidate.clip;
			mTime = float(best.candidate.frame) / sampleRate;
			mAge = 0;
			mDecision.switched = true;
			mActive = true;
		}
		mLastQuery.wish = input.wish;
		mElapsed = 0;
		p.group = input.filter;
	}
	auto& track = mTracks[mClip];
	mRate = track.speed > 0 ? std::clamp(speed(input.velocity) / track.speed, cfg.MinRate, cfg.MaxRate) : p.clips[mClip].Rate;
	auto& sampler = *track.sample;
	sampler.seek(mTime);
	Pose pose = *sampler.getPose();
	// Decay pose and velocity differences, including switches during another blend.
	if (mAge < cfg.Blend) {
		const float u = mAge / cfg.Blend, tail = (1 - u) * (1 - u);
		const float gain = (1 + 2 * u) * tail;
		const float drift = mAge * tail;
		Pose next {};
		if (mDecision.switched) {
			sampler.seek(mTime + mRate / sampleRate);
			next = *sampler.getPose();
		}
		for (size_t i = 0; i < pose.numKeyframes; ++i) {
			auto& r = p.inertia[i];
			auto& target = pose.keyframes[i];
			if (mDecision.switched) {
				const auto& old = mPose.keyframes[i];
				const auto& previous = p.previous.keyframes[i];
				const auto& ahead = next.keyframes[i];
				r.translation = old.translation - target.translation;
				r.angle = angular(old.rotation, target.rotation);
				const float inverse = p.lastDt > 1.e-5f ? 1 / p.lastDt : 0;
				r.velocity = (old.translation - previous.translation) * inverse - (ahead.translation - target.translation) * float(sampleRate);
				r.spin = angular(old.rotation, previous.rotation) * inverse - angular(ahead.rotation, target.rotation) * float(sampleRate);
			}
			target.translation += r.translation * gain + r.velocity * drift;
			target.rotation = Quat::Normalize(rotation(r.angle * gain + r.spin * drift) * target.rotation);
		}
	}
	p.previous = mPose;
	p.lastDt = dt;
	mPose = pose;
	mOutgoing = pose;
	p.applyWarp(*mSkeleton, mOutgoing, input, p.row(currentRow()), mRate, dt);
	return mOutgoing;
}
}
