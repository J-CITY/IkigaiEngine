#pragma once
#ifdef USE_EDITOR
#include <memory>
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
class SpineShowcase {
public:
	bool draw(SCENE_SYSTEM::Scene& scene, bool inspectorOpen);
	const char* studioActor() const;
	bool clean() const {
		return mClean;
	}

private:
	enum class Mode { Studio, Turntable, Gaze, Breakdown, Ensemble };
	int mModel = 0;
	int mFocus = -1;
	Mode mMode = Mode::Studio;
	std::weak_ptr<void> mScene;
	float mOrbit = 0.f;
	float mTilt = 0.f;
	bool mSpin = false;
	bool mPause = false;
	bool mClean = false;
	bool mLabels = true;
	bool mCameraDirty = false;
};
}
#endif
