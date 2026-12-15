#pragma once
#ifdef OCULUS
#include "util_oxr.h"

namespace IKIGAI::WINDOW {
struct HandAim {
	XrPosef pose {};
	bool valid = false;
	bool pinching = false;
};

class QuestFeatures {
public:
	XrInstance createInstance(void* vm, void* activity, bool requestFoveation);
	void initialize(XrInstance instance, XrSystemId system, XrSession session);
	void updateHands(XrSpace base, XrTime time);
	const HandAim& handAim(bool right) const {
		return mHandAims[right];
	}
	bool handMenuPressed() const {
		return mMenuPressed;
	}
	bool applyFoveation(XrFoveationLevelFB level, const std::vector<viewsurface_t>& views);
	bool passthroughSupported() const {
		return mSupported;
	}
	bool foveationSupported() const {
		return mFoveation;
	}
	bool active() const {
		return mActive;
	}
	bool setActive(bool enabled);
	void shutdown();
	XrCompositionLayerPassthroughFB composition() const;

private:
	void initializeHands(XrInstance instance, XrSystemId system);
	bool mHandExtensions = false;
	std::array<XrHandTrackerEXT, 2> mTrackers {};
	std::array<HandAim, 2> mHandAims {};
	bool mMenuDown = false;
	bool mMenuPressed = false;
	PFN_xrLocateHandJointsEXT mLocateJoints = nullptr;
	PFN_xrDestroyHandTrackerEXT mDestroyTracker = nullptr;
	XrSession mSession = XR_NULL_HANDLE;
	XrPassthroughFB mPassthrough = XR_NULL_HANDLE;
	XrPassthroughLayerFB mLayer = XR_NULL_HANDLE;
	bool mSupported = false;
	bool mActive = false;
	bool mFoveation = false;
	PFN_xrCreateFoveationProfileFB mCreateProfile = nullptr;
	PFN_xrDestroyFoveationProfileFB mDestroyProfile = nullptr;
	PFN_xrUpdateSwapchainFB mUpdateSwapchain = nullptr;
	PFN_xrCreatePassthroughFB mCreate = nullptr;
	PFN_xrDestroyPassthroughFB mDestroy = nullptr;
	PFN_xrCreatePassthroughLayerFB mCreateLayer = nullptr;
	PFN_xrDestroyPassthroughLayerFB mDestroyLayer = nullptr;
	PFN_xrPassthroughStartFB mStart = nullptr;
	PFN_xrPassthroughPauseFB mPause = nullptr;
	PFN_xrPassthroughLayerResumeFB mResumeLayer = nullptr;
	PFN_xrPassthroughLayerPauseFB mPauseLayer = nullptr;
};
}
#endif
