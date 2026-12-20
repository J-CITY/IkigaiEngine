#include "window.h"
#ifdef IKIGAI_PHONE_HAPTICS
#include "phoneHaptics.h"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
namespace IKIGAI::WINDOW {
void Window::setHapticStrength(float strength) {
	if (!std::isfinite(strength)) {
		return;
	}
	mHapticStrength = std::clamp(strength, 0.f, 1.f);
	if (mHapticStrength == 0.f) {
		stopAllHaptics();
	}
}
HapticResult Window::playHaptic(HapticTarget target, HapticPulse pulse) {
	if (!pulse.durationMs || !(pulse.low >= 0 && pulse.low <= 1 && pulse.high >= 0 && pulse.high <= 1)) {
		return HapticResult::Invalid;
	}
	if (!hasFocus()) {
		return HapticResult::Unfocused;
	}
	if (mHapticStrength == 0.f) {
		return HapticResult::Disabled;
	}
	pulse.low *= mHapticStrength;
	pulse.high *= mHapticStrength;
	return sendHaptic(target, pulse);
}
HapticResult Window::playPhoneHaptic(HapticEffect effect) {
#ifdef IKIGAI_PHONE_HAPTICS
	if (effect < HapticEffect::LightImpact || effect > HapticEffect::Error) {
		return HapticResult::Invalid;
	}
	if (!hasFocus()) {
		return HapticResult::Unfocused;
	}
	if (mHapticStrength == 0.f) {
		return HapticResult::Disabled;
	}
	return PhoneHaptics::playEffect(effect, mHapticStrength);
#else
	(void)effect;
	return HapticResult::Unsupported;
#endif
}
}
#ifdef USE_SDL
#include <SDL3/SDL.h>
#include <map>
#include <optional>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/platform.hpp"
#include "windowModule/inputManager/inputManager.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <iostream>
#endif

using namespace IKIGAI;
using namespace IKIGAI::WINDOW;

const std::map<SDL_GamepadButton, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON> ToGamepadButton = {
	{ SDL_GAMEPAD_BUTTON_SOUTH, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_a },
	{ SDL_GAMEPAD_BUTTON_EAST, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_b },
	{ SDL_GAMEPAD_BUTTON_WEST, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_x },
	{ SDL_GAMEPAD_BUTTON_NORTH, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_y },
	{ SDL_GAMEPAD_BUTTON_LEFT_STICK, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_leftStick },
	{ SDL_GAMEPAD_BUTTON_RIGHT_STICK, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_rightStick },
	{ SDL_GAMEPAD_BUTTON_BACK, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_back },
	{ SDL_GAMEPAD_BUTTON_START, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_start },
	{ SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_lb },
	{ SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::btn_rb },
	{ SDL_GAMEPAD_BUTTON_DPAD_UP, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::dpad_up },
	{ SDL_GAMEPAD_BUTTON_DPAD_DOWN, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::dpad_down },
	{ SDL_GAMEPAD_BUTTON_DPAD_LEFT, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::dpad_left },
	{ SDL_GAMEPAD_BUTTON_DPAD_RIGHT, IKIGAI::INPUT::Gamepad::GAMEPAD_BUTTON::dpad_right },
};

struct Window::Internal {
	Internal() = default;
	::SDL_Window* mWindow = nullptr;
	SDL_GLContext mContext = nullptr;
	bool mIsFocus = true;
	std::optional<MATH::Vector2f> mMouseEventPosition;
	std::map<int, SDL_Gamepad*> mGamepads;
	std::map<int, std::array<float, 6>> mAxes;
	bool background = false;
};

static SDL_Gamepad* FindGamepad(const std::map<int, SDL_Gamepad*>& pads, HapticTarget target) {
	if (target.device != HapticDevice::Gamepad) {
		return nullptr;
	}
	auto found = pads.find(target.gamepadId);
	return found == pads.end() ? nullptr : found->second;
}

HapticCapabilities Window::hapticCapabilities(HapticTarget target) const {
#ifdef IKIGAI_PHONE_HAPTICS
	if (target.device == HapticDevice::Phone) {
		return { PhoneHaptics::available(), false };
	}
#endif
	auto* pad = FindGamepad(mContext->mGamepads, target);
	if (!pad) {
		return {};
	}
	auto props = SDL_GetGamepadProperties(pad);
	return { SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false),
		SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN, false) };
}

HapticResult Window::sendHaptic(HapticTarget target, HapticPulse pulse) {
#ifdef IKIGAI_PHONE_HAPTICS
	if (target.device == HapticDevice::Phone) {
		if (pulse.triggers) {
			return HapticResult::Unsupported;
		}
		const float amplitude = std::max(pulse.low, pulse.high);
		return amplitude > 0.f ? PhoneHaptics::playPulse(amplitude, pulse.durationMs) : PhoneHaptics::stop();
	}
#endif
	if (target.device != HapticDevice::Gamepad) {
		return HapticResult::Unsupported;
	}
	auto* pad = FindGamepad(mContext->mGamepads, target);
	if (!pad || !SDL_GamepadConnected(pad)) {
		return HapticResult::Disconnected;
	}
	const auto caps = hapticCapabilities(target);
	if (pulse.triggers ? !caps.triggers : !caps.rumble) {
		return HapticResult::Unsupported;
	}
	const auto low = static_cast<Uint16>(std::lround(pulse.low * 65535.f));
	const auto high = static_cast<Uint16>(std::lround(pulse.high * 65535.f));
	const bool ok
		= pulse.triggers ? SDL_RumbleGamepadTriggers(pad, low, high, pulse.durationMs) : SDL_RumbleGamepad(pad, low, high, pulse.durationMs);
	return ok ? HapticResult::Accepted : HapticResult::Failed;
}

HapticResult Window::stopHaptic(HapticTarget target) {
	auto result = sendHaptic(target, {});
	if (target.device == HapticDevice::Gamepad && hapticCapabilities(target).triggers) {
		auto triggers = sendHaptic(target, { .triggers = true });
		if (result == HapticResult::Unsupported || triggers != HapticResult::Accepted) {
			return triggers;
		}
	}
	return result;
}

void Window::stopAllHaptics() {
#ifdef IKIGAI_PHONE_HAPTICS
	PhoneHaptics::stop();
#endif
	for (auto [id, pad] : mContext->mGamepads) {
		stopHaptic({ HapticDevice::Gamepad, id });
	}
}

Window::Window(const WindowSettings& p_windowSettings, bool isMain, Window* sharedWindow)
	: mWindowSettings(p_windowSettings)
	, mContext(std::make_unique<Internal>())
	, mIsMainWindow(isMain) {
	SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD);
	create(sharedWindow);

	// SDL emits GAMEPAD_ADDED for existing devices on initialization.
	// Handle those after InputManager has subscribed, like hot-plugged devices.
}

Window::~Window() {
	stopAllHaptics();
	for (auto [id, pad] : mContext->mGamepads) {
		SDL_CloseGamepad(pad);
	}
#ifdef OPENGL_BACKEND
	if (mWindowSettings.surfaceKind == WindowSurfaceKind::OpenGL && mContext->mContext) {
		SDL_GL_DestroyContext(mContext->mContext);
		mContext->mContext = nullptr;
	}
#endif

	if (mIsMainWindow) {
		SDL_DestroyWindow(mContext->mWindow);
		SDL_Quit();
	}
	else {
		SDL_DestroyWindow(mContext->mWindow);
	}
}

unsigned int Window::getId() const {
	return mWindowID;
}

bool Window::getIsMainWindow() const {
	return mIsMainWindow;
}

MATH::Vector2i Window::getMousePos() const {
	MATH::Vector2i res;
	float x = 0.0f;
	float y = 0.0f;
	SDL_GetMouseState(&x, &y);
	res.x = static_cast<int>(x);
	res.y = static_cast<int>(y);
	return res;
}

void Window::setSize(unsigned width, unsigned height) {
	if (mIsMainWindow) {
		beforeModeChangeEvent.run();
	}
	switch (GetCurrentPlatform()) {
	case Platform::IOS:
	case Platform::ANDROIDOS:
	case Platform::EMSCRIPT: {
		// Can not change window size
		break;
	}
	case Platform::WINDOWS:
	case Platform::MAC: {
		mWindowSettings.size = { width, height };
		SDL_SetWindowSize(mContext->mWindow, width, height);
	}
	default: {
		break;
	}
	}
}

MATH::Vector2u Window::getSize() const {
	uint32_t displayWidth { 0 };
	uint32_t displayHeight { 0 };

#ifdef __EMSCRIPTEN__
	// For Emscripten targets we will invoke some Javascript
	// to find out the dimensions of the canvas in the HTML
	// document. Note that the 'width' and 'height' attributes
	// need to be set on the <canvas /> HTML element, like so:
	// <canvas id="canvas" width="600", height="360"></canvas>
	displayWidth = static_cast<uint32_t>(EM_ASM_INT({ return document.getElementById('canvas').width; }));

	displayHeight = static_cast<uint32_t>(EM_ASM_INT({ return document.getElementById('canvas').height; }));
#else
	if (mContext && mContext->mWindow) {
		int width = 0;
		int height = 0;
		if (SDL_GetWindowSize(mContext->mWindow, &width, &height) && width > 0 && height > 0) {
			return { static_cast<unsigned>(width), static_cast<unsigned>(height) };
		}
	}
	switch (GetCurrentPlatform()) {
	case Platform::IOS:
	case Platform::ANDROIDOS: {
		const SDL_DisplayMode* displayMode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
		if (displayMode) {
			displayWidth = static_cast<uint32_t>(displayMode->w);
			displayHeight = static_cast<uint32_t>(displayMode->h);
		}
		break;
	}
	default: {
		displayWidth = mWindowSettings.size.x;
		displayHeight = mWindowSettings.size.y;
		break;
	}
	}
#endif

	return MATH::Vector2u(displayWidth, displayHeight);
}

MATH::Vector2u Window::getPixelSize() const {
	uint32_t displayWidth { 0 };
	uint32_t displayHeight { 0 };

#ifdef __EMSCRIPTEN__
	return getSize();
#else
	if (mContext && mContext->mWindow) {
		int w = 0;
		int h = 0;
		SDL_GetWindowSizeInPixels(mContext->mWindow, &w, &h);
		if (w > 0 && h > 0) {
			return MATH::Vector2u(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
		}
	}
	return getSize();
#endif
}

void Window::setPosition(int x, int y) {
	SDL_SetWindowPosition(mContext->mWindow, x, y);
}

MATH::Vector2i Window::getPosition() const {
	MATH::Vector2i res;
	SDL_GetWindowPosition(mContext->mWindow, &res.x, &res.y);
	return res;
}

void Window::setTitle(const std::string& title) {
	SDL_SetWindowTitle(mContext->mWindow, title.c_str());
	mWindowSettings.title = title;
}

std::string Window::getTitle() const {
	return SDL_GetWindowTitle(mContext->mWindow);
}

void Window::setDepthBits(int val) {
	if (mContext->mWindow) {
		return;
	}
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, val);
	mWindowSettings.depthBits = val;
}

int Window::getDepathBits() const {
	int res = 0;
	SDL_GL_GetAttribute(SDL_GL_DEPTH_SIZE, &res);
	return res;
}

void Window::setStencilBits(int val) {
	if (mContext->mWindow) {
		return;
	}
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, val);
	mWindowSettings.stencilBits = val;
}

int Window::getStencilBits() const {
	int res = 0;
	SDL_GL_GetAttribute(SDL_GL_STENCIL_SIZE, &res);
	return res;
}

void Window::setMajorVersion(int val) {
	if (mContext->mWindow) {
		return;
	}
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, val);
	mWindowSettings.majorVersion = val;
}

int Window::getMajorVersion() const {
	int res = 0;
	SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &res);
	return res;
}

void Window::setMinorVersion(int val) {
	if (mContext->mWindow) {
		return;
	}
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, val);
	mWindowSettings.minorVersion = val;
}

int Window::getMinorVersion() const {
	int res = 0;
	SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &res);
	return res;
}

void Window::setAntialiasingLevel(int val) {
	if (mContext->mWindow) {
		return;
	}
	SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, val);
	mWindowSettings.antialiasingLevel = val;
}

int Window::getAntialiasingLevel() const {
	int res = 0;
	SDL_GL_GetAttribute(SDL_GL_MULTISAMPLEBUFFERS, &res);
	return res;
}

void Window::setRefreshRate(int val) { }

int Window::getRefreshRate() const {
	return 0;
}

void Window::setFullscreen(bool val) {
	if (mIsMainWindow) {
		beforeModeChangeEvent.run();
	}
	switch (GetCurrentPlatform()) {
	case Platform::IOS:
	case Platform::ANDROIDOS: {
		// Can not change for this platform
		return;
	}
	case Platform::EMSCRIPT:
	case Platform::WINDOWS:
	case Platform::MAC:
	default: {
		break;
	}
	}
	mWindowSettings.isFullscreen = val;
	SDL_SetWindowFullscreen(mContext->mWindow, mWindowSettings.isFullscreen);
}

bool Window::getIsFullscreen() const {
	switch (GetCurrentPlatform()) {
	case Platform::IOS:
	case Platform::ANDROIDOS: {
		return true;
	}
	case Platform::EMSCRIPT:
	case Platform::WINDOWS:
	case Platform::MAC:
	default: {
		break;
	}
	}
	return mWindowSettings.isFullscreen;
}

void Window::toggleFullscreen() {
	switch (GetCurrentPlatform()) {
	case Platform::IOS:
	case Platform::ANDROIDOS: {
		// Can not change for this platform
		return;
	}
	case Platform::EMSCRIPT:
	case Platform::WINDOWS:
	case Platform::MAC:
	default: {
		break;
	}
	}
	mWindowSettings.isFullscreen = !mWindowSettings.isFullscreen;
	SDL_SetWindowFullscreen(mContext->mWindow, mWindowSettings.isFullscreen);
}

void Window::hide() const {
	SDL_HideWindow(mContext->mWindow);
}

void Window::show() const {
	SDL_ShowWindow(mContext->mWindow);
}

void Window::focus() const {
	SDL_RaiseWindow(mContext->mWindow);
}

bool Window::hasFocus() const {
	return mContext->mIsFocus && !mContext->background;
}

MATH::Vector2f Window::getMouseEventPosition() const {
	if (mContext->mMouseEventPosition) {
		return *mContext->mMouseEventPosition;
	}
	const auto position = getMousePos();
	return { static_cast<float>(position.x), static_cast<float>(position.y) };
}

bool Window::setTextInputEnabled(bool enabled) const {
	auto* window = mContext->mWindow;
	if (SDL_TextInputActive(window) == enabled) {
		return true;
	}
	return enabled ? SDL_StartTextInput(window) : SDL_StopTextInput(window);
}

void Window::clearTextComposition() const {
	SDL_ClearComposition(mContext->mWindow);
}

void Window::pollEvent() {
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		sdlEvent.run(event);
		switch (event.type) {
		case SDL_EVENT_QUIT:
			mIsClose = true;
			break;
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
			if (event.window.windowID == getId()) {
				mIsClose = true;
			}
			break;
		case SDL_EVENT_KEY_DOWN:
#ifdef __EMSCRIPTEN__
		{
			static int keyLogs = 8;
			if (keyLogs > 0) {
				--keyLogs;
				std::cout << "[web] key down scancode=" << static_cast<int>(event.key.scancode) << std::endl;
				std::cout.flush();
			}
		}
#endif
			keyPressedEvent.run(event.key.scancode);
			break;
		case SDL_EVENT_KEY_UP:
			keyReleasedEvent.run(event.key.scancode);
			break;
		case SDL_EVENT_TEXT_INPUT:
			if (event.text.windowID == getId() && event.text.text) {
				textCommittedEvent.run(event.text.text);
			}
			break;
		case SDL_EVENT_TEXT_EDITING:
			if (event.edit.windowID == getId()) {
				textCompositionEvent.run(event.edit.text ? event.edit.text : "", event.edit.start);
			}
			break;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			if (event.button.which != SDL_TOUCH_MOUSEID) {
				mContext->mMouseEventPosition = MATH::Vector2f { event.button.x, event.button.y };
				mouseButtonPressedEvent.run(event.button.button);
				mContext->mMouseEventPosition.reset();
			}
			break;
		case SDL_EVENT_MOUSE_BUTTON_UP:
			if (event.button.which != SDL_TOUCH_MOUSEID) {
				mContext->mMouseEventPosition = MATH::Vector2f { event.button.x, event.button.y };
				mouseButtonReleasedEvent.run(event.button.button);
				mContext->mMouseEventPosition.reset();
			}
			break;
		case SDL_EVENT_MOUSE_WHEEL:
			if (event.wheel.windowID == getId()) {
				const float sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.f : 1.f;
				mouseWheelEvent.run(sign * event.wheel.x, sign * event.wheel.y);
			}
			break;
		case SDL_EVENT_MOUSE_MOTION:
			if (event.motion.which != SDL_TOUCH_MOUSEID) {
				mContext->mMouseEventPosition = MATH::Vector2f { event.motion.x, event.motion.y };
				mouseMovedEvent.run(event.motion.xrel, event.motion.yrel);
				mContext->mMouseEventPosition.reset();
			}
			break;
		case SDL_EVENT_FINGER_DOWN:
		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_FINGER_MOTION:
		case SDL_EVENT_FINGER_CANCELED: {
			if (event.tfinger.touchID == SDL_MOUSE_TOUCHID) {
				break;
			}
			const auto size = getSize();
			TouchFingerEvent touch;
			touch.fingerId = static_cast<std::int64_t>(event.tfinger.fingerID);
			touch.x = event.tfinger.x * static_cast<float>(size.x);
			touch.y = event.tfinger.y * static_cast<float>(size.y);
			touch.dx = event.tfinger.dx * static_cast<float>(size.x);
			touch.dy = event.tfinger.dy * static_cast<float>(size.y);
			if (event.type == SDL_EVENT_FINGER_DOWN) {
				touch.phase = TouchFingerEvent::Phase::Down;
			}
			else if (event.type == SDL_EVENT_FINGER_UP) {
				touch.phase = TouchFingerEvent::Phase::Up;
			}
			else if (event.type == SDL_EVENT_FINGER_CANCELED) {
				touch.phase = TouchFingerEvent::Phase::Cancel;
			}
			else {
				touch.phase = TouchFingerEvent::Phase::Move;
			}
			touchFingerEvent.run(touch);
			break;
		}
		case SDL_EVENT_GAMEPAD_ADDED: {
			if (mContext->mGamepads.contains(static_cast<int>(event.gdevice.which))) {
				break;
			}
			auto gp = SDL_OpenGamepad(event.gdevice.which);
			if (!gp) {
				break;
			}
			mContext->mGamepads.emplace(static_cast<int>(event.gdevice.which), gp);
			int id = static_cast<int>(SDL_GetGamepadID(gp));
			std::string name = SDL_GetGamepadName(gp) ? SDL_GetGamepadName(gp) : "";
			gamepadAddEvent.run(INPUT::Gamepad(id, name));
			break;
		}
		case SDL_EVENT_GAMEPAD_REMOVED: {
			auto node = mContext->mGamepads.extract(static_cast<int>(event.gdevice.which));
			if (!node.empty()) {
				mContext->mAxes.erase(node.key());
				SDL_CloseGamepad(node.mapped());
				gamepadRemoveEvent.run(node.key());
			}
			break;
		}
		case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
		case SDL_EVENT_GAMEPAD_BUTTON_UP: {
			const int id = static_cast<int>(event.gbutton.which);
			auto button = ToGamepadButton.find(static_cast<SDL_GamepadButton>(event.gbutton.button));
			if (mContext->mGamepads.contains(id) && button != ToGamepadButton.end()) {
				(event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? gamepadButtonPressedEvent : gamepadButtonReleasedEvent).run(id, button->second);
			}
			break;
		}
		case SDL_EVENT_WINDOW_FOCUS_GAINED:
			if (event.window.windowID != getId()) {
				break;
			}
			mContext->mIsFocus = true;
			break;
		case SDL_EVENT_WINDOW_FOCUS_LOST:
			if (event.window.windowID != getId()) {
				break;
			}
			mContext->mIsFocus = false;
			stopAllHaptics();
			break;
		case SDL_EVENT_DID_ENTER_BACKGROUND:
			mContext->background = true;
			stopAllHaptics();
			appPauseEvent.run();
			break;
		case SDL_EVENT_WILL_ENTER_FOREGROUND:
			mContext->background = false;
			appResumeEvent.run();
			break;
		default:
			break;
		}

		for (auto [id, gp] : mContext->mGamepads) {
			if (gp) {
				auto& [lxstick, lystick, rxstick, rystick, rtrigger, ltrigger] = mContext->mAxes[id];

				float x = (float)SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTX) / (float)INT16_MAX;
				float y = (float)SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTY) / (float)INT16_MAX;
				if (!MATH::CMP(lxstick, x)) {
					gamepadAxisEvent.run(id, INPUT::Gamepad::GAMEPAD_AXIS::leftStick_X, x);
				}
				if (!MATH::CMP(lystick, y)) {
					gamepadAxisEvent.run(id, INPUT::Gamepad::GAMEPAD_AXIS::leftStick_Y, y);
				}
				lxstick = x;
				lystick = y;

				x = (float)SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHTX) / (float)INT16_MAX;
				y = (float)SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHTY) / (float)INT16_MAX;
				if (!MATH::CMP(rxstick, x)) {
					gamepadAxisEvent.run(id, INPUT::Gamepad::GAMEPAD_AXIS::rightStick_X, x);
				}
				if (!MATH::CMP(rystick, y)) {
					gamepadAxisEvent.run(id, INPUT::Gamepad::GAMEPAD_AXIS::rightStick_Y, y);
				}
				rxstick = x;
				rystick = y;

				x = (float)SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / (float)INT16_MAX;
				y = (float)SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / (float)INT16_MAX;
				if (!MATH::CMP(ltrigger, x)) {
					gamepadTriggerEvent.run(id, INPUT::Gamepad::GAMEPAD_TRIGGER::leftTrigger, x);
				}
				if (!MATH::CMP(rtrigger, y)) {
					gamepadTriggerEvent.run(id, INPUT::Gamepad::GAMEPAD_TRIGGER::rightTrigger, y);
				}
				ltrigger = x;
				rtrigger = y;
			}
		}
	}
	if (mWindowSettings.surfaceKind == WindowSurfaceKind::OpenGL) {
		SDL_GL_MakeCurrent(mContext->mWindow, mContext->mContext);
	}
}

void Window::draw(const std::function<void()>& beforeSwap) const {
	if (mWindowSettings.surfaceKind == WindowSurfaceKind::OpenGL) {
		if (beforeSwap) {
			beforeSwap();
		}
		SDL_GL_SwapWindow(mContext->mWindow);
	}
}

bool Window::isClosed() const {
	return mIsClose;
}

void Window::setCursorVisible(bool isVisible, bool isLock) const {
	if (isVisible) {
		SDL_ShowCursor();
	}
	else {
		SDL_HideCursor();
	}
	SDL_SetWindowRelativeMouseMode(mContext->mWindow, isLock);
}

std::pair<int, int> Window::getDrawableSize() {
	int viewportWidth = 0;
	int viewportHeight = 0;
	SDL_GetWindowSizeInPixels(mContext->mWindow, &viewportWidth, &viewportHeight);
	return { viewportWidth, viewportHeight };
}

::SDL_Window* Window::getSDLWindow() const {
	return mContext->mWindow;
}

void* Window::getGLContext() const {
	return mContext->mContext;
}

WindowSettings& Window::getSetting() {
	return mWindowSettings;
}

bool shouldDisplayFullScreen() {
	switch (GetCurrentPlatform()) {
	case Platform::IOS:
	case Platform::ANDROIDOS:
		return true;
	default:
		return false;
	}
}

void Window::create(Window* sharedWindow) {
	auto displaySize = getSize();
	const auto surface = mWindowSettings.surfaceKind;

#ifdef OPENGL_BACKEND
	if (surface == WindowSurfaceKind::OpenGL) {
#ifdef __EMSCRIPTEN__
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#elif defined(__APPLE__)
#if TARGET_OS_IPHONE
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#endif
#elif defined(__ANDROID__)
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#ifndef IKIGAI_GLES_VERSION
#define IKIGAI_GLES_VERSION 320
#endif
#if IKIGAI_GLES_VERSION >= 320
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
#elif IKIGAI_GLES_VERSION >= 310
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
#else
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
		SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 8);
	}
#endif

	SDL_WindowFlags flags = static_cast<SDL_WindowFlags>(SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
	if (surface == WindowSurfaceKind::OpenGL) {
		flags = static_cast<SDL_WindowFlags>(flags | SDL_WINDOW_OPENGL);
	}
	else if (surface == WindowSurfaceKind::Vulkan) {
		flags = static_cast<SDL_WindowFlags>(flags | SDL_WINDOW_VULKAN);
	}
	else if (surface == WindowSurfaceKind::Metal) {
		flags = static_cast<SDL_WindowFlags>(flags | SDL_WINDOW_METAL);
	}
	SDL_Window* _window { SDL_CreateWindow(mWindowSettings.title.c_str(), static_cast<int>(displaySize.x), static_cast<int>(displaySize.y), flags) };

	if (_window == nullptr) {
		// TODO:
		// printf("Error: SDL_CreateWindow(): %s\n", SDL_GetError());
		// return -1;
	}
	else {
		SDL_SetWindowPosition(_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	}

	if (::shouldDisplayFullScreen() || mWindowSettings.isFullscreen) {
		mWindowSettings.isFullscreen = true;
		SDL_SetWindowFullscreen(_window, true);
	}
	mContext->mWindow = _window;
	mWindowID = SDL_GetWindowID(_window);
#ifdef OPENGL_BACKEND
	if (surface == WindowSurfaceKind::OpenGL) {
		if (sharedWindow) {
			SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
			SDL_GL_MakeCurrent(sharedWindow->mContext->mWindow, sharedWindow->mContext->mContext);
		}
		mContext->mContext = SDL_GL_CreateContext(mContext->mWindow);
		if (mContext->mContext) {
			SDL_GL_MakeCurrent(mContext->mWindow, mContext->mContext);
		}
	}
#endif
}
#endif

#ifdef OCULUS
#include "oxrInput.h"
#include <android/input.h>
#include <memory>

using namespace IKIGAI;
using namespace IKIGAI::WINDOW;

static int32_t ProcessAndroidInput(struct android_app* app, AInputEvent* event) {
	auto* appState = static_cast<AndroidAppState*>(app->userData);
	if (!appState || !appState->window || !event) {
		return 0;
	}
	return appState->window->onAndroidInput(event);
}

static void DrainAndroidInputQueue(android_app* app) {
	if (!app || !app->inputQueue) {
		return;
	}
	AInputEvent* event = nullptr;
	while (AInputQueue_getEvent(app->inputQueue, &event) >= 0) {
		int32_t handled = 0;
		if (app->onInputEvent) {
			handled = app->onInputEvent(app, event);
		}
		AInputQueue_finishEvent(app->inputQueue, event, handled);
	}
}

static void ProcessAndroidCmd(struct android_app* app, int32_t cmd) {
	AndroidAppState* appState = (AndroidAppState*)app->userData;

	switch (cmd) {
	case APP_CMD_START:
		LOGI("APP_CMD_START");
		break;

	case APP_CMD_RESUME:
		LOGI("APP_CMD_RESUME");
		appState->Resumed = true;
		break;

	case APP_CMD_PAUSE:
		LOGI("APP_CMD_PAUSE");
		appState->window->stopAllHaptics();
		appState->Resumed = false;
		break;

	case APP_CMD_STOP:
		LOGI("APP_CMD_STOP");
		break;

	case APP_CMD_DESTROY:
		LOGI("APP_CMD_DESTROY");
		appState->NativeWindow = NULL;
		break;

		// The window is being shown, get it ready.
	case APP_CMD_INIT_WINDOW:
		LOGI("APP_CMD_INIT_WINDOW");
		appState->NativeWindow = app->window;
		break;

		// The window is being hidden or closed, clean it up.
	case APP_CMD_TERM_WINDOW:
		LOGI("APP_CMD_TERM_WINDOW");
		appState->NativeWindow = NULL;
		break;
	}
}

Window::Window(const WindowSettings& p_windowSettings, android_app* app)
	: m_app(app) {
	mFoveation = p_windowSettings.foveation;
	mWantPassthrough = p_windowSettings.passthrough;
	appState.window = this;
	app->userData = &appState;
	app->onAppCmd = ProcessAndroidCmd;
	app->onInputEvent = ProcessAndroidInput;
	try {
		init();
	} catch (...) {
		shutdownXr();
		throw;
	}
}

int32_t Window::onAndroidInput(AInputEvent* event) {
	if (!mOxrInput || !event) {
		return 0;
	}
	return mOxrInput->handleAndroidInput(event);
}

void Window::init() {
	void* vm = m_app->activity->vm;
	void* clazz = m_app->activity->clazz;

	oxr_initialize_loader(vm, clazz);

	m_instance = mFeatures.createInstance(vm, clazz, mFoveation != XR_FOVEATION_LEVEL_NONE_FB);
	if (!m_instance) {
		throw std::runtime_error("OpenXR instance creation failed");
	}
	m_systemId = oxr_get_system(m_instance);

	if (!m_systemId) {
		throw std::runtime_error("Cannot find OpenXR system");
	}
#ifndef XR_USE_GRAPHICS_API_VULKAN
	if (egl_init_with_pbuffer_surface(3, 24, 0, 0, 16, 16) != 0) {
		throw std::runtime_error("Cannot initialize OpenXR graphics");
	}
	mEglReady = true;
	oxr_confirm_gfx_requirements(m_instance, m_systemId);

	initializeSession(nullptr, true);
#endif
}

void Window::initializeSession(const void* binding, bool foveation) {
	m_session = oxr_create_session(m_instance, m_systemId, binding);
	if (!m_session) {
		throw std::runtime_error("OpenXR session creation failed");
	}
	m_appSpace = oxr_create_ref_space(m_session, XR_REFERENCE_SPACE_TYPE_LOCAL);
	if (!m_appSpace) {
		throw std::runtime_error("OpenXR LOCAL space unavailable");
	}
	mViewSpace = oxr_create_ref_space(m_session, XR_REFERENCE_SPACE_TYPE_VIEW);
	m_stageSpace = oxr_create_ref_space(m_session, XR_REFERENCE_SPACE_TYPE_STAGE);

	mFeatures.initialize(m_instance, m_systemId, m_session);
	if (foveation && mFeatures.foveationSupported()) {
		m_viewSurface = oxr_create_viewsurface(m_instance, m_systemId, m_session, true, mMultiview);
		if (!mFeatures.applyFoveation(mFoveation, m_viewSurface)) {
			oxr_destroy_viewsurfaces(m_viewSurface);
		}
	}
	if (m_viewSurface.empty()) {
		if (mFoveation != XR_FOVEATION_LEVEL_NONE_FB) {
			LOGW("FFR unavailable, using normal stereo swapchains");
		}
		mFoveation = XR_FOVEATION_LEVEL_NONE_FB;
		m_viewSurface = oxr_create_viewsurface(m_instance, m_systemId, m_session, false, mMultiview);
		if (m_viewSurface.empty() && mMultiview) {
			LOGW("OpenXR array swapchain unavailable, falling back to separate eyes");
			mMultiview = false;
			m_viewSurface = oxr_create_viewsurface(m_instance, m_systemId, m_session, false, false);
		}
	}
	if (m_viewSurface.empty()) {
		throw std::runtime_error("Cannot create OpenXR eye targets");
	}
	setSize(m_viewSurface.front().width, m_viewSurface.front().height);
	LOGI("OpenXR effective FFR level %d", int(mFoveation));
	mOxrInput = std::make_unique<OxrInput>(*this, m_instance, m_session);
}

Window::~Window() {
	shutdownXr();
}
void Window::shutdownXr() {
	m_app->userData = nullptr;
	m_app->onAppCmd = nullptr;
	m_app->onInputEvent = nullptr;
	if (!m_instance) {
		return;
	}
	stopAllHaptics();
	mOxrInput.reset();
	mFeatures.shutdown();
	oxr_destroy_viewsurfaces(m_viewSurface);
	if (mViewSpace) {
		xrDestroySpace(mViewSpace);
	}
	if (m_stageSpace) {
		xrDestroySpace(m_stageSpace);
	}
	if (m_appSpace) {
		xrDestroySpace(m_appSpace);
	}
	if (m_session) {
		xrDestroySession(m_session);
	}
	if (m_instance) {
		xrDestroyInstance(m_instance);
	}
	m_instance = XR_NULL_HANDLE;
	m_session = XR_NULL_HANDLE;
#ifndef XR_USE_GRAPHICS_API_VULKAN
	if (mEglReady) {
		egl_terminate();
	}
#endif
}

bool Window::menuPlacement(MATH::Vector2f size, MATH::Matrix4f& placement) const {
	if (!mViewSpace || !mShouldRender || !hasFocus() || !(size.x > 0 && size.y > 0)) {
		return false;
	}
	XrSpaceLocation location { XR_TYPE_SPACE_LOCATION };
	constexpr auto required = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
	if (XR_FAILED(xrLocateSpace(mViewSpace, m_appSpace, mDisplayTime, &location)) || (location.locationFlags & required) != required) {
		return false;
	}
	const auto& p = location.pose.position;
	const auto& q = location.pose.orientation;
	const float metersPerUnit = std::min(1.25f / size.x, .85f / size.y);
	placement = MATH::Matrix4f::Translation({ p.x, p.y, p.z }) * MATH::QuaternionF::ToMatrix4({ q.x, q.y, q.z, q.w })
		* MATH::Matrix4f::Translation({ -.5f * size.x * metersPerUnit, .5f * size.y * metersPerUnit, -1.4f })
		* MATH::Matrix4f::Scaling({ metersPerUnit, -metersPerUnit, metersPerUnit });
	return true;
}
bool Window::setPassthrough(bool enabled) {
	if (enabled && !mFeatures.passthroughSupported()) {
		return false;
	}
	mWantPassthrough = enabled;
	return true;
}

void Window::pollEvent() {
	// TODO: send event to input system

	// Read all pending events.
	for (;;) {
		int events;
		struct android_poll_source* source;

		int timeout = -1; // blocking
		if (appState.Resumed || oxr_is_session_running() || m_app->destroyRequested) {
			timeout = 0; // non blocking
		}

		const int ident = ALooper_pollOnce(timeout, nullptr, &events, (void**)&source);
		if (ident < 0) {
			break;
		}

		if (ident == LOOPER_ID_INPUT || (source && source->id == LOOPER_ID_INPUT)) {
			DrainAndroidInputQueue(m_app);
		}
		else if (source != nullptr) {
			source->process(m_app, source);
		}
	}
}

bool Window::isClosed() const {
	return mExitRequested || m_app->destroyRequested != 0;
}

bool Window::hasFocus() const {
	return appState.Resumed && oxr_is_session_focused();
}

void Window::setCursorVisible(bool, bool) const {
	// The OpenXR view has no desktop cursor to hide or lock.
}

MATH::Vector2u Window::getSize() const {
	return mSize;
}

MATH::Vector2u Window::getPixelSize() const {
	// The OpenXR viewport size is already expressed in pixels.
	return getSize();
}

void Window::setSize(unsigned int width, unsigned int height) {
	mSize.x = width;
	mSize.y = height;
}

HapticCapabilities Window::hapticCapabilities(HapticTarget target) const {
	if (!mOxrInput || target.device == HapticDevice::Gamepad || target.device == HapticDevice::Phone) {
		return {};
	}
	return { (target.device != HapticDevice::RightHand && mOxrInput->supportsHaptics(false))
			|| (target.device != HapticDevice::LeftHand && mOxrInput->supportsHaptics(true)),
		false };
}
HapticResult Window::sendHaptic(HapticTarget target, HapticPulse pulse) {
	return mOxrInput ? mOxrInput->vibrate(target.device, pulse) : HapticResult::Disconnected;
}
HapticResult Window::stopHaptic(HapticTarget target) {
	return sendHaptic(target, {});
}
void Window::stopAllHaptics() {
	stopHaptic({ HapticDevice::BothHands });
}

void Window::preUpdate() {
	bool exit_loop, req_restart;
	oxr_poll_events(m_instance, m_session, &exit_loop, &req_restart);
	if (exit_loop) {
		mExitRequested = true;
		if (req_restart) {
			LOGW("OpenXR session lost, application restart required");
		}
		return;
	}
	if (mFocused && !hasFocus()) {
		stopAllHaptics();
	}
	mFocused = hasFocus();
	if (!mFeatures.setActive(mWantPassthrough && appState.Resumed && oxr_is_session_running())) {
		LOGW("Passthrough state change failed, continuing in VR");
		mWantPassthrough = false;
	}
	// Locate hands before ECS update at exactly the display time used by both eyes.
	const int render = oxr_is_session_running() ? oxr_begin_frame(m_session, &mDisplayTime) : -1;
	mFrameStarted = render >= 0;
	mShouldRender = render > 0;
	const XrTime inputTime = mShouldRender && mFocused ? mDisplayTime : 0;
	if (mOxrInput) {
		mOxrInput->sync(m_appSpace, inputTime);
	}
	mFeatures.updateHands(m_appSpace, inputTime);
}

ControllerAim ControllerAim::fromPose(const XrPosef& pose, float trigger, bool optical) {
	const auto& p = pose.position;
	const auto& q = pose.orientation;
	const float normSquared = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
	if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(trigger) || !(std::abs(normSquared - 1.f) < .01f)) {
		return {};
	}
	// Both Touch and hand aim poses point along their local -Z in LOCAL space.
	const auto forward = MATH::QuaternionF(q.x, q.y, q.z, q.w) * MATH::Vector3f { 0, 0, -1 };
	return { { p.x, p.y, p.z }, forward, trigger, true, optical };
}

ControllerAim Window::guiAim(bool right) const {
	const auto controller = controllerAim(right);
	const auto& hand = mFeatures.handAim(right);
	if (controller.valid || !hand.valid) {
		return controller;
	}
	return ControllerAim::fromPose(hand.pose, hand.pinching ? 1.f : 0.f, true);
}

ControllerAim Window::controllerAim(bool right) const {
	return mOxrInput ? mOxrInput->aim(right) : ControllerAim {};
}

void Window::update(
	std::function<void(XrCompositionLayerProjectionView& layerView, render_target_t& rtarget, XrPosef& stagePose, uint32_t viewID)> renderCb,
	const std::function<void()>& submit) {
	if (!mFrameStarted) {
		return;
	}
	mFrameStarted = false;
	m_RenderCb = renderCb;
	std::vector<XrCompositionLayerBaseHeader*> all_layers;

	const auto dpy_time = mDisplayTime;
	if (!mShouldRender) {
		oxr_end_frame(m_session, dpy_time, all_layers);
		return;
	}

	std::vector<XrCompositionLayerProjectionView> projLayerViews;
	XrCompositionLayerProjection projLayer;
	if (!renderLayer(dpy_time, projLayerViews, projLayer, submit)) {
		oxr_end_frame(m_session, dpy_time, all_layers);
		return;
	}
	auto background = mFeatures.composition();
	if (mFeatures.active()) {
		all_layers.push_back(reinterpret_cast<XrCompositionLayerBaseHeader*>(&background));
		projLayer.layerFlags |= XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
	}

	all_layers.push_back(reinterpret_cast<XrCompositionLayerBaseHeader*>(&projLayer));

	/* Compose all layers */
	if (XR_FAILED(oxr_end_frame(m_session, dpy_time, all_layers)) && mFeatures.active()) {
		LOGW("Passthrough submission failed");
		mWantPassthrough = false;
	}
}

void Window::draw() const { }

bool Window::renderLayer(XrTime dpy_time, std::vector<XrCompositionLayerProjectionView>& layerViews, XrCompositionLayerProjection& layer,
	const std::function<void()>& submit) {
	/* Acquire View Location */
	const uint32_t surfaceCount = static_cast<uint32_t>(m_viewSurface.size());
	const uint32_t expectedViews = mMultiview ? 2u : surfaceCount;
	uint32_t viewCount = expectedViews;

	std::vector<XrView> views(viewCount, { XR_TYPE_VIEW });
	if (oxr_locate_views(m_session, dpy_time, m_appSpace, &viewCount, views.data()) != 0 || !viewCount || viewCount != expectedViews) {
		return false;
	}

	layerViews.resize(viewCount);

	/* Acquire Stage Location (rerative to the View Location) */
	XrSpaceLocation stageLoc { XR_TYPE_SPACE_LOCATION };
	if (m_stageSpace) {
		xrLocateSpace(m_stageSpace, m_appSpace, dpy_time, &stageLoc);
	}

	// Both views share a submission. Keep every acquired image until its commands are queued.
	std::vector<render_target_t> targets(surfaceCount);
	uint32_t acquired = 0;
	auto release = [&] {
		while (acquired) {
			if (XR_FAILED(oxr_release_viewsurface(m_viewSurface[--acquired]))) {
				mExitRequested = true;
			}
		}
	};
	for (uint32_t i = 0; i < viewCount; ++i) {
		auto& view = layerViews[i];
		view = { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW };
		view.pose = views[i].pose;
		view.fov = views[i].fov;
		if (mMultiview && i == 1) {
			mSecondView = views[i];
			view.subImage = layerViews.front().subImage;
			view.subImage.imageArrayIndex = i;
			continue;
		}
		if (oxr_acquire_viewsurface(m_viewSurface[i], targets[i], view.subImage) != 0) {
			release();
			mExitRequested = true;
			return false;
		}
		++acquired;
	}
	try {
		for (uint32_t i = 0; i < surfaceCount; ++i) {
			m_RenderCb(layerViews[i], targets[i], stageLoc.pose, i);
		}
		submit();
	} catch (...) {
		release();
		std::vector<XrCompositionLayerBaseHeader*> empty;
		oxr_end_frame(m_session, dpy_time, empty);
		throw;
	}
	release();
	if (mExitRequested) {
		return false;
	}
	layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
	layer.space = m_appSpace;
	layer.viewCount = (uint32_t)layerViews.size();
	layer.views = layerViews.data();

	return true;
}

#endif
