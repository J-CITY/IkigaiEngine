#pragma once

#include "coreModule/gui/components/spriteComponent.h"
#include "ecsModule/systemManager.h"
#include "guiGeometry.h"
#include "windowModule/inputManager/inputManager.h"

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}

namespace IKIGAI::ECS {

struct ControllerPointer {
	bool tracked = false;
	bool armed = false;
	bool pressed = false;
	std::optional<INPUT_SYSTEM::PointerPhase> update(bool valid, float trigger);
};
class GuiInputSystem : public System {
public:
	GuiInputSystem();
#ifdef OCULUS
	static void prepareControllers(SCENE_SYSTEM::Scene& scene, INPUT_SYSTEM::InputManager& input);
#endif
	~GuiInputSystem() override;
	void onPhase(SystemPhase phase, World& world, CommandBuffer& cb, std::chrono::duration<double> dt, const SystemPhaseContext* context) override;
	void onUpdate(World& world, CommandBuffer& cb, std::chrono::duration<double> dt) override;
	// Game thread. Submit a finite controller ray before Update, with a stable, non-mouse pointer id.
	void queueRay(std::int64_t pointerId, INPUT_SYSTEM::PointerPhase phase, GUI::Ray ray);

private:
	using Target = UTILS::WeakPtr<InteractionComponent>;
	struct RayEvent {
		std::int64_t pointerId = 0;
		INPUT_SYSTEM::PointerPhase phase = INPUT_SYSTEM::PointerPhase::Moved;
		GUI::Ray ray {};
	};
	void emit(Target target, GUI::EventType type, MATH::Vector2f position, std::int64_t id);
	MATH::Vector2f center(const Target& target) const;
	GUI::PointerView mView {};
#ifdef OCULUS
	// A hand and its Touch controller cannot inherit each other's press.
	ControllerPointer mTouchPointers[2] {};
	ControllerPointer mHandPointers[2] {};
#endif
	std::vector<RayEvent> mRays {};
	std::optional<GUI::Ray> mActiveRay {};
	std::optional<GUI::Ray> mOriginRay {};
	void updateScene(SCENE_SYSTEM::Scene& scene, std::chrono::duration<double> dt);
	void setHover(Target target, MATH::Vector2f position, std::int64_t pointerId);
	void setFocus(Target target, MATH::Vector2f position, std::int64_t pointerId);
	void finishPress(bool cancelled, bool inside);
	void releaseCapture();

	Target mHovered;
	Target mFocused;
	Target mPressed;
	std::optional<std::int64_t> mPointer;
	std::optional<INPUT_SYSTEM::EKey> mKey;
	std::optional<int> mGamepad;
	MATH::Vector2f mPressPosition {};
	MATH::Vector2f mPressOrigin {};
	bool mHoldActivated = false;
	bool mTouchHover = false;
};

}
