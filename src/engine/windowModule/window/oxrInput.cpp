#ifdef OCULUS
#include "oxrInput.h"

#include "util_oxr.h"
#include <algorithm>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <cmath>

namespace IKIGAI::WINDOW {
using HAPTICS::HapticDevice;
using HAPTICS::HapticPulse;
using HAPTICS::HapticResult;
namespace {
	constexpr float kAxisEpsilon = 0.01f;
	constexpr float kGripThreshold = 0.7f;

	bool NearlyEqual(float a, float b) {
		return std::fabs(a - b) < kAxisEpsilon;
	}
}

OxrInput::OxrInput(Window& window, XrInstance instance, XrSession session)
	: mWindow(window)
	, mSession(session) {
	mActionSet = oxr_create_actionset(instance, "gameplay", "Gameplay", 0);
	mLeftPath = oxr_str2path(instance, "/user/hand/left");
	mRightPath = oxr_str2path(instance, "/user/hand/right");
	XrPath hands[2] = { mLeftPath, mRightPath };

	mButtonA = oxr_create_action(mActionSet, XR_ACTION_TYPE_BOOLEAN_INPUT, "a", "A", 2, hands);
	mButtonB = oxr_create_action(mActionSet, XR_ACTION_TYPE_BOOLEAN_INPUT, "b", "B", 2, hands);
	mButtonX = oxr_create_action(mActionSet, XR_ACTION_TYPE_BOOLEAN_INPUT, "x", "X", 2, hands);
	mButtonY = oxr_create_action(mActionSet, XR_ACTION_TYPE_BOOLEAN_INPUT, "y", "Y", 2, hands);
	mMenu = oxr_create_action(mActionSet, XR_ACTION_TYPE_BOOLEAN_INPUT, "menu", "Menu", 2, hands);
	mThumbClick = oxr_create_action(mActionSet, XR_ACTION_TYPE_BOOLEAN_INPUT, "thumb_click", "Thumb click", 2, hands);
	mAim = oxr_create_action(mActionSet, XR_ACTION_TYPE_POSE_INPUT, "aim", "Aim", 2, hands);
	mTrigger = oxr_create_action(mActionSet, XR_ACTION_TYPE_FLOAT_INPUT, "trigger", "Trigger", 2, hands);
	mSqueeze = oxr_create_action(mActionSet, XR_ACTION_TYPE_FLOAT_INPUT, "squeeze", "Squeeze", 2, hands);
	mThumbstick = oxr_create_action(mActionSet, XR_ACTION_TYPE_VECTOR2F_INPUT, "thumbstick", "Thumbstick", 2, hands);

	mVibration = oxr_create_action(mActionSet, XR_ACTION_TYPE_VIBRATION_OUTPUT, "vibrate", "Vibration", 2, hands);
	std::vector<XrActionSuggestedBinding> bindings;
	auto bind = [&](XrAction action, const char* path) { bindings.push_back({ action, oxr_str2path(instance, path) }); };
	if (mVibration != XR_NULL_HANDLE) {
		bind(mVibration, "/user/hand/left/output/haptic");
		bind(mVibration, "/user/hand/right/output/haptic");
	}
	if (mAim != XR_NULL_HANDLE) {
		bind(mAim, "/user/hand/left/input/aim/pose");
		bind(mAim, "/user/hand/right/input/aim/pose");
		mLeftAimSpace = oxr_create_action_space(session, mAim, mLeftPath);
		mRightAimSpace = oxr_create_action_space(session, mAim, mRightPath);
	}
	bind(mButtonX, "/user/hand/left/input/x/click");
	bind(mButtonY, "/user/hand/left/input/y/click");
	bind(mMenu, "/user/hand/left/input/menu/click");
	bind(mThumbClick, "/user/hand/left/input/thumbstick/click");
	bind(mTrigger, "/user/hand/left/input/trigger/value");
	bind(mSqueeze, "/user/hand/left/input/squeeze/value");
	bind(mThumbstick, "/user/hand/left/input/thumbstick");
	bind(mButtonA, "/user/hand/right/input/a/click");
	bind(mButtonB, "/user/hand/right/input/b/click");
	bind(mThumbClick, "/user/hand/right/input/thumbstick/click");
	bind(mTrigger, "/user/hand/right/input/trigger/value");
	bind(mSqueeze, "/user/hand/right/input/squeeze/value");
	bind(mThumbstick, "/user/hand/right/input/thumbstick");
	if (XR_FAILED(oxr_bind_interaction(instance, "/interaction_profiles/oculus/touch_controller", bindings))) {
		LOGE("Touch controller bindings rejected");
	}
	oxr_bind_interaction(instance, "/interaction_profiles/facebook/touch_controller", bindings);
	oxr_bind_interaction(instance, "/interaction_profiles/meta/touch_controller_pro", bindings);
	if (XR_FAILED(oxr_attach_actionsets(session, mActionSet))) {
		LOGE("Cannot attach gameplay actions");
	}
}

bool OxrInput::supportsHaptics(bool right) const {
	if (!mVibration || !oxr_is_session_running()) {
		return false;
	}
	XrInteractionProfileState state { XR_TYPE_INTERACTION_PROFILE_STATE };
	return xrGetCurrentInteractionProfile(mSession, right ? mRightPath : mLeftPath, &state) == XR_SUCCESS && state.interactionProfile != XR_NULL_PATH;
}
HapticResult OxrInput::vibrate(HapticDevice device, HapticPulse pulse) {
	if (!mVibration || device == HapticDevice::Gamepad || device == HapticDevice::Phone || pulse.triggers) {
		return HapticResult::Unsupported;
	}
	if (!oxr_is_session_running()) {
		return HapticResult::Disconnected;
	}
	XrHapticActionInfo info { XR_TYPE_HAPTIC_ACTION_INFO };
	info.action = mVibration;
	info.subactionPath = device == HapticDevice::LeftHand ? mLeftPath : device == HapticDevice::RightHand ? mRightPath : XR_NULL_PATH;
	const float amplitude = std::max(pulse.low, pulse.high);
	if (amplitude > 0 && !(device != HapticDevice::RightHand && supportsHaptics(false))
		&& !(device != HapticDevice::LeftHand && supportsHaptics(true))) {
		return HapticResult::Disconnected;
	}
	const auto result = amplitude > 0 ? oxr_apply_haptic_feedback_vibrate(mSession, mVibration, info.subactionPath,
											static_cast<XrDuration>(pulse.durationMs) * 1000000, XR_FREQUENCY_UNSPECIFIED, amplitude)
									  : xrStopHapticFeedback(mSession, &info);
	if (result == XR_SESSION_NOT_FOCUSED) {
		return HapticResult::Unfocused;
	}
	return result == XR_SUCCESS ? HapticResult::Accepted : HapticResult::Failed;
}
void OxrInput::ensureAnnounced() {
	if (mAnnounced) {
		return;
	}
	mAnnounced = true;
	mWindow.gamepadAddEvent.run(INPUT::Gamepad(0, "Quest Touch"));
	mWindow.gamepadAddEvent.run(INPUT::Gamepad(1, "Quest Touch Left"));
	mWindow.gamepadAddEvent.run(INPUT::Gamepad(2, "Quest Touch Right"));
}

int32_t OxrInput::handleAndroidInput(AInputEvent* event) {
	ensureAnnounced();
	using Btn = INPUT::Gamepad::GAMEPAD_BUTTON;
	using Axis = INPUT::Gamepad::GAMEPAD_AXIS;
	using Trig = INPUT::Gamepad::GAMEPAD_TRIGGER;

	const int32_t type = AInputEvent_getType(event);
	if (type == AINPUT_EVENT_TYPE_KEY) {
		const int32_t action = AKeyEvent_getAction(event);
		const int32_t code = AKeyEvent_getKeyCode(event);
		__android_log_print(ANDROID_LOG_INFO, "IKIGAI", "Quest android KEY code=%d action=%d", code, action);
		if (action != AKEY_EVENT_ACTION_DOWN && action != AKEY_EVENT_ACTION_UP) {
			return 1;
		}
		if (action == AKEY_EVENT_ACTION_DOWN && AKeyEvent_getRepeatCount(event) > 0) {
			return 1;
		}
		const bool down = action == AKEY_EVENT_ACTION_DOWN;
		switch (code) {
		case AKEYCODE_BUTTON_A:
		case AKEYCODE_A:
			emitButton(0, Btn::btn_a, down, mCombined.a);
			emitButton(2, Btn::btn_a, down, mRightHand.a);
			return 1;
		case AKEYCODE_BUTTON_B:
		case AKEYCODE_B:
			emitButton(0, Btn::btn_b, down, mCombined.b);
			emitButton(2, Btn::btn_b, down, mRightHand.b);
			return 1;
		case AKEYCODE_BUTTON_X:
		case AKEYCODE_X:
			emitButton(0, Btn::btn_x, down, mCombined.x);
			emitButton(1, Btn::btn_x, down, mLeft.x);
			return 1;
		case AKEYCODE_BUTTON_Y:
		case AKEYCODE_Y:
			emitButton(0, Btn::btn_y, down, mCombined.y);
			emitButton(1, Btn::btn_y, down, mLeft.y);
			return 1;
		case AKEYCODE_BUTTON_L1:
			emitButton(0, Btn::btn_lb, down, mCombined.grip);
			emitButton(1, Btn::btn_lb, down, mLeft.grip);
			return 1;
		case AKEYCODE_BUTTON_R1:
			emitButton(0, Btn::btn_rb, down, mRight.grip);
			emitButton(2, Btn::btn_lb, down, mRightHand.grip);
			return 1;
		case AKEYCODE_BUTTON_L2:
			mAndroidLeftTrigger = down;
			emitTrigger(0, Trig::leftTrigger, down ? 1.0f : 0.0f, mCombined.trigger);
			emitTrigger(1, Trig::leftTrigger, down ? 1.0f : 0.0f, mLeft.trigger);
			return 1;
		case AKEYCODE_BUTTON_R2:
			mAndroidRightTrigger = down;
			emitTrigger(0, Trig::rightTrigger, down ? 1.0f : 0.0f, mRight.trigger);
			emitTrigger(2, Trig::leftTrigger, down ? 1.0f : 0.0f, mRightHand.trigger);
			return 1;
		case AKEYCODE_BUTTON_THUMBL:
			emitButton(0, Btn::btn_leftStick, down, mCombined.thumb);
			emitButton(1, Btn::btn_leftStick, down, mLeft.thumb);
			return 1;
		case AKEYCODE_BUTTON_THUMBR:
			emitButton(0, Btn::btn_rightStick, down, mRight.thumb);
			emitButton(2, Btn::btn_leftStick, down, mRightHand.thumb);
			return 1;
		case AKEYCODE_BUTTON_START:
		case AKEYCODE_MENU:
			emitButton(0, Btn::btn_start, down, mCombined.menu);
			emitButton(1, Btn::btn_start, down, mLeft.menu);
			return 1;
		default:
			return 0;
		}
	}

	if (type == AINPUT_EVENT_TYPE_MOTION) {
		emitAxis(0, Axis::leftStick_X, AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_X, 0), mCombined.stickX);
		emitAxis(0, Axis::leftStick_Y, AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Y, 0), mCombined.stickY);
		emitAxis(0, Axis::rightStick_X, AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Z, 0), mRight.stickX);
		emitAxis(0, Axis::rightStick_Y, AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RZ, 0), mRight.stickY);
		const float lTrig = std::max({ AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_LTRIGGER, 0),
			AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_BRAKE, 0), mAndroidLeftTrigger ? 1.0f : 0.0f });
		const float rTrig = std::max({ AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RTRIGGER, 0),
			AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_GAS, 0), mAndroidRightTrigger ? 1.0f : 0.0f });
		emitTrigger(0, Trig::leftTrigger, lTrig, mCombined.trigger);
		emitTrigger(1, Trig::leftTrigger, lTrig, mLeft.trigger);
		emitTrigger(0, Trig::rightTrigger, rTrig, mRight.trigger);
		emitTrigger(2, Trig::leftTrigger, rTrig, mRightHand.trigger);
		return 1;
	}
	return 0;
}

void OxrInput::emitButton(int padId, INPUT::Gamepad::GAMEPAD_BUTTON button, bool down, bool& prev) {
	if (down == prev) {
		return;
	}
	prev = down;
	if (down) {
		mWindow.gamepadButtonPressedEvent.run(padId, button);
	}
	else {
		mWindow.gamepadButtonReleasedEvent.run(padId, button);
	}
}

void OxrInput::emitAxis(int padId, INPUT::Gamepad::GAMEPAD_AXIS axis, float value, float& prev) {
	if (NearlyEqual(value, prev)) {
		return;
	}
	prev = value;
	mWindow.gamepadAxisEvent.run(padId, axis, value);
}

void OxrInput::emitTrigger(int padId, INPUT::Gamepad::GAMEPAD_TRIGGER trigger, float value, float& prev) {
	if (NearlyEqual(value, prev)) {
		return;
	}
	prev = value;
	mWindow.gamepadTriggerEvent.run(padId, trigger, value);
}

OxrInput::~OxrInput() {
	if (mLeftAimSpace != XR_NULL_HANDLE) {
		xrDestroySpace(mLeftAimSpace);
	}
	if (mRightAimSpace != XR_NULL_HANDLE) {
		xrDestroySpace(mRightAimSpace);
	}
	if (mActionSet != XR_NULL_HANDLE) {
		xrDestroyActionSet(mActionSet);
	}
}

ControllerAim OxrInput::aim(bool right) const {
	return right ? mRightAim : mLeftAim;
}

ControllerAim OxrInput::locateAim(XrSpace base, XrTime time, XrSpace space, XrPath hand, const XrActionStateFloat& trigger) const {
	if (space == XR_NULL_HANDLE || !trigger.isActive || !oxr_get_action_state_pose(mSession, mAim, hand).isActive) {
		return {};
	}
	XrSpaceLocation location { XR_TYPE_SPACE_LOCATION };
	constexpr XrSpaceLocationFlags required = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT
		| XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
	if (XR_FAILED(xrLocateSpace(space, base, time, &location)) || (location.locationFlags & required) != required) {
		return {};
	}
	return ControllerAim::fromPose(location.pose, trigger.currentState, false);
}

void OxrInput::sync(XrSpace base, XrTime time) {
	mLeftAim = {};
	mRightAim = {};
	ensureAnnounced();
	if (!oxr_is_session_running()) {
		return;
	}
	if (oxr_sync_actions(mSession, mActionSet) != XR_SUCCESS) {
		return;
	}

	const auto aState = oxr_get_action_state_boolean(mSession, mButtonA, mRightPath);
	const auto bState = oxr_get_action_state_boolean(mSession, mButtonB, mRightPath);
	const auto xState = oxr_get_action_state_boolean(mSession, mButtonX, mLeftPath);
	const auto yState = oxr_get_action_state_boolean(mSession, mButtonY, mLeftPath);
	const auto menuState = oxr_get_action_state_boolean(mSession, mMenu, mLeftPath);
	const auto lThumbState = oxr_get_action_state_boolean(mSession, mThumbClick, mLeftPath);
	const auto rThumbState = oxr_get_action_state_boolean(mSession, mThumbClick, mRightPath);
	const auto lTrigState = oxr_get_action_state_float(mSession, mTrigger, mLeftPath);
	const auto rTrigState = oxr_get_action_state_float(mSession, mTrigger, mRightPath);
	if (time > 0 && mWindow.hasFocus()) {
		mLeftAim = locateAim(base, time, mLeftAimSpace, mLeftPath, lTrigState);
		mRightAim = locateAim(base, time, mRightAimSpace, mRightPath, rTrigState);
	}
	const auto lGripState = oxr_get_action_state_float(mSession, mSqueeze, mLeftPath);
	const auto rGripState = oxr_get_action_state_float(mSession, mSqueeze, mRightPath);
	const auto leftStick = oxr_get_action_state_vector2(mSession, mThumbstick, mLeftPath);
	const auto rightStick = oxr_get_action_state_vector2(mSession, mThumbstick, mRightPath);

	using Btn = INPUT::Gamepad::GAMEPAD_BUTTON;
	using Axis = INPUT::Gamepad::GAMEPAD_AXIS;
	using Trig = INPUT::Gamepad::GAMEPAD_TRIGGER;

	// On a transition to hand tracking, neutralize the old Touch pad once.
	// Keep Android events independent on frames with no OpenXR controller.
	const bool releaseLeft = mLeftActive && !lTrigState.isActive;
	const bool releaseRight = mRightActive && !rTrigState.isActive;
	mLeftActive = lTrigState.isActive;
	mRightActive = rTrigState.isActive;
	if (aState.isActive || releaseRight) {
		emitButton(0, Btn::btn_a, aState.currentState, mCombined.a);
		emitButton(2, Btn::btn_a, aState.currentState, mRightHand.a);
	}
	if (bState.isActive || releaseRight) {
		emitButton(0, Btn::btn_b, bState.currentState, mCombined.b);
		emitButton(2, Btn::btn_b, bState.currentState, mRightHand.b);
	}
	if (xState.isActive || releaseLeft) {
		emitButton(0, Btn::btn_x, xState.currentState, mCombined.x);
		emitButton(1, Btn::btn_x, xState.currentState, mLeft.x);
	}
	if (yState.isActive || releaseLeft) {
		emitButton(0, Btn::btn_y, yState.currentState, mCombined.y);
		emitButton(1, Btn::btn_y, yState.currentState, mLeft.y);
	}
	if (menuState.isActive || releaseLeft) {
		emitButton(0, Btn::btn_start, menuState.currentState, mCombined.menu);
		emitButton(1, Btn::btn_start, menuState.currentState, mLeft.menu);
	}
	if (lThumbState.isActive || releaseLeft) {
		emitButton(0, Btn::btn_leftStick, lThumbState.currentState, mCombined.thumb);
		emitButton(1, Btn::btn_leftStick, lThumbState.currentState, mLeft.thumb);
	}
	if (rThumbState.isActive || releaseRight) {
		emitButton(0, Btn::btn_rightStick, rThumbState.currentState, mRight.thumb);
		emitButton(2, Btn::btn_leftStick, rThumbState.currentState, mRightHand.thumb);
	}
	if (lGripState.isActive || releaseLeft) {
		const bool lGrip = lGripState.currentState >= kGripThreshold;
		emitButton(0, Btn::btn_lb, lGrip, mCombined.grip);
		emitButton(1, Btn::btn_lb, lGrip, mLeft.grip);
	}
	if (rGripState.isActive || releaseRight) {
		const bool rGrip = rGripState.currentState >= kGripThreshold;
		emitButton(0, Btn::btn_rb, rGrip, mRight.grip);
		emitButton(2, Btn::btn_lb, rGrip, mRightHand.grip);
	}
	if ((lTrigState.isActive || releaseLeft) && !mAndroidLeftTrigger) {
		emitTrigger(0, Trig::leftTrigger, lTrigState.currentState, mCombined.trigger);
		emitTrigger(1, Trig::leftTrigger, lTrigState.currentState, mLeft.trigger);
	}
	if ((rTrigState.isActive || releaseRight) && !mAndroidRightTrigger) {
		emitTrigger(0, Trig::rightTrigger, rTrigState.currentState, mRight.trigger);
		emitTrigger(2, Trig::leftTrigger, rTrigState.currentState, mRightHand.trigger);
	}
	if (leftStick.isActive || releaseLeft) {
		emitAxis(0, Axis::leftStick_X, leftStick.currentState.x, mCombined.stickX);
		emitAxis(0, Axis::leftStick_Y, leftStick.currentState.y, mCombined.stickY);
		emitAxis(1, Axis::leftStick_X, leftStick.currentState.x, mLeft.stickX);
		emitAxis(1, Axis::leftStick_Y, leftStick.currentState.y, mLeft.stickY);
	}
	if (rightStick.isActive || releaseRight) {
		emitAxis(0, Axis::rightStick_X, rightStick.currentState.x, mRight.stickX);
		emitAxis(0, Axis::rightStick_Y, rightStick.currentState.y, mRight.stickY);
		emitAxis(2, Axis::leftStick_X, rightStick.currentState.x, mRightHand.stickX);
		emitAxis(2, Axis::leftStick_Y, rightStick.currentState.y, mRightHand.stickY);
	}
}
}
#endif
