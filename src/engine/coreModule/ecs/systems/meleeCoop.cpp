#include "meleeCoop.h"
#if USE_PHYSICS_3D
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "coreModule/ecs/components/meleeComponent.h"
#include "coreModule/ecs/components/variableContextComponent.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <type_traits>
#include <winsock2.h>
#ifdef USE_SDL
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/characterCameraComponent.h"
#include "coreModule/ecs/components/thirdPersonController.h"
#include "resourceModule/serviceManager.h"
#include "windowModule/window/window.h"
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_hints.h>
#include <optional>
#include <string>
#endif
#endif

namespace IKIGAI::ECS {
#ifdef _WIN32
namespace {
	using Vec = MATH::Vector3f;
	using Quat = MATH::QuaternionF;
	using Motor = CharacterMotorComponent;
	using Game = MeleeComponent;
	using Clock = std::chrono::steady_clock;

	// Same-build loopback protocol. Wire data contains only initialized 32-bit
	// words, never engine types, pointers, platform-sized fields or bools.
	constexpr uint16_t port = 47931;
	constexpr uint32_t protocol = 0x4B440003;
	constexpr size_t maxWeapons = 16;
	constexpr size_t maxActors = 8;
	constexpr size_t maxBones = 24;
	constexpr auto timeout = std::chrono::seconds(4);
	struct Header {
		uint32_t version = protocol;
		uint32_t session = 0;
		uint32_t sequence = 0;
		uint32_t actors = 0;
		uint32_t weapons = 0;
	};
	struct Point {
		float x = 0;
		float y = 0;
		float z = 0;
		Vec vector() const {
			return { x, y, z };
		}
		bool valid(float bound) const {
			return std::abs(x) <= bound && std::abs(y) <= bound && std::abs(z) <= bound;
		}
	};
	Point point(Vec v) {
		return { v.x, v.y, v.z };
	}
	struct Frame {
		Point position {};
		float x = 0;
		float y = 0;
		float z = 0;
		float w = 1;
		Quat orientation() const {
			return Quat::Normalize(Quat { x, y, z, w });
		}
		bool valid() const {
			return position.valid(10000.f) && std::abs(x * x + y * y + z * z + w * w - 1.f) < .01f;
		}
	};
	Frame frame(const PHYSICS::Body& body) {
		const auto q = body.getOrientation();
		return { point(body.getPosition()), q.x, q.y, q.z, q.w };
	}
	enum Button : uint32_t { sprint = 1, running = 2, block = 4, grab = 8 };
	struct Command {
		Header header {};
		Point wish {};
		float yaw = 0.f;
		float pitch = 0.f;
		uint32_t buttons = 0;
		// Repeat edge counts so one lost tick doesn't lose the press.
		uint32_t jumpCount = 0;
		uint32_t pickCount = 0;
		uint32_t tossCount = 0;
		uint32_t shoveCount = 0;
		uint32_t strikeCount = 0;
		bool valid() const {
			return wish.valid(20.f) && std::abs(yaw) <= 180.f && std::abs(pitch) <= 85.f;
		}
	};
#ifdef USE_SDL
	struct GuestPad {
		std::optional<std::string> previousHint {};
		bool changedHint = false;
		int device = 0;
		uint32_t previousButtons = 0;

		void enableBackground() {
			constexpr auto hint = SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS;
			if (SDL_GetHintBoolean(hint, false)) {
				return;
			}
			if (const char* value = SDL_GetHint(hint)) {
				previousHint = value;
			}
			changedHint = SDL_SetHint(hint, "1");
		}
		~GuestPad() {
			constexpr auto hint = SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS;
			if (!changedHint || !SDL_GetHintBoolean(hint, false)) {
				return;
			}
			if (previousHint) {
				SDL_SetHint(hint, previousHint->c_str());
			}
			else {
				SDL_ResetHint(hint);
			}
		}
		static Vec stick(SDL_Gamepad* pad, SDL_GamepadAxis horizontal, SDL_GamepadAxis vertical) {
			const Vec raw { SDL_GetGamepadAxis(pad, horizontal) / 32768.f, 0.f, SDL_GetGamepadAxis(pad, vertical) / 32768.f };
			const float length = raw.magnitude();
			constexpr float deadzone = .16f;
			if (length <= deadzone) {
				return {};
			}
			return raw * ((std::min(length, 1.f) - deadzone) / ((1.f - deadzone) * length));
		}
		bool sample(Game& game, Motor& motor, Command& command, float dt) {
			if (!RESOURCES::ServiceManager::Check<WINDOW::Window>()) {
				return false;
			}
			const auto& window = RESOURCES::ServiceManager::Get<WINDOW::Window>();
			// Window owns SDL handles and handles hot-plug events. Borrow only for this tick.
			const auto& pads = window.getSDLGamepads();
			const auto current = std::ranges::find_if(pads, [](const auto& pad) { return SDL_GamepadConnected(pad.second); });
			const int oldDevice = device;
			device = current != pads.end() ? current->first : 0;
			if (!device || window.hasFocus()) {
				previousButtons = ~0u;
				return false;
			}
			auto controller = motor.obj->getComponent<ThirdPersonController>();
			if (!controller) {
				return false;
			}
			auto camera = Resolve<CharacterCameraComponent>(*game.obj->getScene(), controller->settings.Camera);
			if (!camera) {
				return false;
			}
			auto* pad = current->second;
			const Vec look = stick(pad, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
			const float turn = game.tuning.Sensitivity * dt * look.magnitude();
			camera->yaw = std::remainder(camera->yaw - look.x * 260.f * turn, 360.f);
			const float pitch = camera->pitch + look.z * 180.f * turn;
			camera->pitch = camera->settings.FirstPerson ? std::clamp(pitch, -80.f, 82.f) : std::clamp(pitch, -35.f, 70.f);
			command.yaw = camera->yaw;
			command.pitch = camera->pitch;

			const Vec move = stick(pad, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
			const float angle = camera->yaw * .01745329252f;
			const Vec forward { std::sin(angle), 0.f, std::cos(angle) };
			const Vec right { -forward.z, 0.f, forward.x };
			const bool fast = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_STICK);
			const float speed = fast ? controller->settings.SprintSpeed : controller->settings.RunSpeed;
			command.wish = point((right * move.x - forward * move.z) * (speed * game.tuning.Speed));
			const bool attack = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8192;
			const bool defend = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8192;
			const bool hold = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
			command.buttons = (fast ? sprint : 0u) | (attack ? running : 0u) | (defend ? block : 0u) | (hold ? grab : 0u);
			enum Action : uint32_t { jump = 1, pick = 2, toss = 4, shove = 8, strike = 16 };
			const uint32_t down = (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH) ? jump : 0u)
				| (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST) ? pick : 0u) | (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST) ? toss : 0u)
				| (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH) ? shove : 0u) | (attack ? strike : 0u);
			const auto pressed = device == oldDevice ? down & ~previousButtons : 0u;
			previousButtons = down;
			command.jumpCount += (pressed & jump) != 0;
			command.pickCount += (pressed & pick) != 0;
			command.tossCount += (pressed & toss) != 0;
			command.shoveCount += (pressed & shove) != 0;
			command.strikeCount += (pressed & strike) != 0;
			return true;
		}
	};
#endif
	struct Actor {
		Point feet {};
		Point velocity {};
		float heading = 0.f;
		float health = 0.f;
		float respawn = 0.f;
		int32_t held = -1;
		float swing = 0.f;
		float gripTime = 0.f;
		float stability = 0.f;
		uint32_t blocking = 0;
		uint32_t boneCount = 0;
		std::array<Frame, maxBones> bones {};
	};
	struct Weapon {
		Frame pose {};
		float remaining = 0.f;
		float respawn = 0.f;
	};
	struct Snapshot {
		Header header {};
		std::array<Actor, maxActors> actors {};
		std::array<Weapon, maxWeapons> weapons {};
		bool valid() const {
			for (size_t i = 0; i < header.actors; ++i) {
				const auto& a = actors[i];
				if (!a.feet.valid(10000.f) || !a.velocity.valid(500.f) || !(std::abs(a.heading) <= 180.f) || !(std::abs(a.health) <= 10000.f)
					|| !(std::abs(a.respawn) <= 600.f) || a.held < -1 || a.held >= static_cast<int>(header.weapons) || !(std::abs(a.swing) <= 60.f)
					|| !(std::abs(a.gripTime) <= 1.e7f) || !(std::abs(a.stability) <= 1000.f) || a.boneCount > maxBones) {
					return false;
				}
				for (size_t j = 0; j < a.boneCount; ++j) {
					if (!a.bones[j].valid()) {
						return false;
					}
				}
			}
			for (size_t i = 0; i < header.weapons; ++i) {
				const auto& w = weapons[i];
				if (!w.pose.valid() || !(std::abs(w.remaining) <= 1.e7f) || !(std::abs(w.respawn) <= 600.f)) {
					return false;
				}
			}
			return true;
		}
	};
	static_assert(std::is_trivially_copyable_v<Command> && std::is_trivially_copyable_v<Snapshot> && sizeof(Snapshot) < 8192);

	void captureActor(Actor& out, const Motor& motor, const RagdollComponent& rag, PHYSICS::World& world) {
		out.feet = point(motor.motor.capsule.feet);
		out.velocity = point(motor.motor.velocity);
		out.heading = std::remainder(motor.heading, 360.f);
		if (rag.state() != RagdollState::Simulated || !rag.simulation()) {
			return;
		}
		const auto& bones = rag.simulation()->bodies();
		if (bones.size() > maxBones) {
			return;
		}
		for (size_t j = 0; j < bones.size(); ++j) {
			const auto* body = world.body(bones[j]);
			if (!body) {
				return;
			}
			out.bones[j] = frame(*body);
		}
		out.boneCount = static_cast<uint32_t>(bones.size());
	}
	void capture(Snapshot& snapshot, const Game& game, const Motor& motor, PHYSICS::World& world) {
		auto& host = snapshot.actors[0];
		captureActor(host, motor, *game.player, world);
		host.health = game.health;
		host.respawn = game.respawn;
		host.held = game.right.held;
		host.gripTime = game.right.gripTime;
		host.swing = game.right.swing;
		host.stability = game.right.grip.stability;
		host.blocking = game.blocking;
		for (size_t i = 0; i < game.targets.size(); ++i) {
			const auto& dummy = game.targets[i];
			auto& actor = snapshot.actors[i + 1];
			captureActor(actor, *dummy.motor, *dummy.ragdoll, world);
			actor.health = dummy.health;
			actor.respawn = dummy.respawn;
			actor.held = dummy.held;
			actor.gripTime = dummy.gripTime;
			actor.swing = dummy.swing;
			actor.stability = dummy.grip.stability;
			actor.blocking = dummy.blocking;
		}
		for (size_t i = 0; i < game.bodies.size(); ++i) {
			const auto& component = game.bodies[i];
			auto& item = snapshot.weapons[i];
			if (auto* body = component ? component->body() : nullptr) {
				item.pose = frame(*body);
			}
			item.remaining = game.wear[i].remaining;
			item.respawn = game.wear[i].respawn;
		}
	}
	void alignActor(const Actor& actor, Motor& motor, RagdollComponent& rag, PHYSICS::World& world, bool local) {
		const auto position = actor.feet.vector();
		const bool jump = (motor.motor.capsule.feet - position).squareMagnitude() > .64f;
		motor.motor.capsule.feet = position;
		motor.motor.velocity = actor.velocity.vector();
		motor.heading = actor.heading;
		motor.resetRequested = false;
		if (!local) {
			motor.desiredHeading = actor.heading;
			motor.wish = { actor.velocity.x, 0, actor.velocity.z };
		}
		if (actor.boneCount == 0) {
			if (rag.state() == RagdollState::Simulated) {
				rag.reset();
			}
			else if (jump) {
				rag.relocate(position, Quat(Vec { 0, actor.heading, 0 }));
			}
			return;
		}
		if (rag.state() != RagdollState::Simulated) {
			rag.activate();
		}
		if (!rag.simulation() || rag.simulation()->bodies().size() != actor.boneCount) {
			return;
		}
		for (size_t i = 0; i < actor.boneCount; ++i) {
			const auto id = rag.simulation()->bodies()[i];
			world.teleport(id, actor.bones[i].position.vector(), actor.bones[i].orientation());
			world.setVelocity(id, {}, {});
		}
	}
	void grip(const Game& game, Motor& motor, int held, size_t hand, size_t weight) {
		auto variables = motor.obj->getComponent<VariableContextComponent>();
		if (!variables || !variables->runtime() || hand == weight) {
			return;
		}
		const auto* body = held >= 0 && game.bodies[held] ? game.bodies[held]->body() : nullptr;
		variables->write(weight, body ? 1.f : 0.f);
		if (body) {
			variables->write(hand, body->getPointInWorldSpace(game.settings.Weapons[held].Grip));
		}
	}
	void mirror(const Snapshot& snapshot, Game& game, Motor& motor, PHYSICS::World& world) {
		for (size_t i = 0; i < game.bodies.size(); ++i) {
			const auto& item = snapshot.weapons[i];
			game.wear[i].remaining = item.remaining;
			game.wear[i].respawn = item.respawn;
			const auto& component = game.bodies[i];
			if (!component) {
				continue;
			}
			if (item.respawn > 0.f) {
				if (component->obj->getIsActive()) {
					if (game.breakEffect) {
						game.breakEffect->obj->tryGetTransform()->setLocalPosition(component->obj->tryGetTransform()->getWorldPosition());
						game.breakEffect->restart(world.tick());
					}
					component->obj->setActive(false);
				}
				continue;
			}
			if (!component->obj->getIsActive()) {
				component->obj->tryGetTransform()->setLocalPose(item.pose.position.vector(), item.pose.orientation());
				component->obj->setActive(true);
			}
			if (auto* body = component->body()) {
				body->mask = 0;
				body->gravityScale = 0;
				world.teleport(body->id, item.pose.position.vector(), item.pose.orientation());
				world.setVelocity(body->id, {}, {});
			}
		}
		// The local first-person model represents guest slot 1. Show the
		// host in its place on this client. Other scene indices are unchanged.
		const auto& guest = snapshot.actors[1];
		alignActor(guest, motor, *game.player, world, true);
		game.health = guest.health;
		game.respawn = guest.respawn;
		game.blocking = guest.blocking != 0;
		game.right.held = guest.held;
		game.right.swing = guest.swing;
		game.right.gripTime = guest.gripTime;
		game.right.grip.stability = guest.stability;
		game.left.held = -1;
		grip(game, motor, game.right.held, game.right.handSlot, game.right.weightSlot);
		grip(game, motor, -1, game.left.handSlot, game.left.weightSlot);
		for (size_t i = 0; i < game.targets.size(); ++i) {
			auto& target = game.targets[i];
			const auto& actor = snapshot.actors[i == 0 ? 0 : i + 1];
			if (actor.respawn > 0.f && target.respawn <= 0.f && target.burst) {
				target.burst->obj->tryGetTransform()->setLocalPosition(target.ragdoll->pelvisPosition());
				target.burst->restart(world.tick());
			}
			target.health = actor.health;
			target.respawn = actor.respawn;
			target.held = actor.held;
			target.gripTime = actor.gripTime;
			target.swing = actor.swing;
			target.grip.stability = actor.stability;
			target.blocking = actor.blocking != 0;
			auto& proxy = *target.motor;
			if (proxy.obj->getIsActive() != (actor.respawn <= 0.f)) {
				proxy.obj->setActive(actor.respawn <= 0.f);
			}
			if (actor.respawn > 0.f) {
				continue;
			}
			alignActor(actor, proxy, *target.ragdoll, world, false);
			grip(game, proxy, target.held, target.handSlot, target.weightSlot);
		}
	}
}
#endif

struct MeleeCoop::Session {
	bool hosting = false;
	bool live = false;
#ifdef _WIN32
	SOCKET socketHandle = INVALID_SOCKET;
	sockaddr_in peer {};
	Clock::time_point lastReceive = Clock::now();
	uint32_t token = 0;
	uint32_t outgoing = 0;
	uint32_t incoming = 0;
	Command command {};
#ifdef USE_SDL
	GuestPad pad {};
#endif
	Snapshot latest {};
	std::vector<UTILS::WeakPtr<Physics3DComponent>> mirrors {};
	UTILS::WeakPtr<CharacterMotorComponent> guestMotor {};
	Vec previousSpawn {};
	~Session() {
		if (socketHandle != INVALID_SOCKET) {
			closesocket(socketHandle);
		}
		WSACleanup();
		for (const auto& item : mirrors) {
			if (auto* body = item ? item->body() : nullptr) {
				body->mask = static_cast<uint32_t>(item->settings.Mask);
				body->gravityScale = item->settings.GravityScale;
			}
		}
		if (guestMotor) {
			guestMotor->wish = {};
			guestMotor->jump = false;
			guestMotor->sprint = false;
			guestMotor->spawn = previousSpawn;
		}
	}
	bool open(bool host) {
		hosting = host;
		socketHandle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		if (socketHandle == INVALID_SOCKET) {
			return false;
		}
		u_long nonblocking = 1;
		BOOL exclusive = TRUE;
		if (ioctlsocket(socketHandle, FIONBIO, &nonblocking) != 0
			|| setsockopt(socketHandle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0) {
			return false;
		}
		sockaddr_in local {};
		local.sin_family = AF_INET;
		local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		local.sin_port = htons(host ? port : 0);
		peer = local;
		peer.sin_port = htons(port);
		if (!hosting) {
			token = static_cast<uint32_t>(Clock::now().time_since_epoch().count()) | 1u;
#ifdef USE_SDL
			pad.enableBackground();
#endif
		}
		return bind(socketHandle, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) == 0;
	}
	template <class Packet> void send(Packet& packet, const Game& game) {
		packet.header = { protocol, token, ++outgoing, static_cast<uint32_t>(game.targets.size() + 1), static_cast<uint32_t>(game.bodies.size()) };
		sendto(socketHandle, reinterpret_cast<const char*>(&packet), sizeof(packet), 0, reinterpret_cast<const sockaddr*>(&peer), sizeof(peer));
	}
	template <class Packet> bool receive(Packet& packet, const Game& game) {
		bool received = false;
		for (int count = 0; count < 32; ++count) {
			Packet next {};
			sockaddr_in source {};
			int length = sizeof(source);
			const auto bytes = recvfrom(socketHandle, reinterpret_cast<char*>(&next), sizeof(next), 0, reinterpret_cast<sockaddr*>(&source), &length);
			if (bytes == SOCKET_ERROR) {
				if (WSAGetLastError() == WSAEMSGSIZE) {
					continue;
				}
				break;
			}
			if (bytes != sizeof(next) || source.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) {
				continue;
			}
			const auto& h = next.header;
			if (h.version != protocol || h.session == 0 || h.actors != game.targets.size() + 1 || h.weapons != game.bodies.size()) {
				continue;
			}
			if ((!hosting || live) && (h.session != token || source.sin_port != peer.sin_port)) {
				continue;
			}
			if (h.sequence <= incoming || !next.valid()) {
				continue;
			}
			token = h.session;
			peer = source;
			incoming = h.sequence;
			packet = next;
			lastReceive = Clock::now();
			live = received = true;
		}
		return received;
	}
	void updateHost(Game& game, Motor& motor, PHYSICS::World& world, MeleeCoopInput& input) {
		const auto previous = command;
		input.pick = input.toss = input.shove = input.strike = input.jump = false;
		auto& guest = game.targets.front();
		const bool joined = !live;
		if (receive(command, game)) {
			if (joined) {
				guestMotor = guest.motor;
				previousSpawn = guest.motor->spawn;
				const Vec spawn { -2.f, .05f, 3.f };
				guest.motor->spawn = spawn;
				guest.motor->obj->tryGetTransform()->setLocalPosition(spawn);
				if (!guest.motor->obj->getIsActive()) {
					guest.motor->obj->setActive(true);
				}
				guest.health = game.settings.Health;
				guest.respawn = 0.f;
				guest.downTime = 0.f;
				guest.reaction = {};
				if (guest.ragdoll->state() == RagdollState::Simulated) {
					guest.ragdoll->reset();
				}
				guest.motor->motor.reset(spawn);
				guest.motor->previous = guest.motor->rendered = spawn;
				guest.motor->heading = guest.motor->desiredHeading = 180.f;
				guest.ragdoll->relocate(spawn, Quat(Vec { 0, 180.f, 0 }));
				if (guest.held >= 0) {
					const auto& weapon = game.bodies[guest.held];
					if (auto* body = weapon ? weapon->body() : nullptr) {
						world.teleport(body->id, spawn + Vec { .3f, 1.25f, -.75f }, Quat(Vec { 0, 180.f, 0 }));
						world.setVelocity(body->id, {}, {});
					}
				}
			}
			input.sprint = (command.buttons & sprint) != 0;
			input.running = (command.buttons & running) != 0;
			input.block = (command.buttons & block) != 0;
			input.grab = (command.buttons & grab) != 0;
			input.pick = command.pickCount != previous.pickCount;
			input.toss = command.tossCount != previous.tossCount;
			input.shove = command.shoveCount != previous.shoveCount;
			input.strike = command.strikeCount != previous.strikeCount;
			input.jump = command.jumpCount != previous.jumpCount;
			input.pitch = std::clamp(command.pitch, -80.f, 82.f);
			input.yaw = command.yaw;
			input.wish = { command.wish.x, 0, command.wish.z };
			const float speed = input.wish.magnitude();
			const float limit = (input.sprint ? 6.5f : 3.5f) * game.tuning.Speed;
			if (speed > limit) {
				input.wish *= limit / speed;
			}
		}
		if (!live) {
			return;
		}
		if (Clock::now() - lastReceive > std::chrono::milliseconds(250)) {
			input.wish = {};
			input.running = input.block = input.grab = input.sprint = false;
		}
		guest.motor->wish = input.wish;
		guest.motor->desiredHeading = input.yaw;
		guest.motor->jump |= input.jump;
		guest.motor->sprint = input.sprint;
		Snapshot snapshot {};
		capture(snapshot, game, motor, world);
		send(snapshot, game);
	}
	void updateGuest(Game& game, Motor& motor, PHYSICS::World& world, float dt) {
		auto& input = game.input;
#ifdef USE_SDL
		if (!pad.sample(game, motor, command, dt))
#endif
		{
			command.wish = point(motor.wish);
			command.yaw = std::remainder(motor.desiredHeading, 360.f);
			command.pitch = input.pitch;
			command.buttons = (motor.sprint ? sprint : 0u) | (input.running ? running : 0u) | (input.block ? block : 0u) | (input.grab ? grab : 0u);
			command.jumpCount += motor.jump;
			command.pickCount += input.pick;
			command.tossCount += input.toss;
			command.shoveCount += input.shove;
			command.strikeCount += input.strike;
		}
		send(command, game);
		input.pick = input.toss = input.shove = input.strike = false;
		input.leftPick = input.leftToss = input.leftStrike = input.thrust = false;
		input.wheel = 0.f;
		if (receive(latest, game) && mirrors.empty()) {
			mirrors = game.bodies;
			game.right.clear();
			game.left.clear();
			game.grabbed = -1;
			game.recoilVelocity = {};
		}
		if (live) {
			mirror(latest, game, motor, world);
			game.lastTick = world.tick();
		}
	}
#endif
};

bool MeleeCoop::host() {
	return start(true);
}
bool MeleeCoop::join() {
	return start(false);
}
bool MeleeCoop::isHost() const {
	return mSession && mSession->hosting;
}
bool MeleeCoop::isClient() const {
	return mSession && !mSession->hosting;
}
bool MeleeCoop::connected() const {
	return mSession && mSession->live;
}
const MeleeCoopInput& MeleeCoop::remote() const {
	return mRemote;
}
const char* MeleeCoop::status() const {
	if (isHost()) {
		return connected() ? "Хост · гость подключён" : "Хост · ожидаем второго игрока";
	}
	if (isClient()) {
#if defined(_WIN32) && defined(USE_SDL)
		if (connected() && mSession->pad.device) {
			return SDL_GetHintBoolean(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, false) ? "Гость · геймпад подключён"
																						: "Гость · фоновый ввод отключён в SDL";
		}
#endif
		return connected() ? "Гость · подключено к хосту" : "Подключение к локальной игре…";
	}
	return mStatus;
}
void MeleeCoop::stop() {
	mSession.reset();
	mRemote = {};
	mStatus = "Одиночная игра";
}
bool MeleeCoop::start(bool hosting) {
	stop();
#ifdef _WIN32
	WSADATA data {};
	if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
		mStatus = "WinSock недоступен";
		return false;
	}
	auto session = std::make_shared<Session>();
	if (!session->open(hosting)) {
		mStatus = hosting ? "Не удалось создать игру. Проверьте, не запущен ли другой хост." : "Не удалось открыть локальное соединение";
		return false;
	}
	mSession = std::move(session);
	return true;
#else
	return false;
#endif
}
bool MeleeCoop::step(MeleeComponent& game, CharacterMotorComponent& motor, float dt) {
#ifdef _WIN32
	if (!mSession) {
		return false;
	}
	if (game.targets.empty() || game.targets.size() >= maxActors || game.bodies.size() > maxWeapons || game.bodies.size() != game.wear.size()
		|| std::ranges::any_of(game.targets, [](const auto& d) { return !d.ragdoll || !d.motor; })) {
		stop();
		mStatus = "Сцена не подходит для кооператива";
		return false;
	}
	auto& world = game.obj->getScene()->physics3d();
	if (isHost()) {
		mSession->updateHost(game, motor, world, mRemote);
	}
	else {
		mSession->updateGuest(game, motor, world, dt);
	}
	if ((isClient() || connected()) && Clock::now() - mSession->lastReceive > timeout) {
		stop();
		mStatus = "Нет ответа от второго окна";
		return false;
	}
	return isClient();
#else
	return false;
#endif
}
}
#endif
