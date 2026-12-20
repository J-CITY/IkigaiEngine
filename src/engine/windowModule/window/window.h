#pragma once
#include "haptics.h"
#include "windowModule/inputManager/gamepad/gamepad.h"
#include <cstdint>
#include <functional>
#include <mathModule/math.h>
#include <memory>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <utilsModule/event.h>
#include <vector>
#ifdef OCULUS
#include "questFeatures.h"
#include "util_oxr.h"
#include <android/input.h>
#endif

union SDL_Event;
struct SDL_Window;

namespace IKIGAI::WINDOW {

enum class WindowSurfaceKind { Native, OpenGL, Vulkan, Metal };

struct WindowSettings {
	bool isFullscreen = false;
	bool isCursorVisible = true;
	bool isCursorLock = true;
	int depthBits = 24;
	int stencilBits = 8;
	int antialiasingLevel = 4;
	int majorVersion = 4;
	int minorVersion = 3;
	std::string title;
	MATH::Vector2u size = MATH::Vector2u(800, 600);
	int refreshRate = 60;
	WindowSurfaceKind surfaceKind = WindowSurfaceKind::OpenGL;
#ifdef OCULUS
	XrFoveationLevelFB foveation = XR_FOVEATION_LEVEL_NONE_FB;
	bool passthrough = false;
#endif

	template <class Context> constexpr static auto serde(Context& context, WindowSettings& value) {
		using Self = WindowSettings;
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&Self::isFullscreen, "IsFullscreen", default_ { false })
			.field(&Self::isCursorVisible, "IsCursorVisible", default_ { true })
			.field(&Self::isCursorLock, "IsCursorLock", default_ { true })
			.field(&Self::depthBits, "DepthBits", default_ { 24 })
			.field(&Self::stencilBits, "StencilBits", default_ { 8 })
			.field(&Self::antialiasingLevel, "AntialiasingLevel", default_ { 4 })
			.field(&Self::majorVersion, "MajorVersion", default_ { 4 })
			.field(&Self::minorVersion, "MinorVersion", default_ { 3 })
			.field(&Self::title, "Title", default_ { std::string {} })
			.field(&Self::refreshRate, "RefreshRate", default_ { 60 })
			.field(&Self::size, "Size", default_ { MATH::Vector2u(800, 600) });
	}
};

#ifdef USE_SDL
struct TouchFingerEvent {
	enum class Phase { Down, Move, Up, Cancel };
	Phase phase = Phase::Move;
	std::int64_t fingerId = 0;
	float x = 0.0f;
	float y = 0.0f;
	float dx = 0.0f;
	float dy = 0.0f;
};

class Window {
public:
	EVENT::Event<const SDL_Event&> sdlEvent;
	EVENT::Event<int> keyPressedEvent;
	EVENT::Event<int> keyReleasedEvent;
	EVENT::Event<std::string_view> textCommittedEvent;
	EVENT::Event<std::string_view, int> textCompositionEvent;
	EVENT::Event<int> mouseButtonPressedEvent;
	EVENT::Event<int> mouseButtonReleasedEvent;
	EVENT::Event<float, float> mouseMovedEvent;
	EVENT::Event<float, float> mouseWheelEvent;
	EVENT::Event<TouchFingerEvent> touchFingerEvent;

	EVENT::Event<int, INPUT::Gamepad::GAMEPAD_BUTTON> gamepadButtonPressedEvent;
	EVENT::Event<int, INPUT::Gamepad::GAMEPAD_BUTTON> gamepadButtonReleasedEvent;
	EVENT::Event<int, INPUT::Gamepad::GAMEPAD_AXIS, float> gamepadAxisEvent;
	EVENT::Event<int, INPUT::Gamepad::GAMEPAD_TRIGGER, float> gamepadTriggerEvent;

	EVENT::Event<INPUT::Gamepad> gamepadAddEvent;
	EVENT::Event<int> gamepadRemoveEvent;

	EVENT::Event<> appPauseEvent;
	EVENT::Event<> appResumeEvent;
	EVENT::Event<> beforeModeChangeEvent;

	explicit Window(const WindowSettings& p_windowSettings, bool isMain = true, Window* sharedWindow = nullptr);
	Window() = delete;
	~Window();

	[[nodiscard]] unsigned int getId() const;
	[[nodiscard]] bool getIsMainWindow() const;

	[[nodiscard]] MATH::Vector2i getMousePos() const;
	[[nodiscard]] MATH::Vector2f getMouseEventPosition() const;
	void setSize(unsigned int width, unsigned int height);
	[[nodiscard]] MATH::Vector2u getSize() const;
	[[nodiscard]] MATH::Vector2u getPixelSize() const;
	void setPosition(int x, int y);
	[[nodiscard]] MATH::Vector2i getPosition() const;
	void setTitle(const std::string& title);
	[[nodiscard]] std::string getTitle() const;
	void setDepthBits(int val);
	[[nodiscard]] int getDepathBits() const;
	void setStencilBits(int val);
	[[nodiscard]] int getStencilBits() const;
	void setMajorVersion(int val);
	[[nodiscard]] int getMajorVersion() const;
	void setMinorVersion(int val);
	[[nodiscard]] int getMinorVersion() const;
	void setAntialiasingLevel(int val);
	[[nodiscard]] int getAntialiasingLevel() const;
	void setRefreshRate(int val);
	[[nodiscard]] int getRefreshRate() const;
	void setFullscreen(bool val);
	[[nodiscard]] bool getIsFullscreen() const;
	void toggleFullscreen();

	void hide() const;
	void show() const;
	void focus() const;
	[[nodiscard]] bool hasFocus() const;
	HapticCapabilities hapticCapabilities(HapticTarget target) const;
	HapticResult playHaptic(HapticTarget target, HapticPulse pulse);
	HapticResult playPhoneHaptic(HapticEffect effect);
	HapticResult stopHaptic(HapticTarget target);
	void stopAllHaptics();
	void setHapticStrength(float strength);
	float hapticStrength() const {
		return mHapticStrength;
	}
	bool setTextInputEnabled(bool enabled) const;
	void clearTextComposition() const;

	void pollEvent();
	void draw(const std::function<void()>& beforeSwap = {}) const;
	[[nodiscard]] bool isClosed() const;

	void setCursorVisible(bool isVisible, bool isLock) const;

	std::pair<int, int> getDrawableSize();
	::SDL_Window* getSDLWindow() const;
	void* getGLContext() const;

private:
	float mHapticStrength = 1.f;
	HapticResult sendHaptic(HapticTarget target, HapticPulse pulse);
	[[nodiscard]] WindowSettings& getSetting();

	void create(Window* sharedWindow = nullptr);
	WindowSettings mWindowSettings;
	struct Internal;
	std::unique_ptr<Internal> mContext;
	bool mIsClose = false;
	bool mIsMainWindow = true;
	unsigned int mWindowID = 0;
};

#endif

#ifdef OCULUS
class Window;
class OxrInput;
struct ControllerAim {
	MATH::Vector3f origin {};
	MATH::Vector3f direction {};
	float trigger = 0.f;
	bool valid = false;
	bool optical = false;
	static ControllerAim fromPose(const XrPosef& pose, float trigger, bool optical);
};

struct GuiPointer {
	MATH::Vector3f origin {};
	MATH::Vector3f end {};
	bool visible = false;
	bool hit = false;
	bool consumesTrigger = false;
	bool consumesStick = false;
	bool held = false;
};
struct AndroidAppState {
	ANativeWindow* NativeWindow = nullptr;
	bool Resumed = false;
	Window* window = nullptr;
};

class Window {
	bool renderLayer(XrTime dpy_time, std::vector<XrCompositionLayerProjectionView>& layerViews, XrCompositionLayerProjection& layer,
		const std::function<void()>& submit);

public:
	EVENT::Event<int> keyPressedEvent;
	EVENT::Event<int> keyReleasedEvent;
	EVENT::Event<int> mouseButtonPressedEvent;
	EVENT::Event<int> mouseButtonReleasedEvent;
	EVENT::Event<float, float> mouseMovedEvent;

	EVENT::Event<int, INPUT::Gamepad::GAMEPAD_BUTTON> gamepadButtonPressedEvent;
	EVENT::Event<int, INPUT::Gamepad::GAMEPAD_BUTTON> gamepadButtonReleasedEvent;
	EVENT::Event<int, INPUT::Gamepad::GAMEPAD_AXIS, float> gamepadAxisEvent;
	EVENT::Event<int, INPUT::Gamepad::GAMEPAD_TRIGGER, float> gamepadTriggerEvent;

	EVENT::Event<INPUT::Gamepad> gamepadAddEvent;
	EVENT::Event<int> gamepadRemoveEvent;

	explicit Window(const WindowSettings& p_windowSettings, android_app* app);
	void init();
#ifdef XR_USE_GRAPHICS_API_VULKAN
	uint32_t vulkanApiVersion(uint32_t available) const;
	VkInstance createVulkanInstance(const VkInstanceCreateInfo& info) const;
	VkPhysicalDevice vulkanPhysicalDevice(VkInstance instance) const;
	VkDevice createVulkanDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo& info) const;
	bool bindVulkan(const XrGraphicsBindingVulkan2KHR& binding, bool densityMaps, bool multiview);
	const XrView* secondView() const {
		return mMultiview ? &mSecondView : nullptr;
	}
	void unbindVulkan();
#endif

	Window() = delete;
	~Window();

	[[nodiscard]] unsigned int getId() const {
		return 1;
	}
	[[nodiscard]] bool getIsMainWindow() const {
		return true;
	}
	[[nodiscard]] MATH::Vector2i getMousePos() const {
		return {};
	}
	void setSize(unsigned int width, unsigned int height);
	MATH::Vector2u getSize() const;
	[[nodiscard]] MATH::Vector2u getPixelSize() const;

	[[nodiscard]] bool getIsFullscreen() const {
		return true;
	};
	void toggleFullscreen() { };

	void pollEvent();

	void preUpdate();
	void update(
		std::function<void(XrCompositionLayerProjectionView& layerView, render_target_t& rtarget, XrPosef& stagePose, uint32_t viewID)> renderCb,
		const std::function<void()>& submit);
	void draw() const;
	[[nodiscard]] bool isClosed() const;
	[[nodiscard]] bool hasFocus() const;
	HapticCapabilities hapticCapabilities(HapticTarget target) const;
	HapticResult playHaptic(HapticTarget target, HapticPulse pulse);
	HapticResult playPhoneHaptic(HapticEffect effect);
	HapticResult stopHaptic(HapticTarget target);
	void stopAllHaptics();
	void setHapticStrength(float strength);
	float hapticStrength() const {
		return mHapticStrength;
	}
	void setCursorVisible(bool isVisible, bool isLock) const;
	XrSession getXrSession() const {
		return m_session;
	}
	XrInstance getXrInstance() const {
		return m_instance;
	}
	int32_t onAndroidInput(AInputEvent* event);
	ControllerAim controllerAim(bool right) const;
	ControllerAim guiAim(bool right) const;
	bool handMenuPressed() const {
		return mFeatures.handMenuPressed();
	}
	GuiPointer& guiPointer(bool right) {
		return mGuiPointers[right];
	}
	void setGuiModal(bool modal) {
		mBlockActions = modal || mGuiModal;
		mGuiModal = modal;
	}
	bool blocksActions() const {
		return mBlockActions;
	}
	bool guiModal() const {
		return mGuiModal;
	}
	bool setPassthrough(bool enabled);
	bool menuPlacement(MATH::Vector2f size, MATH::Matrix4f& placement) const;
	bool passthroughSupported() const {
		return mFeatures.passthroughSupported();
	}
	bool passthroughActive() const {
		return mFeatures.active();
	}
	XrFoveationLevelFB foveation() const {
		return mFoveation;
	}

private:
	float mHapticStrength = 1.f;
	HapticResult sendHaptic(HapticTarget target, HapticPulse pulse);
	MATH::Vector2u mSize;

	struct android_app* m_app = nullptr;

	XrInstance m_instance = XR_NULL_HANDLE;
	XrSession m_session = XR_NULL_HANDLE;
	XrSpace m_appSpace = XR_NULL_HANDLE;
	XrSpace mViewSpace = XR_NULL_HANDLE;
	XrTime mDisplayTime = 0;
	bool mFrameStarted = false;
	bool mShouldRender = false;
	XrSpace m_stageSpace = XR_NULL_HANDLE;
	XrSystemId m_systemId = XR_NULL_SYSTEM_ID;
	std::vector<viewsurface_t> m_viewSurface;
	bool mMultiview = false;
	XrView mSecondView { XR_TYPE_VIEW };

	AndroidAppState appState;

	std::function<void(XrCompositionLayerProjectionView& layerView, render_target_t& rtarget, XrPosef& stagePose, uint32_t viewID)> m_RenderCb;
	QuestFeatures mFeatures;
	XrFoveationLevelFB mFoveation = XR_FOVEATION_LEVEL_NONE_FB;
	bool mWantPassthrough = false;
	bool mExitRequested = false;
	bool mFocused = false;
	GuiPointer mGuiPointers[2] {};
	bool mGuiModal = false;
	bool mBlockActions = false;
	bool mEglReady = false;
	void shutdownXr();
	void initializeSession(const void* binding, bool foveation);
	std::unique_ptr<OxrInput> mOxrInput;
};
#endif
}
