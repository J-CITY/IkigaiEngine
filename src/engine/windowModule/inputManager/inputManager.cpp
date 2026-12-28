#include "inputManager.h"

#include "utilsModule/log/loggerDefine.h"
#include <cmath>
#include <stdexcept>
#include <utility>

namespace {
uint64_t GamepadButtonKey(int id, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON btn) {
	return (static_cast<uint64_t>(static_cast<uint32_t>(id)) << 32) | static_cast<uint32_t>(btn);
}
}

namespace IKIGAI::INPUT_SYSTEM {

InputManager::InputManager(IKIGAI::WINDOW::Window& _window)
	: mWindow(_window) {
	mKeyPressedListener = mWindow.keyPressedEvent.add(std::bind(&InputManager::onKeyPressed, this, std::placeholders::_1));
	mKeyReleasedListener = mWindow.keyReleasedEvent.add(std::bind(&InputManager::onKeyReleased, this, std::placeholders::_1));
	mMouseButtonPressedListener = mWindow.mouseButtonPressedEvent.add(std::bind(&InputManager::onMouseButtonPressed, this, std::placeholders::_1));
	mMouseButtonReleasedListener = mWindow.mouseButtonReleasedEvent.add(std::bind(&InputManager::onMouseButtonReleased, this, std::placeholders::_1));
	mMouseMovedListener = mWindow.mouseMovedEvent.add(std::bind(&InputManager::onMouseMoved, this, std::placeholders::_1, std::placeholders::_2));

	mGamepadButtonPressedListener
		= mWindow.gamepadButtonPressedEvent.add(std::bind(&InputManager::onGamepadButtonPressed, this, std::placeholders::_1, std::placeholders::_2));
	mGamepadButtonReleasedListener = mWindow.gamepadButtonReleasedEvent.add(
		std::bind(&InputManager::onGamepadButtonReleased, this, std::placeholders::_1, std::placeholders::_2));
	mGamepadAxisListener = mWindow.gamepadAxisEvent.add(
		std::bind(&InputManager::onGamepadAxis, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
	mGamepadTriggerListener = mWindow.gamepadTriggerEvent.add(
		std::bind(&InputManager::onGamepadTrigger, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
	mGamepadAddListener = mWindow.gamepadAddEvent.add(std::bind(&InputManager::addGamepad, this, std::placeholders::_1));
	mGamepadRemoveListener = mWindow.gamepadRemoveEvent.add(std::bind(&InputManager::removeGamepad, this, std::placeholders::_1));
#ifdef USE_SDL
	mMouseWheelListener = mWindow.mouseWheelEvent.add([this](float x, float y) {
		mMouseWheelDelta.x += x;
		mMouseWheelDelta.y += y;
	});
	mTouchFingerListener = mWindow.touchFingerEvent.add(std::bind(&InputManager::onTouchFinger, this, std::placeholders::_1));
	mTextCommittedListener = mWindow.textCommittedEvent.add([this](std::string_view text) {
		if (mTextInputEnabled) {
			mTextInputEvents.push_back({ TextInputEvent::Type::Commit, std::string(text) });
		}
	});
	mTextCompositionListener = mWindow.textCompositionEvent.add([this](std::string_view text, int cursor) {
		if (mTextInputEnabled) {
			mTextInputEvents.push_back({ TextInputEvent::Type::Composition, std::string(text), cursor });
		}
	});
#endif
}

InputManager::~InputManager() {
	mWindow.keyPressedEvent.removeListener(mKeyPressedListener);
	mWindow.keyReleasedEvent.removeListener(mKeyReleasedListener);
	mWindow.mouseButtonPressedEvent.removeListener(mMouseButtonPressedListener);
	mWindow.mouseButtonReleasedEvent.removeListener(mMouseButtonReleasedListener);
	mWindow.mouseMovedEvent.removeListener(mMouseMovedListener);
	mWindow.gamepadButtonPressedEvent.removeListener(mGamepadButtonPressedListener);
	mWindow.gamepadButtonReleasedEvent.removeListener(mGamepadButtonReleasedListener);
	mWindow.gamepadAxisEvent.removeListener(mGamepadAxisListener);
	mWindow.gamepadTriggerEvent.removeListener(mGamepadTriggerListener);
	mWindow.gamepadAddEvent.removeListener(mGamepadAddListener);
	mWindow.gamepadRemoveEvent.removeListener(mGamepadRemoveListener);
#ifdef USE_SDL
	mWindow.mouseWheelEvent.removeListener(mMouseWheelListener);
	mWindow.touchFingerEvent.removeListener(mTouchFingerListener);
	mWindow.textCommittedEvent.removeListener(mTextCommittedListener);
	mWindow.textCompositionEvent.removeListener(mTextCompositionListener);
	setTextInputEnabled(false);
#endif
}

void InputManager::setUiCaptureProvider(UiCaptureProvider provider) {
	mUiCaptureProvider = provider;
}

void InputManager::setMousePositionTransform(MousePositionTransform transform) {
	mMousePositionTransform = std::move(transform);
}

void InputManager::setGameViewport(MATH::Vector2f logicalSize, MATH::Vector2i pixelSize) {
	mGameViewportLogicalSize = logicalSize;
	mGameViewportPixelSize = pixelSize;
	mGameViewportActive = logicalSize.x > 0 && logicalSize.y > 0 && pixelSize.x > 0 && pixelSize.y > 0;
}

void InputManager::clearGameViewport() {
	mGameViewportActive = false;
}

MATH::Vector2f InputManager::getGameLogicalSize() const {
	if (mGameViewportActive) {
		return mGameViewportLogicalSize;
	}
	const auto size = mWindow.getSize();
	return { float(size.x), float(size.y) };
}

MATH::Vector2i InputManager::getGamePixelSize() const {
	if (mGameViewportActive) {
		return mGameViewportPixelSize;
	}
	const auto size = mWindow.getPixelSize();
	return { int(size.x), int(size.y) };
}

bool InputManager::hasGameViewport() const {
	return mGameViewportActive;
}

InputManager::UiCapture InputManager::getUiCapture() const {
#if USE_IMGUI
	if (mOverlayCapture) {
		return { true, true };
	}
#endif
	return mUiCaptureProvider ? mUiCaptureProvider() : UiCapture {};
}

#if USE_IMGUI
void InputManager::setOverlayCapture(bool active) {
	mOverlayCapture = active;
}

bool InputManager::overlayCaptured() const {
	return mOverlayCapture;
}

bool InputManager::isCapturedByUi(EKey key) const {
	return getUiCapture().keyboard || mUiHeldKeys.contains(key);
}

bool InputManager::isCapturedByUi(EMouseButton button) const {
	return getUiCapture().mouse || mUiHeldButtons.contains(button);
}
#endif

bool InputManager::hasWindowFocus() const {
	return mWindow.hasFocus();
}

void InputManager::setTextInputEnabled(bool enabled) {
#ifdef USE_SDL
	if (enabled == mTextInputEnabled || !mWindow.setTextInputEnabled(enabled)) {
		return;
	}
	mTextInputEnabled = enabled;
	if (!enabled) {
		mTextInputEvents.clear();
	}
#else
	(void)enabled;
#endif
}

const std::vector<InputManager::TextInputEvent>& InputManager::textInputEventsThisFrame() const {
	return mTextInputEvents;
}

void InputManager::beginInputFrame(std::chrono::duration<double> dt) {
	mFrameDeltaSeconds = static_cast<float>(dt.count());
	mSwipeRecognizer.beginFrame();
}

void InputManager::pushPointerEvent(PointerEvent event) {
	if (mDragCapture.hasCapture() && !mDragCapture.ownsPointer(event.pointerId) && event.phase != PointerPhase::Ended
		&& event.phase != PointerPhase::Cancelled) {
		return;
	}
	mPointerEvents.push_back(event);
	mSwipeRecognizer.onPointer(event, mFrameDeltaSeconds);
	mVirtualStick.onPointer(event);
}

#ifdef USE_SDL
void InputManager::onTouchFinger(const WINDOW::TouchFingerEvent& event) {
	PointerEvent pointer;
	pointer.pointerId = event.fingerId;
	pointer.source = PointerSource::Touch;
	pointer.position = { event.x, event.y };
	pointer.delta = { event.dx, event.dy };
	switch (event.phase) {
	case WINDOW::TouchFingerEvent::Phase::Down:
		pointer.phase = PointerPhase::Began;
		break;
	case WINDOW::TouchFingerEvent::Phase::Move:
		pointer.phase = PointerPhase::Moved;
		break;
	case WINDOW::TouchFingerEvent::Phase::Up:
		pointer.phase = PointerPhase::Ended;
		break;
	case WINDOW::TouchFingerEvent::Phase::Cancel:
		pointer.phase = PointerPhase::Cancelled;
		break;
	}
	pushPointerEvent(pointer);
}
#endif

bool InputManager::tryCapturePointer(std::int64_t pointerId) {
	return mDragCapture.tryCapture(pointerId);
}

void InputManager::releasePointerCapture(std::int64_t pointerId) {
	mDragCapture.release(pointerId);
}

bool InputManager::isPointerCaptured(std::int64_t pointerId) const {
	return mDragCapture.ownsPointer(pointerId);
}

void InputManager::configureVirtualStick(MATH::Vector2f center, float hitRadius, float deadzone) {
	mVirtualStick.configure(center, hitRadius, deadzone);
}

MATH::Vector2f InputManager::getVirtualStickValue() const {
	return mVirtualStick.value();
}

bool InputManager::isKeyPressed(EKey p_key) const {
	return mKeyEvents.find(p_key) != mKeyEvents.end() && mKeyEvents.at(p_key) == EKeyState::KEY_DOWN;
}

bool InputManager::isKeyReleased(EKey p_key) const {
	return mKeyEvents.find(p_key) != mKeyEvents.end() && mKeyEvents.at(p_key) == EKeyState::KEY_UP;
}

bool InputManager::wasKeyPressedThisFrame(EKey p_key) const {
	return mKeysPressedThisFrame.contains(p_key);
}

bool InputManager::wasKeyReleasedThisFrame(EKey p_key) const {
	return mKeysReleasedThisFrame.contains(p_key);
}

bool InputManager::isMouseButtonPressed(EMouseButton p_button) const {
	return mMouseButtonEvents.find(p_button) != mMouseButtonEvents.end() && mMouseButtonEvents.at(p_button) == EMouseButtonState::MOUSE_DOWN;
}

bool InputManager::isMouseButtonReleased(EMouseButton p_button) const {
	bool res = mMouseButtonEvents.find(p_button) != mMouseButtonEvents.end() && mMouseButtonEvents.at(p_button) == EMouseButtonState::MOUSE_UP;
	return res;
}

bool InputManager::wasMouseButtonPressedThisFrame(EMouseButton p_button) const {
	return mMousePressedThisFrame.contains(p_button);
}

bool InputManager::wasMouseButtonReleasedThisFrame(EMouseButton p_button) const {
	return mMouseReleasedThisFrame.contains(p_button);
}

bool InputManager::isButtonPressed(int id, INPUT::Gamepad::GAMEPAD_BUTTON btn) const {
	const auto gp = getGamepad(id);
	if (!gp) {
		LOG_ERROR << "Wrong gamepad id: " << id;
		return false;
	}
	return gp->getData().mButtons.at(btn);
}

bool InputManager::wasButtonPressedThisFrame(int id, INPUT::Gamepad::GAMEPAD_BUTTON btn) const {
	return mGamepadPressedThisFrame.contains(GamepadButtonKey(id, btn));
}

bool InputManager::wasButtonReleasedThisFrame(int id, INPUT::Gamepad::GAMEPAD_BUTTON btn) const {
	return mGamepadReleasedThisFrame.contains(GamepadButtonKey(id, btn));
}

float InputManager::getAxisPosition(int id, INPUT::Gamepad::GAMEPAD_AXIS axis) const {
	const auto gp = getGamepad(id);
	if (!gp) {
		LOG_ERROR << "Wrong gamepad id: " << id;
		return 0.0f;
	}
	switch (axis) {
	case INPUT::Gamepad::GAMEPAD_AXIS::leftStick_X:
		return gp->getData().mLeftSticX;
	case INPUT::Gamepad::GAMEPAD_AXIS::leftStick_Y:
		return gp->getData().mLeftSticY;
	case INPUT::Gamepad::GAMEPAD_AXIS::rightStick_X:
		return gp->getData().mRightSticX;
	case INPUT::Gamepad::GAMEPAD_AXIS::rightStick_Y:
		return gp->getData().mRightSticY;
	}
	return 0.0f;
}

float InputManager::getTriggerValue(int id, INPUT::Gamepad::GAMEPAD_TRIGGER tgr) const {
	const auto gp = getGamepad(id);
	if (!gp) {
		LOG_ERROR << "Wrong gamepad id: " << id;
		return 0.0f;
	}
	switch (tgr) {
	case INPUT::Gamepad::GAMEPAD_TRIGGER::rightTrigger:
		return gp->getData().mLeftTrigger;
	case INPUT::Gamepad::GAMEPAD_TRIGGER::leftTrigger:
		return gp->getData().mRightTrigger;
	}
	return 0.0f;
}

bool InputManager::isGamepadExist(int id) const {
	const auto gp = getGamepad(id);
	return gp != nullptr;
}

IKIGAI::MATH::Vector2i InputManager::getMousePosition() const {
	const auto raw = mWindow.getMousePos();
	return mMousePositionTransform ? mMousePositionTransform(raw) : raw;
}

IKIGAI::MATH::Vector2f InputManager::getMouseDelta() const {
	return mMouseDelta;
}

IKIGAI::MATH::Vector2f InputManager::getMouseWheelDelta() const {
	return mMouseWheelDelta;
}

const IKIGAI::INPUT::Gamepad* InputManager::getFirstGamepad() const {
	return mGamepads.empty() ? nullptr : &mGamepads.front();
}

void InputManager::clearEvents() {
	mKeyEvents.clear();
	mMouseButtonEvents.clear();
#if USE_IMGUI
	mUiHeldKeys.clear();
	mUiHeldButtons.clear();
#endif
	endFrame();
}

void InputManager::endFrame() {
#if USE_IMGUI
	// A held control must not start a new game action when focus returns from the UI.
	for (auto key : mKeysReleasedThisFrame) {
		mUiHeldKeys.erase(key);
	}
	for (auto button : mMouseReleasedThisFrame) {
		mUiHeldButtons.erase(button);
	}
	const auto capture = getUiCapture();
	if (capture.keyboard) {
		for (const auto& [key, state] : mKeyEvents) {
			if (state == EKeyState::KEY_DOWN) {
				mUiHeldKeys.insert(key);
			}
		}
	}
	if (capture.mouse) {
		for (const auto& [button, state] : mMouseButtonEvents) {
			if (state == EMouseButtonState::MOUSE_DOWN) {
				mUiHeldButtons.insert(button);
			}
		}
	}
#endif
	mKeysPressedThisFrame.clear();
	mKeysReleasedThisFrame.clear();
	mMousePressedThisFrame.clear();
	mMouseReleasedThisFrame.clear();
	mGamepadPressedThisFrame.clear();
	mGamepadReleasedThisFrame.clear();
	mMouseDelta = {};
	mMouseWheelDelta = {};
	mPointerEvents.clear();
	mTextInputEvents.clear();
}

void InputManager::onKeyPressed(int p_key) {
	const auto key = static_cast<EKey>(p_key);
#if USE_IMGUI
	if (wasKeyReleasedThisFrame(key)) {
		mUiHeldKeys.erase(key);
	}
#endif
	mKeyEvents[key] = EKeyState::KEY_DOWN;
	mKeysPressedThisFrame.insert(key);
	if (mTextInputEnabled) {
		const bool shift = isKeyPressed(EKey::KEY_LEFT_SHIFT) || isKeyPressed(EKey::KEY_RIGHT_SHIFT);
		const bool control = isKeyPressed(EKey::KEY_LEFT_CONTROL) || isKeyPressed(EKey::KEY_RIGHT_CONTROL);
		mTextInputEvents.push_back({ .type = TextInputEvent::Type::KeyPress, .key = key, .shift = shift, .control = control });
	}
}

void InputManager::onKeyReleased(int p_key) {
	const auto key = static_cast<EKey>(p_key);
	mKeyEvents[key] = EKeyState::KEY_UP;
	mKeysReleasedThisFrame.insert(key);
}

MATH::Vector2f InputManager::getMouseEventPosition() const {
#ifdef USE_SDL
	const auto position = mWindow.getMouseEventPosition();
	if (mMousePositionTransform) {
		const auto transformed = mMousePositionTransform({ int(std::lround(position.x)), int(std::lround(position.y)) });
		return { float(transformed.x), float(transformed.y) };
	}
	return position;
#else
	const auto position = getMousePosition();
	return { static_cast<float>(position.x), static_cast<float>(position.y) };
#endif
}

void InputManager::onMouseButtonPressed(int p_button) {
	const auto button = static_cast<EMouseButton>(p_button);
#if USE_IMGUI
	if (wasMouseButtonReleasedThisFrame(button)) {
		mUiHeldButtons.erase(button);
	}
#endif
	mMouseButtonEvents[button] = EMouseButtonState::MOUSE_DOWN;
	mMousePressedThisFrame.insert(button);
	if (button == EMouseButton::MOUSE_BUTTON_LEFT) {
		mMousePointerDown = true;
		pushPointerEvent({ kMousePointerId, PointerPhase::Began, PointerSource::Mouse, getMouseEventPosition(), {} });
	}
}

void InputManager::onMouseButtonReleased(int p_button) {
	const auto button = static_cast<EMouseButton>(p_button);
	mMouseButtonEvents[button] = EMouseButtonState::MOUSE_UP;
	mMouseReleasedThisFrame.insert(button);
	if (button == EMouseButton::MOUSE_BUTTON_LEFT) {
		mMousePointerDown = false;
		pushPointerEvent({ kMousePointerId, PointerPhase::Ended, PointerSource::Mouse, getMouseEventPosition(), {} });
		mDragCapture.release(kMousePointerId);
	}
}

void InputManager::onMouseMoved(float dx, float dy) {
	mMouseDelta.x += dx;
	mMouseDelta.y += dy;
	if (mMousePointerDown) {
		pushPointerEvent({ kMousePointerId, PointerPhase::Moved, PointerSource::Mouse, getMouseEventPosition(), { dx, dy } });
	}
}

void InputManager::onGamepadButtonPressed(int id, INPUT::Gamepad::GAMEPAD_BUTTON key) {
	auto gp = getGamepad(id);
	if (!gp) {
		return;
	}
	gp->getData().mButtons[key] = true;
	mGamepadPressedThisFrame.insert(GamepadButtonKey(id, key));
}

void InputManager::onGamepadButtonReleased(int id, INPUT::Gamepad::GAMEPAD_BUTTON key) {
	auto gp = getGamepad(id);
	if (!gp) {
		return;
	}
	gp->getData().mButtons[key] = false;
	mGamepadReleasedThisFrame.insert(GamepadButtonKey(id, key));
}

void InputManager::onGamepadAxis(int id, INPUT::Gamepad::GAMEPAD_AXIS key, float val) {
	auto gp = getGamepad(id);
	if (!gp) {
		return;
	}
	switch (key) {
	case INPUT::Gamepad::GAMEPAD_AXIS::leftStick_X:
		gp->getData().mLeftSticX = val;
		break;
	case INPUT::Gamepad::GAMEPAD_AXIS::leftStick_Y:
		gp->getData().mLeftSticY = val;
		break;
	case INPUT::Gamepad::GAMEPAD_AXIS::rightStick_X:
		gp->getData().mRightSticX = val;
		break;
	case INPUT::Gamepad::GAMEPAD_AXIS::rightStick_Y:
		gp->getData().mRightSticY = val;
		break;
	default:
		break;
	}
}

void InputManager::onGamepadTrigger(int id, INPUT::Gamepad::GAMEPAD_TRIGGER key, float val) {
	auto gp = getGamepad(id);
	if (!gp) {
		return;
	}
	switch (key) {
	case INPUT::Gamepad::GAMEPAD_TRIGGER::leftTrigger:
		gp->getData().mLeftTrigger = val;
		break;
	case INPUT::Gamepad::GAMEPAD_TRIGGER::rightTrigger:
		gp->getData().mRightTrigger = val;
		break;
	default:
		break;
	}
}

void InputManager::addGamepad(INPUT::Gamepad gp) {
	mGamepads.push_back(gp);
}

void InputManager::removeGamepad(int id) {
	std::erase_if(mGamepads, [id](const INPUT::Gamepad& e) { return e.getId() == id; });
}

const IKIGAI::INPUT::Gamepad* InputManager::getGamepad(int id) const {
	for (auto& e : mGamepads) {
		if (e.getId() == id) {
			return &e;
		}
	}
	return nullptr;
}

IKIGAI::INPUT::Gamepad* InputManager::getGamepad(int id) {
	for (auto& e : mGamepads) {
		if (e.getId() == id) {
			return &e;
		}
	}
	return nullptr;
}
}
