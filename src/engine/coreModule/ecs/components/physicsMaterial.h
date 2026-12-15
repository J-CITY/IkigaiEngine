#pragma once
#include <string>
namespace IKIGAI::ECS {
struct PhysicsMaterial {
	float Friction = .5f;
	float Restitution = .1f;
};
class PhysicsMaterialBinding {
public:
	PhysicsMaterial resolve(const std::string& path, float friction, float restitution);

private:
	std::string mPath {};
	PhysicsMaterial mMaterial {};
};
}
