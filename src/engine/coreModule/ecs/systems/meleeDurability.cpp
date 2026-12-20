#include "meleeDurability.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/meleeComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/ecs/object.h"
#include "meleeSystem.h"
#include <algorithm>

namespace IKIGAI::ECS {
namespace {
	using Kind = MeleeComponent::WeaponKind;

	float measureWear(const MeleeComponent& game, int index, const PHYSICS::Body& body, const PHYSICS::World& world, float dt, float& cooldown) {
		const auto& weapon = game.settings.Weapons[index];
		const bool right = game.right.held == index;
		const bool left = game.left.held == index;
		const bool guest = game.coop.isHost() && game.coop.connected() && !game.targets.empty() && game.targets.front().held == index;
		const bool powered = weapon.Kind == Kind::Saw
			&& ((right && game.input.running) || (left && game.input.leftRunning) || (guest && game.coop.remote().running));
		const bool held = right || left || std::ranges::any_of(game.targets, [index](const auto& target) { return target.held == index; });
		const bool pickingUp
			= (right && game.right.gripTime < .2f) || (left && game.left.gripTime < .2f) || (guest && game.targets.front().gripTime < .2f);
		bool cutting = false;
		float speed = 0.f;
		for (const auto& hit : world.impacts()) {
			if (body.id != hit.bodyA && body.id != hit.bodyB) {
				continue;
			}
			// Hands can cross during a swing. An owner's other item is not a target.
			const int other = right ? game.left.held : left ? game.right.held : -1;
			if (other >= 0 && game.bodies[other] && game.bodies[other]->simulationId() == (body.id == hit.bodyA ? hit.bodyB : hit.bodyA)) {
				continue;
			}
			if (powered && body.getPointInLocalSpace(hit.point).z >= weapon.WorkingStart) {
				cutting = true;
			}
			// Ignore settling contacts, initial pickup and gentle drops. A throw
			// can still damage a loose weapon on impact with the ground or a target.
			if (!pickingUp && hit.normalImpulse >= .4f && hit.closingSpeed >= (held ? 3.f : 6.f)) {
				speed = std::max(speed, hit.closingSpeed);
			}
		}
		const float chainWear = powered ? dt * (cutting ? 1.f : .25f) : 0.f;
		if (speed == 0.f) {
			return chainWear;
		}
		// A sweep can hit several limbs and then bounce against the floor.
		// Charge the strongest contact once, through the rest of this swing.
		const bool ready = cooldown <= 0.f;
		const float swing = right ? game.right.swing : left ? game.left.swing : guest ? game.targets.front().swing : 0.f;
		cooldown = std::max({ cooldown, .2f, swing / game.tuning.SwingSpeed });
		return ready ? std::clamp(speed * .12f, .65f, 1.5f) : chainWear;
	}
}

void MeleeDurability::bind(MeleeComponent& game) {
	game.wear.clear();
	game.wear.reserve(game.bodies.size());
	for (size_t i = 0; i < game.bodies.size(); ++i) {
		const auto* transform = game.bodies[i]->obj->tryGetTransform();
		auto& wear = game.wear.emplace_back();
		wear.remaining = game.settings.Weapons[i].Durability;
		wear.spawnPosition = transform->getLocalPosition();
		wear.spawnRotation = transform->getLocalRotation();
	}
}

void MeleeDurability::step(MeleeComponent& game, PHYSICS::World& world, float dt) {
	if (world.tick() == game.lastTick) {
		return;
	}
	for (size_t i = 0; i < game.wear.size(); ++i) {
		auto& wear = game.wear[i];
		const auto& item = game.bodies[i];
		const auto& weapon = game.settings.Weapons[i];
		if (!item) {
			continue;
		}
		if (wear.respawn > 0.f) {
			wear.respawn = std::max(0.f, wear.respawn - dt);
			if (wear.respawn <= 0.f) {
				// Reuse the scene object. Physics3DSystem creates a fresh body at
				// its transform on reactivation, without the previous throw velocity.
				item->obj->tryGetTransform()->setLocalPose(wear.spawnPosition, wear.spawnRotation);
				wear.remaining = weapon.Durability;
				item->obj->setActive(true);
			}
			continue;
		}
		wear.cooldown = std::max(0.f, wear.cooldown - dt);
		const auto* body = item->body();
		if (!body || game.tuning.WearRate == 0.f) {
			continue;
		}
		const int index = static_cast<int>(i);
		const float loss = measureWear(game, index, *body, world, dt, wear.cooldown) * game.tuning.WearRate;
		if (loss <= 0.f) {
			continue;
		}
		const float previous = wear.remaining;
		wear.remaining = std::max(0.f, previous - loss);
		const bool metal = weapon.Kind != Kind::Bat;
		const auto position = body->getPosition();
		if (wear.remaining <= 0.f) {
			game.feedback.play(MeleeCue::Break, position, 1.f, metal);
			if (game.breakEffect) {
				game.breakEffect->obj->tryGetTransform()->setLocalPosition(position);
				game.breakEffect->restart(world.tick() + body->id);
			}
			MeleeSystem::releaseWeapon(game, index);
			wear.respawn = 5.f;
			wear.cooldown = 0.f;
			item->obj->setActive(false);
		}
		else if (previous > weapon.Durability * .25f && wear.remaining <= weapon.Durability * .25f) {
			game.feedback.play(MeleeCue::Crack, position, .85f, metal);
		}
	}
}
}
#endif
