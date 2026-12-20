#pragma once
#if USE_PHYSICS_3D
#include "mathModule/math.h"
#include <memory>

namespace IKIGAI::ECS {
class CharacterMotorComponent;
class MeleeComponent;

struct MeleeCoopInput {
	MATH::Vector3f wish {};
	float yaw = 0.f;
	float pitch = 15.f;
	bool sprint = false;
	bool jump = false;
	bool pick = false;
	bool toss = false;
	bool shove = false;
	bool strike = false;
	bool running = false;
	bool block = false;
	bool grab = false;
};

// One host and one guest on this machine. Only the host evaluates combat.
class MeleeCoop {
public:
	bool host();
	bool join();
	void stop();
	bool isHost() const;
	bool isClient() const;
	bool connected() const;
	const char* status() const;
	const MeleeCoopInput& remote() const;
	// True only if the current tick is driven by an authoritative snapshot.
	bool step(MeleeComponent& game, CharacterMotorComponent& motor, float dt);

private:
	struct Session;
	bool start(bool hosting);
	std::shared_ptr<Session> mSession {};
	const char* mStatus = "Одиночная игра";
	MeleeCoopInput mRemote {};
};
}
#endif
