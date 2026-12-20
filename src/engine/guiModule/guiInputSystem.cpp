#include "guiInputSystem.h"
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/gui/components/vectorComponents.h"
#if USE_PHYSICS_3D
#include "physicsModule/worldQueries.h"
#endif
#include "coreModule/gui/components/flexLayoutComponent.h"
#include "coreModule/gui/components/guiBindingComponent.h"
#include "gridLayout.h"

#include "coreModule/gui/components/guiTextInputComponent.h"
#include "coreModule/gui/components/guiWidgetComponents.h"
#include "guiGeometry.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "sceneModule/sceneSystem.h"
#include "windowModule/haptics/hapticSystem.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::ECS {
namespace {
	using namespace INPUT_SYSTEM;
	using Target = UTILS::WeakPtr<InteractionComponent>;
	using GUI::EventType;
	constexpr std::int64_t keyboardPointer = -1;
#ifdef OCULUS
	constexpr std::int64_t leftTouchPointer = -2;
	constexpr std::int64_t rightTouchPointer = -3;
	constexpr std::int64_t leftHandPointer = -4;
	constexpr std::int64_t rightHandPointer = -5;
	bool isController(std::int64_t id) {
		return id == leftTouchPointer || id == rightTouchPointer;
	}
#endif

	struct Candidate {
		Target target;
		std::pair<int, std::int64_t> order;
		GUI::ClipBounds clip;
		MATH::Matrix4f matrix;
		MATH::Vector2f size;
		bool world = false;
		bool depthTest = true;
	};

	bool available(const Target& target) {
		return target && target->mEnabled && target->obj->isAlive() && target->obj->getIsActive() && target->obj->getIsVisible();
	}

	UTILS::WeakPtr<ScrollViewComponent> scrollParent(const Object& object) {
		for (auto child = &object; child;) {
			auto parent = child->getParent();
			if (!parent) {
				break;
			}
			auto scroll = parent->getComponent<ScrollViewComponent>();
			if (scroll && scroll->scrolls(*child) && GUI::layoutSize(*child)) {
				return scroll;
			}
			if (parent->getComponent<ClipComponent>()) {
				break;
			}
			child = parent.get();
		}
		return {};
	}

	// Keyboard focus can reveal a child clipped by its own scroll viewport.
	bool reveal(const Target& target, bool apply) {
		auto scroll = scrollParent(target->obj.get());
		if (!scroll) {
			return false;
		}
		const auto& owner = scroll->obj.get();
		const auto clip = owner.getComponent<ClipComponent>();
		if (!clip) {
			return false;
		}
		const auto extent = GUI::layoutSize(owner).value_or(MATH::Vector2f(clip->mWidth, clip->mHeight));
		const auto canvas = GUI::canvasGeometry(owner);
		const auto viewport = canvas.correction * owner.getTransform()->getWorldMatrix();
		const auto matrix = GUI::canvasGeometry(target->obj.get()).correction * target->obj->getTransform()->getWorldMatrix();
		const auto size = target->hitSize();
		const auto config = scroll->getDescriptor();
		auto low = MATH::Vector2f { INFINITY, INFINITY };
		auto high = MATH::Vector2f { -INFINITY, -INFINITY };
		for (float x : { 0.f, size.x }) {
			for (float y : { 0.f, size.y }) {
				auto point = matrix * MATH::Vector4f(x, canvas.worldSpace ? -y : y, 0, 1);
				std::optional<MATH::Vector2f> local;
				if (canvas.worldSpace) {
					if (MATH::Matrix4f::Determinant(viewport) == 0) {
						return false;
					}
					auto p = MATH::Matrix4f::Inverse(viewport) * point;
					local = MATH::Vector2f { p.x, -p.y };
				}
				else {
					local = GUI::localPoint(viewport, { point.x, point.y });
				}
				if (!local) {
					return false;
				}
				low.x = std::min(low.x, local->x);
				low.y = std::min(low.y, local->y);
				high.x = std::max(high.x, local->x);
				high.y = std::max(high.y, local->y);
			}
		}
		auto offset = scroll->offset();
		for (int axis = 0; axis < 2; ++axis) {
			if (!(axis == 0 ? config.ScrollHorizontal : config.ScrollVertical)) {
				if (high[axis] <= 0 || low[axis] >= extent[axis]) {
					return false;
				}
				continue;
			}
			offset[axis] += low[axis] < 0 ? low[axis] : std::max(0.f, high[axis] - extent[axis]);
		}
		if (apply) {
			scroll->setOffset(offset);
		}
		return true;
	}

	std::optional<MATH::Vector2f> panelPoint(const MATH::Matrix4f& matrix, const std::optional<GUI::Ray>& ray) {
		if (ray) {
			if (auto hit = GUI::intersectPanel(matrix, *ray)) {
				return hit->local;
			}
		}
		return {};
	}
	Target dragOwner(const Target& target, MATH::Vector2f start, MATH::Vector2f position, const GUI::PointerView& view,
		const std::optional<GUI::Ray>& origin, const std::optional<GUI::Ray>& current) {
		if (!target || target->obj->getComponent<ScrollViewComponent>()) {
			return {};
		}
		auto scroll = scrollParent(target->obj.get());
		if (!scroll) {
			return {};
		}
		auto owner = scroll->obj->getComponent<InteractionComponent>();
		if (!available(owner)) {
			return {};
		}
		const auto canvas = GUI::canvasGeometry(scroll->obj.get());
		const auto matrix = canvas.correction * scroll->obj->getTransform()->getWorldMatrix();
		const auto a = canvas.worldSpace ? panelPoint(matrix, origin ? origin : view.ray(start)) : GUI::localPoint(matrix, start);
		const auto b = canvas.worldSpace ? panelPoint(matrix, current ? current : view.ray(position)) : GUI::localPoint(matrix, position);
		if (!a || !b) {
			return {};
		}
		const auto delta = *b - *a;
		const bool horizontal = std::abs(delta.x) > std::abs(delta.y);
		constexpr float dragThreshold = 6.f;
		if (std::abs(horizontal ? delta.x : delta.y) < dragThreshold) {
			return {};
		}
		const auto config = scroll->getDescriptor();
		if (!(horizontal ? config.ScrollHorizontal : config.ScrollVertical)) {
			return {};
		}
		if (auto slider = target->obj->getComponent<SliderComponent>();
			slider && (slider->getDescriptor().Orientation == GuiOrientation::Horizontal) == horizontal) {
			return {};
		}
		return owner;
	}

	bool isLegacy3D(const Object& object) {
		if (auto sprite = object.getComponent<SpriteComponent>(); sprite && sprite->mIs3D) {
			return true;
		}
		if (auto sprite = object.getComponent<SpriteAnimateComponent>(); sprite && sprite->mIs3D) {
			return true;
		}
		if (auto label = object.getComponent<LabelComponent>(); label && label->mIs3D) {
			return true;
		}
		auto spine = object.getComponent<SpineComponent>();
		return spine && spine->mIs3D;
	}

	std::vector<Candidate> collectCandidates(SCENE_SYSTEM::Scene& scene, const GUI::PointerView& view, bool clearEvents = true) {
		std::vector<Candidate> result;
#ifdef OCULUS
		const bool modal = RESOURCES::ServiceManager::Get<WINDOW::Window>().guiModal();
#endif
		for (const auto& object : scene.getObjects()) {
			auto target = object->getComponent<InteractionComponent>();
			if (!target) {
				continue;
			}
			if (clearEvents) {
				target->clearGuiEvents();
			}
			if (!available(target) || isLegacy3D(*object)) {
				continue;
			}
			auto canvas = GUI::canvasGeometry(*object);
#ifdef OCULUS
			if (canvas.hidden || (!canvas.menu && modal)) {
				continue;
			}
#endif
			const auto size = target->hitSize();
			if (size.x <= 0.f || size.y <= 0.f) {
				continue;
			}
			auto clip = GUI::clipBounds(*object, view.viewport, canvas.worldSpace && view.valid ? &view.projection : nullptr);
			const auto matrix = canvas.correction * object->getTransform()->getWorldMatrix();
			if (clip.empty() || (!canvas.worldSpace && !GUI::localPoint(matrix, {}).has_value())) {
				continue;
			}
			// Reject a hit box wholly outside any boundary, including for keyboard navigation.
			if (!clip.planes.empty()) {
				auto p = matrix * MATH::Vector4f(0, 0, 0, 1);
				auto x = matrix * MATH::Vector4f(size.x, 0, 0, 0);
				auto y = matrix * MATH::Vector4f(0, canvas.worldSpace ? -size.y : size.y, 0, 0);
				if (std::any_of(clip.planes.begin(), clip.planes.end(),
						[&](const auto& plane) {
							return plane.distance({ p.x, p.y, p.z }) + std::max(0.f, plane.normal.dot({ x.x, x.y, x.z }))
								+ std::max(0.f, plane.normal.dot({ y.x, y.y, y.z }))
								<= 0;
						})
					&& (!target->mFocusable || !reveal(target, false))) {
					continue;
				}
			}
			if (canvas.worldSpace) {
				auto p = matrix * MATH::Vector4f(size.x * .5f, -size.y * .5f, 0, 1);
				if (view.valid && !view.project({ p.x, p.y, p.z })) {
					continue;
				}
			}
			// A clipped item remains a keyboard stop only if its scroll view can reveal it.
			else {
				const auto origin = matrix * MATH::Vector4f(0, 0, 0, 1);
				const auto extentX = matrix * MATH::Vector4f(size.x, 0, 0, 0);
				const auto extentY = matrix * MATH::Vector4f(0, size.y, 0, 0);
				if (origin.x + std::max(0.f, extentX.x) + std::max(0.f, extentY.x) <= clip.minimum.x
					|| origin.y + std::max(0.f, extentX.y) + std::max(0.f, extentY.y) <= clip.minimum.y
					|| origin.x + std::min(0.f, extentX.x) + std::min(0.f, extentY.x) >= clip.maximum.x
					|| origin.y + std::min(0.f, extentX.y) + std::min(0.f, extentY.y) >= clip.maximum.y) {
					if (!target->mFocusable || !reveal(target, false)) {
						continue;
					}
				}
			}
			result.push_back({ target, GUI::drawOrder(*object, canvas), std::move(clip), matrix, size, canvas.worldSpace, canvas.depthTest });
		}
		std::stable_sort(result.begin(), result.end(), [](const Candidate& a, const Candidate& b) { return a.order < b.order; });
		return result;
	}

	Target hitTest(SCENE_SYSTEM::Scene& scene, const std::vector<Candidate>& candidates, MATH::Vector2f& position, const GUI::PointerView& view,
		const std::optional<GUI::Ray>& controller, MATH::Vector3f* worldPoint = nullptr) {
		auto inside = [](MATH::Vector2f p, MATH::Vector2f size) { return p.x >= 0 && p.y >= 0 && p.x < size.x && p.y < size.y; };
		if (!controller) {
			for (auto it = candidates.rbegin(); it != candidates.rend(); ++it) {
				if (it->world || !it->clip.contains(position) || !available(it->target)) {
					continue;
				}
				auto point = GUI::localPoint(it->matrix, position);
				if (point && inside(*point, it->size)) {
					return it->target;
				}
			}
		}
		const auto ray = controller ? controller : view.ray(position);
		if (!ray) {
			return {};
		}
		Target target {};
		std::optional<GUI::RayHit> nearest;
		for (auto it = candidates.rbegin(); it != candidates.rend(); ++it) {
			if (!it->world || !available(it->target)) {
				continue;
			}
			const auto hit = GUI::intersectPanel(it->matrix, *ray);
			if (!hit || !inside(hit->local, it->size) || !it->clip.containsWorld(hit->point)) {
				continue;
			}
			if (nearest && hit->fraction >= nearest->fraction - 1.e-6f) {
				continue;
			}
#if USE_PHYSICS_3D
			if (it->depthTest && scene.simulation()) {
				auto blocker
					= PHYSICS::QUERY::raycast(scene.physics3d(), ray->origin, ray->delta * hit->fraction, { .layer = ~0u, .staticsOnly = false });
				if (blocker && blocker.fraction < .9999f) {
					continue;
				}
			}
#endif
			nearest = hit;
			target = it->target;
		}
		if (controller && nearest) {
			if (worldPoint) {
				*worldPoint = nearest->point;
			}
			position = view.project(nearest->point).value_or(MATH::Vector2f {});
		}
		return target;
	}

	Target gridTarget(const Target& focused, const std::vector<Candidate>& candidates, int dx, int dy) {
		if (!dx && !dy) {
			return {};
		}
		if (!focused) {
			Target first {};
			for (const auto& candidate : candidates) {
				auto target = candidate.target;
				if (!available(target) || !target->mFocusable) {
					continue;
				}
				auto parent = target->obj->getParent();
				if (!parent) {
					continue;
				}
				auto layout = parent->getComponent<FlexLayoutComponent>();
				if (!layout || !layout->arranged || !layout->grid) {
					continue;
				}
				if (!first) {
					first = target;
				}
				if (auto box = target->obj->getComponent<CheckboxComponent>(); box && box->isChecked()) {
					return target;
				}
			}
			return first;
		}
		auto parent = focused->obj->getParent();
		if (!parent) {
			return {};
		}
		auto grid = parent->getComponent<FlexLayoutComponent>();
		if (!grid || !grid->arranged || !grid->grid) {
			return {};
		}
		auto origin = grid->boxes.find(focused->obj->getID());
		if (origin == grid->boxes.end()) {
			return {};
		}
		std::vector<GUI::FlexBox> boxes;
		std::vector<Target> stops;
		for (const auto& candidate : candidates) {
			auto target = candidate.target;
			if (!available(target) || target == focused || !target->mFocusable || target->obj->getParent() != parent) {
				continue;
			}
			if (auto it = grid->boxes.find(target->obj->getID()); it != grid->boxes.end()) {
				boxes.push_back(it->second);
				stops.push_back(target);
			}
		}
		auto index = GUI::gridNeighbour(origin->second, boxes, dx, dy);
		return index ? stops[*index] : Target {};
	}
}

std::optional<PointerPhase> ControllerPointer::update(bool valid, float trigger) {
	if (!valid || !std::isfinite(trigger)) {
		const bool cancel = tracked;
		*this = {};
		if (cancel) {
			return PointerPhase::Cancelled;
		}
		return {};
	}
	tracked = true;
	// Require a release after tracking loss, including a hand returning mid-pinch.
	if (trigger <= .35f) {
		armed = true;
		if (std::exchange(pressed, false)) {
			return PointerPhase::Ended;
		}
	}
	if (armed && !pressed && trigger >= .65f) {
		pressed = true;
		return PointerPhase::Began;
	}
	return PointerPhase::Moved;
}

#ifdef OCULUS
// InputActions run before the ECS update. Reserve controls here without emitting
// widget events or changing pointer capture twice in a frame.
void GuiInputSystem::prepareControllers(SCENE_SYSTEM::Scene& scene, InputManager& input) {
	auto& window = input.window();
	using Button = INPUT::Gamepad::GAMEPAD_BUTTON;
	const bool toggle = window.hasFocus() && window.handMenuPressed();
	const bool show = toggle || (window.hasFocus() && input.wasButtonPressedThisFrame(0, Button::btn_start));
	const bool close = window.hasFocus() && input.wasButtonPressedThisFrame(0, Button::btn_b);
	bool modal = false;
	for (const auto& object : scene.getObjects()) {
		auto canvas = object->getComponent<VectorCanvasComponent>();
		if (!canvas || canvas->XrMenuSize.x <= 0) {
			continue;
		}
		if (close || (toggle && canvas->xrMenuOpen) || !object->getIsActive() || !object->getIsVisible()) {
			canvas->xrMenuOpen = false;
		}
		else if (show && window.menuPlacement(canvas->XrMenuSize, canvas->xrPlacement)) {
			canvas->xrMenuOpen = true;
		}
		modal = modal || canvas->xrMenuOpen;
	}
	window.setGuiModal(modal);
	const auto size = input.getGamePixelSize();
	GUI::PointerView view {};
	view.viewport = { float(size.x), float(size.y) };
	const auto candidates = collectCandidates(scene, view, false);
	const bool panels = std::any_of(candidates.begin(), candidates.end(), [](const Candidate& c) { return c.world; });
	for (int hand = 0; hand < 2; ++hand) {
		auto& pointer = window.guiPointer(hand == 1);
		const auto aim = window.guiAim(hand == 1);
		const bool valid = window.hasFocus() && aim.valid && !input.getUiCapture().mouse;
		pointer.visible = valid && panels;
		pointer.hit = false;
		pointer.consumesStick = false;
		if (pointer.visible) {
			pointer.origin = aim.origin;
			pointer.end = aim.origin + aim.direction * 2.f;
			MATH::Vector2f unused {};
			const GUI::Ray ray { aim.origin, aim.direction * 100.f };
			if (auto hit = hitTest(scene, candidates, unused, view, ray, &pointer.end)) {
				pointer.hit = true;
				pointer.consumesStick = !aim.optical && (bool(hit->obj->getComponent<ScrollViewComponent>()) || bool(scrollParent(hit->obj.get())));
			}
		}
		// Keep ownership when dragging outside and until the trigger returns to rest.
		pointer.held = valid && !aim.optical && (pointer.hit || pointer.held) && aim.trigger > .2f;
		pointer.consumesTrigger = !valid || aim.optical || pointer.hit || pointer.held;
	}
}
#endif

void GuiInputSystem::queueRay(std::int64_t pointerId, PointerPhase phase, GUI::Ray ray) {
	if (pointerId != keyboardPointer && pointerId != kMousePointerId) {
		mRays.push_back({ pointerId, phase, ray });
	}
}

void GuiInputSystem::emit(Target target, EventType type, MATH::Vector2f position, std::int64_t id) {
	if (!target) {
		return;
	}
	const auto canvas = GUI::canvasGeometry(target->obj.get());
	const auto matrix = canvas.correction * target->obj->getTransform()->getWorldMatrix();
	auto local = GUI::localPoint(matrix, position);
	if (canvas.worldSpace) {
		if (id == keyboardPointer) {
			local = target->hitSize() * .5f;
		}
		else {
			const auto ray = mActiveRay ? mActiveRay : mView.ray(position);
			auto hit = ray ? GUI::intersectPanel(matrix, *ray) : std::nullopt;
			if (hit) {
				local = hit->local;
				if (mActiveRay) {
					position = mView.project(hit->point).value_or(position);
				}
			}
			else {
				local.reset();
			}
		}
	}
#ifdef IKIGAI_PHONE_HAPTICS
	// Queued controller rays also use PointerSource::Touch. Only screen taps get phone feedback.
	if (type == EventType::Activate && mTouchHover && !mActiveRay && id != keyboardPointer) {
		RESOURCES::ServiceManager::Get<HAPTICS::HapticSystem>().playPhone(HAPTICS::HapticEffect::LightImpact);
	}
#endif
	target->emitGuiEvent({ type, position, local.value_or(MATH::Vector2f {}), id });
#ifdef OCULUS
	if (type == EventType::Activate && isController(id)) {
		auto& haptics = RESOURCES::ServiceManager::Get<HAPTICS::HapticSystem>();
		haptics.play({ id == rightTouchPointer ? HAPTICS::HapticDevice::RightHand : HAPTICS::HapticDevice::LeftHand }, { .22f, .22f, 24 });
	}
#endif
}

MATH::Vector2f GuiInputSystem::center(const Target& target) const {
	const auto size = target->hitSize();
	const auto canvas = GUI::canvasGeometry(target->obj.get());
	const auto matrix = canvas.correction * target->obj->getTransform()->getWorldMatrix();
	auto p = matrix * MATH::Vector4f(size.x * .5f, canvas.worldSpace ? -size.y * .5f : size.y * .5f, 0, 1);
	if (canvas.worldSpace) {
		return mView.project({ p.x, p.y, p.z }).value_or(MATH::Vector2f {});
	}
	return { p.x, p.y };
}

GuiInputSystem::GuiInputSystem() {
	mName = "GuiInputSystem";
	mPriority = 11;
	mExclusiveBatch = true;
	setPhases({ SystemPhase::Update });
	runAfter("GuiLayoutSystem");
}

GuiInputSystem::~GuiInputSystem() {
	releaseCapture();
}

void GuiInputSystem::releaseCapture() {
	if (mPointer && RESOURCES::ServiceManager::Check<InputManager>()) {
		RESOURCES::ServiceManager::Get<InputManager>().releasePointerCapture(*mPointer);
	}
	mPointer.reset();
	mKey.reset();
	mGamepad.reset();
}

void GuiInputSystem::setHover(Target target, MATH::Vector2f position, std::int64_t id) {
	if (target == mHovered) {
		return;
	}
	emit(mHovered, EventType::HoverOut, position, id);
	mHovered = target;
	emit(mHovered, EventType::HoverIn, position, id);
}

void GuiInputSystem::setFocus(Target target, MATH::Vector2f position, std::int64_t id) {
	if (target == mFocused) {
		return;
	}
	if (mKey || mGamepad) {
		finishPress(true, false);
	}
	emit(mFocused, EventType::FocusOut, position, id);
	mFocused = target;
	emit(mFocused, EventType::FocusIn, position, id);
}

void GuiInputSystem::finishPress(bool cancelled, bool inside) {
	auto target = mPressed;
	const auto id = mPointer.value_or(keyboardPointer);
	const bool activate = !cancelled && inside && available(target) && !mHoldActivated && target->mHoldDuration <= 0.f;
	mPressed = nullptr;
	releaseCapture();
	emit(target, cancelled ? EventType::PressCancel : EventType::PressFinish, mPressPosition, id);
	if (activate && available(target)) {
		emit(target, EventType::Activate, mPressPosition, id);
	}
}

void GuiInputSystem::onPhase(
	SystemPhase phase, World& world, CommandBuffer& cb, std::chrono::duration<double> dt, const SystemPhaseContext* context) {
	if (const auto* active = dynamic_cast<const SCENE_SYSTEM::ScenePhaseContext*>(context); active && phase == SystemPhase::Update) {
		updateScene(active->scene, dt);
	}
	else {
		System::onPhase(phase, world, cb, dt, context);
	}
}

void GuiInputSystem::onUpdate(World& world, CommandBuffer&, std::chrono::duration<double> dt) {
	if (RESOURCES::ServiceManager::Check<SCENE_SYSTEM::SceneManager>()) {
		auto* scene = RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>().getPresentedScene();
		if (scene && &scene->getWorld() == &world) {
			updateScene(*scene, dt);
		}
	}
}

void GuiInputSystem::updateScene(SCENE_SYSTEM::Scene& scene, std::chrono::duration<double> dt) {
	if (!RESOURCES::ServiceManager::Check<InputManager>() || !RESOURCES::ServiceManager::Check<WINDOW::Window>()) {
		return;
	}
	auto& input = RESOURCES::ServiceManager::Get<InputManager>();
	auto& window = RESOURCES::ServiceManager::Get<WINDOW::Window>();
	const auto display = input.getGamePixelSize();
	const auto logical = input.getGameLogicalSize();
	mView.viewport = { float(display.x), float(display.y) };
	mView.valid = false;
#ifndef OCULUS
	if (auto camera = scene.findMainCamera(); camera && display.x && display.y) {
		auto transform = camera->obj->getTransform();
		auto& lens = camera->getCamera();
		mView.setCamera(lens.calculateProjectionMatrix(display.x, display.y)
			* lens.calculateViewMatrix(transform->getWorldPosition(), transform->getWorldRotation()));
	}
#endif
	const auto candidates = collectCandidates(scene, mView);
	auto pick = [&](MATH::Vector2f& pixel) { return hitTest(scene, candidates, pixel, mView, mActiveRay); };
	auto listed = [&](const Target& target) {
		return available(target) && std::any_of(candidates.begin(), candidates.end(), [&](const Candidate& c) { return c.target == target; });
	};
	const auto capture = input.getUiCapture();
	const bool focused = window.hasFocus() && logical.x && logical.y && display.x && display.y;
	const bool allowKeyboard = focused && !capture.keyboard;
	const bool allowPointer = focused && !capture.mouse;
#ifdef OCULUS
	// The two eyes use different frusta. Test XR rays directly in LOCAL space.
	// Only one pointer owns hover/capture. A second idle hand must not erase the first hit.
	std::optional<RayEvent> hover;
	bool handAction = false;
	auto submit = [&](std::int64_t id, ControllerPointer& pointer, const WINDOW::ControllerAim& aim, bool active) {
		const auto phase = pointer.update(allowPointer && active && aim.valid, aim.trigger);
		if (!phase || (mPointer && *mPointer != id)) {
			return;
		}
		const GUI::Ray ray = *phase == PointerPhase::Cancelled ? GUI::Ray {} : GUI::Ray { aim.origin, aim.direction * 100.f };
		if (mPointer || *phase == PointerPhase::Began) {
			queueRay(id, *phase, ray);
			handAction = true;
		}
		else if (*phase == PointerPhase::Moved) {
			MATH::Vector2f unused {};
			if (!hover || hitTest(scene, candidates, unused, mView, ray)) {
				hover = RayEvent { id, *phase, ray };
			}
		}
		else if (*phase == PointerPhase::Cancelled && !hover) {
			hover = RayEvent { id, *phase, ray };
		}
	};
	for (int hand = 0; hand < 2; ++hand) {
		const bool right = hand == 1;
		const auto aim = window.guiAim(right);
		submit(right ? rightTouchPointer : leftTouchPointer, mTouchPointers[hand], aim, !aim.optical);
		submit(right ? rightHandPointer : leftHandPointer, mHandPointers[hand], aim, aim.optical);
	}
	if (hover && !handAction) {
		queueRay(hover->pointerId, hover->phase, hover->ray);
		if (hover->phase == PointerPhase::Moved && isController(hover->pointerId)) {
			MATH::Vector2f unused {};
			if (auto hit = hitTest(scene, candidates, unused, mView, hover->ray)) {
				auto scroll = hit->obj->getComponent<ScrollViewComponent>();
				if (!scroll) {
					scroll = scrollParent(hit->obj.get());
				}
				if (scroll) {
					const auto axis = input.getAxisPosition(hover->pointerId == rightTouchPointer ? 2 : 1, INPUT::Gamepad::GAMEPAD_AXIS::leftStick_Y);
					if (std::abs(axis) > .18f) {
						scroll->setOffset(scroll->offset() - MATH::Vector2f { 0, axis * 480.f * float(dt.count()) });
					}
				}
			}
		}
	}
#endif
	auto queued = std::exchange(mRays, {});
	const bool lostGamepad = mGamepad && !input.isGamepadExist(*mGamepad);
	if ((mPointer || mKey || mGamepad)
		&& (!listed(mPressed) || (mPointer && !allowPointer) || ((mKey || mGamepad) && !allowKeyboard) || lostGamepad)) {
		finishPress(true, false);
	}
	if (mFocused && (!listed(mFocused) || !mFocused->mFocusable || !focused)) {
		setFocus({}, mPressPosition, keyboardPointer);
	}
	if (!allowPointer) {
		setHover({}, mPressPosition, mPointer.value_or(kMousePointerId));
	}

	bool began = false;
	auto begin = [&](Target target, MATH::Vector2f position, std::int64_t id) {
		mPressed = target;
		mPressOrigin = position;
		mPressPosition = position;
		mHoldActivated = false;
		began = true;
		emit(target, EventType::Press, position, id);
	};
	if (allowPointer) {
		auto toPixels = [&](MATH::Vector2f point) { return MATH::Vector2f { point.x * display.x / logical.x, point.y * display.y / logical.y }; };
		auto process = [&](const PointerEvent& pointer, std::optional<GUI::Ray> ray) {
			if (mPointer && *mPointer != pointer.pointerId) {
				return;
			}
			mActiveRay = ray;
			auto position = toPixels(pointer.position);
			auto hit = pick(position);
			// Losing the plane during capture must not send a fake (0,0) drag to a slider.
			if (mPointer && available(mPressed) && (pointer.phase == PointerPhase::Moved || pointer.phase == PointerPhase::Ended)) {
				const auto canvas = GUI::canvasGeometry(mPressed->obj.get());
				if (canvas.worldSpace
					&& !panelPoint(canvas.correction * mPressed->obj->getTransform()->getWorldMatrix(), ray ? ray : mView.ray(position))) {
					finishPress(true, false);
					setHover({}, position, pointer.pointerId);
					return;
				}
			}
			const bool touch = pointer.source == PointerSource::Touch;
			mTouchHover = touch;
			if (pointer.phase != PointerPhase::Cancelled) {
				setHover(hit, position, pointer.pointerId);
			}
			switch (pointer.phase) {
			case PointerPhase::Began:
				if (mPointer || input.dragCapture().hasCapture()) {
					break;
				}
				setFocus(hit && hit->mFocusable ? hit : Target {}, position, pointer.pointerId);
				if (mKey || mGamepad) {
					finishPress(true, false);
				}
				if (available(hit) && input.tryCapturePointer(pointer.pointerId)) {
					mOriginRay = mActiveRay;
					mPointer = pointer.pointerId;
					begin(hit, position, pointer.pointerId);
				}
				break;
			case PointerPhase::Moved:
				if (mPointer) {
					if (!mHoldActivated && mPressed && !mPressed->mDraggable) {
						if (auto scroll = dragOwner(mPressed, mPressOrigin, position, mView, mOriginRay, mActiveRay)) {
							// Transfer the existing pointer capture without activating the child.
							emit(mPressed, EventType::PressCancel, position, pointer.pointerId);
							mActiveRay = mOriginRay;
							begin(scroll, mPressOrigin, pointer.pointerId);
							mActiveRay = ray;
							mHoldActivated = true;
						}
					}
					mPressPosition = position;
					emit(mPressed, EventType::PressMove, position, pointer.pointerId);
					if (mPressed && hit != mPressed && !mHoldActivated) {
						mPressed->mHoldElapsed = 0.f;
						mPressed->mHoldProgress = 0.f;
					}
				}
				break;
			case PointerPhase::Ended:
			case PointerPhase::Cancelled:
				if (mPointer) {
					mPressPosition = position;
					const auto source = mPressed;
					const bool drop = pointer.phase == PointerPhase::Ended && !mHoldActivated && available(source) && source->mDraggable
						&& hit != source && available(hit) && hit->mOnDrop;
					std::optional<MATH::Vector2f> dropPoint;
					if (drop) {
						const auto canvas = GUI::canvasGeometry(hit->obj.get());
						const auto matrix = canvas.correction * hit->obj->getTransform()->getWorldMatrix();
						dropPoint = canvas.worldSpace ? panelPoint(matrix, ray ? ray : mView.ray(position)) : GUI::localPoint(matrix, position);
					}
					finishPress(pointer.phase == PointerPhase::Cancelled, hit == mPressed);
					// PressFinish callbacks can destroy either participant or replace the receiver.
					if (dropPoint && available(source) && available(hit)) {
						if (auto callback = hit->mOnDrop) {
							callback(*source, *dropPoint);
						}
					}
				}
				if (touch || pointer.phase == PointerPhase::Cancelled) {
					setHover({}, position, pointer.pointerId);
				}
				break;
			}
		};
		for (const auto& pointer : input.pointerEventsThisFrame()) {
			process(pointer, {});
		}
		for (const auto& e : queued) {
			process({ e.pointerId, e.phase, PointerSource::Touch }, e.ray);
		}
		if (!mPointer) {
			mActiveRay.reset();
		}
		const auto mouseDelta = input.getMouseDelta();
		if (queued.empty() && !mPointer && (mouseDelta.x != 0.f || mouseDelta.y != 0.f)) {
			mTouchHover = false;
		}
		if (!mTouchHover) {
			const auto mouse = input.getMousePosition();
			auto position = toPixels({ float(mouse.x), float(mouse.y) });
			setHover(pick(position), position, kMousePointerId);
			const auto wheel = input.getMouseWheelDelta();
			if (!mPointer && mHovered && (wheel.x != 0 || wheel.y != 0)) {
				auto scroll = mHovered->obj->getComponent<ScrollViewComponent>();
				if (!scroll) {
					scroll = scrollParent(mHovered->obj.get());
				}
				if (scroll) {
					constexpr float wheelStep = 40.f;
					scroll->setOffset(scroll->offset() - wheel * wheelStep);
				}
			}
		}
		else if (mPointer) {
			auto hovered = pick(mPressPosition);
			setHover(hovered, mPressPosition, *mPointer);
		}
	}
	if (allowKeyboard) {
		using Button = INPUT::Gamepad::GAMEPAD_BUTTON;
		const auto* gamepad = input.getFirstGamepad();
		auto buttonPressed = [&](Button button) { return gamepad && input.wasButtonPressedThisFrame(gamepad->getId(), button); };
		bool previous = buttonPressed(Button::dpad_left) || buttonPressed(Button::dpad_up);
		bool next = buttonPressed(Button::dpad_right) || buttonPressed(Button::dpad_down);
		if (available(mFocused) && !mPointer && !mKey && !mGamepad) {
			if (auto slider = mFocused->obj->getComponent<SliderComponent>()) {
				const auto settings = slider->getDescriptor();
				const bool horizontal = settings.Orientation == GuiOrientation::Horizontal;
				const bool decrease = input.wasKeyPressedThisFrame(horizontal ? EKey::KEY_LEFT : EKey::KEY_DOWN)
					|| buttonPressed(horizontal ? Button::dpad_left : Button::dpad_down);
				const bool increase = input.wasKeyPressedThisFrame(horizontal ? EKey::KEY_RIGHT : EKey::KEY_UP)
					|| buttonPressed(horizontal ? Button::dpad_right : Button::dpad_up);
				if (decrease != increase) {
					const float step = settings.Step > 0 ? settings.Step : (settings.Max - settings.Min) / 100.f;
					const auto before = slider->value();
					slider->setValue(before + (increase ? step : -step));
					if (auto binding = mFocused->obj->getComponent<GuiBindingComponent>(); binding && slider->value() != before) {
						binding->commit(GuiTarget::Slider, slider->value());
					}
					previous = false;
					next = false;
				}
			}
		}
		const bool tab = input.wasKeyPressedThisFrame(EKey::KEY_TAB);
		Target neighbour {};
		if (!tab && !mPointer && !mKey && !mGamepad
			&& (!mFocused
				|| (available(mFocused) && !mFocused->obj->getComponent<SliderComponent>()
					&& !mFocused->obj->getComponent<GuiTextInputComponent>()))) {
			const int dx = int(input.wasKeyPressedThisFrame(EKey::KEY_RIGHT) || buttonPressed(Button::dpad_right))
				- int(input.wasKeyPressedThisFrame(EKey::KEY_LEFT) || buttonPressed(Button::dpad_left));
			const int dy = int(input.wasKeyPressedThisFrame(EKey::KEY_DOWN) || buttonPressed(Button::dpad_down))
				- int(input.wasKeyPressedThisFrame(EKey::KEY_UP) || buttonPressed(Button::dpad_up));
			neighbour = gridTarget(mFocused, candidates, dx, dy);
		}
		if (input.wasKeyPressedThisFrame(EKey::KEY_ESCAPE) || buttonPressed(Button::btn_b)) {
			if (mPointer || mKey || mGamepad) {
				finishPress(true, false);
			}
			setFocus({}, mPressPosition, keyboardPointer);
		}
		else if (neighbour) {
			reveal(neighbour, true);
			setFocus(neighbour, center(neighbour), keyboardPointer);
		}
		else if (tab || previous || next) {
			std::vector<Target> stops;
			for (const auto& candidate : candidates) {
				if (available(candidate.target) && candidate.target->mFocusable) {
					stops.push_back(candidate.target);
				}
			}
			if (!stops.empty()) {
				const bool reverse = previous || (tab && (input.isKeyPressed(EKey::KEY_LEFT_SHIFT) || input.isKeyPressed(EKey::KEY_RIGHT_SHIFT)));
				auto found = std::find(stops.begin(), stops.end(), mFocused);
				Target next;
				if (reverse) {
					next = found == stops.begin() || found == stops.end() ? stops.back() : *std::prev(found);
				}
				else {
					next = found == stops.end() || std::next(found) == stops.end() ? stops.front() : *std::next(found);
				}
				reveal(next, true);
				setFocus(next, center(next), keyboardPointer);
			}
		}
		if (!mPointer && !mKey && !mGamepad && available(mFocused) && mFocused->mKeyboardActivation
			&& !mFocused->obj->getComponent<GuiTextInputComponent>()) {
			for (auto key : { EKey::KEY_ENTER, EKey::KEY_SPACE, EKey::KEY_KP_ENTER }) {
				if (input.wasKeyPressedThisFrame(key)) {
					mKey = key;
					begin(mFocused, center(mFocused), keyboardPointer);
					break;
				}
			}
			if (!mKey && buttonPressed(Button::btn_a)) {
				mGamepad = gamepad->getId();
				begin(mFocused, center(mFocused), keyboardPointer);
			}
		}
		if ((mKey && input.wasKeyReleasedThisFrame(*mKey)) || (mGamepad && input.wasButtonReleasedThisFrame(*mGamepad, Button::btn_a))) {
			finishPress(false, mFocused == mPressed);
		}
	}
	if (!began && available(mPressed)) {
		const bool inside = mKey || mGamepad || mPressed == mHovered;
		if (inside || mPressed->mHoldDuration <= 0.f) {
			mPressed->mHoldElapsed += float(std::max(0., dt.count()));
		}
		else if (!mHoldActivated) {
			mPressed->mHoldElapsed = 0.f;
		}
		if (mPressed->mHoldDuration > 0.f && !mHoldActivated) {
			mPressed->mHoldProgress = std::clamp(mPressed->mHoldElapsed / mPressed->mHoldDuration, 0.f, 1.f);
			if (inside && mPressed->mHoldProgress >= 1.f) {
				mHoldActivated = true;
				emit(mPressed, EventType::Activate, mPressPosition, mPointer.value_or(keyboardPointer));
			}
		}
		if (mPressed) {
			mPressed->mCurEvent = GuiEventType::PRESS_CONTINUE;
			const auto callback = mPressed->mOnPressContinue;
			if (callback) {
				callback();
			}
		}
	}
}

}
