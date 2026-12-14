#pragma once
#include "navigation/navMesh.h"
namespace IKIGAI::AI {
struct Sense {
	float range = 15;
	float fov = 100;
	float hearing = 12;
	float memory = 3;
	int team = 0;
	int observer = 0;
};
struct Stimulus {
	int id = 0;
	int team = 0;
	Point position {};
	Point aim {};
	float noise = 0;
	bool visible = true;
};
struct Contact {
	int id = 0;
	Point position {};
	bool seen = false;
	bool heard = false;
	float age = 0;
};
Contact perceive(
	const Sense& sense, Point eye, Point forward, std::span<const Stimulus> stimuli, std::span<const Bounds> occluders, Contact previous, float dt);
}
