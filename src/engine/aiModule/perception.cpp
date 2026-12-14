#include "perception.h"
#include <algorithm>
#include <cmath>
namespace IKIGAI::AI {
Contact perceive(
	const Sense& sense, Point eye, Point forward, std::span<const Stimulus> stimuli, std::span<const Bounds> occluders, Contact previous, float dt) {
	float best = std::numeric_limits<float>::infinity();
	Contact current {};
	bool remembered = false;
	const float cosine = std::cos(sense.fov * (MATH::PI / 360.f));
	const float length = Point::Length(forward);
	for (const auto& target : stimuli) {
		if (target.id == sense.observer || (sense.team != 0 && target.team == sense.team)) {
			continue;
		}
		remembered |= target.id == previous.id;
		auto delta = target.aim - eye;
		const float distance = Point::Length(delta);
		bool seen = target.visible && sense.range > 0 && distance <= sense.range && length > 0
			&& Point::Dot(forward, delta) >= cosine * length * distance - 1e-6f;
		if (seen) {
			seen = std::none_of(occluders.begin(), occluders.end(), [&](const Bounds& box) { return box.intersects(eye, target.aim); });
		}
		const bool heard = target.noise > 0 && sense.hearing > 0 && distance <= std::min(target.noise, sense.hearing);
		if (!seen && !heard) {
			continue;
		}
		if (seen != current.seen ? !seen : distance >= best) {
			continue;
		}
		best = distance;
		current = { target.id, target.position, seen, heard, 0 };
	}
	if (current.seen || current.heard) {
		return current;
	}
	previous.seen = false;
	previous.heard = false;
	previous.age += std::max(0.f, dt);
	return remembered && previous.age < sense.memory ? previous : Contact {};
}
}
