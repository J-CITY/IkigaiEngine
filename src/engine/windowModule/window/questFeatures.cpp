#ifdef OCULUS
#include "questFeatures.h"
#include <algorithm>
#include <string_view>
#include <utility>

namespace IKIGAI::WINDOW {
namespace {
	template <class Function> bool loadFunction(XrInstance instance, const char* name, Function& fn) {
		PFN_xrVoidFunction address = nullptr;
		if (XR_FAILED(xrGetInstanceProcAddr(instance, name, &address)) || !address) {
			return false;
		}
		fn = reinterpret_cast<Function>(address);
		return true;
	}
}

XrInstance QuestFeatures::createInstance(void* vm, void* activity, bool requestFoveation) {
	uint32_t count = 0;
	std::vector<XrExtensionProperties> properties;
	if (XR_SUCCEEDED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr))) {
		properties.resize(count, { XR_TYPE_EXTENSION_PROPERTIES });
		if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, count, &count, properties.data()))) {
			properties.clear();
		}
	}
	auto has = [&](std::string_view name) {
		return std::any_of(properties.begin(), properties.end(), [&](const auto& prop) { return name == prop.extensionName; });
	};
	mSupported = has(XR_FB_PASSTHROUGH_EXTENSION_NAME);
	const std::array ffr = { XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME, XR_FB_FOVEATION_EXTENSION_NAME, XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME
#ifdef XR_USE_GRAPHICS_API_VULKAN
		,
		XR_FB_FOVEATION_VULKAN_EXTENSION_NAME, XR_FB_SWAPCHAIN_UPDATE_STATE_VULKAN_EXTENSION_NAME
#endif
	};
	mFoveation = requestFoveation && std::all_of(ffr.begin(), ffr.end(), has);
	std::vector<const char*> extensions;
	if (mSupported) {
		extensions.push_back(XR_FB_PASSTHROUGH_EXTENSION_NAME);
	}
	if (mFoveation) {
		extensions.insert(extensions.end(), ffr.begin(), ffr.end());
	}
	const std::array hands = { XR_EXT_HAND_TRACKING_EXTENSION_NAME, XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME };
	mHandExtensions = std::all_of(hands.begin(), hands.end(), has);
#if !defined(USE_OXR_HANDTRACK)
	if (mHandExtensions) {
		extensions.insert(extensions.end(), hands.begin(), hands.end());
	}
#endif
	auto instance = oxr_create_instance(vm, activity, extensions);
#if !defined(USE_OXR_HANDTRACK)
	if (!instance && mHandExtensions) {
		LOGW("Hand extensions rejected, retrying with controllers");
		mHandExtensions = false;
		extensions.resize(extensions.size() - hands.size());
		instance = oxr_create_instance(vm, activity, extensions);
	}
#endif
	if (!instance && !extensions.empty()) {
		LOGW("Optional OpenXR extensions rejected, retrying base VR");
		mSupported = false;
		mFoveation = false;
		instance = oxr_create_instance(vm, activity, {});
	}
	return instance;
}

void QuestFeatures::initialize(XrInstance instance, XrSystemId system, XrSession session) {
	mSession = session;
	if (mHandExtensions) {
		initializeHands(instance, system);
	}
	auto load = [instance](const char* name, auto& fn) { return loadFunction(instance, name, fn); };
	mFoveation = mFoveation && load("xrCreateFoveationProfileFB", mCreateProfile) && load("xrDestroyFoveationProfileFB", mDestroyProfile)
		&& load("xrUpdateSwapchainFB", mUpdateSwapchain);
	XrSystemPassthroughPropertiesFB passthrough { XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES_FB };
	XrSystemProperties properties { XR_TYPE_SYSTEM_PROPERTIES };
	properties.next = &passthrough;
	mSupported = mSupported && XR_SUCCEEDED(xrGetSystemProperties(instance, system, &properties)) && passthrough.supportsPassthrough
		&& load("xrCreatePassthroughFB", mCreate) && load("xrDestroyPassthroughFB", mDestroy) && load("xrCreatePassthroughLayerFB", mCreateLayer)
		&& load("xrDestroyPassthroughLayerFB", mDestroyLayer) && load("xrPassthroughStartFB", mStart) && load("xrPassthroughPauseFB", mPause)
		&& load("xrPassthroughLayerResumeFB", mResumeLayer) && load("xrPassthroughLayerPauseFB", mPauseLayer);
	LOGI("OpenXR passthrough available: %d, FFR enabled extensions: %d", mSupported, mFoveation);
}

void QuestFeatures::initializeHands(XrInstance instance, XrSystemId system) {
	XrSystemHandTrackingPropertiesEXT tracking { XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT };
	XrSystemProperties properties { XR_TYPE_SYSTEM_PROPERTIES };
	properties.next = &tracking;
	PFN_xrCreateHandTrackerEXT createTracker = nullptr;
	if (XR_FAILED(xrGetSystemProperties(instance, system, &properties)) || !tracking.supportsHandTracking
		|| !loadFunction(instance, "xrCreateHandTrackerEXT", createTracker) || !loadFunction(instance, "xrDestroyHandTrackerEXT", mDestroyTracker)
		|| !loadFunction(instance, "xrLocateHandJointsEXT", mLocateJoints)) {
		LOGW("Hand tracking unavailable, using controllers");
		return;
	}
	for (size_t index = 0; index < mTrackers.size(); ++index) {
		XrHandTrackerCreateInfoEXT info { XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT };
		info.hand = index == 0 ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
		info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
		XrHandTrackerEXT tracker = XR_NULL_HANDLE;
		if (XR_SUCCEEDED(createTracker(mSession, &info, &tracker))) {
			mTrackers[index] = tracker;
		}
		else {
			LOGW("Cannot create hand tracker %d", int(info.hand));
		}
	}
}

void QuestFeatures::updateHands(XrSpace base, XrTime time) {
	mHandAims = {};
	bool menuDown = false;
	for (size_t index = 0; index < mTrackers.size(); ++index) {
		if (!mTrackers[index] || !base || time <= 0) {
			continue;
		}
		XrHandJointsLocateInfoEXT info { XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT };
		info.baseSpace = base;
		info.time = time;
		std::array<XrHandJointLocationEXT, XR_HAND_JOINT_COUNT_EXT> joints {};
		XrHandTrackingAimStateFB aim { XR_TYPE_HAND_TRACKING_AIM_STATE_FB };
		XrHandJointLocationsEXT locations { XR_TYPE_HAND_JOINT_LOCATIONS_EXT };
		locations.next = &aim;
		locations.jointCount = joints.size();
		locations.jointLocations = joints.data();
		if (XR_FAILED(mLocateJoints(mTrackers[index], &info, &locations)) || !locations.isActive) {
			continue;
		}
		// The runtime chooses the menu hand. A system gesture must never also click a widget.
		const bool menu = (aim.status & XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB) != 0;
		menuDown |= menu;
		if (menu || (aim.status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB) || !(aim.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB)) {
			continue;
		}
		mHandAims[index] = { aim.aimPose, true, (aim.status & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB) != 0 };
	}
	mMenuPressed = menuDown && !mMenuDown;
	mMenuDown = menuDown;
}

bool QuestFeatures::applyFoveation(XrFoveationLevelFB level, const std::vector<viewsurface_t>& views) {
	if (!mFoveation || views.empty()) {
		return false;
	}
	XrFoveationLevelProfileCreateInfoFB settings { XR_TYPE_FOVEATION_LEVEL_PROFILE_CREATE_INFO_FB };
	settings.level = level;
	settings.dynamic = XR_FOVEATION_DYNAMIC_DISABLED_FB;
	XrFoveationProfileCreateInfoFB info { XR_TYPE_FOVEATION_PROFILE_CREATE_INFO_FB };
	info.next = &settings;
	XrFoveationProfileFB profile = XR_NULL_HANDLE;
	if (XR_FAILED(mCreateProfile(mSession, &info, &profile))) {
		return false;
	}
	XrSwapchainStateFoveationFB state { XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB };
	state.profile = profile;
	const bool applied = std::all_of(views.begin(), views.end(), [&](const auto& view) {
		return XR_SUCCEEDED(mUpdateSwapchain(view.swapchain, reinterpret_cast<const XrSwapchainStateBaseHeaderFB*>(&state)));
	});
	mDestroyProfile(profile);
	return applied;
}

bool QuestFeatures::setActive(bool enabled) {
	if (enabled == mActive) {
		return true;
	}
	if (!mSupported) {
		return false;
	}
	if (!enabled) {
		mActive = false;
		const auto layer = mPauseLayer(mLayer);
		const auto service = mPause(mPassthrough);
		return XR_SUCCEEDED(layer) && XR_SUCCEEDED(service);
	}
	if (!mPassthrough) {
		XrPassthroughCreateInfoFB info { XR_TYPE_PASSTHROUGH_CREATE_INFO_FB };
		if (XR_FAILED(mCreate(mSession, &info, &mPassthrough))) {
			return false;
		}
	}
	if (!mLayer) {
		XrPassthroughLayerCreateInfoFB info { XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB };
		info.passthrough = mPassthrough;
		info.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
		if (XR_FAILED(mCreateLayer(mSession, &info, &mLayer))) {
			return false;
		}
	}
	if (XR_FAILED(mStart(mPassthrough))) {
		return false;
	}
	if (XR_FAILED(mResumeLayer(mLayer))) {
		mPause(mPassthrough);
		return false;
	}
	mActive = true;
	return true;
}

XrCompositionLayerPassthroughFB QuestFeatures::composition() const {
	XrCompositionLayerPassthroughFB layer { XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB };
	layer.layerHandle = mLayer;
	return layer;
}

void QuestFeatures::shutdown() {
	for (auto& tracker : mTrackers) {
		if (tracker) {
			mDestroyTracker(std::exchange(tracker, XR_NULL_HANDLE));
		}
	}
	updateHands(XR_NULL_HANDLE, 0);
	setActive(false);
	if (mLayer) {
		mDestroyLayer(mLayer);
	}
	if (mPassthrough) {
		mDestroy(mPassthrough);
	}
	mLayer = XR_NULL_HANDLE;
	mPassthrough = XR_NULL_HANDLE;
}
}
#endif
