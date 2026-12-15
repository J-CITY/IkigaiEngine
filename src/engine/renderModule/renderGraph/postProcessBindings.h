#pragma once
#include "mathModule/math.h"
#include <memory>
#include <vector>
namespace IKIGAI::ECS {
struct ColorLut;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::RENDER {
struct PipelineStage;
class Renderer;
class TextureInterface;
class PostProcessBindings {
public:
	void resolve(PipelineStage& stage);
	void update(SCENE_SYSTEM::Scene& scene, const MATH::Vector3f& eye, Renderer& renderer, const std::shared_ptr<TextureInterface>& fallback);
	bool usesCameraHistory(const PipelineStage* stage) const {
		return stage == mExposure;
	}

private:
	struct CachedLut {
		std::weak_ptr<const ECS::ColorLut> source {};
		std::shared_ptr<TextureInterface> texture {};
	};
	std::shared_ptr<TextureInterface> texture(Renderer& renderer, const std::shared_ptr<const ECS::ColorLut>& source);
	std::vector<CachedLut> mTextures {};
	PipelineStage* mExposure = nullptr;
	PipelineStage* mToneMap = nullptr;
	PipelineStage* mGrade = nullptr;
};
}
