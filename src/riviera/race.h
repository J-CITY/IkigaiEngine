#pragma once
#include "physicsModule/vehicle.h"
#include <filesystem>
#include <glm/glm.hpp>

namespace Riviera {
using V = glm::vec3;
constexpr float step = 1.f / 120;
constexpr int finish = 1770;
constexpr int fork = 665;
constexpr int merge = fork + 170;
constexpr float halfWidth = 7.f;
float grade(float distance);
constexpr std::array gates { 265, 573, 879, 1180, 1470, finish };
struct Bend {
	int start;
	int length;
	float endYaw;
};
constexpr std::array bends { Bend { 68, 99, -1.22f }, Bend { 375, 121, 1.29f }, Bend { 939, 112, -1.34f }, Bend { 1230, 102, 1.32f },
	Bend { 1490, 126, -1.08f }, Bend { 1685, 59, -.31f } };
struct Road {
	V p {};
	float yaw = 0;
	float scale = 1;
	float curvature = 0;
	V at(float x = 0, float y = 0, float ahead = 0) const;
};
Road road(float s, bool market = false);
V forward(float yaw);
V right(float yaw);
float stall(float s);
struct Input {
	float steer = 0;
	float gas = 0;
	float brake = 0;
	bool drift = false;
};
struct Frame {
	float distance = 0;
	float offset = 0;
	float heading = 0;
	float slip = 0;
	bool market = false;
};
struct Run {
	std::vector<Frame> frames {};
	float time() const;
	Frame sample(float seconds) const;
	float split(float distance) const;
	bool save(const std::filesystem::path& file) const;
	void load(const std::filesystem::path& file);
};
struct Race {
	IKIGAI::PHYSICS::Vehicle car {};
	Frame player {};
	Run current {};
	Run best {};
	float speed = 0;
	float yawRate = 0;
	float impact = 0;
	float delta = 0;
	float checkpointTime = -5;
	float driftTime = 0;
	int passed = 0;
	bool tookMarket = false;
	bool record = false;
	bool saved = true;
	bool done() const;
	void reset();
	void tick(Input input);
};
}
