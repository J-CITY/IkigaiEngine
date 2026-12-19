#pragma once
#if USE_AI && USE_PHYSICS_3D
#include "component.h"
#include "coreModule/ecs/componentReference.h"
#include "skeletalModule/animationInstance.h"
#include "skeletalModule/motionWarping.h"
#include "utilsModule/variables/variableContext.h"
#include <array>
#include <optional>
namespace IKIGAI::ECS {
enum class ArenaAction {
	None,
	Strike,
	Hit,
	Takedown,
	Fall,
	RecoverRun,
	RecoverCrouch,
	Roll,
	Stumble,
	Across,
	Cliff,
	Catch,
	Climb,
	Reach,
	ArmsFirst,
	LegsFirst,
	Spin,
	Shuffle,
	Reface,
	ToRun,
	ToWalk,
	ToSprint,
	FromSprint,
	ToCrouch,
	Stand,
	LeanLeft,
	LeanRight,
	LeanBase,
	CircleLeft,
	CircleRight,
	FightingIdle,
	Jab,
	Cross,
	Heavy,
	FrontKick,
	StepKick,
	HitLeft,
	HitRight,
	Knockdown,
	EnterGuard,
	LeaveGuard,
	FirstPunch,
	MovingLeft,
	MovingRight,
	HardLeft,
	HardRight,
	FallLeft,
	FallRight,
	DeathOne,
	DeathTwo,
	DodgeF,
	DodgeFR,
	DodgeR,
	DodgeBR,
	DodgeB,
	DodgeBL,
	DodgeL,
	DodgeFL,
	LongF,
	LongR,
	LongB,
	LongL,
	Tackle,
	TackleTarget,
	GrappleBack,
	BackTarget,
	GrappleLeft,
	LeftTarget,
	GrappleRight,
	RightTarget,
	ThrowFront,
	ThrowTarget,
	RollLeft,
	RollRight,
	WalkUp,
	Injured,
	SlideIn,
	SlideHold,
	SlideOut,
	SlideWalk,
	SlideCrouch,
	Hurdle,
	Vault,
	Mantle,
	ClimbWall,
	SitDown,
	Seated,
	StandUp,
	BenchIn,
	BenchIdle,
	BenchOut,
	Button,
	Keypad,
	Lever,
	Door,
	PickUp,
	ThrowStart,
	ThrowIdle,
	ThrowNear,
	ThrowFar,
	ThrowCancel,
	Drop,
	KickCan,
	Patrol,
	Alert,
	IdleA,
	IdleB,
	IdleC,
	IdleD,
	IdleE,
	Shrug,
	Count
};
enum class ArenaVariant {
	Default,
	Left,
	Right,
	Back,
	RearLeft,
	RearRight,
	SideLeft,
	SideRight,
	Walk,
	Run,
	Sprint,
	Second,
	LeftSecond,
	RightSecond,
	BackSecond,
	Idle,
	Low,
	Alternate,
	AlternateSecond,
	AlternateIdle,
	AlternateLow,
	AlternateSprint,
	SprintSecond,
	AlternateSprintSecond,
	AlternateWalk,
	AlternateRun,
	AlternateCrouch,
	Transition,
	Count
};
enum class ArenaKind { Chair, Bench, Button, Keypad, Lever, Door, Pickup, Can, Hurdle, Vault, Mantle, Climb };
// Times and horizontal progress are normalized. Height is relative to the approach point, in metres.
struct ArenaWaypoint {
	float Phase = 0;
	float Progress = 0;
	float Height = 0;
	template <class C> static auto serde(C& c, ArenaWaypoint& v) {
		serde::serde_struct(c, v)
			.field(&ArenaWaypoint::Phase, "Phase")
			.field(&ArenaWaypoint::Progress, "Progress")
			.field(&ArenaWaypoint::Height, "Height");
	}
};
struct ArenaStation {
	ArenaKind Kind = ArenaKind::Chair;
	MATH::Vector3f Spot {};
	MATH::Vector3f End {};
	float Heading = 0;
	ComponentReference Target {};
	MATH::Vector3f Contact {};
	ComponentReference Handle {};
	std::string Prompt {};
	std::vector<ArenaWaypoint> Path {};
	template <class C> static auto serde(C& c, ArenaStation& v) {
		using serde::attribute::default_;
		serde::serde_struct(c, v)
			.field(&ArenaStation::Kind, "Kind")
			.field(&ArenaStation::Spot, "Spot")
			.field(&ArenaStation::End, "End", default_ { MATH::Vector3f {} })
			.field(&ArenaStation::Heading, "Heading")
			.field(&ArenaStation::Contact, "Contact", default_ { MATH::Vector3f {} })
			.field(&ArenaStation::Handle, "Handle", default_ { ComponentReference {} })
			.field(&ArenaStation::Target, "Target", default_ { ComponentReference {} })
			.field(&ArenaStation::Prompt, "Prompt")
			.field(&ArenaStation::Path, "Path", default_ { std::vector<ArenaWaypoint> {} });
	}
};
enum class ArenaPhase { Free, Approach, Use, Seated, Carry, Aiming, Throw, Step, Slide, Paired, Rest, LedgeCatch, Hang, PullUp, Drop };
struct ArenaParkour {
	float SlideHeight = 1.05f;
	float GripHeight = 1.76f;
	float GripReach = .74f;
	float GripHalfWidth = .25f;
	float TopInset = .66f;
	float GripTime = 34.f / 30.f;
	float PullEnd = 77.f / 30.f;
	template <class C> static auto serde(C& c, ArenaParkour& v) {
		using serde::attribute::default_;
		serde::serde_struct(c, v)
			.field(&ArenaParkour::SlideHeight, "SlideHeight", default_ { 1.05f })
			.field(&ArenaParkour::GripHeight, "GripHeight", default_ { 1.76f })
			.field(&ArenaParkour::GripReach, "GripReach", default_ { .74f })
			.field(&ArenaParkour::GripHalfWidth, "GripHalfWidth", default_ { .25f })
			.field(&ArenaParkour::TopInset, "TopInset", default_ { .66f })
			.field(&ArenaParkour::GripTime, "GripTime", default_ { 34.f / 30.f })
			.field(&ArenaParkour::PullEnd, "PullEnd", default_ { 77.f / 30.f });
	}
};
struct ArenaActivity {
	ArenaPhase phase = ArenaPhase::Free;
	ArenaVariant variant = ArenaVariant::Default;
	bool leftHand = false;
	bool finisher = false;
	bool physical = false;
	bool rising = false;
	bool autoTraversal = false;
	bool fromSide = false;
	bool exitMoving = false;
	bool lowSlide = false;
	bool otherFoot = false;
	bool slideTransition = false;
	bool slideCovered = false;
	bool gripHeld = false;
	bool pullPressed = false;
	bool dropPressed = false;
	bool topClear = false;
	float gripCooldown = 0.f;
	float gripBuffer = 0.f;
	MATH::Vector3f lip {};
	MATH::Vector3f gripLocal {};
	MATH::Vector3f slideExitWish {};
	float gripWeight = 0.f;
	bool atLedge() const {
		return phase == ArenaPhase::LedgeCatch || phase == ArenaPhase::Hang || phase == ArenaPhase::PullUp || phase == ArenaPhase::Drop;
	}
	float impactCooldown = 0;
	float evadeCooldown = 0;
	float downTime = 0;
	float obstacleHeight = 0;
	float approachAngle = 0;
	float handWeight = 0;
	unsigned evasions = 0;
	unsigned wallHits = 0;
	unsigned finishes = 0;
	unsigned observedStrike = 0;
	MATH::Vector3f handTarget {};
	MATH::Vector3f landing {};
	MATH::Vector3f approach {};
	MATH::Vector3f exitWish {};
	MATH::Vector3f shove {};
	float shoveTime = 0;
	std::array<size_t, 3> ikSlots {};
	SKELETON::MotionWarping warp {};
	int nearest = -1;
	int station = -1;
	int carried = -1;
	int thrown = -1;
	float time = 0;
	float length = 0;
	float idle = 0;
	float dodge = 0;
	float counter = 0;
	float rest = 0;
	float retreat = 0;
	float throwTime = 0;
	float slideTime = 0;
	unsigned variation = 0;
	unsigned counters = 0;
	bool use = false;
	bool dodgePressed = false;
	bool slidePressed = false;
	bool grapple = false;
	bool throwHeld = false;
	bool shortThrow = false;
	bool release = false;
	bool abort = false;
	bool alternate = false;
	bool applied = false;
	bool wasInside = false;
	bool lethal = false;
	bool counterAttack = false;
	bool moving = false;
	bool recovering = false;
	int partner = -1;
	MATH::Vector3f origin {};
	MATH::Vector3f endpoint {};
	MATH::Vector3f direction {};
	MATH::Vector3f carryPoint {};
	MATH::Vector3f lastProjectile {};
	std::vector<bool> switches {};
};
struct ArenaAttack {
	float Seconds = 0;
	float Contact = 0;
	float Reach = 0;
	float Cost = 0;
	float Push = 0;
	int Damage = 0;
	MATH::Vector3f Impact {};
	template <class C> static auto serde(C& c, ArenaAttack& v) {
		serde::serde_struct(c, v)
			.field(&ArenaAttack::Seconds, "Seconds")
			.field(&ArenaAttack::Contact, "Contact")
			.field(&ArenaAttack::Reach, "Reach")
			.field(&ArenaAttack::Cost, "Cost")
			.field(&ArenaAttack::Push, "Push")
			.field(&ArenaAttack::Damage, "Damage")
			.field(&ArenaAttack::Impact, "Impact", serde::attribute::default_ { MATH::Vector3f {} });
	}
};
enum class ArenaLayer {
	None,
	Breathe,
	Head,
	Aim,
	Agree,
	Disagree,
	Beckon,
	Break,
	Turn,
	PatrolIdle,
	PatrolWalk,
	Walk,
	Sprint,
	Low,
	RelaxedIdle,
	RelaxedAdd,
	Count
};

struct ArenaAttention {
	bool captured = false;
	bool aiming = false;
	bool tracking = false;
	float viewYaw = 0;
	float viewPitch = 0;
	float targetYaw = 0;
	float targetPitch = 0;
	float yaw = 0;
	float pitch = 0;
	float breathTime = 0;
	float breathWeight = 0;
	float aimWeight = 0;
	float lookWeight = 0;
	float ambientTime = 0;
	float ambientWeight = 0;
	float expressionTime = 0;
	float expressionWeight = 0;
	int expression = -1;
	bool releasing = false;
	int ambient = -1;
	float turnTime = 0;
	float turnAngle = 0;
	float turnLength = 0;
	int turn = -1;
};

struct ArenaClip {
	std::string Name {};
	std::string File {};
	ArenaAction Action = ArenaAction::None;
	ArenaLayer Layer = ArenaLayer::None;
	bool Low = false;
	int Yaw = 0;
	int Pitch = 0;
	ArenaVariant Variant = ArenaVariant::Default;
	bool Relaxed = false;
	std::optional<ArenaAttack> Attack {};
	float Seconds = 0;
	float TraversalStart = 0;
	float TraversalEnd = 0;
	template <class C> static auto serde(C& c, ArenaClip& v) {
		using serde::attribute::default_;
		serde::serde_struct(c, v)
			.field(&ArenaClip::Name, "Name")
			.field(&ArenaClip::Seconds, "Seconds", default_ { 0.f })
			.field(&ArenaClip::TraversalStart, "TraversalStart", default_ { 0.f })
			.field(&ArenaClip::TraversalEnd, "TraversalEnd", default_ { 0.f })
			.field(&ArenaClip::File, "File")
			.field(&ArenaClip::Action, "Action", default_ { ArenaAction::None })
			.field(&ArenaClip::Layer, "Layer", default_ { ArenaLayer::None })
			.field(&ArenaClip::Low, "Low", default_ { false })
			.field(&ArenaClip::Yaw, "Yaw", default_ { 0 })
			.field(&ArenaClip::Pitch, "Pitch", default_ { 0 })
			.field(&ArenaClip::Variant, "Variant", default_ { ArenaVariant::Default })
			.field(&ArenaClip::Relaxed, "Relaxed", default_ { false })
			.field(&ArenaClip::Attack, "Attack", default_ { std::optional<ArenaAttack> {} });
	}
};
class ArenaCombatComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		ComponentReference Player {};
		MATH::Vector3f Center {};
		MATH::Vector3f Extent {};
		MATH::Vector3f Offset {};
		float Reach = 1.65f;
		float Windup = .32f;
		float Cooldown = 1.65f;
		int Health = 6;
		bool Relaxed = false;
		std::vector<ArenaClip> Clips {};
		std::vector<ArenaStation> Stations {};
		ArenaParkour Parkour {};
		template <class C> static auto serde(C& c, Descriptor& v) {
			using serde::attribute::default_;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "ArenaCombatComponentType")
				.field(&Descriptor::Player, "Player", default_ { ComponentReference {} })
				.field(&Descriptor::Center, "Center", default_ { MATH::Vector3f {} })
				.field(&Descriptor::Extent, "Extent", default_ { MATH::Vector3f {} })
				.field(&Descriptor::Offset, "Offset", default_ { MATH::Vector3f {} })
				.field(&Descriptor::Reach, "Reach", default_ { 1.65f })
				.field(&Descriptor::Windup, "Windup", default_ { .32f })
				.field(&Descriptor::Cooldown, "Cooldown", default_ { 1.65f })
				.field(&Descriptor::Health, "Health", default_ { 6 })
				.field(&Descriptor::Relaxed, "Relaxed", default_ { false })
				.field(&Descriptor::Clips, "Clips")
				.field(&Descriptor::Stations, "Stations", default_ { std::vector<ArenaStation> {} })
				.field(&Descriptor::Parkour, "Parkour", default_ { ArenaParkour {} });
		}
	};
	explicit ArenaCombatComponent(UTILS::Ref<Object>);
	ArenaCombatComponent(UTILS::Ref<Object>, const ComponentBase::Descriptor&);
	Descriptor getDescriptor() const {
		return settings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}
	void onDisable() override;
	void play(ArenaAction, float duration);
	void preview(size_t);
	void applyPose(std::shared_ptr<SKELETON::Skeleton>, SKELETON::Pose&, float);
	bool guard() const {
		return !settings.Player.empty();
	}
	Descriptor settings {};
	ArenaActivity activity {};
	ArenaAttention attention {};
	bool express(ArenaLayer kind, unsigned variation = 0);
	float orient(float heading, float change, float dt);
	bool worldEnabled = false;
	bool hasPose = false;
	std::array<int, 8> contactBones {};
	std::array<MATH::Vector3f, 8> contactPoints {};
	float clipDuration(ArenaAction kind, float fallback = 1.f) const;
	void updateContacts(const SKELETON::Pose& pose);
	bool pacifist = false;
	bool relaxed = false;
	bool crouched = false;
	bool inside = false;
	bool attackRequested = false;
	bool blocking = false;
	bool fighting = false;
	float stamina = 100.f;
	float chainTime = 0;
	float inputTime = 0;
	float attackTime = 0;
	float stanceTime = 0;
	float stanceWeight = 0;
	int combo = 0;
	unsigned blocks = 0;
	ArenaAction pending = ArenaAction::None;
	ArenaAction attacking = ArenaAction::None;
	const ArenaAttack* moveData(ArenaAction) const;
	void cancelAttack();
	void requestAttack(ArenaAction);

	int health = 0;
	unsigned strikes = 0;
	unsigned hits = 0;
	float cooldown = 0;
	float windup = 0;
	float stun = 0;
	float immunity = 0;
	float lastSpeed = 0;

	float lean = 0;
	float airTime = 0;
	int grade = 0;
	ArenaAction action = ArenaAction::None;
	float elapsed = 0;
	float duration = 0;
	int playing = -1;
	MATH::Vector3f home {};
	std::weak_ptr<DATA::VariableContext> context {};
	std::array<size_t, 10> slots {};

private:
	std::array<std::array<int, static_cast<size_t>(ArenaAction::Count)>, 2> lookup {};
	int resolveClip(ArenaAction kind) const;
	std::array<std::vector<int>, static_cast<size_t>(ArenaLayer::Count)> layers {};
	std::array<std::vector<int>, 2> gripArms {};
	std::array<std::array<int, 21>, 2> aimGrid {};
	std::vector<int> upperBody {};
	std::vector<int> spine {};
	std::vector<int> neck {};
	void applyAttention(SKELETON::Pose&, float dt);
	struct Alternative {
		ArenaAction action = ArenaAction::None;
		ArenaVariant variant = ArenaVariant::Default;
		bool relaxed = false;
		int index = -1;
	};
	std::vector<Alternative> alternatives {};
	std::vector<std::shared_ptr<SKELETON::AnimSample>> samples {};
	std::shared_ptr<SKELETON::Skeleton> rig {};
	SKELETON::AnimSample* sample(int);
};
template <> inline std::string GetType<ArenaCombatComponent>() {
	return "class IKIGAI::ECS::ArenaCombatComponent";
}
template <> inline std::string GetComponentName<ArenaCombatComponent>() {
	return "ArenaCombatComponent";
}
}
#endif
