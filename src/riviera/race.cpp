#include "race.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>

namespace Riviera {
using std::clamp;
V forward(float yaw) {
	return { sin(yaw), 0, -cos(yaw) };
}
V right(float yaw) {
	return { cos(yaw), 0, sin(yaw) };
}
V Road::at(float x, float y, float ahead) const {
	return p + right(yaw) * x + V(0, y, 0) + forward(yaw) * ahead;
}
float grade(float distance) {
	return .063f + .094f * clamp((176 - distance) / 62.f, 0.f, 1.f);
}
namespace {
	constexpr size_t maxRecordingFrames = 120 * 1800 + 1;
	constexpr float pi = std::numbers::pi_v<float>;
	float yawAt(float s) {
		float yaw = .64f;
		for (auto b : bends) {
			if (s < b.start) {
				break;
			}
			float u = clamp((s - b.start) / b.length, 0.f, 1.f);
			// Short clothoid-like transitions keep the middle of a switchback circular.
			constexpr float ease = .15f;
			float v = u < ease ? u * u / (2 * ease) : u > 1 - ease ? 1 - ease - (1 - u) * (1 - u) / (2 * ease) : u - ease * .5f;
			yaw = std::lerp(yaw, b.endYaw, v / (1 - ease));
		}
		return yaw;
	}
	const auto route = []() {
		std::array<V, finish + 1> points {};
		points[0].y = 4;
		for (int i = 1; i <= finish; i++) {
			points[0].y += grade(i - .5f);
		}
		for (int i = 1; i <= finish; i++) {
			points[i] = points[i - 1] + forward(yawAt(i - .5f)) - V(0, grade(i - .5f), 0);
		}
		return points;
	}();
}
Road road(float s, bool market) {
	int i = clamp(int(s), 0, finish - 1);
	Road r;
	r.p = glm::mix(route[i], route[i + 1], s - i);
	r.yaw = yawAt(s);
	r.curvature = (yawAt(s + .5f) - yawAt(s - .5f));
	if (s > fork && s < merge && !market) {
		constexpr float k = pi / (merge - fork);
		constexpr float bulge = 46;
		float a = k * (s - fork);
		float derivative = -bulge * k * sin(2 * a);
		r.p -= right(r.yaw) * (bulge * sin(a) * sin(a));
		r.yaw += atan(derivative);
		r.scale = sqrt(1 + derivative * derivative);
		r.curvature = -2 * bulge * k * k * cos(2 * a) / (r.scale * r.scale * r.scale);
	}
	return r;
}
float stall(float s) {
	float u = clamp((s - fork) / float(merge - fork), 0.f, 1.f);
	return 3.55f + 2.26f * sin(4 * pi * u) * sin(pi * u);
}
float Run::time() const {
	return frames.empty() ? 0.f : (frames.size() - 1) * step;
}
Frame Run::sample(float seconds) const {
	if (frames.empty()) {
		return {};
	}
	float tick = clamp(seconds / step, 0.f, float(frames.size() - 1));
	auto i = size_t(tick);
	auto a = frames[i];
	if (i + 1 == frames.size()) {
		return a;
	}
	const auto& b = frames[i + 1];
	return { std::lerp(a.distance, b.distance, tick - i), std::lerp(a.offset, b.offset, tick - i), std::lerp(a.heading, b.heading, tick - i),
		std::lerp(a.slip, b.slip, tick - i), a.market };
}
float Run::split(float distance) const {
	auto it = std::lower_bound(frames.begin(), frames.end(), distance, [](auto& f, float d) { return f.distance < d; });
	return (it - frames.begin()) * step;
}
bool Run::save(const std::filesystem::path& path) const {
	if (frames.size() > maxRecordingFrames) {
		return false;
	}
	auto temp = path;
	temp += ".tmp";
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	std::ofstream out(temp, std::ios::binary);
	out.write("RR03", 4);
	for (auto& frame : frames) {
		const float data[] = { frame.distance, frame.offset, frame.heading, frame.slip };
		out.write(reinterpret_cast<const char*>(data), sizeof(data));
		out.put(frame.market ? 1 : 0);
	}
	out.close();
	if (!out) {
		return false;
	}
	std::filesystem::rename(temp, path, error);
	return !error;
}
void Run::load(const std::filesystem::path& path) {
	std::ifstream in(path, std::ios::binary);
	char magic[4] {};
	if (!in.read(magic, 4) || std::string_view(magic, 4) != "RR03") {
		return;
	}
	Run decoded;
	float last = 0;
	while (in.peek() != EOF) {
		float data[4] {};
		if (!in.read(reinterpret_cast<char*>(data), sizeof(data))) {
			return;
		}
		int lane = in.get();
		if (!(lane >= 0 && lane <= 1 && data[0] >= last && data[0] <= finish && data[0] - last <= .6f && std::abs(data[1]) <= 7
				&& std::abs(data[2]) < 2 && std::abs(data[3]) < 1)
			|| decoded.frames.size() >= maxRecordingFrames) {
			return;
		}
		decoded.frames.push_back({ data[0], data[1], data[2], data[3], lane != 0 });
		last = data[0];
	}
	if (last == finish && decoded.frames.front().distance == 0) {
		frames.swap(decoded.frames);
	}
}
bool Race::done() const {
	return passed == gates.size();
}
void Race::reset() {
	Run pb = std::move(best);
	*this = Race {};
	best = std::move(pb);
	car.profile = IKIGAI::PHYSICS::VehicleProfile::Casual;
	car.driftTuning = IKIGAI::PHYSICS::downhillDrift;
	// The road constraint keeps both axles loaded, even when scraping a rail.
	for (auto& wheel : car.state.wheels) {
		wheel.normalLoad = 2700;
	}
}
void Race::tick(Input input) {
	if (done()) {
		return;
	}
	if (current.frames.empty()) {
		if (input.gas < .08f) {
			return;
		}
		current.frames.push_back(player);
	}
	auto& f = player;
	auto& state = car.state;
	float s = f.distance;
	Road r = road(s, f.market);
	impact = std::max(0.f, impact - step);
	car.throttle = input.gas;
	car.handbrake = input.drift ? 1.f : 0.f;
	car.brake = input.brake;
	car.steering = std::lerp(car.steering, input.steer, step * 10);
	float steer = advanceSteering(car, speed, 1, step).fraction;
	state.driftAngle = f.slip;
	updateDriftEngagement(car, speed, steer, true, 1, step);
	float slide = std::abs(state.driftEngagement);
	f.slip += step * (slide > 0 ? driftYawCorrection(car, steer) : -6 * f.slip);
	if (std::abs(f.slip) < .0001f) {
		f.slip = 0;
	}
	if (std::abs(f.slip) > .17f) {
		driftTime += step;
	}
	else {
		driftTime = 0;
	}
	// Steering changes travel direction. The body can rotate further than the tyres' path.
	float available = std::min(speed * .095f, (17.f + slide * 9.f) / std::max(1.f, speed));
	float demand = steer * (1 - .55f * slide) + .33f * state.driftEngagement;
	yawRate = std::lerp(yawRate, available * clamp(demand, -1.f, 1.f), step * 8);
	float accel = input.gas * 9.5f + .9f - 10.4f * speed * speed / (36 * 36) - 1.8f * (1 - input.gas) - input.brake * 17 - car.handbrake * 6
		- std::abs(yawRate) * speed * (.14f + .09f * slide);
	// Rolling losses rise on the market cobbles.
	if (f.market) {
		accel -= std::max(0.f, speed - 23.15f) * 2.7f;
	}
	speed = clamp(speed + accel * step, 0.f, 36.f);
	// Convert travel in metres to course progress, including the longer outer radius.
	float ds = speed * step * cos(f.heading) / (r.scale * (1 - r.curvature * f.offset));
	f.distance = std::min(float(finish), s + ds);
	f.offset += speed * step * sin(f.heading);
	if (s < fork && f.distance >= fork) {
		f.market = f.offset > 1.07f;
		tookMarket = f.market;
	}
	if (f.distance >= merge) {
		f.market = false;
	}
	f.heading = clamp(f.heading + yawRate * step + r.yaw - road(f.distance, f.market).yaw, -1.15f, 1.15f);
	float lo = -halfWidth + 1;
	float hi = halfWidth - 1;
	if (f.market) {
		lo = stall(f.distance) - 1.72f;
		hi = stall(f.distance) + 1.72f;
	}
	else if (f.distance >= fork && f.distance < merge) {
		float edge = f.distance - fork;
		hi = std::min(hi, .25f + edge * edge * .013f);
	}
	// In a slide the corners of the hatchback sweep a wider path.
	float extraWidth = .94f * std::abs(sin(f.heading + f.slip));
	lo += extraWidth;
	hi -= extraWidth;
	if (f.offset < lo || f.offset > hi) {
		float side = f.offset < lo ? -1.f : 1.f;
		f.offset = clamp(f.offset, lo, hi);
		if (impact <= 0) {
			speed *= f.market ? .48f : clamp(.70f - std::abs(f.heading) * .55f, .38f, .69f);
			impact = .36f;
		}
		speed = std::max(0.f, speed - step * 12);
		// A stall row can turn faster than the rail rebound angle. Direct
		// the rebound relative to the lane so it always clears the obstacle.
		float tangent = f.market ? atan((stall(f.distance + 1) - stall(f.distance - 1)) * .5f) : 0.f;
		f.heading = tangent - side * .105f;
		yawRate = 0;
		state.driftEngagement = 0;
	}
	current.frames.push_back(f);
	if (f.distance >= gates[passed]) {
		++passed;
		checkpointTime = current.time();
		if (!best.frames.empty()) {
			delta = current.time() - best.split(float(gates[passed - 1]));
		}
		if (done()) {
			record = best.frames.empty() || current.time() < best.time();
			if (record) {
				best = current;
			}
		}
	}
}
}
