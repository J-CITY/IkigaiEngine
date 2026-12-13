#pragma once

#ifdef USE_EDITOR
#include <memory>
#include <string>
#include <vector>
namespace IKIGAI::RENDER::SPINE {
class SpineController;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
inline constexpr char SponzaLightShaftsPath[] = "/scenes/sponza-light-shafts.json";
inline constexpr char ScreenProbeRoomPath[] = "/scenes/screen-probe-room.json";
inline constexpr char VirtualGeometryGalleryPath[] = "/scenes/virtual-geometry-gallery.json";
inline constexpr char FurRabbitPath[] = "/scenes/fur-rabbit.json";
inline constexpr char Cloth2DPath[] = "/scenes/physics2d-cloth-wind.json";
inline constexpr char Cloth3DPath[] = "/scenes/physics3d-cloth.json";
inline constexpr char SoftBodyPath[] = "/scenes/physics3d-soft.json";
inline constexpr char ParticleEventPath[] = "/scenes/particle-events-demo.json";
inline constexpr char VfxDemoPath[] = "/scenes/vfx-demo.json";
inline constexpr char DirectionalSpritePath[] = "/scenes/directional-sprite.json";
inline constexpr char LayeredSpinePath[] = "/scenes/layered-spine.json";
inline constexpr char SpineboyMixerPath[] = "/scenes/spineboy-mixer.json";
inline constexpr char SpineboyGraphPath[] = "/scenes/spineboy-graph.json";
inline constexpr char DirectionalRigPath[] = "/scenes/directional-rig.json";
inline constexpr char DirectionalSpinePath[] = "/scenes/directional-spine.json";

class LayeredSpineControls {
public:
	void draw(SCENE_SYSTEM::Scene& scene, bool directionalRig, bool inspectorOpen, const char* actorName = "Actor");

private:
	struct Clip {
		std::string name;
		std::vector<std::string> views;
	};
	std::weak_ptr<RENDER::SPINE::SpineController> mController;
	std::vector<Clip> mClips;
	int mClip = 0;
	int mView = 0;
	int mBone = 1;
	float mRotation = 0.f;
	bool mPaused = false;
	float mDisplayWidth = 0.f;
	float mDisplayHeight = 0.f;
	bool mInspectorOpen = false;
};

class ScreenProbeRoomControls {
public:
	void reset();
	void draw(SCENE_SYSTEM::Scene& scene);

private:
	bool mIndirect = true;
};

void DrawVirtualGeometryGallery(SCENE_SYSTEM::Scene& scene);
void DrawFurRabbit(SCENE_SYSTEM::Scene& scene);
void DrawClothWind(SCENE_SYSTEM::Scene& scene, bool planar);
void DrawSoftBodyDemo();
void DrawParticleEvents(SCENE_SYSTEM::Scene& scene);
void DrawDirectionalSprite(SCENE_SYSTEM::Scene& scene);
}
#endif
