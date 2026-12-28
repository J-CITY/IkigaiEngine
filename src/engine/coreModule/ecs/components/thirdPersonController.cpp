#include "thirdPersonController.h"
#include "arenaCombatComponent.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/capsuleColliderComponent.h"
#include "coreModule/ecs/components/characterCameraComponent.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/climbingComponent.h"
#include "coreModule/ecs/components/meleeComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/ecs/components/traversalComponent.h"
#include "coreModule/ecs/systems/characterSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "windowModule/inputManager/inputManager.h"
#include "windowModule/window/window.h"
namespace IKIGAI::ECS {
ThirdPersonController::ThirdPersonController(UTILS::Ref<Object> o)
	: ComponentBase(o) {
	__NAME__ = "ThirdPersonController";
	settings.Type = GetType<ThirdPersonController>();
}
ThirdPersonController::ThirdPersonController(UTILS::Ref<Object> o, const ComponentBase::Descriptor& d)
	: ThirdPersonController(o) {
	settings = static_cast<const Descriptor&>(d);
}
void ThirdPersonController::readInput(SCENE_SYSTEM::Scene& scene) {
	if (settings.Motor.empty() && settings.Camera.empty()) {
		return;
	}
	using namespace PHYSICS::CHARACTER;
	using PHYSICS::Vec3;
	constexpr float radians = .01745329252f;
	auto motor = Resolve<CharacterMotorComponent>(scene, settings.Motor);
	auto camera = Resolve<CharacterCameraComponent>(scene, settings.Camera);
	if (!motor || !camera) {
		throw std::runtime_error("Missing controller motor/camera reference");
	}
	auto& input = RESOURCES::ServiceManager::Get<INPUT_SYSTEM::InputManager>();
	auto& window = RESOURCES::ServiceManager::Get<WINDOW::Window>();
	using K = INPUT_SYSTEM::EKey;
#if USE_AI
	auto arena = motor->obj->getComponent<ArenaCombatComponent>();
	if (arena) {
		arena->blocking = false;
		if (arena->worldEnabled) {
			auto& state = arena->activity;
			if (!window.hasFocus() || input.wasKeyPressedThisFrame(K::KEY_ESCAPE)) {
				state.abort = true;
				state.gripHeld = false;
				state.throwHeld = false;
			}
			if (window.hasFocus() && !input.getUiCapture().keyboard && input.wasKeyPressedThisFrame(K::KEY_F8)) {
				state.lethal = !state.lethal;
			}
		}
	}
#endif
	bool justCaptured = false;
	float heading = camera->yaw;
	const auto melee = motor->obj->getComponent<MeleeComponent>();
	const bool wasCaptured = camera->captured;
	if (melee && melee->settingsOpen) {
		heading = motor->desiredHeading;
	}
	bool releaseCamera = (melee && melee->settingsOpen) || !window.hasFocus() || input.wasKeyPressedThisFrame(K::KEY_ESCAPE);
#if USE_IMGUI
	releaseCamera |= input.overlayCaptured();
#endif
	if (releaseCamera) {
		camera->onDisable();
	}
	else if (input.wasMouseButtonPressedThisFrame(INPUT_SYSTEM::EMouseButton::MOUSE_BUTTON_LEFT) && !input.getUiCapture().mouse) {
		justCaptured = !camera->captured;
		camera->captured = true;
		window.setCursorVisible(false, true);
	}
#if USE_AI
	if (arena) {
		arena->attention.captured = camera->captured;
		arena->attention.aiming = false;
	}
#endif
	if (camera->captured && !justCaptured) {
		const auto mouse = input.getMouseDelta();
		camera->yaw -= mouse.x * camera->settings.Sensitivity;
		const float pitch = camera->pitch + mouse.y * camera->settings.Sensitivity;
		camera->pitch = camera->settings.FirstPerson ? std::clamp(pitch, -80.f, 82.f) : std::clamp(pitch, -35.f, 70.f);
	}
	if (melee) {
		using Button = INPUT_SYSTEM::EMouseButton;
		const float pitch = melee->settingsOpen ? melee->input.pitch : camera->pitch;
		if (!camera->captured) {
			melee->input = {};
			if (wasCaptured || melee->settingsOpen) {
				for (auto* hand : { &melee->right, &melee->left }) {
					hand->charging = false;
					hand->charge = hand->queued = 0.f;
				}
			}
		}
		else if (!justCaptured) {
			const bool secondary = input.isMouseButtonPressed(Button::MOUSE_BUTTON_RIGHT);
			const bool left = melee->settings.LeftHand && !melee->coop.isClient() && secondary;
			const bool pick = input.wasKeyPressedThisFrame(K::KEY_E);
			const bool toss = input.wasKeyPressedThisFrame(K::KEY_Q);
			melee->input.pick |= pick && !left;
			melee->input.leftPick |= pick && left;
			melee->input.toss |= toss && !(left && melee->left.held >= 0);
			melee->input.leftToss |= toss && left && melee->left.held >= 0;
			melee->input.leftStrike |= melee->left.held >= 0 && !pick && !toss && input.wasMouseButtonPressedThisFrame(Button::MOUSE_BUTTON_RIGHT);
			melee->input.leftRunning = left && melee->left.held >= 0;
			melee->input.block = (secondary && melee->left.held < 0 && !pick) || input.isKeyPressed(K::KEY_V);
			melee->input.grab = input.isKeyPressed(K::KEY_X);
			melee->input.thrust = input.isKeyPressed(K::KEY_W);
			melee->input.wheel += input.getMouseWheelDelta().y;
			melee->input.shove |= input.wasKeyPressedThisFrame(K::KEY_F);
			melee->input.strike |= input.wasMouseButtonPressedThisFrame(Button::MOUSE_BUTTON_LEFT);
			melee->input.running = input.isMouseButtonPressed(Button::MOUSE_BUTTON_LEFT);
		}
		melee->input.pitch = pitch;
	}
	if (camera->captured) {
		const float x = float(input.isKeyPressed(K::KEY_D)) - float(input.isKeyPressed(K::KEY_A));
		const float z = float(input.isKeyPressed(K::KEY_W)) - float(input.isKeyPressed(K::KEY_S));
		Vec3 local { x, 0, z };
		if (length(local) > 1) {
			local = unit(local);
		}
		heading = camera->yaw;
#if USE_AI
		if (arena && arena->inside && input.isKeyPressed(K::KEY_Q)) {
			float best = std::numeric_limits<float>::max();
			for (const auto& other : scene.getObjects()) {
				auto guard = other->getComponent<ArenaCombatComponent>();
				if (!guard || !guard->guard() || !other->getIsActive() || guard->health <= 0) {
					continue;
				}
				auto target = other->getComponent<CharacterMotorComponent>();
				if (!target || !target->initialized) {
					continue;
				}
				const auto delta = target->motor.capsule.feet - motor->motor.capsule.feet;
				const float distanceSquared = delta.x * delta.x + delta.z * delta.z;
				if (distanceSquared > .01f && distanceSquared < best) {
					best = distanceSquared;
					heading = std::atan2(delta.x, delta.z) / radians;
				}
			}
		}
#endif
		const Vec3 facing = { std::sin(heading * radians), 0, std::cos(heading * radians) };
		const Vec3 right { -facing.z, 0, facing.x };
		const bool walking = settings.WalkSpeed > 0.f && input.isKeyPressed(K::KEY_LEFT_CONTROL);
		motor->sprint = !walking && input.isKeyPressed(K::KEY_LEFT_SHIFT);
		const float speed = walking ? settings.WalkSpeed : motor->sprint ? settings.SprintSpeed : settings.RunSpeed;
		motor->wish = (right * local.x + facing * local.z) * (melee ? speed * melee->tuning.Speed : speed);
		motor->jump |= input.wasKeyPressedThisFrame(K::KEY_SPACE);
#if USE_AI
		if (arena) {
			using Action = ArenaAction;
			auto& state = arena->activity;
			if (arena->worldEnabled) {
				auto& gaze = arena->attention;
				gaze.viewYaw = heading;
				gaze.viewPitch = camera->pitch;
				gaze.aiming = input.isKeyPressed(K::KEY_Q) && state.phase == ArenaPhase::Free && arena->stun <= 0;
				if (input.wasKeyPressedThisFrame(K::KEY_U)) {
					arena->express(ArenaLayer::Agree);
				}
				else if (input.wasKeyPressedThisFrame(K::KEY_I)) {
					arena->express(ArenaLayer::Disagree);
				}
				else if (input.wasKeyPressedThisFrame(K::KEY_O)) {
					arena->express(ArenaLayer::Beckon);
				}
				state.use |= input.wasKeyPressedThisFrame(K::KEY_E);
				state.gripHeld = input.isKeyPressed(K::KEY_E);
				if (state.atLedge()) {
					state.pullPressed |= input.wasKeyPressedThisFrame(K::KEY_SPACE);
					state.dropPressed |= input.wasKeyPressedThisFrame(K::KEY_C);
				}
				if (state.phase == ArenaPhase::Slide) {
					state.slideExitWish = motor->wish;
				}
				state.slidePressed |= motor->sprint && input.wasKeyPressedThisFrame(K::KEY_C);
				state.dodgePressed |= input.wasKeyPressedThisFrame(K::KEY_LEFT_ALT);
				state.grapple |= input.wasKeyPressedThisFrame(K::KEY_X);
				state.alternate = input.isKeyPressed(K::KEY_LEFT_SHIFT);
				state.moving = local.squareMagnitude() > .1f;
				if (state.phase == ArenaPhase::Seated || state.phase == ArenaPhase::Free) {
					state.exitWish = motor->wish;
				}
				if (state.phase == ArenaPhase::Slide && input.wasKeyPressedThisFrame(K::KEY_C)) {
					state.slideTransition = true;
				}
				if (state.physical) {
					motor->jump = false;
					motor->wish = {};
					if (input.wasKeyPressedThisFrame(K::KEY_R)) {
						if (auto visual = Resolve<TransformComponent>(scene, motor->settings.Visual)) {
							if (auto rag = visual->obj->getComponent<RagdollComponent>()) {
								rag->reset();
							}
						}
						state.rising = true;
						state.finisher = true;
					}
					return;
				}
				state.shortThrow = walking;
				if (state.phase == ArenaPhase::Carry) {
					if (input.wasKeyPressedThisFrame(K::KEY_F)) {
						state.variant = ArenaVariant::Second;
					}
					else if (input.wasKeyPressedThisFrame(K::KEY_G)) {
						state.variant = ArenaVariant::AlternateSecond;
					}
				}
				if (arena->health <= 0 && arena->stun > .95f && state.dodgePressed) {
					state.recovering = true;
					state.direction.x = local.x;
				}
				const bool held = !justCaptured && input.isMouseButtonPressed(INPUT_SYSTEM::EMouseButton::MOUSE_BUTTON_LEFT);
				state.release |= state.throwHeld && !held;
				state.throwHeld = held;
				state.abort |= input.wasMouseButtonPressedThisFrame(INPUT_SYSTEM::EMouseButton::MOUSE_BUTTON_RIGHT);
				if (state.phase != ArenaPhase::Free) {
					motor->jump = false;
					if (state.phase != ArenaPhase::Carry) {
						motor->wish = {};
					}
					motor->desiredHeading = heading;
					if (input.wasKeyPressedThisFrame(K::KEY_R)) {
						motor->resetRequested = true;
					}
					return;
				}
				if (input.wasKeyPressedThisFrame(K::KEY_Z) && arena->stun <= 0 && arena->attackTime <= 0) {
					arena->play(Action::Shrug, 0);
				}
			}
			if (input.wasKeyPressedThisFrame(K::KEY_V)) {
				arena->relaxed = !arena->relaxed;
			}
			if (!state.slidePressed && input.wasKeyPressedThisFrame(K::KEY_C) && motor->motor.grounded && arena->stun <= 0
				&& arena->attackTime <= 0) {
				arena->crouched = !arena->crouched;
				arena->play(arena->crouched ? Action::ToCrouch : Action::Stand, .5f);
			}
			if (arena->crouched) {
				motor->wish = (right * local.x + facing * local.z) * 1.55f;
				motor->sprint = false;
			}
			if (arena->stun <= 0 && arena->attackTime <= 0) {
				if (!arena->worldEnabled && input.wasKeyPressedThisFrame(K::KEY_E)) {
					const bool climb = input.isKeyPressed(K::KEY_LEFT_SHIFT);
					arena->play(climb ? Action::Climb : Action::Catch, 0);
				}
				if (input.wasKeyPressedThisFrame(K::KEY_Y) && arena->worldEnabled) {
					using V = ArenaVariant;
					auto& v = state.variant;
					if (input.isKeyPressed(K::KEY_LEFT_SHIFT)) {
						v = x < 0 ? V::SideLeft : x > 0 ? V::SideRight : z < 0 ? V::BackSecond : V::Alternate;
					}
					else {
						v = x < 0 ? V::Left : x > 0 ? V::Right : z < 0 ? V::Back : z > 0 ? V::Default : V::Low;
					}
					arena->play(Action::Reach, .7f);
					v = V::Default;
				}
				if (input.wasKeyPressedThisFrame(K::KEY_B)) {
					state.variant = walking ? ArenaVariant::Low : ArenaVariant::Default;
					arena->play(input.isKeyPressed(K::KEY_LEFT_SHIFT) ? Action::LegsFirst : Action::ArmsFirst, 0);
					state.variant = ArenaVariant::Default;
				}
			}
			const bool shift = input.isKeyPressed(K::KEY_LEFT_SHIFT);
			if (arena->fighting && arena->inside) {
				arena->blocking = input.isMouseButtonPressed(INPUT_SYSTEM::EMouseButton::MOUSE_BUTTON_RIGHT) && arena->attackTime <= 0
					&& arena->stun <= 0 && motor->motor.grounded;
				if (arena->blocking) {
					arena->pending = Action::None;
					arena->crouched = false;
				}
				else if (input.wasKeyPressedThisFrame(K::KEY_G)) {
					arena->requestAttack(shift ? Action::StepKick : Action::FrontKick);
				}
				else if (input.wasKeyPressedThisFrame(K::KEY_F)
					|| (!justCaptured && input.wasMouseButtonPressedThisFrame(INPUT_SYSTEM::EMouseButton::MOUSE_BUTTON_LEFT))) {
					Action punch = shift ? Action::Heavy : Action::Jab;
					if (!shift && arena->worldEnabled && state.moving) {
						punch = !arena->strikes ? Action::FirstPunch : arena->strikes % 2 ? Action::MovingRight : Action::MovingLeft;
					}
					arena->requestAttack(punch);
				}
				else if (input.wasKeyPressedThisFrame(K::KEY_T)) {
					arena->requestAttack(Action::Strike);
				}
			}
			else {
				arena->attackRequested |= input.wasKeyPressedThisFrame(K::KEY_F);
			}
			if (arena->stun > 0 || arena->attackTime > 0 || arena->blocking) {
				motor->wish = {};
				motor->jump = false;
				motor->sprint = false;
			}
		}
#endif
		const bool gentle = input.wasKeyPressedThisFrame(K::KEY_H);
		const bool strong = input.wasKeyPressedThisFrame(K::KEY_J);
		const bool toggle = input.wasKeyPressedThisFrame(K::KEY_G)
#if USE_AI
			&& !arena
#endif
			;
		if ((gentle || strong || toggle) && !motor->settings.Visual.empty()) {
			if (auto visual = Resolve<TransformComponent>(scene, motor->settings.Visual)) {
				if (auto ragdoll = visual->obj->getComponent<RagdollComponent>(); ragdoll && (!toggle || !ragdoll->settings.GetUpClips.empty())) {
					if (!toggle) {
						ragdoll->push(right * (strong ? 720.f : 250.f));
					}
					else if (ragdoll->state() == RagdollState::Simulated) {
						ragdoll->tryGetUp();
					}
					else if (motor->motionStep.owner == CharacterMotionOwner::Motor) {
						ragdoll->activate();
					}
				}
			}
		}
		if (input.wasKeyPressedThisFrame(K::KEY_R)) {
			motor->resetRequested = true;
		}
	}
	else {
		motor->wish = {};
		motor->jump = false;
		motor->sprint = false;
	}
	if (auto climbing = motor->obj->getComponent<ClimbingComponent>()) {
		climbing->leftRequested = camera->captured && input.isKeyPressed(K::KEY_Q);
		climbing->rightRequested = camera->captured && input.isKeyPressed(K::KEY_E);
	}
	motor->desiredHeading = heading;
}
}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::ThirdPersonController>();
	return true;
}();
}

#endif
