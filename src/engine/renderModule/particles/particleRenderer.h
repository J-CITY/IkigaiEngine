#pragma once
#include "mathModule/math.h"
#include "renderModule/backends/interface/renderEnums.h"
#include <memory>
#include <vector>
namespace IKIGAI::ECS {
class Object;
class EnvironmentComponent;
class GpuParticleSystem3DComponent;
}
namespace IKIGAI::PARTICLES {
template <int D> class Runtime;
}
namespace IKIGAI::RESOURCES {
struct ParticleAsset;
struct ParticleMesh;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ENVIRONMENT {
struct GpuState;
}
namespace IKIGAI::RENDER {
class Renderer;
class FrameBufferInterface;
class UniformBufferInterface;
struct LightOGL;
class TextureInterface;
class MaterialInterface;
class MeshInterface;
class ParticleRenderer {
public:
	template <int D>
	void drawPreview(const PARTICLES::Runtime<D>& runtime, const RESOURCES::ParticleAsset& asset, Renderer& renderer, const MATH::Matrix4f& transform,
		const MATH::Matrix4f& view, const MATH::Matrix4f& projection);
	struct Statistics {
		size_t particles = 0, draws = 0, uploadBytes = 0;
	};
	Statistics statistics() const {
		return mStatistics;
	}
	static void prepareGpuBursts(SCENE_SYSTEM::Scene& scene, Renderer& renderer);
	void drawScreen(ECS::Object& object, Renderer& renderer, const MATH::Matrix4f& projection, const Scissor& clip, bool clipped,
		const MATH::Matrix4f& correction);
	struct WorldInputs {
		const std::shared_ptr<FrameBufferInterface>& target;
		const std::shared_ptr<MeshInterface>& fullscreen;
		const std::shared_ptr<UniformBufferInterface>& engine;
		const std::shared_ptr<UniformBufferInterface>& frame;
		const std::vector<LightOGL>& lights;
		const ENVIRONMENT::GpuState& environment;
	};
	void drawWorld(
		SCENE_SYSTEM::Scene& scene, Renderer& renderer, const MATH::Matrix4f& view, const MATH::Matrix4f& projection, const WorldInputs& world);
	void drawWeather(ECS::EnvironmentComponent& environment, Renderer& renderer, const MATH::Matrix4f& view, const MATH::Matrix4f& projection,
		std::shared_ptr<TextureInterface> fallback, std::shared_ptr<TextureInterface> sceneDepth);

private:
	struct WorldView;
	std::shared_ptr<FrameBufferInterface> mDepthCopy = {};
	std::shared_ptr<FrameBufferInterface> mColorCopy = {};
	std::shared_ptr<MaterialInterface> mCopyMaterial = {};
	std::shared_ptr<MaterialInterface> mSurfaceMaterial = {};
	std::shared_ptr<MaterialInterface> mWeatherMaterial = {};
	struct Instance {
		MATH::Vector3f origin, right, up;
		MATH::Vector4f color, uv;
		MATH::Vector2f pivot;
		MATH::Vector3f forward;
	};
	struct Item {
		Instance instance;
		ECS::GpuParticleSystem3DComponent* gpuComponent = nullptr;
		std::shared_ptr<TextureInterface> texture;
		std::shared_ptr<MaterialInterface> material;
		std::shared_ptr<const RESOURCES::ParticleMesh> mesh;
		int layer = 0, order = 0;
		float depth = 0;
		float softDistance = 0;
		float distortion = 0;
		int blend = 0;
		bool depthTest = false;
	};
	Statistics mStatistics;
	template <int D, class C>
	void gather(const C& component, std::vector<Item>& items, bool screen, MATH::Matrix4f transform, MATH::Matrix4f view,
		const MATH::Matrix4f& correction = MATH::Matrix4f::Identity, WorldView* world = nullptr);
	void capture(Renderer& renderer, const WorldInputs& world, const std::shared_ptr<TextureInterface>& source, bool depth);
	void draw(std::vector<Item>& items, Renderer& renderer, const MATH::Matrix4f& projection, const Scissor& clip, bool clipped,
		std::shared_ptr<TextureInterface> sceneDepth = {}, const MATH::Matrix4f& view = MATH::Matrix4f::Identity, const WorldView* frame = nullptr);
};
}
