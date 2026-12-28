#include "gameRenderer.h"
#include "coreModule/ecs/components/facialAnimationComponent.h"
#include "coreModule/ecs/components/nineSliceComponent.h"
#include "coreModule/ecs/systems/environmentSystem.h"
#include "diagnostics/renderStatistics.h"
#include "environmentModule/surfaceWeather.h"
#include "frustum.h"
#include "gpuScene.h"
#include "gpuSceneMaterials.h"
#include "hairRenderer.h"
#include "indirectLighting/temporalDenoiseStage.h"
#include "instanceBatch.h"
#include "particles/particleRenderer.h"
#include "profilerModule/profiler.h"
#include "profilerModule/profilerSpy.h"
#include "renderGraph/computeStage.h"
#include "renderGraph/pipelinePreparation.h"
#include "renderGraph/screenProbeStage.h"
#include "renderModule/virtualGeometry/virtualGeometryRenderer.h"
#include "renderModule/virtualGeometry/virtualMeshAsset.h"
#include "renderer2D.h"
#include "traceModule/trace.h"
#include "utilsModule/time/loadTimer.h"
#include "virtualGeometry/virtualGeometryPostStage.h"
#include "virtualGeometry/virtualGeometryScene.h"
#if USE_PHYSICS_3D
#include "physics/deformableRenderer.h"
#endif
#include "captureModule/screenshot.h"
#include "profilerModule/profiler.h"

#include "backends/interface/frameBufferInterface.h"
#include "resourceModule/serviceManager.h"
#include <renderModule/backends/graphicsWrapper.hpp>

#include "resourceModule/materialManager.h"
#include "resourceModule/shaderManager.h"
#include "resourceModule/textureManager.h"
#include "sceneModule/scene.h"

#include "backends/interface/indexBufferInterface.h"
#include "backends/interface/uniformTypes.h"
#include "backends/interface/vertexBufferInterface.h"
#include "renderModule/backends/interface/storageBufferInterface.h"
#include "renderModule/backends/interface/uniformBufferInterface.h"

#include "backends/driverFactory.h"
#include "backends/meshFactory.h"
#include "coreModule/ecs/components/directionalSpriteAnimationComponent.h"
#include "coreModule/ecs/components/directionalSpriteComponent.h"
#include "coreModule/ecs/components/spineDirectionalComponent.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "coreModule/gui/components/vectorComponents.h"
#include "guiClipMesh.h"
#include "guiModule/font.h"
#include "guiModule/guiGeometry.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/light.h"
#include "renderModule/render.h"
#include "renderModule/vectorGraphics/vectorRenderer.h"
#include "resourceModule/jsonLoader.h"
#include "skeletalModule/animationOffset.h"
#include "skeletalModule/animationTransform.h"
#include "skeletalModule/iAnimationPlayable.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/time/time.h"
#include "windowModule/window/window.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <magic_enum.hpp>
#include <numbers>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

#ifdef OCULUS
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/object.h"
#include "util_matrix.h"
#include "xr_linear.h"
#endif

namespace IKIGAI::RENDER {
std::shared_ptr<RayTracingProgram> LoadRayTracingProgram(Renderer&, const std::string&);

namespace {
	class RenderFrameRecorder {
	public:
		RenderFrameRecorder(
			const RenderGraphPipeline& pipeline, uint64_t frame, uint64_t revision, const std::string& scene, PresentationMode presentation) {
			Snapshot = std::make_shared<RenderPassInspectionSnapshot>();
			Snapshot->Frame = frame;
			Snapshot->PipelineRevision = revision;
			Snapshot->Pipeline = pipeline.mPipelineAsset.empty() ? pipeline.mDescriptor.Name : pipeline.mPipelineAsset;
			Snapshot->Scene = scene;
			Snapshot->Backend = magic_enum::enum_name(DriverInterface::settings.backend);
			Snapshot->ExplicitGraph = pipeline.mDescriptor.Graph.Enabled;
			Snapshot->EditorViewport = presentation == PresentationMode::EditorViewport;
			const auto add = [&](const PipelineStage& stage, const std::string& group) -> RenderPassSnapshot& {
				mPassIndices.emplace(&stage, Snapshot->Passes.size());
				auto& pass = Snapshot->Passes.emplace_back();
				pass.Name = stage.mName;
				pass.Group = group;
				pass.Content = stage.mDrawContent;
				const auto& descriptor = stage.mDescriptor;
				const auto addOutput = [&](const std::string& name) {
					if (!name.empty() && std::ranges::find(pass.Outputs, name) == pass.Outputs.end()) {
						pass.Outputs.push_back(name);
					}
				};
				for (const auto& output : descriptor.Writes) {
					addOutput(output);
				}
				for (const auto& use : descriptor.ResourceUses) {
					if (GRAPH::IsWrite(use.Mode)) {
						addOutput(use.Resource);
					}
				}
				for (const auto& [output, input] : descriptor.Bypass) {
					addOutput(output);
				}
				const auto& frames = pipeline.mDescriptor.FrameBuffers;
				const auto framebuffer = std::ranges::find(frames, descriptor.FrameBuffer, &RenderGraphPipeline::FrameDesc::Name);
				if (framebuffer != frames.end()) {
					for (const auto& name : framebuffer->Textures) {
						addOutput(name);
					}
					addOutput(framebuffer->Depth);
				}
				else if (descriptor.FrameBuffer.empty() && stage.mDrawContent != DrawContent::COMPUTE && stage.mDrawContent != DrawContent::RAY_TRACE
					&& stage.mDrawContent != DrawContent::LIGHT_ACCUMULATION && stage.mDrawContent != DrawContent::FRAME_GENERATION) {
					pass.PresentationOutput = true;
				}
				addOutput(descriptor.Compute.MipChain.Texture);
				if (stage.mDrawContent == DrawContent::UPSCALE) {
					if (const auto output = descriptor.Bindings.find("Output"); output != descriptor.Bindings.end()) {
						addOutput(output->second);
						pass.PresentationOutput = false;
					}
				}
				return pass;
			};
			for (const auto& stage : pipeline.mStartStages) {
				add(*stage, "StartStages");
			}
			const auto& plan = pipeline.mGraphPlan;
			for (size_t order = 0; order < plan.Schedule.size(); ++order) {
				const auto& scheduled = plan.Schedule[order];
				auto& pass = add(*pipeline.mStageIndex[scheduled.Id], "Stages");
				pass.GraphPass = scheduled.Id;
				pass.ScheduleIndex = order;
				pass.PlannedQueue = scheduled.ExecutionQueue;
				pass.WaitForCompute = scheduled.WaitForCompute;
				for (const auto& barrier : scheduled.Barriers) {
					pass.BarrierResources.push_back(plan.ResourceNames.at(barrier.Resource));
				}
			}
			for (auto id : plan.Culled) {
				auto& pass = add(*pipeline.mStageIndex[id], "Stages");
				pass.GraphPass = id;
				pass.Culled = true;
			}
			for (const auto& [name, light] : pipeline.mLightPasses) {
				const auto addGroup = [&](const RenderGraphPipeline::StagesArr& stages, const char* phase) {
					for (const auto& stage : stages) {
						add(*stage, name + "/" + phase);
					}
				};
				addGroup(light.InitStages, "Init");
				addGroup(light.PrepareStages, "Prepare");
				addGroup(light.CaptureStages, "Capture");
				addGroup(light.ResolveStages, "Resolve");
			}
		}
		size_t record(const PipelineStage& stage, GRAPH::Queue queue, PassExecutionStatus status, const char* detail = "") {
			const auto index = Snapshot->Events.size();
			Snapshot->Events.push_back({ mPassIndices.at(&stage), status, queue, detail });
			return index;
		}
		void skip(size_t index, const char* detail) {
			auto& event = Snapshot->Events.at(index);
			event.Status = PassExecutionStatus::Skipped;
			event.Detail = detail;
		}
		std::shared_ptr<RenderPassInspectionSnapshot> Snapshot;

	private:
		std::map<const PipelineStage*, size_t> mPassIndices;
	};

	void updateTextureStreaming(const std::vector<RenderChunk>& chunks, const MATH::Matrix4f& viewProjection, float projectionPixels) {
		auto& streaming = RESOURCES::ServiceManager::Get<RESOURCES::TextureLoader>().streaming();
		if (streaming.empty()) {
			return;
		}
		// Group after visibility extraction and before instancing. Use the largest
		// projected sphere sharing each material, including explicit instances.
		std::map<const MaterialInterface*, float> diameters;
		const auto collect = [&](const auto& queue) {
			for (const auto& [distance, drawable] : queue) {
				if (!drawable.material || !drawable.mesh) {
					continue;
				}
				auto& diameter = diameters[drawable.material.get()];
				const auto& sphere = drawable.mesh->getBoundingSphere();
				const auto measure = [&](const MATH::Matrix4f& world) {
					const auto center = world * MATH::Vector4f(sphere.position, 1.f);
					const float depth = (viewProjection * center).w;
					if (depth <= 0) {
						return;
					}
					const auto* matrix = world.getData();
					float scaleSquared = 0;
					for (int column = 0; column < 3; ++column) {
						const MATH::Vector3f axis { matrix[column], matrix[4 + column], matrix[8 + column] };
						scaleSquared = std::max(scaleSquared, axis.dot(axis));
					}
					diameter = std::max(diameter, projectionPixels * sphere.radius * std::sqrt(scaleSquared) / std::max(.001f, depth));
				};
				if (drawable.instances) {
					for (const auto& transform : drawable.instances->transforms()) {
						measure(transform.World);
					}
				}
				else {
					measure(drawable.world);
				}
			}
		};
		for (const auto& chunk : chunks) {
			collect(chunk.opaqueDrawablesForward);
			collect(chunk.opaqueDrawablesDeferred);
			collect(chunk.transparentDrawablesForward);
			collect(chunk.transparentDrawablesDeferred);
		}
		for (const auto& [material, diameter] : diameters) {
			if (const auto shader = material->getShader()) {
				for (const auto& uniform : shader->getReflection().mUniforms) {
					if (uniform.mType == ShaderReflection::UniformType::SAMPLER_2D) {
						const auto* texture = std::get_if<std::shared_ptr<TextureInterface>>(material->findUniform(uniform.mName));
						if (texture && *texture) {
							streaming.request(**texture, diameter);
						}
					}
				}
			}
		}
		streaming.update();
	}

	// Opt-in for opaque passes whose shaders obtain the complete per-object pose
	// and tint from engine_InstanceTransforms. Preserve the nearest draw's order.
	template <typename Submit> void submitOpaque(const OpaqueDrawables& queue, bool batch, const Submit& submit) {
		if (!batch || queue.size() < 2) {
			for (const auto& entry : queue) {
				submit(entry.second);
			}
			return;
		}
		struct Group {
			const Drawable* first = nullptr;
			std::vector<InstanceTransform> transforms {};
		};
		std::map<std::pair<const MeshInterface*, const MaterialInterface*>, Group> groups {};
		const auto eligible = [](const Drawable& d) {
			// A shared draw has a single material UBO, so each atlas region needs its own draw.
			return d.lightmapScaleOffset.x == 0.f && d.mesh && d.material && !d.instances && !d.skeleton && !d.animationPlayable && !d.facialAnimation
				&& !d.mAnimOffset && !d.mAnimLocalTransform && !d.mAnimGlobalTransform && !d.material->isBlendable()
				&& d.material->getGPUInstances() == 1 && d.material->deformation().Mode == DeformationMode::None && d.mesh->morphTargets().empty()
				&& !d.mesh->vertexLayout();
		};
		for (const auto& [distance, d] : queue) {
			if (!eligible(d)) {
				continue;
			}
			auto& group = groups[{ d.mesh.get(), d.material.get() }];
			if (!group.first) {
				group.first = &d;
			}
			else {
				if (group.transforms.empty()) {
					group.transforms.push_back({ group.first->world, group.first->prevWorld, group.first->tint });
				}
				group.transforms.push_back({ d.world, d.prevWorld, d.tint });
			}
		}
		for (const auto& [distance, d] : queue) {
			auto found = groups.find({ d.mesh.get(), d.material.get() });
			if (found == groups.end() || !eligible(d) || found->second.transforms.size() > 20000) {
				submit(d);
				continue;
			}
			auto& group = found->second;
			if (group.first != &d) {
				continue;
			}
			if (group.transforms.empty()) {
				submit(d);
				continue;
			}
			auto instanced = d;
			instanced.instances = std::make_shared<InstanceBatch>(std::move(group.transforms));
			submit(instanced);
		}
	}
#if defined(IKIGAI_USE_GPU_DRIVEN)
	constexpr std::string_view OrdinaryGeometryShader = "/shaders/render/portable/gbuffer.shader";
	constexpr std::string_view OrdinaryEmissiveGeometryShader = "/shaders/render/portable/gbufferEmissive.shader";

	bool SupportsGpuSceneInstancing(const MaterialInterface& material, std::string_view path, std::string_view alternate = {}) {
		const auto shader = material.getShader();
		if (!shader || material.getGPUInstances() != 1 || material.isBlendable()
			|| (shader->mPath != path && (alternate.empty() || shader->mPath != alternate))) {
			return false;
		}
		const auto& uniforms = shader->getReflection().mNameToUniforms;
		return uniforms.contains("engine_InstanceTransforms") && uniforms.contains("engine_InstanceMeta");
	}
#endif

	struct MorphWeightsGpu {
		std::array<int, 4> Meta {};
		std::array<MATH::Vector4f, 16> Current {};
		std::array<MATH::Vector4f, 16> Previous {};
	};
	static_assert(sizeof(MorphWeightsGpu) == 528);

	void setMorphWeight(std::array<MATH::Vector4f, 16>& values, std::size_t index, float weight) {
		auto& vector = values[index / 4];
		switch (index % 4) {
		case 0:
			vector.x = weight;
			break;
		case 1:
			vector.y = weight;
			break;
		case 2:
			vector.z = weight;
			break;
		default:
			vector.w = weight;
			break;
		}
	}
}

GameRenderer::GameRenderer(Renderer& renderer, WINDOW::Window& window, std::function<RenderSceneInput()> sceneInput, bool profileLoading)
	: mContext { &renderer, &window, std::move(sceneInput), profileLoading } {
	Init();
}

VG::VirtualGeometryRenderer& GameRenderer::virtualGeometry() {
	if (!mVirtualGeometry) {
		mVirtualGeometry = std::make_shared<VG::VirtualGeometryRenderer>();
	}
	return *mVirtualGeometry;
}

const VG::VirtualGeometryShadowStatistics& GameRenderer::virtualGeometryShadowStatistics() const {
	return mVirtualGeometryShadows.statistics();
}

void GameRenderer::Init() {
	auto& render = mContext.render;

	mEmptyMaterial = nullptr;
	// mEmptyMaterial = render->createMaterial();
	// ShaderResource shaderRes;
	// mEmptyMaterial->setShader(render->createShader(shaderRes));
	// mEmptyMaterial->set("u_Diffuse", MATH::Vector4(1.f, 0.f, 1.f, 1.f));

#if !defined(IKIGAI_GL_HAS_SSBO)
	mLightSSBO = render->createStorageBuffer(nullptr, MAX_LIGHTS, sizeof(LightOGL));
#else
	mLightSSBO = render->createStorageBuffer(nullptr, 0, 0);
#endif
	TextureResource white {};
	white.width = 1;
	white.height = 1;
	white.channels = 4;
	white.colorData = { 255, 255, 255, 255 };
	white.useMipmap = false;
	mEmptyTexture = render->createTexture(white);
	TextureResource volume;
	volume.texType = TextureType::TEXTURE_3D;
	volume.width = 1;
	volume.height = 1;
	volume.depth = 1;
	volume.channels = 4;
	volume.colorData = { 0, 0, 0, 0 };
	volume.useMipmap = false;
	mEmptyVolume = render->createTexture(volume);

	mEngineUbo = render->createUniformBuffer<EngineUBO>({});
	mEnvironmentUbo = render->createUniformBuffer<ENVIRONMENT::GpuState>({});
	mSurfaceWeatherUbo = render->createUniformBuffer<ENVIRONMENT::SurfaceWeatherGpu>({});
	mInteractionUbo = render->createUniformBuffer<InteractionGpu>({});
	mSurfaceUbo = render->createUniformBuffer<SurfaceGpu>({});
	mInstanceMetaUbo = render->createUniformBuffer<InstanceMetaGpu>({});
	const InstanceTransform emptyInstance;
	mEmptyInstanceBuffer = render->createStorageBuffer(&emptyInstance, 1, sizeof(emptyInstance));
	mBoneUbo = render->createUniformBuffer<BonesUBO>({});
	mMorphUbo = render->createUniformBuffer<MorphWeightsGpu>({});
	const MorphVertexDelta emptyMorph {};
	mEmptyMorphBuffer = render->createStorageBuffer(&emptyMorph, 1, sizeof(emptyMorph));
	mFrameUbo = render->createUniformBuffer<FrameUBO>({});
	if (DriverInterface::settings.backend == RenderSettings::Backend::VULKAN
		|| DriverInterface::settings.backend == RenderSettings::Backend::OPENGL) {
		mDrawFrameUbo = render->createUniformBuffer<FrameUBO>({});
	}
	mShadowUbo = render->createUniformBuffer(ShadowUBO {});
	mShadowPassUbo = render->createUniformBuffer<MATH::Matrix4f>({});
	mPointShadowPassUbo = render->createUniformBuffer<PointShadowPassUBO>({});
	mCurrentShadowUbo = render->createUniformBuffer(CurrentShadowUBO {});
	mFullscreenMesh = CreateMesh({ Vertex({ -1, -1, 0 }, { 0, 0 }), Vertex({ 3, -1, 0 }, { 2, 0 }), Vertex({ -1, 3, 0 }, { 0, 2 }) }, { 0, 1, 2 });

	RenderGraphPipeline::Descriptor desc;

	PipelineStage::Descriptor stageDesc;
	stageDesc.Draw = DrawContent::FORWARD;
	stageDesc.Name = "Forward";
	desc.Stages.push_back(stageDesc);

	if (!DriverInterface::settings.pipeline.empty()) {
		auto loaded = UTILS::FromJson<RenderGraphPipeline::Descriptor>(DriverInterface::settings.pipeline);
		if (loaded.isErr()) {
			throw std::runtime_error("Render pipeline: " + loaded.unwrapErr().text);
		}
		desc = loaded.unwrap();
	}
	std::cout << "Render pipeline: " << DriverInterface::settings.pipeline << "; stages=" << desc.Stages.size() << std::endl;
	setPipeline(std::make_unique<RenderGraphPipeline>(desc, *render, DriverInterface::settings.pipeline));
	mStartupPipelineAsset = mActivePipelineAsset = DriverInterface::settings.pipeline;
}

void GameRenderer::setPresentationMode(PresentationMode mode, MATH::Vector2i viewportSize) {
	viewportSize.x = std::max(1, viewportSize.x);
	viewportSize.y = std::max(1, viewportSize.y);
	if (mode != mPresentationMode || (mode == PresentationMode::EditorViewport && viewportSize != mPresentationSize)) {
		resetTemporalHistory(HistoryReason::CameraCut);
	}
	mPresentationMode = mode;
	mPresentationSize = viewportSize;
}

std::shared_ptr<TextureInterface> GameRenderer::getEditorViewportTexture() const {
	return mEditorViewportTexture;
}

MATH::Vector2i GameRenderer::presentationSize() const {
	if (mPresentationMode == PresentationMode::EditorViewport) {
		return mPresentationSize;
	}
	const auto windowSize = mContext.window->getPixelSize();
	return { int(windowSize.x), int(windowSize.y) };
}

void GameRenderer::prepareEditorViewport() {
	if (mPresentationMode != PresentationMode::EditorViewport) {
		return;
	}
	const auto size = presentationSize();
	if (mEditorViewportTexture && mEditorViewportTexture->getWidth() == static_cast<size_t>(size.x)
		&& mEditorViewportTexture->getHeight() == static_cast<size_t>(size.y)) {
		return;
	}
	TextureResource color {};
	color.width = size.x;
	color.height = size.y;
	color.channels = 4;
	color.useMipmap = false;
	auto texture = mContext.render->createTexture(color);
	TextureResource depth {};
	depth.width = size.x;
	depth.height = size.y;
	depth.channels = 1;
	depth.texType = TextureType::DEPTH;
	depth.pixelType = PixelFormat::DEPTH32_FLOAT;
	depth.isFloat = true;
	depth.minFilter = MinMagFilter::NEAREST;
	depth.magFilter = MinMagFilter::NEAREST;
	depth.useMipmap = false;
	auto depthTexture = mContext.render->createTexture(depth);
	auto frameBuffer = mContext.render->createFrameBuffer({ texture }, depthTexture);
	if (mEditorViewportTexture) {
		mRetiredEditorViewportTextures.push_back(std::move(mEditorViewportTexture));
		const auto limit = static_cast<size_t>(DriverInterface::settings.framesInFlight) + 2;
		if (mRetiredEditorViewportTextures.size() > limit) {
			mRetiredEditorViewportTextures.erase(mRetiredEditorViewportTextures.begin());
		}
	}
	mEditorViewportTexture = std::move(texture);
	mEditorViewportDepth = std::move(depthTexture);
	mEditorViewportFrameBuffer = std::move(frameBuffer);
}

void GameRenderer::renderScene() {
	IKIGAI_PROFILE_SCOPE("Record Scene Frame");
	prepareEditorViewport();
	const auto input = mContext.sceneInput();
	if (input.loading || !input.scene) {
		mLatestInspection.reset();
#if defined(IKIGAI_USE_GPU_DRIVEN)
		if (mGpuSceneMaterials) {
			mGpuSceneMaterials->clear(*mContext.render);
		}
		mGpuScene.reset();
#endif
		renderLoadingScene(input.scene);
		mPrimitives.clear();
		return;
	}
	auto& scene = *input.scene;
	std::unique_ptr<UTILS::LoadTimer> firstFrameTiming;
	if (const bool profileLoading = mContext.profileLoading; profileLoading && mRenderedScene.lock() != scene.lifetime) {
		firstFrameTiming = std::make_unique<UTILS::LoadTimer>("scene-first-frame", profileLoading);
	}
	auto& render = mContext.render;

	const auto asset = HasCliRenderPipelineOverride() ? mStartupPipelineAsset
		: scene.renderPipelineAsset.empty()			  ? DriverInterface::settings.defaultPipeline
													  : scene.renderPipelineAsset;
	if (asset != mActivePipelineAsset) {
		RenderGraphPipeline::Descriptor descriptor;
		if (asset.empty()) {
			PipelineStage::Descriptor forward;
			forward.Name = "Forward";
			forward.Draw = DrawContent::FORWARD;
			descriptor.Stages.push_back(forward);
		}
		else {
			auto loaded = UTILS::FromJson<RenderGraphPipeline::Descriptor>(asset);
			if (loaded.isErr()) {
				throw std::runtime_error("Scene render pipeline: " + loaded.unwrapErr().text);
			}
			descriptor = loaded.unwrap();
		}
		auto candidate = std::make_unique<RenderGraphPipeline>(descriptor, *render, asset);
		setPipeline(std::move(candidate));
		mActivePipelineAsset = asset;
		std::cout << "Scene render pipeline: " << asset << std::endl;
	}
	if (mRenderedScene.lock() != scene.lifetime) {
		resetTemporalHistory(HistoryReason::CameraCut);
		mPreviousCamera = nullptr;
#if defined(IKIGAI_USE_GPU_DRIVEN)
		mGpuScene.reset();
#endif
		mRenderedScene = scene.lifetime;
	}
	if (mRenderedTopologyRevision != scene.renderTopologyRevision) {
		resetTemporalHistory(HistoryReason::SceneTopology);
		mRenderedTopologyRevision = scene.renderTopologyRevision;
	}

	if (auto mainCameraComponent = scene.findRenderCamera()) {

		auto sz = presentationSize();
		auto winWidth = sz.x;
		auto winHeight = sz.y;
		const auto windowSize = mContext.window->getPixelSize();
		if (windowSize.x > 0 && windowSize.y > 0) {
			render->getDriver()->resize(windowSize.x, windowSize.y);
		}

		const auto& transform = mainCameraComponent->obj->getTransform();
		const auto& cameraPosition = transform->getWorldPosition();
		const auto& cameraRotation = transform->getWorldRotation();
		auto& camera = mainCameraComponent->getCamera();
		if (scene.streaming()) {
			// Form the basis at zero. At large distances adding a unit look vector to the eye loses rotation precision.
			camera.cacheProjectionMatrix(winWidth, winHeight);
			const auto rotation
				= MATH::Matrix4f::CreateView(MATH::Vector3f {}, cameraRotation * MATH::Vector3f::Forward, cameraRotation * MATH::Vector3f::Up);
			camera.cacheViewMatrix(rotation * MATH::Matrix4f::Translation(-cameraPosition));
			camera.cacheFrustum(camera.getViewMatrix(), camera.getProjectionMatrix());
		}
		else {
			camera.cacheMatrices(winWidth, winHeight, cameraPosition, cameraRotation);
		}

		// const auto glState = mDriver->fetchGLState();
		renderScene(scene, *mainCameraComponent, input.sourcePath);
		// mDriver->applyStateMask(glState);
	}
	else {
		mLatestInspection.reset();
		auto& screenshot = CAPTURE::ScreenshotService::Get();
		if (screenshot.pending() && !screenshot.textureName().empty()) {
			render->getDriver()->screenshotReadback().fail("Screenshot pipeline texture was not produced: " + screenshot.textureName());
		}
		render->setFrameBuffer(mPresentationMode == PresentationMode::EditorViewport ? mEditorViewportFrameBuffer : nullptr);
		const auto size = presentationSize();
		render->setViewport({ { 0, 0 }, { float(size.x), float(size.y) } });
		render->resetScissor();
		render->setClearColor(1.0f, 0.0f, 0.0f, 1.0f);
		render->clear(true, true, false);
		render->setFrameBuffer(nullptr);
	}
	mPrimitives.clear();
	mFrameCount++;
}

void GameRenderer::renderLoadingScene(SCENE_SYSTEM::Scene* scene) {
	auto& render = *mContext.render;
	const auto size = presentationSize();
	if (size.x <= 0 || size.y <= 0) {
		return;
	}
	const auto windowSize = mContext.window->getPixelSize();
	render.getDriver()->resize(windowSize.x, windowSize.y);
	resetTemporalHistory(HistoryReason::SceneLoading);
	mPreviousCamera = nullptr;
	mSkinningPoses.clear();
	render.getDriver()->screenshotReadback().reset();
	if (auto& driver = *render.getDriver(); driver.mFrameGeneration) {
		driver.mFrameGeneration->suspend();
		driver.mFrameGenerationStatus = driver.mFrameGeneration->status();
	}
	render.setFrameBuffer(mPresentationMode == PresentationMode::EditorViewport ? mEditorViewportFrameBuffer : nullptr);
	render.setViewport({ { 0, 0 }, { float(size.x), float(size.y) } });
	render.resetScissor();
	render.resetBlending();
	render.resetDepth();
	render.resetStencil();
	render.setClearColor(0.f, 0.f, 0.f, 1.f);
	render.clear(true, true, true);
	if (scene) {
		uboData.View = MATH::Matrix4f::Identity;
		uboData.Projection = MATH::Matrix4f::Identity;
		uboData.ViewportSize = { float(size.x), float(size.y) };
		uboData.Time = static_cast<float>(TIME::Timer::GetInstance().getTimeSinceStart().count());
		mContext.render->updateUniformBuffer(mEngineUbo, uboData);
		renderGui(*scene);
	}
	render.setFrameBuffer(nullptr);
}

const GameRenderer::SkinningPose* GameRenderer::skinningPose(const Drawable& drawable) {
	if (!drawable.skeleton || !drawable.animationPlayable || !drawable.mAnimLocalTransform || !drawable.mAnimGlobalTransform
		|| !drawable.mAnimOffset) {
		return nullptr;
	}
	if (drawable.skeleton->getNumJolts() > 128) {
		throw std::runtime_error("Skinning supports at most 128 joints");
	}
	auto [iterator, inserted] = mSkinningPoses.try_emplace(drawable.mAnimOffset);
	auto& pose = iterator->second;
	if (!inserted && pose.Frame == mFrameCount && pose.Skeleton == drawable.skeleton && pose.Playable == drawable.animationPlayable) {
		return &pose;
	}
	const bool continuous
		= !inserted && pose.Frame + 1 == mFrameCount && pose.Skeleton == drawable.skeleton && pose.Playable == drawable.animationPlayable;
	pose.Previous = pose.Current;
	auto* local = drawable.mAnimLocalTransform->generateTransforms(drawable.animationPlayable->getPose());
	auto* global = drawable.mAnimGlobalTransform->generateTransforms(local);
	auto* final = drawable.mAnimOffset->offset(global);
	pose.Current.fill(MATH::Matrix4f::Identity);
	std::copy_n(final->transforms, drawable.skeleton->getNumJolts(), pose.Current.begin());
	if (!continuous) {
		pose.Previous = pose.Current;
	}
	BonesUBO current {}, previous {};
	current.use = previous.use = 1;
	for (size_t i = 0; i < 128; ++i) {
		current.bones[i] = MATH::Matrix4f::Transpose(pose.Current[i]);
		previous.bones[i] = MATH::Matrix4f::Transpose(pose.Previous[i]);
	}
	pose.CurrentUbo = mContext.render->createUniformBuffer<BonesUBO>(current);
	pose.PreviousUbo = mContext.render->createUniformBuffer<BonesUBO>(previous);
	pose.Frame = mFrameCount;
	pose.Skeleton = drawable.skeleton;
	pose.Playable = drawable.animationPlayable;
	return &pose;
}

void GameRenderer::drawDrawable(const Drawable& drawable) {
	drawDrawable(drawable, nullptr);
}

#if defined(IKIGAI_USE_GPU_DRIVEN)
void GameRenderer::drawGpuScene(bool shadow) {
	for (const auto& batch : shadow ? mGpuScene->shadowDraws() : mGpuScene->draws()) {
		const Drawable drawable { MATH::Matrix4f::Identity, MATH::Matrix4f::Identity, batch.Mesh, batch.Material };
		drawDrawable(drawable, &batch.Buffers);
	}
}
#endif

void GameRenderer::drawDrawable(const Drawable& drawable, const GpuSceneDraw* indirect) {
	const bool surfaceGeometry
		= drawable.material && drawable.material->usesSurfaceGeometryShader() && mActiveStage && mActiveStage->mDrawContent == DrawContent::DEFERRED;
	const bool overrideShader = mOverrideMaterial && !surfaceGeometry;
	auto material = overrideShader ? mOverrideMaterial : drawable.material;
	const bool gpuMaterialDraw = indirect && bool(indirect->MaterialIds);
#if defined(IKIGAI_USE_GPU_DRIVEN)
	if (gpuMaterialDraw) {
		material = mGpuSceneMaterials->pass(indirect->PooledGeometry);
	}
#endif
	if (!material || !drawable.mesh) {
		return;
	}
	if (overrideShader && drawable.material && drawable.material->hasShader() && drawable.material->getShader()->supportsPbrLayers()) {
		const auto passShader = mOverrideMaterial->getShader();
		const auto count = drawable.material->getShader()->compiledPbrLayerCount();
		if (passShader->pbrLayerVariant().empty()) {
			throw std::runtime_error("Pass shader has no layered PBR variant: " + passShader->mPath);
		}
		const auto key = std::make_tuple(reinterpret_cast<ShaderInterface::Id>(mOverrideMaterial.get()), passShader->generation(), count);
		auto& variant = mPbrPassMaterials[key];
		if (!variant) {
			auto descriptor = mOverrideMaterial->getDescriptor();
			descriptor.ShaderPath = passShader->pbrLayerVariant();
			descriptor.PbrLayers.Layers.resize(count);
			variant = mContext.render->createMaterial(descriptor);
			if (mActiveStage && mActiveStage->mUsesClusteredLighting) {
				ClusteredLighting::validateBindings(variant->getShader()->getReflection());
			}
		}
		material = variant;
	}
	if (!gpuMaterialDraw && overrideShader && drawable.material) {
		for (const auto& [key, value] : mOverrideDefaults) {
			material->set(key, value);
		}
		const auto copyUniform = [&](const std::string& target, const std::string& source) {
			const auto* value = drawable.material->findUniform(source);
			if (!value || !material->findUniform(target)) {
				return false;
			}
			material->set(target, *value);
			return true;
		};
		for (const auto& uniform : material->getShader()->getReflection().mUniforms) {
			if (material->isEngineUniform(uniform.mName)) {
				continue;
			}
			if (uniform.mMembers.empty()) {
				if (!copyUniform(uniform.mName, uniform.mName) && uniform.mName == "u_AlbedoMap") {
					copyUniform(uniform.mName, "u_DiffuseMap");
				}
			}
			else {
				for (const auto& member : uniform.mMembers) {
					const auto key = uniform.mName + member.mName;
					if (!copyUniform(key, key) && !copyUniform(key, member.mName)) {
						if (member.mName == "u_Albedo") {
							copyUniform(key, "data_UBOu_Diffuse");
						}
						else if (member.mName == "u_EmissiveColor" && material->findUniform(key)) {
							// The pass material is shared by all drawables: surfaces without emissive data must not inherit the previous one.
							material->set(key, MATH::Vector4f {});
						}
					}
				}
			}
		}
	}
	if (overrideShader && !gpuMaterialDraw) {
		// Override materials are shared across drawables. Always reset the region for unbaked objects.
		static const std::string lightmap = "data_UBOu_LightmapScaleOffset";
		if (material->findUniform(lightmap)) {
			material->set(lightmap, drawable.lightmapScaleOffset);
		}
	}
	if (drawable.instances
		&& (!material->hasShader() || !material->getShader()->getReflection().mNameToUniforms.contains("engine_InstanceTransforms"))) {
		for (const auto& transform : drawable.instances->transforms()) {
			auto single = drawable;
			single.instances.reset();
			single.world = transform.World;
			single.prevWorld = transform.PreviousWorld;
			single.tint = transform.Tint;
			drawDrawable(single);
		}
		return;
	}

	static int skipLogs = 4;
	const bool canDraw = material && material->hasShader() && material->getGPUInstances() > 0 && drawable.mesh;
	if (skipLogs > 0 && !canDraw) {
		--skipLogs;
		IKIGAI_COUT("draw skip material=" << (material ? 1 : 0) << " shader=" << (material && material->hasShader() ? 1 : 0)
										  << " instances=" << (material ? material->getGPUInstances() : 0) << " mesh=" << (drawable.mesh ? 1 : 0));
	}
	if (material->hasShader() && material->getGPUInstances() > 0) {
		auto& render = mContext.render;

		const auto& passState = mOverrideMaterial ? mOverrideMaterial : material;
		render->setDepth({ passState->isDepthTest() ? passState->getDepthFunc() : DepthFunction::ALWAYS, passState->isDepthWriting() });
		// Pass overrides replace shaders, while the surface retains its
		// double-sided setting (including G-buffer and shadow passes).
		const auto& surface = drawable.material ? drawable.material : material;
		render->setCull(surface->isBackfaceCulling() ? CullFace::BACK : CullFace::NONE);
		if (passState->isBlendable()) {
			render->setBlending({ BlendMode::SRC_ALPHA, BlendMode::ONE_MINUS_SRC_ALPHA });
		}
		else {
			render->resetBlending();
		}
		// render->setCull(CullFace::NONE);

		const auto shaderAnisotropy
			= material->getShader()->supportsPbrLayers() ? mRenderPipeline->mDescriptor.Settings.MaterialAnisotropy.value_or(1) : 1;
		render->setShader(material->getShader(), static_cast<unsigned>(shaderAnisotropy));
		material->bind(mEmptyTexture, true);
#if defined(IKIGAI_USE_GPU_DRIVEN)
		if (gpuMaterialDraw) {
			mGpuSceneMaterials->bind(*render, indirect->MaterialIds);
		}
#endif
		if (!gpuMaterialDraw && overrideShader && mActiveStage) {
			if (mActiveStage->mUsesClusteredLighting) {
				mRenderPipeline->mClusteredLighting->bind(*render);
			}
			const auto shader = material->getShader();
			if (mActiveStage->mResolved.Shader == shader) {
				for (const auto& texture : mActiveStage->mResolved.Textures) {
					render->setTexture(texture.Binding, *texture.Slot);
				}
			}
			else {
				// A layered surface can replace the stage's base shader with its variant.
				const auto& reflection = shader->getReflection();
				for (const auto& [name, value] : mActiveStage->mDescriptor.Uniforms) {
					if (const auto* texture = std::get_if<std::string>(&value)) {
						render->setTexture(
							reflection.mUniforms.at(reflection.mNameToUniforms.at(name)).mBind, mRenderPipeline->mTextures.at(*texture));
					}
				}
			}
		}

		// TODO: use render for it
		const auto model
			= DriverInterface::settings.backend == RenderSettings::Backend::OPENGL ? drawable.world : MATH::Matrix4f::Transpose(drawable.world);
		render->setPushConstant(IKIGAI::RENDER::ShaderType::VERTEX, 0, sizeof(MATH::Matrix4f), &model);

		const auto* pose = skinningPose(drawable);
		// mBoneUbo is the immutable empty pose; animated draws use pose-owned buffers.

		// std::static_pointer_cast<ShaderGl>(material->getShader())->setMat4("engine_Model.Projection",
		// MATH::Matrix4f::Transpose(uboData.Projection)); std::static_pointer_cast<ShaderGl>(material->getShader())->setMat4("engine_Model.View",
		// MATH::Matrix4f::Transpose(uboData.View));
		const auto& reflected = material->getShader()->getReflection().mNameToUniforms;
		bindEnvironment(*render, material->getShader()->getReflection());
		unsigned shellCount = 1;
		const auto& deformation = surface->deformation();
		if (deformation.Mode == DeformationMode::Fur) {
			const auto position = drawable.world * MATH::Vector3f {};
			const auto delta = position - uboData.ViewPos;
			const float distance = std::sqrt(delta.dot(delta));
			shellCount = std::max(2u,
				std::min(deformation.FurShells, mEnvironmentQuality.FurShellLimit)
					/ (distance > 40		? 4u
							: distance > 15 ? 2u
											: 1u));
		}
		if (reflected.contains("engine_Surface")) {
			auto state = surfaceGpu(deformation, shellCount);
			// CPU-deformed hair uses the negative mode in the portable forward pass.
			if (drawable.hairCards) {
				state.Parameters.x = -1.f;
			}
			state.Pivot.w = float(drawable.OwnerId);
			mContext.render->updateUniformBuffer(mSurfaceUbo, state);
			render->setUniformBuffer("engine_Surface", mSurfaceUbo);
		}
		if (reflected.contains("engine_InstanceTransforms")) {
			const float instanceSource = indirect ? 1.f : drawable.instances ? float(drawable.instances->transforms().size()) : 0.f;
			const InstanceMetaGpu state { { instanceSource, float(shellCount), mCameraRelative ? 1.f : 0.f, 0 }, drawable.tint,
				mPreviousRelativeViewProjection, mPreviousRelativeCamera };
			mContext.render->updateUniformBuffer(mInstanceMetaUbo, state);
			render->setUniformBuffer("engine_InstanceMeta", mInstanceMetaUbo);
			render->setStorageBuffer("engine_InstanceTransforms",
				indirect				 ? indirect->Transforms
					: drawable.instances ? drawable.instances->buffer()
										 : mEmptyInstanceBuffer);
		}
		if (reflected.contains("engine_UBO")) {
			render->setUniformBuffer("engine_UBO", mEngineUbo);
		}
		if (reflected.contains("engine_Bones")) {
			render->setUniformBuffer("engine_Bones", pose ? pose->CurrentUbo : mBoneUbo);
		}
		if (reflected.contains("engine_PreviousBones")) {
			render->setUniformBuffer("engine_PreviousBones", pose ? pose->PreviousUbo : mBoneUbo);
		}
		if (reflected.contains("engine_MorphWeights") || reflected.contains("engine_MorphDeltas")) {
			MorphWeightsGpu morph {};
			const auto& targets = drawable.mesh->morphTargets();
			morph.Meta[0] = static_cast<int>(targets.size());
			morph.Meta[1] = static_cast<int>(drawable.mesh->getVertexCount());
			const auto* current = drawable.facialAnimation ? drawable.facialAnimation->weightsFor(*drawable.mesh) : nullptr;
			const auto* previous = drawable.facialAnimation ? drawable.facialAnimation->previousWeightsFor(*drawable.mesh) : nullptr;
			for (std::size_t index = 0; index < targets.size(); ++index) {
				setMorphWeight(morph.Current, index, current ? (*current)[index] : targets[index].DefaultWeight);
				setMorphWeight(morph.Previous, index, previous ? (*previous)[index] : targets[index].DefaultWeight);
			}
			if (reflected.contains("engine_MorphWeights")) {
				mContext.render->updateUniformBuffer(mMorphUbo, morph);
				render->setUniformBuffer("engine_MorphWeights", mMorphUbo);
			}
			if (reflected.contains("engine_MorphDeltas")) {
				render->setStorageBuffer("engine_MorphDeltas", drawable.mesh->morphBuffer() ? drawable.mesh->morphBuffer() : mEmptyMorphBuffer);
			}
		}
		if (reflected.contains("engine_Lights")) {
			render->setStorageBuffer("engine_Lights", mLightSSBO);
		}
		if (reflected.contains("engine_Frame")) {
			auto frame = mFrameData;
			frame.PreviousModel = MATH::Matrix4f::Transpose(drawable.prevWorld);
			if (mDrawFrameUbo) {
				// Vulkan snapshots the payload; OpenGL replaces the buffer store on update.
				// Both paths reuse the buffer object instead of allocating one per draw.
				mContext.render->updateUniformBuffer(mDrawFrameUbo, frame);
				render->setUniformBuffer("engine_Frame", mDrawFrameUbo);
			}
			else {
				render->setUniformBuffer("engine_Frame", render->createUniformBuffer<FrameUBO>(frame));
			}
		}
		if (reflected.contains("engine_ShadowData")) {
			render->setUniformBuffer("engine_ShadowData", mShadowUbo);
		}
		if (reflected.contains("engine_ShadowPass")) {
			render->setUniformBuffer("engine_ShadowPass", mShadowPassUbo);
		}
		if (reflected.contains("engine_PointShadowPass")) {
			render->setUniformBuffer("engine_PointShadowPass", mPointShadowPassUbo);
		}

		// glBindBufferBase(GL_UNIFORM_BUFFER, 0, std::static_pointer_cast<UniformBufferGl>(mEngineUbo)->getId());

		// drawable.mesh->bind();
		// if (drawable.mesh->getIndexCount() > 0) {
		//	// EBO
		//	glDrawElements(GL_TRIANGLES, drawable.mesh->getIndexCount(), GL_UNSIGNED_INT, nullptr);
		//
		// }
		// drawable.mesh->unbind();

		if (indirect) {
			render->setPrimitiveMode(PrimitiveMode::TRIANGLES);
			render->execute([mesh = drawable.mesh] { mesh->bind(); });
			render->drawIndexedIndirect(indirect->Arguments, 0, indirect->CommandCount, sizeof(DrawIndexedIndirectCommand));
			render->execute([mesh = drawable.mesh] { mesh->unbind(); });
		}
		else {
			const unsigned instances = drawable.instances ? unsigned(drawable.instances->transforms().size()) : material->getGPUInstances();
			render->draw(drawable.mesh, PrimitiveMode::TRIANGLES, instances * shellCount);
		}

		// std::static_pointer_cast<ShaderGl>(material->getShader())->unbind();
		material->unbind();
	}
}
// TODO: split it
void GameRenderer::renderScene(
	SCENE_SYSTEM::Scene& scene, ECS::CameraComponent& cameraComponent, const std::string& sceneSourcePath, uint32_t eyeIndex) {
	// Stereo can reuse a single scene camera. Keep the 32-bit entity ID and distinguish its views in the high word.
	const uint64_t viewId = (uint64_t(eyeIndex) << 32) | cameraComponent.obj->getID().getUniqueId().value();
	IKIGAI_PROFILE_SCOPE("Record Scene View");
	// Draw lists are local to view recording. Recorded commands own their payloads and resource handles.
	mDrawableArena.reset();
	const auto drawableDomain = mDrawableArena.domain();
	// Timestamp readback resets driver queries and must run on the graphics thread.
	const bool requestTiming = mRenderPipeline->mSupportsRenderScale && DriverInterface::settings.upscaler.resolution.dynamic
		&& DriverInterface::settings.execution == RenderSettings::Execution::IMMEDIATE;
	mGpuProfiler.beginFrame(requestTiming);
	auto frameProfile = mGpuProfiler.measure("Frame");
	RenderStatistics::Get().beginFrame();
	ParticleRenderer::prepareGpuBursts(scene, *mContext.render);
	auto* hairDebug = HairRenderer::prepare(scene);
	PROFILER::ProfilerSpy renderSceneCpuProfile("GameRenderer::renderScene");
#if USE_PHYSICS_3D
	if (!mDeformableRenderer) {
		mDeformableRenderer = std::make_shared<DeformableRenderer>();
	}
	mDeformableRenderer->update(scene);
#endif
	uboData.View = MATH::Matrix4f::Transpose(cameraComponent.getCamera().getViewMatrix());
	auto projection = cameraComponent.getCamera().getProjectionMatrix();
	if (DriverInterface::settings.backend == RenderSettings::Backend::VULKAN || DriverInterface::settings.backend == RenderSettings::Backend::METAL
		|| DriverInterface::settings.backend == RenderSettings::Backend::DIRECTX12) {
		// OpenGL-style projection (NDC z in [-1, 1]); Vulkan/Metal clip space uses z in [0, 1].
		// Y flip: DriverVk negative viewport height; DriverMetal flips viewport origin in applyFixedState.
		MATH::Matrix4f clipCorrection = MATH::Matrix4f::Identity;
		clipCorrection(2, 2) = 0.5f;
		clipCorrection(2, 3) = 0.5f;
		projection = clipCorrection * projection;
	}
	uboData.ViewPos = cameraComponent.obj->getTransform()->getWorldPosition();
	if (cameraComponent.isFrustumLightCulling()) {
		updateLightsInFrustum(scene, cameraComponent.getCamera().getFrustum());
	}
	else {
		updateLights(scene);
	}
	updateEnvironment(scene);
	updateLocalLighting(scene);
	mRenderPipeline->mPostProcess.update(scene, uboData.ViewPos, *mContext.render, mEmptyTexture);
	const float previousTime = uboData.Time;
	uboData.Time = static_cast<float>(TIME::Timer::GetInstance().getTimeSinceStart().count());
	auto sz = presentationSize();
	const MATH::Vector2i displaySize { int(sz.x), int(sz.y) };
	uboData.ViewportSize = MATH::Vector2f(sz.x, sz.y);
	uboData.FPS = static_cast<float>(TIME::Timer::GetInstance().getFPS());
	uboData.FrameCount = static_cast<int>(mFrameCount);
	if (mFrameCount % 60 == 0) {
		mRenderPipeline->pollSettings(*mContext.render);
	}
	mRenderPipeline->mFrameTimingAvailable = requestTiming && mGpuProfiler.frameTimingAvailable();
	mRenderPipeline->prepareUpscaler(
		*mContext.render, sz.x, sz.y, mRenderPipeline->mFrameTimingAvailable ? mGpuProfiler.latestFrameMilliseconds() : std::nullopt);
	auto* presentationDriver = mContext.render->getDriver();
	const auto fgStages = std::count_if(mRenderPipeline->mStages.begin(), mRenderPipeline->mStages.end(),
		[](auto& s) { return s->mDescriptor.Enabled && s->mDrawContent == DrawContent::FRAME_GENERATION; });
	if (fgStages > 1) {
		throw std::runtime_error("A pipeline can have only one active FRAME_GENERATION stage");
	}
	presentationDriver->prepareFrameGeneration(
		fgStages == 1 && mPresentationMode == PresentationMode::Window, mRenderPipeline->mRenderSize, { int(sz.x), int(sz.y) });
	mRenderPipeline->resize(*mContext.render, sz.x, sz.y);
	mRenderPipeline->pollResourceUpdates();
	const bool upscaleEnabled = bool(mRenderPipeline->mUpscaler);
	const auto renderSize = mRenderPipeline->mRenderSize;
	uboData.ViewportSize = { float(renderSize.x), float(renderSize.y) };
	auto unjitteredViewProjection = projection * cameraComponent.getCamera().getViewMatrix();
	const auto unjitteredProjection = projection;
	const bool relative = scene.streaming() && !dynamic_cast<ECS::VrCameraComponent*>(&cameraComponent);
	if (mPreviousCamera != &cameraComponent || mCameraRelative != relative) {
		mRenderPipeline->mHistory.invalidate(HistoryReason::CameraCut);
	}
	else {
		float difference = 0;
		for (int row = 0; row < 4; ++row) {
			for (int column = 0; column < 4; ++column) {
				difference = std::max(difference, std::abs(unjitteredViewProjection(row, column) - mPreviousUnjitteredViewProjection(row, column)));
			}
		}
		if (difference > 2.0f) {
			mRenderPipeline->mHistory.invalidate(HistoryReason::CameraCut);
		}
	}
	mCameraRelative = relative;
	const bool taaEnabled = mRenderPipeline->mDescriptor.TemporalJitter
		&& std::any_of(mRenderPipeline->mStages.begin(), mRenderPipeline->mStages.end(),
			[](const auto& stage) { return stage->mDescriptor.Enabled && stage->mName == "TAA"; });
	mJitter = {};
	if (upscaleEnabled) {
		mJitter = mRenderPipeline->mUpscaler->jitter(mFrameCount, renderSize, displaySize);
		auto jitter = MATH::Matrix4f::Identity;
		jitter(0, 3) = 2 * mJitter.x / renderSize.x;
		jitter(1, 3) = (DriverInterface::settings.backend == RenderSettings::Backend::OPENGL ? 2.f : -2.f) * mJitter.y / renderSize.y;
		projection = jitter * projection;
	}
	else if (taaEnabled) {
		const float ratio = float(displaySize.x) / renderSize.x;
		mJitter = UpscalerHaltonJitter(mFrameCount, std::max(8u, static_cast<unsigned>(std::ceil(8 * ratio * ratio))));
		auto jitter = MATH::Matrix4f::Identity;
		jitter(0, 3) = mJitter.x * 2 / renderSize.x;
		jitter(1, 3) = (DriverInterface::settings.backend == RenderSettings::Backend::OPENGL ? 2.f : -2.f) * mJitter.y / renderSize.y;
		projection = jitter * projection;
	}
	uboData.Projection = MATH::Matrix4f::Transpose(projection);
	mContext.render->updateUniformBuffer(mEngineUbo, uboData);
	const auto viewProjection = projection * cameraComponent.getCamera().getViewMatrix();
	mFrameData.InvViewProjection = MATH::Matrix4f::Transpose(MATH::Matrix4f::Inverse(viewProjection));
	const bool temporalValid = mRenderPipeline->mHistory.isValid(HistoryEffect::Presentation);
	auto rotationView = cameraComponent.getCamera().getViewMatrix();
	rotationView(0, 3) = 0;
	rotationView(1, 3) = 0;
	rotationView(2, 3) = 0;
	const auto relativeProjection = MATH::Matrix4f::Transpose(projection * rotationView);
	const MATH::Vector4f relativeCamera { uboData.ViewPos.x, uboData.ViewPos.y, uboData.ViewPos.z, 0.f };
	if (!temporalValid) {
		mPreviousRelativeViewProjection = relativeProjection;
		mPreviousRelativeCamera = relativeCamera;
	}
	mFrameData.PreviousViewProjection = MATH::Matrix4f::Transpose(temporalValid ? mPreviousViewProjection : viewProjection);
	mFrameData.PreviousModel = MATH::Matrix4f::Identity;
	const float zeroToOne = DriverInterface::settings.backend == RenderSettings::Backend::OPENGL ? 0.0f : 1.0f;
	mFrameData.CameraParams = { cameraComponent.getNear(), cameraComponent.getFar(), zeroToOne, zeroToOne };
	// Jitter is expressed in texture pixels on every backend. G-buffer
	// velocity subtracts this delta so a stationary camera has zero motion;
	// RT denoising restores it when sampling its jittered history grid.
	mFrameData.FrameState = { temporalValid ? 1.0f : 0.0f, std::clamp(uboData.Time - previousTime, 0.0f, .25f),
		temporalValid ? (mJitter.x - mPreviousJitter.x) / renderSize.x : 0, temporalValid ? (mJitter.y - mPreviousJitter.y) / renderSize.y : 0 };
	const auto cameraFrameState = mFrameData.FrameState;
	mContext.render->updateUniformBuffer(mFrameUbo, mFrameData);

	std::vector<float> sun;
	for (const auto& light : mLights) {
		if (light.type == 1) {
			sun = { light.forward[0], light.forward[1], light.forward[2], light.color[0], light.color[1], light.color[2], light.intensity };
			break;
		}
	}
	if (mEnvironmentState.Atmosphere.x < .5f && mFrameCount > 0 && sun != mEnvironmentSun) {
		mRenderPipeline->invalidateResources({ "Environment", "SkyEnvironment" });
		mFrameData.FrameState.x = 0;
		mContext.render->updateUniformBuffer(mFrameUbo, mFrameData);
	}
	mEnvironmentSun = std::move(sun);

	const auto& cameraPosition = cameraComponent.obj->getTransform()->getWorldPosition();
	auto chunks = mSceneRenderData.findDrawables(scene, cameraPosition, cameraComponent.getCamera(), nullptr, mEmptyMaterial, drawableDomain);
	updateTextureStreaming(chunks, unjitteredViewProjection, std::abs(projection(1, 1)) * renderSize.y);
	GpuSceneSnapshot* gpuSnapshot = nullptr;
#if defined(IKIGAI_USE_GPU_DRIVEN)
	GpuSceneSnapshot ordinary;
	const PipelineStage* ordinaryPost = nullptr;
	std::shared_ptr<TextureInterface> ordinaryHzb;
	if (mGpuSceneStage && mGpuSceneStage->mDescriptor.Enabled
		&& SupportsGpuSceneInstancing(*mGpuSceneStage->mMaterial, OrdinaryGeometryShader, OrdinaryEmissiveGeometryShader)) {
		if (!mGpuScene) {
			mGpuScene = std::make_unique<GpuScene>();
		}
		if (mGpuScene->available(*mContext.render)) {
			ordinary.UseBvhBounds = cameraComponent.getCamera().isFrustumGeometryBVHCulling();
			gpuSnapshot = &ordinary;
			if (!mRenderPipeline->mDescriptor.Execution.AsyncCompute) {
				ordinaryPost = FindActiveGeometryOcclusionPostStage(*mRenderPipeline, DrawContent::GPU_SCENE_OCCLUSION_POST, ordinaryHzb);
			}
		}
	}
	else {
		mGpuScene.reset();
	}
#endif
	bool rayTracingActive = false, raySceneNeeded = false, progressive = false, rayLightsNeeded = false;
	for (const auto* stages : mRenderPipeline->stageGroups()) {
		for (const auto& stage : *stages) {
			if (stage->mDescriptor.Enabled && stage->mRayTracingProgram) {
				rayTracingActive = true;
				progressive |= stage->mDescriptor.Progressive;
				for (const auto& [name, source] : stage->mDescriptor.Bindings) {
					if (source == "engine_Lights") {
						rayLightsNeeded = true;
					}
					if (source == "@Scene" || source == "@Triangles" || source == "@Instances") {
						raySceneNeeded = true;
					}
				}
			}
		}
	}
	std::optional<RenderChunk> rayRemainder;
	if (raySceneNeeded) {
		rayRemainder.emplace(nullptr, UTILS::WeakPtr<ECS::CameraComponent> {}, drawableDomain);
	}
	auto shadowChunks = mSceneRenderData.findAndSortDrawables(
		scene, cameraPosition, mEmptyMaterial, gpuSnapshot, drawableDomain, true, rayRemainder ? &*rayRemainder : nullptr);
#if defined(IKIGAI_USE_GPU_DRIVEN)
	if (gpuSnapshot) {
		IKIGAI_PROFILE_SCOPE("Prepare GPU Scene Draws");
		auto profile = mGpuProfiler.measure("Ordinary GPU cull");
		const auto& camera = cameraComponent.getCamera();
		const bool culling = ordinary.UseBvhBounds || camera.isFrustumGeometryCulling();
		GpuSceneMaterialIds materialIds;
		if (mGpuSceneMaterials) {
			if (mGpuSceneStage->mDescriptor.Uniforms.empty() && mGpuSceneStage->mMaterial->getShader()->mPath == OrdinaryGeometryShader) {
				try {
					materialIds = mGpuSceneMaterials->update(*mContext.render, ordinary, mGpuSceneStage->mDefaults, mEmptyTexture);
				} catch (const std::exception& error) {
					std::cerr << "GPU_SCENE_MATERIAL_FALLBACK " << error.what() << '\n';
					mGpuSceneMaterials->clear(*mContext.render);
					mGpuSceneMaterials.reset();
				}
			}
			else {
				mGpuSceneMaterials->clear(*mContext.render);
			}
		}
		mGpuScene->prepare(*mContext.render, ordinary, culling ? &camera.getFrustum() : nullptr, cameraPosition,
			{ ordinaryHzb, mEmptyTexture, viewProjection, mPreviousViewProjection, temporalValid }, &materialIds,
			mGpuSceneMaterials && bool(mGpuSceneMaterials->pass(true)));
		if (mContext.profileLoading && mGpuSceneMaterials) {
			const auto draws = std::ranges::count_if(mGpuScene->draws(), [](const auto& draw) { return bool(draw.Buffers.MaterialIds); });
			std::cout << "GPU_SCENE_MATERIAL_TABLE draws=" << draws << " materials=" << materialIds.size() << '\n';
		}
	}
	else if (mGpuSceneMaterials) {
		mGpuSceneMaterials->clear(*mContext.render);
	}
#endif
	{
		IKIGAI_PROFILE_SCOPE("Prepare Virtual Geometry Draws");
		// Virtual geometry: LOD selection (GPU compute passes or CPU) and uploads before any stage; fallback meshes join
		// the regular drawables (shadows/RT always, the view when the cluster path is unavailable).
		VG::VirtualGeometryFrameInput virtualGeometryInput;
		virtualGeometryInput.SelectionPath = mRenderPipeline->mDescriptor.Execution.DrivenMode;
		virtualGeometryInput.View.CameraPosition = cameraPosition;
		virtualGeometryInput.View.Frustum = cameraComponent.getCamera().getFrustum().getPlanes();
		virtualGeometryInput.View.Orthographic = cameraComponent.getProjectionMode() == Camera::ProjectionMode::ORTHOGRAPHIC;
		virtualGeometryInput.View.ProjectionScale = float(renderSize.y) * unjitteredProjection.getData()[1 * 4 + 1] * 0.5f;
		virtualGeometryInput.View.ZNear = cameraComponent.getNear();
		virtualGeometryInput.Frame = mFrameCount;
		virtualGeometryInput.ViewId = viewId;
		virtualGeometryInput.VisibilityRequested = bool(mRenderPipeline->mVgVisibilityShader);
		virtualGeometryInput.ViewMatrix = cameraComponent.getCamera().getViewMatrix();
		virtualGeometryInput.GpuProfiler = &mGpuProfiler;
		virtualGeometryInput.GeometryStageActive
			= std::any_of(mRenderPipeline->mStages.begin(), mRenderPipeline->mStages.end(), [](const auto& stage) {
				  return stage->mDescriptor.Enabled && stage->mDrawContent == DrawContent::DEFERRED && stage->mName == "Geometry";
			  });
		// Two-phase HZB occlusion (M4-V2): phase 1 may reject only when the post stage runs this frame.
		virtualGeometryInput.OcclusionPostStageActive
			= FindActiveGeometryOcclusionPostStage(*mRenderPipeline, DrawContent::VIRTUAL_GEOMETRY_POST, virtualGeometryInput.Hzb) != nullptr;
		virtualGeometryInput.HistoryValid = temporalValid;
		virtualGeometryInput.ViewProjection = viewProjection;
		virtualGeometryInput.PreviousViewProjection = mPreviousViewProjection;
		virtualGeometryInput.FallbackTexture = mEmptyTexture;
		auto& geometry = virtualGeometry();
		const bool useVgShadows = geometry.settings().Enabled && std::ranges::any_of(mRenderPipeline->mStages, [](const auto& stage) {
			return stage->mDescriptor.Enabled && bool(stage->mVgShadowShader);
		});
		const auto instances = CollectVirtualGeometryInstances(scene, virtualGeometryInput.Frame, useVgShadows);
		geometry.prepareFrame(*mContext.render, instances, virtualGeometryInput, chunks, shadowChunks);
		mVirtualGeometryShadows.prepare(instances, useVgShadows);
	}
	for (auto i = mSkinningPoses.begin(); i != mSkinningPoses.end();) {
		if (i->second.Frame + 1 < mFrameCount) {
			i = mSkinningPoses.erase(i);
		}
		else {
			++i;
		}
	}
	if (raySceneNeeded) {
		IKIGAI_PROFILE_SCOPE("Prepare Ray Tracing Scene");
		// The RT lane consumes stable cooked fallback meshes. Raster cascades may
		// skip selected draws but never change this input or its mesh identities.
		const bool hasRemainder = !rayRemainder->opaqueDrawablesForward.empty() || !rayRemainder->opaqueDrawablesDeferred.empty();
		if (hasRemainder) {
			shadowChunks.push_back(std::move(*rayRemainder));
		}
		prepareRayTracingScene(shadowChunks);
		if (hasRemainder) {
			shadowChunks.pop_back();
		}
	}
	else {
		mRenderPipeline->mHistory.beginFrame();
	}
	if (rayTracingActive) {
		auto lights = rayLightsNeeded ? SceneRenderData::findLightData(scene) : std::vector<LightOGL> {};
		if (lights.empty()) {
			lights.resize(1);
			lights[0].type = -1;
			lights[0].intensity = 0;
		}
		if (rayLightsNeeded
			&& (lights.size() != mRayLights.size() || std::memcmp(lights.data(), mRayLights.data(), lights.size() * sizeof(LightOGL)) != 0)) {
			mRayLightSSBO = mContext.render->createStorageBuffer(lights.data(), lights.size(), sizeof(LightOGL));
			mRayLights = std::move(lights);
			mRenderPipeline->mHistory.invalidate(HistoryReason::LightChange);
			mRaySceneChanged = true;
		}
		float difference = 0;
		for (int r = 0; r < 4; ++r) {
			for (int c = 0; c < 4; ++c) {
				difference = std::max(difference, std::abs(unjitteredViewProjection(r, c) - mPreviousUnjitteredViewProjection(r, c)));
			}
		}
		auto& history = mRenderPipeline->mHistory;
		if (progressive && (difference > 1e-6f || history.sceneMoved())) {
			// Progressive accumulation has no per-pixel rejection: any motion restarts it.
			history.invalidate(HistoryReason::ProgressiveMotion);
		}
		if (!history.allValid(HistoryRayTracedEffects)) {
			mRaySample = 0;
			mFrameData.FrameState.x = 0;
			mContext.render->updateUniformBuffer(mFrameUbo, mFrameData);
		}
	}
	const bool sdfMoved
		= !mRenderPipeline->mDescriptor.ScreenProbes.SdfAtlas.empty() && UpdateSdfTrace(*mRenderPipeline, *mContext.render, scene, sceneSourcePath);
	if (sdfMoved) {
		mRenderPipeline->mHistory.invalidate(
			HistoryReason::SceneDynamicPose, historyEffectBit(HistoryEffect::GlobalIllumination) | historyEffectBit(HistoryEffect::Reflections));
		mFrameData.FrameState.x = 0;
		mContext.render->updateUniformBuffer(mFrameUbo, mFrameData);
	}
	if (HasTemporalDenoisers(*mRenderPipeline)) {
		// Pipelines without a ray traced light list (hybrid-sp) detect light changes for their GI history here.
		if (!(rayTracingActive && rayLightsNeeded)) {
			DetectTemporalDenoiseLightChange(*mRenderPipeline, SceneRenderData::findLightData(scene));
		}
		UpdateTemporalDenoiseBuffers(*mContext.render, *mRenderPipeline, mFrameData.FrameState.x > .5f);
	}
	const auto lightingFrameState = mFrameData.FrameState;
	FrameGenerationInputs temporalCamera;
	temporalCamera.RenderSize = renderSize;
	temporalCamera.DisplaySize = displaySize;
	temporalCamera.View = cameraComponent.getCamera().getViewMatrix();
	temporalCamera.Projection = unjitteredProjection;
	temporalCamera.PreviousViewProjection = temporalValid ? mPreviousUnjitteredViewProjection : unjitteredViewProjection;
	temporalCamera.Position = uboData.ViewPos;
	temporalCamera.Right = { temporalCamera.View(0, 0), temporalCamera.View(0, 1), temporalCamera.View(0, 2) };
	temporalCamera.Up = { temporalCamera.View(1, 0), temporalCamera.View(1, 1), temporalCamera.View(1, 2) };
	temporalCamera.Forward = { -temporalCamera.View(2, 0), -temporalCamera.View(2, 1), -temporalCamera.View(2, 2) };
	temporalCamera.Jitter = mJitter;
	temporalCamera.PreviousJitter = mPreviousJitter;
	temporalCamera.Near = cameraComponent.getNear();
	temporalCamera.Far = cameraComponent.getFar();
	temporalCamera.VerticalFov = cameraComponent.getFov() * 3.14159265358979323846f / 180.f;
	temporalCamera.DeltaMilliseconds = mFrameData.FrameState.y * 1000.f;
	temporalCamera.RealFrameId = presentationDriver->mRealFrameId == UINT64_MAX ? mFrameCount : presentationDriver->mRealFrameId;
	const bool frameGenerationStarting = presentationDriver->mFrameGeneration && !presentationDriver->mFrameGenerationStatus.Active;
	const bool upscaleReset = !mRenderPipeline->mHistory.isValid(HistoryEffect::Upscaler);
	temporalCamera.Reset = !temporalValid || (upscaleEnabled ? upscaleReset : frameGenerationStarting);
	if (upscaleEnabled && DriverInterface::settings.pipelined()) {
		mContext.render->execute([presentationDriver, temporalCamera] { presentationDriver->setTemporalCamera(temporalCamera); });
	}
	else {
		presentationDriver->setTemporalCamera(temporalCamera);
	}
	RenderViewSnapshot viewSnapshot;
	viewSnapshot.ViewId = viewId;
	std::copy_n(temporalCamera.View.getData(), 16, viewSnapshot.View.begin());
	std::copy_n(temporalCamera.Projection.getData(), 16, viewSnapshot.Projection.begin());
	std::copy_n(temporalCamera.PreviousViewProjection.getData(), 16, viewSnapshot.PreviousViewProjection.begin());
	viewSnapshot.Position = { temporalCamera.Position.x, temporalCamera.Position.y, temporalCamera.Position.z };
	viewSnapshot.RenderSize = { uint32_t(renderSize.x), uint32_t(renderSize.y) };
	viewSnapshot.DisplaySize = { uint32_t(displaySize.x), uint32_t(displaySize.y) };
	viewSnapshot.Jitter = { mJitter.x, mJitter.y };
	viewSnapshot.Near = temporalCamera.Near;
	viewSnapshot.Far = temporalCamera.Far;
	mContext.render->addView(std::move(viewSnapshot));
	if (auto& clusters = mRenderPipeline->mClusteredLighting) {
		auto profile = mGpuProfiler.measure("ClusteredLighting");
		clusters->prepare(*mContext.render, mEngineUbo, mLightSSBO, mLights.size(), renderSize.x, renderSize.y, cameraComponent.getNear(),
			cameraComponent.getFar(), cameraComponent.getProjectionMode() == Camera::ProjectionMode::PERSPECTIVE);
	}
	if (mFrameCount == 0) {
		for (const auto& chunk : chunks) {
			std::cout << "Render drawables: opaque=" << chunk.opaqueDrawablesForward.size() + chunk.opaqueDrawablesDeferred.size()
					  << " transparent=" << chunk.transparentDrawablesForward.size() + chunk.transparentDrawablesDeferred.size() << std::endl;
		}
	}
	mShadowData.LightIndices = { -1, -1, -1, 0 };
	bool rayFrameNeeded = rayTracingActive;
	for (const auto* stages : mRenderPipeline->stageGroups()) {
		for (const auto& stage : *stages) {
			if (stage->mDescriptor.Enabled && stage->mMaterial
				&& stage->mMaterial->getShader()->getReflection().mNameToUniforms.contains("engine_RayFrame")) {
				rayFrameNeeded = true;
			}
		}
	}
	if (rayFrameNeeded) {
		mRayFrameUbo = mContext.render->createUniformBuffer<RayFrameData>(rayFrameData());
	}
	UpdateScrollingDdgi(*mRenderPipeline, *mContext.render, cameraPosition);
	if (mRenderPipeline->mDescriptor.SurfaceCache) {
		const bool changed = mRenderPipeline->mDescriptor.ScreenProbes.SdfAtlas.empty()
			? mRaySceneChanged
			: UpdateSdfCacheLights(*mRenderPipeline, *mContext.render, SceneRenderData::findLightData(scene));
		UpdateSurfaceCache(*mRenderPipeline, *mContext.render, sceneSourcePath, changed || sdfMoved);
	}
	mContext.render->updateUniformBuffer(mShadowUbo, mShadowData);

	// Re-establish physical resources before applying disabled-stage aliases.
	for (const auto& [name, texture] : mRenderPipeline->mAllocatedTextures) {
		mRenderPipeline->mTextures.at(name) = texture;
	}
	const auto setFrameState = [&](const MATH::Vector4f& frameState) {
		if (mFrameData.FrameState.x != frameState.x) {
			mFrameData.FrameState = frameState;
			mContext.render->updateUniformBuffer(mFrameUbo, mFrameData);
		}
	};
	// Submit once, even when a pipeline has both world vectors and a geometry pass.
	PipelineStage* spriteStage = nullptr;
	for (const auto draw : { DrawContent::TRANSPARENT_GEOMETRY, DrawContent::FORWARD, DrawContent::VECTOR_WORLD }) {
		const auto found = std::ranges::find_if(
			mRenderPipeline->mStages, [draw](const auto& stage) { return stage->mDescriptor.Enabled && stage->mDrawContent == draw; });
		if (found != mRenderPipeline->mStages.end()) {
			spriteStage = found->get();
			break;
		}
	}
	std::unique_ptr<RenderFrameRecorder> frameRecorder;
	if (mInspectionRequested || mFrameCaptureRequested) {
		frameRecorder = std::make_unique<RenderFrameRecorder>(*mRenderPipeline, mFrameCount, mPipelineRevision, sceneSourcePath, mPresentationMode);
		frameRecorder->Snapshot->CpuFrameId = PROFILER::Profiler::CurrentFrameId();
		frameRecorder->Snapshot->SceneLifetime = scene.lifetime;
	}
	std::function<void(PipelineStage*, bool)> runStage;
	runStage = [&](PipelineStage* stage, bool graphManaged) {
		const auto event = frameRecorder ? frameRecorder->record(*stage, GRAPH::Queue::GRAPHICS, PassExecutionStatus::Executed) : 0;
		const auto skip = [&](const char* detail) {
			if (frameRecorder) {
				frameRecorder->skip(event, detail);
			}
		};
		if (!stage->mDescriptor.Enabled || (upscaleEnabled && (stage->mName == "TAA" || stage->mName == "fxaa"))) {
			skip(!stage->mDescriptor.Enabled ? "Disabled (may clear, bypass or run light init)" : "Replaced by upscaler");
			if (stage->mDrawContent == DrawContent::LIGHT_ACCUMULATION) {
				for (auto& init : mRenderPipeline->mLightPasses.at(stage->mDescriptor.LightPass).InitStages) {
					runStage(init.get(), false);
				}
				return;
			}
			for (const auto& [output, input] : stage->mDescriptor.Bypass) {
				mRenderPipeline->mTextures.at(output) = mRenderPipeline->mTextures.at(input);
			}
			if (stage->mDescriptor.Bypass.empty() && stage->mFrameBuffer) {
				mContext.render->setFrameBuffer(stage->mFrameBuffer);
				mContext.render->setClearColor(stage->mDescriptor.ClearValue);
				mContext.render->clear(stage->mDescriptor.ClearColor, stage->mDescriptor.ClearDepth, false);
				mContext.render->setFrameBuffer(nullptr);
			}
			return;
		}
		if (stage->mDescriptor.Once && stage->mExecuted) {
			skip("Already initialized (Once)");
			return;
		}
		if (stage->mDescriptor.UpdateInterval < 1) {
			throw std::runtime_error("Invalid stage update interval: " + stage->mName);
		}
		const bool cloudShadowUpdate = stage->mName == "CloudShadowMap" && mCloudShadowNeedsUpdate;
		if (stage->mName == "CloudShadowMap" && mEnvironmentState.CloudShadowMap.w > .5f && !cloudShadowUpdate) {
			skip("Cloud shadow map unchanged");
			return;
		}
		bool forceUpdate = cloudShadowUpdate;
#ifdef USE_EDITOR
		forceUpdate |= std::exchange(stage->mRefreshAfterShaderReload, false);
#endif
		if (stage->mDescriptor.UpdateInterval > 1 && mFrameCount == 0 && !forceUpdate) {
			skip("Update interval excludes first frame");
			return;
		}
		if (mFrameCount % stage->mDescriptor.UpdateInterval != 0 && !forceUpdate) {
			skip("Update interval");
			return;
		}
		IKIGAI_PROFILE_SCOPE("Record Render Graph Stage");
		IKIGAI_PROFILE_ZONE_TEXT(stage->mName.data(), stage->mName.size());
		// Geometric reprojection stays valid when only lighting history was invalidated.
		const auto content = stage->mDrawContent;
		const bool writesMotion = content == DrawContent::DEFERRED || content == DrawContent::GPU_SCENE_OCCLUSION_POST
			|| content == DrawContent::VIRTUAL_GEOMETRY_POST || content == DrawContent::VIRTUAL_GEOMETRY_RESOLVE
			|| stage->mName == "PrepareUpscaleVelocity" || stage->mName == "PrepareFrameGenMotion";
		setFrameState(writesMotion || mRenderPipeline->mPostProcess.usesCameraHistory(stage) ? cameraFrameState : lightingFrameState);
		auto stageProfile = mGpuProfiler.measure(stage->mName);
		auto stageStatistics = RenderStatistics::Get().measureStage(stage->mName);
		PROFILER::ProfilerSpy stageCpuProfile(PROFILER::Profiler::IsRecording() ? "Stage::" + stage->mName : std::string {});
		const bool vgVisibility = stage->mDrawContent == DrawContent::VIRTUAL_GEOMETRY_VISIBILITY;
		if (vgVisibility || stage->mDrawContent == DrawContent::VIRTUAL_GEOMETRY_RESOLVE) {
			auto& render = *mContext.render;
			render.setFrameBuffer(stage->mFrameBuffer);
			const MATH::Vector2f size(stage->mFrameBuffer->getWidth(), stage->mFrameBuffer->getHeight());
			render.setViewport({ { 0, 0 }, size });
			render.resetScissor();
			uboData.ViewportSize = size;
			render.updateUniformBuffer(mEngineUbo, uboData);
			const VG::VirtualGeometryDrawBindings bindings { mEngineUbo, mFrameUbo, mEmptyTexture };
			if (vgVisibility) {
				render.clearIntColorAttachment(0, -1, -1);
				virtualGeometry().drawVisibility(render, bindings, mRenderPipeline->mVgVisibilityShader, stage->mFrameBuffer);
			}
			else {
				virtualGeometry().resolveVisibility(render, bindings, *mRenderPipeline->mVgVisibilityIds);
			}
			return;
		}
		if (mRenderPipeline->mVgVisibilityIds && stage->mDrawContent == DrawContent::TRANSPARENT_GEOMETRY
			&& stage->mDescriptor.Material == "/materials/render/portable/forwardTransparent.mat" && stage->mMaterial->isDepthWriting()) {
			throw std::invalid_argument("Visibility pipeline transparent material must keep depth writing disabled");
		}
		if (stage->mDrawContent == DrawContent::GPU_SCENE_OCCLUSION_POST) {
#if defined(IKIGAI_USE_GPU_DRIVEN)
			auto& render = *mContext.render;
			if (stage == ordinaryPost
				&& mGpuScene->recordOcclusionPost(render, mRenderPipeline->mTextures.at(stage->mDescriptor.Bindings.at("Hzb")))) {
				render.setFrameBuffer(stage->mFrameBuffer);
				const MATH::Vector2f size(float(stage->mFrameBuffer->getWidth()), float(stage->mFrameBuffer->getHeight()));
				uboData.ViewportSize = size;
				render.updateUniformBuffer(mEngineUbo, uboData);
				render.setViewport({ { 0, 0 }, size });
				render.resetScissor();
				bindStage(*mGpuSceneStage);
				setDrawStage(*mGpuSceneStage);
				drawGpuScene();
				mOverrideMaterial.reset();
				mActiveStage = nullptr;
				mGpuSceneStage->mMaterial->unbind();
				render.setFrameBuffer(nullptr);
			}
			else {
				skip("No GPU scene occlusion post work");
			}
#else
			skip("GPU-driven submission unavailable");
#endif
			stage->mExecuted = true;
			return;
		}
		if (stage->mDrawContent == DrawContent::VIRTUAL_GEOMETRY_POST) {
			// Virtual geometry phase 2: compute outside the pass, then draw into the G-buffer without clearing it.
			auto& render = *mContext.render;
			const auto hzb = mRenderPipeline->mTextures.at(stage->mDescriptor.Bindings.at("Hzb"));
			if (mVirtualGeometry && mVirtualGeometry->recordOcclusionPost(render, hzb, &mGpuProfiler)) {
				render.setFrameBuffer(stage->mFrameBuffer);
				const MATH::Vector2f size(float(stage->mFrameBuffer->getWidth()), float(stage->mFrameBuffer->getHeight()));
				uboData.ViewportSize = size;
				mContext.render->updateUniformBuffer(mEngineUbo, uboData);
				render.setViewport({ { 0, 0 }, size });
				render.resetScissor();
				mVirtualGeometry->drawOcclusionPost(render, { mEngineUbo, mFrameUbo, mEmptyTexture });
				render.setFrameBuffer(nullptr);
			}
			else {
				skip("No virtual geometry occlusion post work");
			}
			stage->mExecuted = true;
			return;
		}
		if (stage->mDrawContent == DrawContent::LIGHT_ACCUMULATION) {
			auto& pass = mRenderPipeline->mLightPasses.at(stage->mDescriptor.LightPass);
			bool rayShadows = false;
			if (!pass.Descriptor.ShadowProviderStage.empty()) {
				const auto provider = std::find_if(pass.PrepareStages.begin(), pass.PrepareStages.end(),
					[&](const auto& value) { return value->mName == pass.Descriptor.ShadowProviderStage; });
				if (provider == pass.PrepareStages.end()) {
					throw std::runtime_error("Unknown shadow provider stage: " + pass.Descriptor.ShadowProviderStage);
				}
				rayShadows = (*provider)->mDescriptor.Enabled && bool((*provider)->mRayTracingProgram);
			}
			for (auto& init : pass.InitStages) {
				runStage(init.get(), false);
			}
			int used = 0, shadowed = 0, rasterCaptures = 0;
			struct RestoreCapture {
				int& index;
				~RestoreCapture() {
					index = -1;
				}
			} restoreCapture { mCaptureLightIndex };
			for (size_t i = 0; i < mLights.size(); ++i) {
				const auto& light = mLights[i];
				const bool rectangle = light.type == static_cast<int>(Light::Type::RECTANGLE) - 1;
				if (light.type < 0 || (light.type > 2 && !rectangle) || light.intensity <= 0) {
					continue;
				}
				const int id = i < mLightObjectIds.size() ? mLightObjectIds[i] : -1;
				if (!pass.Descriptor.LightIds.empty()
					&& std::find(pass.Descriptor.LightIds.begin(), pass.Descriptor.LightIds.end(), id) == pass.Descriptor.LightIds.end()) {
					continue;
				}
				mCaptureLightIndex = static_cast<int>(i);
				mShadowData.LightIndices = { -1, -1, -1, 0 };
				const bool hasShadow = light.shadowEnabled && (pass.Descriptor.ShadowBudget < 0 || shadowed < pass.Descriptor.ShadowBudget);
				float nearPlane = .1f, farPlane = 100.f;
				bool captured = false;
				for (auto& capture : pass.CaptureStages) {
					const auto& type = capture->mDescriptor.ShadowType;
					const int captureType = type == "directional" ? 1 : type == "spot" ? 2 : 0;
					// A streamed rectangle uses radial blocker depths from its centre.
					// Only the linear-distance cube contract supports area filtering.
					if (captureType != light.type && !(rectangle && type == "pointCube")) {
						continue;
					}
					if (type == "pointCube") {
						auto scalar = [&](const std::string& key) {
							auto it = capture->mDescriptor.Uniforms.find(key);
							return it == capture->mDescriptor.Uniforms.end() ? std::get<float>(capture->mDefaults.at(key))
																			 : std::get<float>(it->second);
						};
						nearPlane = scalar("data_UBONear");
						farPlane = scalar("data_UBOFar");
					}
					else {
						farPlane = capture->mDescriptor.ShadowRange;
					}
					if (hasShadow && !rayShadows) {
						runStage(capture.get(), false);
						++rasterCaptures;
						captured = true;
					}
				}
				if (light.shadowNear > 0) {
					nearPlane = light.shadowNear;
				}
				if (light.shadowFar > 0) {
					farPlane = light.shadowFar;
				}
				if (!std::isfinite(nearPlane) || !std::isfinite(farPlane) || nearPlane <= 0 || farPlane <= nearPlane) {
					throw std::runtime_error("Invalid per-light shadow range");
				}
				const bool shadowAvailable = captured || (hasShadow && rayShadows);
				if (shadowAvailable) {
					++shadowed;
				}
				mCurrentShadow = CurrentShadowUBO {};
				for (int c = 0; c < 4; ++c) {
					mCurrentShadow.Matrices[c] = mShadowData.Matrices[light.type == 2 ? 4 : c];
				}
				mCurrentShadow.CascadeSplits = mShadowData.CascadeSplits;
				mCurrentShadow.CascadeFilter = mShadowData.CascadeFilter;
				mCurrentShadow.Penumbra = mShadowData.Penumbra;
				std::ranges::copy(mShadowData.ShadowPages, mCurrentShadow.ShadowPages);
				mCurrentShadow.PositionRange = { light.pos[0], light.pos[1], light.pos[2], farPlane };
				mCurrentShadow.Settings = { mShadowData.Settings.x, nearPlane, farPlane, 0 };
				const bool volume = !rectangle && (pass.Descriptor.VolumeLightLimit < 0 || used < pass.Descriptor.VolumeLightLimit);
				mCurrentShadow.LightInfo = { static_cast<float>(i), static_cast<float>(light.type), shadowAvailable ? 1.f : 0.f, volume ? 1.f : 0.f };
				// Each queued resolve owns a distinct immutable buffer snapshot.
				mCurrentShadowUbo = mContext.render->createUniformBuffer<CurrentShadowUBO>(mCurrentShadow);
				for (auto& prepare : pass.PrepareStages) {
					runStage(prepare.get(), false);
				}
				for (auto& resolve : pass.ResolveStages) {
					runStage(resolve.get(), false);
				}
				++used;
			}
			mCaptureLightIndex = -1;
			mShadowData.LightIndices = { -1, -1, -1, 0 };
			mContext.render->updateUniformBuffer(mShadowUbo, mShadowData);
			if (!stage->mExecuted) {
				std::cout << "LIGHT_ACCUMULATION " << pass.Descriptor.Name << " lights=" << used << " shadows=" << shadowed
						  << " shadow_provider=" << (rayShadows ? "ray" : "raster") << " raster_captures=" << rasterCaptures << std::endl;
			}
			stage->mExecuted = true;
			return;
		}
		if (stage->mDrawContent == DrawContent::COMPUTE) {
			if (stage->mCompute) {
				if (stage->mCompute->Bypassed || !stage->mCompute->Resolved) {
					skip("Compute bypassed or unavailable");
				}
				runComputeStage(*stage, false, graphManaged);
				return;
			}
			if (!stage->mDescriptor.Program.empty()) {
				if (!stage->mRayTracingProgram) {
					skip("Ray query program unavailable (bypass)");
				}
				runRayTracingStage(*stage);
				return;
			}
			if (!stage->mMaterial || stage->mDescriptor.DispatchTexture.empty()) {
				throw std::runtime_error("Compute requires material and DispatchTexture");
			}
			bindStage(*stage);
			const auto target = mRenderPipeline->mTextures.at(stage->mDescriptor.DispatchTexture);
			const auto& ref = stage->mMaterial->getShader()->getReflection();
			auto ceilDiv = [](size_t n, uint32_t d) {
				if (!d) {
					throw std::runtime_error("Invalid compute local size");
				}
				return static_cast<uint32_t>((n + d - 1) / d);
			};
			mContext.render->dispatch(ceilDiv(target->getWidth(), ref.mLocalSize[0]), ceilDiv(target->getHeight(), ref.mLocalSize[1]),
				ceilDiv(std::max<size_t>(1, target->getDepth()), ref.mLocalSize[2]));
			stage->mExecuted = true;
			std::cout << "Pipeline compute: " << stage->mName << std::endl;
			return;
		}
		if (stage->mDrawContent == DrawContent::RAY_TRACE) {
			if (!stage->mRayTracingProgram) {
				skip("Ray tracing program unavailable (bypass)");
			}
			runRayTracingStage(*stage);
			return;
		}
		if (stage->mDrawContent == DrawContent::FRAME_GENERATION) {
			if (mPresentationMode == PresentationMode::EditorViewport) {
				skip("Frame generation unavailable in editor viewport");
				stage->mExecuted = true;
				return;
			}
			if (DriverInterface::settings.frameGeneration.technology != FrameGenerationType::OFF
				&& !presentationDriver->mFrameGenerationStatus.Supported && stage->mDescriptor.Unsupported == "ERROR") {
				throw UnsupportedFrameGeneration(presentationDriver->mFrameGenerationStatus.Reason);
			}
			const auto& b = stage->mDescriptor.Bindings;
			FrameGenerationInputs f = temporalCamera;
			f.Color = mRenderPipeline->mTextures.at(b.at("Color"));
			f.UI = mRenderPipeline->mTextures.at(b.at("UI"));
			f.Depth = mRenderPipeline->mTextures.at(b.at("Depth"));
			f.MotionVectors = mRenderPipeline->mTextures.at(b.at("MotionVectors"));
			f.RenderSize = renderSize;
			f.DisplaySize = displaySize;
			f.Jitter = mJitter;
			f.PreviousJitter = mPreviousJitter;
			f.View = cameraComponent.getCamera().getViewMatrix();
			f.Projection = unjitteredProjection;
			f.Position = uboData.ViewPos;
			f.Right = { f.View(0, 0), f.View(0, 1), f.View(0, 2) };
			f.Up = { f.View(1, 0), f.View(1, 1), f.View(1, 2) };
			f.Forward = { -f.View(2, 0), -f.View(2, 1), -f.View(2, 2) };
			f.Near = cameraComponent.getNear();
			f.Far = cameraComponent.getFar();
			f.VerticalFov = cameraComponent.getFov() * 3.14159265358979323846f / 180.f;
			f.DeltaMilliseconds = mFrameData.FrameState.y * 1000.f;
			f.RealFrameId = temporalCamera.RealFrameId;
			f.Reset = temporalCamera.Reset || frameGenerationStarting;
			// SDK tagging and interpolation commands must follow the graph's producers.
			mContext.render->flush();
			presentationDriver->dispatchFrameGeneration(f);
			auto& screenshot = CAPTURE::ScreenshotService::Get();
			if (screenshot.pending() && screenshot.textureName().empty() && presentationDriver->mFrameGeneration
				&& presentationDriver->mFrameGenerationStatus.Active && presentationDriver->mFrameGeneration->composesUI()) {
				presentationDriver->screenshotReadback().setSource(f.Color, f.UI);
			}
			if (stage->mDescriptor.Unsupported == "ERROR" && !presentationDriver->mFrameGenerationStatus.Reason.empty()) {
				throw UnsupportedFrameGeneration(presentationDriver->mFrameGenerationStatus.Reason);
			}
			if (!presentationDriver->mFrameGenerationStatus.Active) {
				skip("Frame generation inactive");
			}
			stage->mExecuted = true;
			return;
		}
		if (stage->mDrawContent == DrawContent::UPSCALE && mRenderPipeline->mUpscaler) {
			const auto& bindings = stage->mDescriptor.Bindings;
			auto texture = [&](const char* name, bool required = true) -> std::shared_ptr<TextureInterface> {
				auto found = bindings.find(name);
				if (found == bindings.end()) {
					if (required) {
						throw std::runtime_error(stage->mName + ": missing UPSCALE binding " + name);
					}
					return {};
				}
				return mRenderPipeline->mTextures.at(found->second);
			};
			UpscaleFrameInputs f;
			f.Color = texture("Color");
			f.Depth = texture("Depth");
			f.MotionVectors = texture("MotionVectors");
			f.Output = texture("Output");
			f.Exposure = texture("Exposure", false);
			f.Reactive = texture("Reactive", false);
			f.Transparency = texture("Transparency", false);
			f.RenderSize = renderSize;
			f.DisplaySize = displaySize;
			f.Jitter = mJitter;
			f.Near = cameraComponent.getNear();
			f.Far = cameraComponent.getFar();
			f.VerticalFov = cameraComponent.getFov() * 3.14159265358979323846f / 180.f;
			f.DeltaMilliseconds = mFrameData.FrameState.y * 1000.f;
			f.Reset = temporalCamera.Reset;
			f.Sharpness = mRenderPipeline->mUpscalerSettings.sharpness;
			try {
				// Keep native SDK commands in replay order with the graph barriers and input producers.
				auto failure = std::make_shared<std::exception_ptr>();
				auto* upscaler = mRenderPipeline->mUpscaler.get();
				mContext.render->execute([upscaler, f, failure] {
					try {
						upscaler->dispatch(f);
					} catch (...) {
						*failure = std::current_exception();
					}
				});
				mContext.render->flush();
				if (*failure) {
					std::rethrow_exception(*failure);
				}
				if (!stage->mExecuted || f.Reset) {
					std::cout << "UPSCALE_DISPATCH " << mRenderPipeline->mUpscalerStatus.Implementation << " reset=" << f.Reset << '\n';
				}
				mRenderPipeline->mHistory.markValid(historyEffectBit(HistoryEffect::Upscaler));
				stage->mExecuted = true;
				return;
			} catch (const UnsupportedUpscaler& error) {
				if (stage->mDescriptor.Unsupported == "ERROR") {
					throw;
				}
				mRenderPipeline->mUpscalerStatus.Supported = false;
				mRenderPipeline->mUpscalerStatus.Reason = error.what();
				mRenderPipeline->mUpscalerFailed = true;
				mRenderPipeline->mHistory.invalidate(
					HistoryReason::ResourceUpdate, historyEffectBit(HistoryEffect::Upscaler) | historyEffectBit(HistoryEffect::Presentation));
				std::cerr << "UPSCALER_FALLBACK " << error.what() << '\n';
				// Draw the stage's spatial fallback for this already-rendered frame.
			}
		}
		auto& render = *mContext.render;
		const auto outputFrameBuffer = stage->mFrameBuffer
			? stage->mFrameBuffer
			: (mPresentationMode == PresentationMode::EditorViewport ? mEditorViewportFrameBuffer : nullptr);
		render.setFrameBuffer(outputFrameBuffer);
		const auto size = outputFrameBuffer ? MATH::Vector2f(outputFrameBuffer->getWidth(), outputFrameBuffer->getHeight())
											: MATH::Vector2f(float(sz.x), float(sz.y));
		uboData.ViewportSize = size;
		mContext.render->updateUniformBuffer(mEngineUbo, uboData);
		render.setViewport({ { 0, 0 }, size });
		render.resetScissor();
		auto clearValue = stage->mDescriptor.ClearValue;
#ifdef OCULUS
		if (!outputFrameBuffer && mContext.window->passthroughActive())
			clearValue = { 0, 0, 0, 0 };
#endif
		render.setClearColor(clearValue);
		render.clear(stage->mDescriptor.ClearColor, stage->mDescriptor.ClearDepth, false);
		if (stage->mName == "TAA" && stage->mDefaults.contains("data_UBOJitter")) {
			stage->mDefaults.at("data_UBOJitter") = mJitter;
		}
		if (stage->mName == "PrepareFrameGenMotion") {
			// G-buffer motion excludes projection jitter for both native
			// TAA and upscalers. Frame generation uses that same motion.
			stage->mDefaults["data_UBOJitterDelta"] = MATH::Vector2f {};
		}
		if (stage->mDescriptor.PresentationSink && stage->mDrawContent == DrawContent::QUAD) {
			stage->mDefaults["data_UBOCompositeUI"]
				= int(!(presentationDriver->mFrameGeneration && presentationDriver->mFrameGeneration->composesUI()));
		}
		if (stage->mMaterial) {
			bindStage(*stage);
		}
		if (stage->mResolved.ProjectedDecalsBinding) {
			bindProjectedDecals(scene, cameraComponent.getCamera().getFrustum(), *stage->mResolved.ProjectedDecalsBinding);
		}
		setDrawStage(*stage);
		if (stage->mDrawContent == DrawContent::SHADOW) {
			GpuScene* gpuShadows = nullptr;
#if defined(IKIGAI_USE_GPU_DRIVEN)
			if (gpuSnapshot && mRenderPipeline->mDescriptor.Execution.GpuShadowViews) {
				gpuShadows = mGpuScene.get();
			}
#endif
			captureShadows(*stage, shadowChunks, cameraPosition, unjitteredViewProjection, size, gpuShadows);
		}
		else if (stage->mDrawContent == DrawContent::QUAD || stage->mDrawContent == DrawContent::UPSCALE) {
			if (!stage->mMaterial) {
				throw std::runtime_error("Fullscreen stage requires Material: " + stage->mName);
			}
			render.draw(mFullscreenMesh, PrimitiveMode::TRIANGLES, 1);
		}
		else if (stage->mDrawContent == DrawContent::GUI) {
			renderGui(scene);
#if USE_IMGUI
			if (stage->mDescriptor.IncludeEditorUI && mPresentationMode == PresentationMode::Window) {
				render.flush();
				presentationDriver->renderPresentationUI(stage->mFrameBuffer);
			}
#endif
		}
		else if (stage->mDrawContent == DrawContent::PRIMITIVES_WORLD || stage->mDrawContent == DrawContent::PRIMITIVES_SCREEN) {
			mPrimitives.render(render, MATH::Matrix4f::Transpose(uboData.View * uboData.Projection), size,
				stage->mDrawContent == DrawContent::PRIMITIVES_WORLD ? PrimitiveSpace::World : PrimitiveSpace::Screen);
		}
		else if (stage->mDrawContent == DrawContent::WEATHER) {
			if (auto* environment = ECS::EnvironmentSystem::active(scene)) {
				if (!mParticleRenderer) {
					mParticleRenderer = std::make_shared<ParticleRenderer>();
				}
				mParticleRenderer->drawWeather(*environment, render, uboData.View, uboData.View * uboData.Projection, mEmptyTexture,
					mRenderPipeline->mTextures.at("CloudDepth"));
			}
		}
		else if (stage->mDrawContent == DrawContent::VECTOR_WORLD) {
			renderGui(scene, true);
		}
		else {
			const auto drawOpaque = [&](const Drawable& drawable) {
#if defined(IKIGAI_USE_GPU_DRIVEN)
				if (gpuSnapshot && stage == mGpuSceneStage && mGpuScene->contains(drawable)) {
					return;
				}
#endif
				drawDrawable(drawable);
			};
			for (auto& chunk : chunks) {
				if (stage->mDrawContent == DrawContent::FORWARD || stage->mDrawContent == DrawContent::DEFERRED
					|| stage->mDrawContent == DrawContent::SHADOW) {
					const bool batch = stage->mDescriptor.BatchOpaque && !gpuSnapshot;
					submitOpaque(chunk.opaqueDrawablesForward, batch, drawOpaque);
					submitOpaque(chunk.opaqueDrawablesDeferred, batch, drawOpaque);
				}
				if (stage->mDrawContent == DrawContent::FORWARD || stage->mDrawContent == DrawContent::TRANSPARENT_GEOMETRY) {
					for (const auto& [distance, drawable] : chunk.transparentDrawablesForward) {
						drawDrawable(drawable);
					}
					for (const auto& [distance, drawable] : chunk.transparentDrawablesDeferred) {
						drawDrawable(drawable);
					}
				}
			}
#if defined(IKIGAI_USE_GPU_DRIVEN)
			if (gpuSnapshot && stage == mGpuSceneStage) {
				drawGpuScene();
			}
#endif
			if (stage->mDrawContent == DrawContent::DEFERRED && stage->mName == "Geometry" && mVirtualGeometry) {
				mVirtualGeometry->drawGeometry(render, { mEngineUbo, mFrameUbo, mEmptyTexture });
			}
		}
		const bool defaultParticles = stage->mDrawContent == DrawContent::TRANSPARENT_GEOMETRY || stage->mDrawContent == DrawContent::FORWARD;
		if (stage->mDescriptor.DrawParticles.value_or(defaultParticles)) {
			if (!mParticleRenderer) {
				mParticleRenderer = std::make_shared<ParticleRenderer>();
			}
			mParticleRenderer->drawWorld(scene, render, uboData.View, uboData.View * uboData.Projection,
				{ outputFrameBuffer, mFullscreenMesh, mEngineUbo, mFrameUbo, mLights, mEnvironmentState });
		}
		if (stage == spriteStage) {
			renderDirectionalSprites(scene, cameraComponent.getProjectionMode() == Camera::ProjectionMode::ORTHOGRAPHIC);
			if (hairDebug) {
				hairDebug->render(render, MATH::Matrix4f::Transpose(uboData.View * uboData.Projection), size, PrimitiveSpace::World);
			}
		}
		mOverrideMaterial.reset();
		mActiveStage = nullptr;
		if (stage->mMaterial) {
			stage->mMaterial->unbind();
		}
		render.setFrameBuffer(nullptr);
		stage->mExecuted = true;
		if (stage->mName == "CloudShadowMap") {
			mCloudShadowNeedsUpdate = false;
		}
		if (stage->mDescriptor.Once) {
			std::cout << "Pipeline init: " << stage->mName << std::endl;
		}
		else if (stage->mDescriptor.UpdateInterval > 1 && stage->mName != "CloudShadowMap") {
			std::cout << "Pipeline update: " << stage->mName << std::endl;
		}
	};
	std::optional<PROFILER::ProfilerSpy> submitCpuProfile(std::in_place, "GameRenderer::submitStages");
	if (!mRenderPipeline->mIsInitialized) {
		for (auto& stage : mRenderPipeline->mStartStages) {
			runStage(stage.get(), false);
		}
		mRenderPipeline->mIsInitialized = true;
	}
	const bool asyncCompute = mRenderPipeline->mDescriptor.Execution.AsyncCompute && presentationDriver->hasGraphComputeQueue();
	bool computePending = false;
	for (const auto& pass : mRenderPipeline->mGraphPlan.Schedule) {
		if (asyncCompute && pass.WaitForCompute) {
			mContext.render->execute([presentationDriver] { presentationDriver->joinGraphCompute(); });
			computePending = false;
		}
		if (auto activations = mRenderPipeline->mAliasActivations.find(pass.Id); activations != mRenderPipeline->mAliasActivations.end()) {
			mContext.render->execute([presentationDriver, textures = activations->second] {
				for (const auto& texture : textures) {
					presentationDriver->activateAliasedRenderTarget(*texture);
				}
			});
		}
		const auto& barriers = mRenderPipeline->mGraphBarriers[pass.Id];
		if (barriers.Conservative || !barriers.Buffers.empty()) {
			mContext.render->execute([presentationDriver, conservative = barriers.Conservative, uav = barriers.Uav, buffers = barriers.Buffers] {
				if (conservative) {
					presentationDriver->renderGraphBarrier(uav);
				}
				for (const auto& buffer : buffers) {
					presentationDriver->renderGraphBufferBarrier(buffer.Buffer, buffer.Transition);
				}
			});
		}
		for (const auto& image : barriers.Images) {
			// Resolve the current allocation when recording, so resize and delayed replay use the right texture.
			mContext.render->execute([presentationDriver, texture = *image.Slot, transition = image.Transition] {
				presentationDriver->renderGraphImageBarrier(*texture, transition);
			});
		}
		auto* stage = mRenderPipeline->mStageIndex[pass.Id];
		if (asyncCompute && pass.ExecutionQueue == GRAPH::Queue::ASYNC_COMPUTE
			&& (stage->mCompute->AsyncImageProgramBindings.empty() || presentationDriver->supportsGraphComputeImages())) {
			if (frameRecorder) {
				const bool bypassed = stage->mCompute->Bypassed || !stage->mCompute->Resolved;
				frameRecorder->record(*stage, GRAPH::Queue::ASYNC_COMPUTE, bypassed ? PassExecutionStatus::Skipped : PassExecutionStatus::Executed,
					bypassed ? "Compute bypassed or unavailable" : "");
			}
			IKIGAI_PROFILE_SCOPE("Record Async Compute Stage");
			IKIGAI_PROFILE_ZONE_TEXT(stage->mName.data(), stage->mName.size());
			setFrameState(lightingFrameState);
			runComputeStage(*stage, true);
			computePending = true;
		}
		else {
			runStage(stage, barriers.ComputeBarriersCovered);
		}
	}
	if (computePending) {
		mContext.render->execute([presentationDriver] { presentationDriver->joinGraphCompute(); });
	}
	mVirtualGeometryShadows.endFrame();
	if (mVirtualGeometry) {
		mVirtualGeometry->endFrame();
	}
	submitCpuProfile.reset();
	auto& screenshot = CAPTURE::ScreenshotService::Get();
#if USE_CAPTURE
	// Resolve only the scene input of Present. No backbuffer, editor overlay or client-selected attachment.
	if (screenshot.previewPending(scene.lifetime)) {
		const auto& desc = mRenderPipeline->mDescriptor;
		std::shared_ptr<TextureInterface> color;
		const auto hasUI = [](const auto& stage) { return stage.IncludeEditorUI; };
		if (DriverInterface::settings.backend == RenderSettings::Backend::OPENGL && !std::ranges::any_of(desc.Stages, hasUI)
			&& !std::ranges::any_of(desc.StartStages, hasUI)) {
			for (const auto& stage : mRenderPipeline->mStages) {
				if (stage->mName != "Present" || stage->mDrawContent != DrawContent::QUAD || !stage->mExecuted) {
					continue;
				}
				const auto& uniforms = stage->mDescriptor.Uniforms;
				auto it = uniforms.find("Scene");
				auto* name = it == uniforms.end() ? nullptr : std::get_if<std::string>(&it->second);
				if (name && mRenderPipeline->mTextures.contains(*name)
					&& (!desc.Graph.Enabled || std::ranges::find(desc.Graph.Exports, *name) != desc.Graph.Exports.end())) {
					color = mRenderPipeline->mTextures.at(*name);
				}
			}
		}
		mContext.render->flush();
		ScreenshotReadback::capturePreview(*mContext.render->getDriver(), color, mFrameCount);
	}
#endif
	if (screenshot.pending() && !screenshot.textureName().empty()) {
		auto& readback = mContext.render->getDriver()->screenshotReadback();
		const auto& name = screenshot.textureName();
		const auto& descriptor = mRenderPipeline->mDescriptor;
		const auto source = mRenderPipeline->mTextures.find(name);
		if (source == mRenderPipeline->mTextures.end()) {
			readback.fail("Unknown screenshot texture: " + name);
		}
		else if (descriptor.Graph.Enabled
			&& std::find(descriptor.Graph.Exports.begin(), descriptor.Graph.Exports.end(), name) == descriptor.Graph.Exports.end()
			&& std::none_of(descriptor.Textures.begin(), descriptor.Textures.end(),
				[&](const auto& texture) { return texture.Name == name && texture.History; })) {
			readback.fail("Screenshot texture is not exported by the render graph: " + name);
		}
		else {
			readback.setSource(source->second);
		}
	}
	mRenderPipeline->advanceHistory(*mContext.render);
	if (rayTracingActive) {
		++mRaySample;
	}
	mPreviousViewProjection = viewProjection;
	mPreviousRelativeViewProjection = relativeProjection;
	mPreviousRelativeCamera = relativeCamera;
	mPreviousJitter = mJitter;
	mPreviousUnjitteredViewProjection = unjitteredViewProjection;
	mPreviousCamera = &cameraComponent;
	mRenderPipeline->mHistory.markValid(historyEffectBit(HistoryEffect::Presentation));
	if (mFrameCount % 60 == 59) {
		logHistoryCounters(false);
	}
	if (frameRecorder) {
		if (mInspectionRequested) {
			mLatestInspection = frameRecorder->Snapshot;
			mInspectionRequested = false;
		}
		if (mFrameCaptureRequested) {
			mCapturedFrame = frameRecorder->Snapshot;
			mFrameCaptureRequested = false;
		}
	}
}

namespace {
	// A directional shadow map only clips casters along its two image axes.
	// Keep the full depth range and the original instance order in each cascade.
	std::shared_ptr<InstanceBatch> CullDirectionalShadowInstances(const Drawable& drawable, const MATH::Matrix4f& lightViewProjection) {
		const auto& deformation = drawable.material->deformation();
		if (!drawable.mesh || drawable.skeleton || drawable.animationPlayable || drawable.facialAnimation || drawable.hairCards
			|| drawable.mAnimOffset || drawable.mAnimLocalTransform || drawable.mAnimGlobalTransform || drawable.mesh->vertexLayout()
			|| !drawable.mesh->morphTargets().empty() || deformation.Mode == DeformationMode::Fur || drawable.material->getGPUInstances() != 1) {
			return drawable.instances;
		}
		const auto& sphere = drawable.mesh->getBoundingSphere();
		if (!(sphere.radius > 0.f)) {
			return drawable.instances;
		}
		// deformWorld rotates the offset from the root towards offset + bend while
		// preserving its length. The displacement is at most twice the clamped bend.
		const float padding = deformation.Mode == DeformationMode::None ? 0.f : 2.f * deformation.MaxBend;
		const auto* light = lightViewProjection.getData();
		const MATH::Vector3f axes[] = { { light[0], light[1], light[2] }, { light[4], light[5], light[6] } };
		const float limits[] = { 1.0001f + padding * MATH::Vector3f::Length(axes[0]), 1.0001f + padding * MATH::Vector3f::Length(axes[1]) };
		const auto& transforms = drawable.instances->transforms();
		std::vector<InstanceTransform> visible;
		size_t firstOutside = transforms.size();
		for (size_t index = 0; index < transforms.size(); ++index) {
			const auto& transform = transforms[index];
			const auto& world = transform.World;
			const auto center = lightViewProjection.transform(world.transform(sphere.position));
			const auto outside = [&](size_t axis) {
				// The transpose maps the projection axis into local space, including nonuniform scale.
				const auto localAxis = world.transformInverseDirection(axes[axis]);
				const float extent = sphere.radius * MATH::Vector3f::Length(localAxis);
				return std::abs(center[axis]) > limits[axis] + extent;
			};
			if (outside(0) || outside(1)) {
				if (firstOutside == transforms.size()) {
					firstOutside = index;
					visible.insert(visible.end(), transforms.begin(), transforms.begin() + index);
				}
			}
			else if (firstOutside != transforms.size()) {
				visible.push_back(transform);
			}
		}
		if (firstOutside == transforms.size()) {
			return drawable.instances;
		}
		return visible.empty() ? nullptr : std::make_shared<InstanceBatch>(std::move(visible));
	}

	// Project rigid mesh bounds onto the XY axes of the orthographic cascade or
	// page. Keeping depth unrestricted also preserves casters ahead of receivers.
	// Deformed and instanced geometry may extend beyond the source sphere.
	bool IntersectsDirectionalShadow(const Drawable& drawable, const MATH::Matrix4f& lightViewProjection) {
		if (!drawable.mesh || drawable.instances || drawable.skeleton || drawable.animationPlayable || drawable.facialAnimation
			|| drawable.mesh->vertexLayout() || !drawable.mesh->morphTargets().empty()
			|| drawable.material->deformation().Mode != DeformationMode::None || drawable.material->getGPUInstances() != 1) {
			return true;
		}
		const auto& sphere = drawable.mesh->getBoundingSphere();
		if (!(sphere.radius > 0.f)) {
			return true;
		}
		auto projection = lightViewProjection * drawable.world;
		const auto center = projection * MATH::Vector4f(sphere.position, 1.f);
		for (uint8_t axis = 0; axis < 2; ++axis) {
			const MATH::Vector3f row { projection(axis, 0), projection(axis, 1), projection(axis, 2) };
			if (std::abs(center[axis]) > 1.f + sphere.radius * MATH::Vector3f::Length(row)) {
				return false;
			}
		}
		return true;
	}
}

void GameRenderer::captureShadows(PipelineStage& active, const std::vector<RenderChunk>& shadowChunks, const MATH::Vector3f& cameraPosition,
	const MATH::Matrix4f& cameraViewProjection, const MATH::Vector2f& size, GpuScene* gpuScene) {
	auto* stage = &active;
	auto& render = *mContext.render;

	if (!stage->mMaterial || !stage->mFrameBuffer) {
		throw std::runtime_error("Shadow stage requires material and framebuffer");
	}
#if defined(IKIGAI_USE_GPU_DRIVEN)
	if (gpuScene) {
		if (!mOverrideMaterial
			|| !SupportsGpuSceneInstancing(
				*stage->mMaterial, "/shaders/render/portable/shadow.shader", "/shaders/render/portable/pointShadowCube.shader")) {
			gpuScene = nullptr;
		}
	}
#endif
	const auto& type = stage->mDescriptor.ShadowType;
	const int lightType = type == "directional" ? 1 : type == "spot" ? 2 : (type == "point" || type == "pointCube") ? 0 : -2;
	int index = mCaptureLightIndex;
	for (size_t i = 0; index < 0 && i < mLights.size(); ++i) {
		if (mLights[i].type == lightType && mLights[i].shadowEnabled
			&& (stage->mDescriptor.ShadowLightId < 0 || (i < mLightObjectIds.size() && mLightObjectIds[i] == stage->mDescriptor.ShadowLightId))) {
			index = static_cast<int>(i);
			break;
		}
	}
	if (index >= 0) {
		const auto& light = mLights[index];
		MATH::Vector3f position(light.pos[0], light.pos[1], light.pos[2]);
		auto direction = MATH::Vector3f::Normalize(MATH::Vector3f(light.forward[0], light.forward[1], light.forward[2]));
		const bool cube = type == "pointCube";
		const float nearPlane = mCaptureLightIndex >= 0 && light.shadowNear > 0 ? light.shadowNear
			: cube																? std::get<float>(stage->mMaterial->get("data_UBONear"))
																				: .1f;
		const float range = mCaptureLightIndex >= 0 && light.shadowFar > 0 ? light.shadowFar
			: cube														   ? std::get<float>(stage->mMaterial->get("data_UBOFar"))
																		   : std::max(stage->mDescriptor.ShadowRange, 1.0f);
		if (!std::isfinite(nearPlane) || !std::isfinite(range) || nearPlane <= 0 || range <= nearPlane) {
			throw std::runtime_error("Invalid point shadow near/far");
		}
		if (cube) {
			mShadowData.Settings.y = nearPlane;
		}
		const int faces = lightType == 1 ? 4 : lightType == 0 ? 6 : 1;
		const int columns = lightType == 1 ? 2 : lightType == 0 ? 3 : 1, rows = faces / columns;
		const int base = lightType == 1 ? 0 : lightType == 2 ? 4 : 5;
		const bool singleCascade = lightType == 1 && stage->mDescriptor.SingleDirectionalCascade;
		const auto shadowShader = mOverrideMaterial ? mOverrideMaterial->getShader() : nullptr;
		const bool cullInstances = lightType == 1 && shadowShader && shadowShader->mPath == "/shaders/render/portable/shadow.shader"
			&& shadowShader->pbrLayerVariant() == "/shaders/render/portable/shadowLayered.shader";
		if (lightType == 1) {
			mShadowData.LightIndices.x = static_cast<float>(index);
			// Keep the 2x2 atlas layout even when only the outermost tile is rendered.
			const auto& filter = stage->mDescriptor.ShadowFilter;
			const auto fractions = filter.CascadeFractions;
			const float splitRange = singleCascade ? 0.f : range;
			mShadowData.CascadeSplits = { splitRange * fractions.x, splitRange * fractions.y, splitRange * fractions.z, range };
			mShadowData.CascadeFilter = { filter.BiasTexels, filter.NormalBiasTexels, filter.SlopeBiasTexels, filter.BlendFraction };
			const float angularRadius = filter.AngularRadiusDegrees * std::numbers::pi_v<float> / 180.f;
			mShadowData.Penumbra = { std::tan(angularRadius), filter.MaxRadiusTexels, static_cast<float>(filter.PcssCascades), range * 2.f };
			mShadowData.ShadowPages[0].x = 0.f;
		}
		if (lightType == 2) {
			mShadowData.LightIndices.y = static_cast<float>(index);
		}
		if (lightType == 0) {
			mShadowData.LightIndices.z = static_cast<float>(index);
			mShadowData.PointPositionRange = { position.x, position.y, position.z, range };
		}
		const MATH::Vector3f directions[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		const MATH::Vector3f ups[6] = { { 0, -1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 }, { 0, -1, 0 } };
		const int firstFace = cube ? stage->mDescriptor.ShadowFace : singleCascade ? 3 : 0;
		for (int face = firstFace; face < (cube ? firstFace + 1 : faces); ++face) {
			MATH::Matrix4f view, proj;
			const bool requestPages
				= lightType == 1 && face == 0 && stage->mDescriptor.VirtualShadowMap.Enabled && VirtualShadowPages::supports(size);
			if (lightType == 1) {
				const float radius = mShadowData.CascadeSplits[face];
				const auto up = std::abs(direction.y) > .95f ? MATH::Vector3f(0, 0, 1) : MATH::Vector3f(0, 1, 0);
				// Derive the light basis independently of camera coordinates. Snap the translation
				// in light space using each tile's actual resolution, before culling casters.
				view = MATH::Matrix4f::CreateView(-direction, MATH::Vector3f {}, up);
				for (std::uint8_t axis = 0; axis < 3; ++axis) {
					const MATH::Vector3f basis { view(axis, 0), view(axis, 1), view(axis, 2) };
					view(axis, 3) = -MATH::Vector3f::Dot(cameraPosition, basis);
					if (axis < 2 && stage->mDescriptor.ShadowFilter.Stabilize) {
						const float pixels = axis == 0 ? size.x : size.y;
						const float resolution = requestPages ? pixels - 2.f * VirtualShadowPages::Border * VirtualShadowPages::Grid : pixels * .5f;
						const float texel = 2.f * radius / std::max(1.f, resolution);
						view(axis, 3) = std::round(view(axis, 3) / texel) * texel;
					}
				}
				view(2, 3) -= range;
				proj = MATH::Matrix4f::CreateOrthographic(-radius, radius, -radius, radius, 0.f, range * 2.f);
			}
			else {
				const auto dir = lightType == 0 ? directions[face] : direction;
				const auto up = lightType == 0 ? ups[face] : (std::abs(dir.y) > .95f ? MATH::Vector3f(0, 0, 1) : MATH::Vector3f(0, 1, 0));
				view = MATH::Matrix4f::CreateView(position, position + dir, up);
				const float fov = lightType == 0 ? 90.0f : std::clamp(light.outerCutoff * 2, 1.0f, 175.0f);
				// Near is a radial cutoff, while projection clips axially.
				proj = MATH::Matrix4f::CreatePerspective(fov, 1.0f, cube ? nearPlane / std::sqrt(3.0f) : nearPlane, range);
			}
			const bool explicitApi = DriverInterface::settings.backend != RenderSettings::Backend::OPENGL;
			const auto fullViewProjection = proj * view;
			VirtualShadowPages pages;
			if (requestPages) {
				pages = RequestVirtualShadowPages(stage->mDescriptor.VirtualShadowMap, cameraViewProjection, explicitApi, cameraPosition,
					mShadowData.CascadeSplits.x, fullViewProjection, size, mShadowData.ShadowPages);
			}
			const bool vgCasters = lightType == 1 && stage->mVgShadowShader && mVirtualGeometry && mVirtualGeometry->settings().Enabled;
			if (explicitApi) {
				auto correction = MATH::Matrix4f::Identity;
				correction(2, 2) = .5f;
				correction(2, 3) = .5f;
				proj = correction * proj;
			}
			// Cube addressing has the same -Y face rule on all APIs. Explicit APIs
			// reverse the viewport Y convention; compensate only capture projection.
			if (cube && explicitApi) {
				auto flip = MATH::Matrix4f::Identity;
				flip(1, 1) = -1;
				proj = flip * proj;
			}
			// Receivers address the entire virtual tile. Only the caster pass gets
			// the cropped matrix. Rebuild all requested pages after each atlas clear.
			const auto receiverMatrix = proj * view;
			mShadowData.Matrices[base + face] = MATH::Matrix4f::Transpose(receiverMatrix);
			for (uint32_t slot = 0; slot < std::max(1u, pages.Count); ++slot) {
				const bool paged = pages.Count != 0;
				auto crop = paged ? pages.crop(slot) : MATH::Matrix4f::Identity;
				const auto casterMatrix = paged ? crop * fullViewProjection : fullViewProjection;
				Frustum frustum;
				if (gpuScene || vgCasters) {
					frustum.make(casterMatrix);
				}
#if defined(IKIGAI_USE_GPU_DRIVEN)
				const bool gpuCasters = gpuScene && gpuScene->recordShadow(render, frustum);
#endif
				const auto vp = paged ? MATH::Matrix4f::Transpose(crop * receiverMatrix) : mShadowData.Matrices[base + face];
				mShadowPassUbo = render.createUniformBuffer<MATH::Matrix4f>(vp);
				if (cube) {
					mPointShadowPassUbo = render.createUniformBuffer<PointShadowPassUBO>(
						{ vp, { position.x, position.y, position.z, range }, { nearPlane, range, 0, 0 } });
					render.setViewport({ { 0, 0 }, size });
				}
				else if (paged) {
					render.setViewport({ pages.origin(slot), pages.Size });
				}
				else {
					render.setViewport(
						{ { size.x / columns * (face % columns), size.y / rows * (face / columns) }, { size.x / columns, size.y / rows } });
				}
				if (vgCasters) {
					VG::VirtualGeometryView shadowView;
					shadowView.Frustum = frustum.getPlanes();
					shadowView.Orthographic = true;
					shadowView.ProjectionScale = (paged ? pages.Size.y : size.y / rows) * crop(1, 1) * proj(1, 1) * 0.5f;
					const Depth depth { stage->mMaterial->isDepthTest() ? stage->mMaterial->getDepthFunc() : DepthFunction::ALWAYS,
						stage->mMaterial->isDepthWriting() };
					mVirtualGeometryShadows.record(
						render, shadowView, stage->mDescriptor.VirtualGeometryShadows, stage->mVgShadowShader, mShadowPassUbo, depth);
				}
				const auto drawCaster = [&](const Drawable& drawable) {
					if (drawable.material && drawable.material->isCastShadow()) {
						if (vgCasters && mVirtualGeometryShadows.replaces(drawable)) {
							return;
						}
#if defined(IKIGAI_USE_GPU_DRIVEN)
						if (gpuCasters && gpuScene->containsShadow(drawable)) {
							return;
						}
#endif
						if (lightType == 1 && !IntersectsDirectionalShadow(drawable, casterMatrix)) {
							return;
						}
						if (cullInstances && drawable.instances) {
							auto visible = CullDirectionalShadowInstances(drawable, casterMatrix);
							if (!visible) {
								return;
							}
							if (visible != drawable.instances) {
								auto clipped = drawable;
								clipped.instances = std::move(visible);
								drawDrawable(clipped);
								return;
							}
						}
						drawDrawable(drawable);
					}
				};
				for (const auto& chunk : shadowChunks) {
					const bool batch = stage->mDescriptor.BatchOpaque && !gpuScene && !vgCasters;
					submitOpaque(chunk.opaqueDrawablesForward, batch, drawCaster);
					submitOpaque(chunk.opaqueDrawablesDeferred, batch, drawCaster);
				}
#if defined(IKIGAI_USE_GPU_DRIVEN)
				if (gpuCasters) {
					drawGpuScene(true);
				}
#endif
			}
		}
	}
	mContext.render->updateUniformBuffer(mShadowUbo, mShadowData);
}

namespace {
#if !defined(IKIGAI_GL_HAS_SSBO)
	void PadLightsForEsUbo(std::vector<LightOGL>& lights) {
		// Native Metal uses variable-length storage buffers even when the platform GL profile has no SSBOs.
		if (DriverInterface::settings.backend == RenderSettings::Backend::METAL) {
			return;
		}
		if (lights.size() > MAX_LIGHTS) {
			lights.resize(MAX_LIGHTS);
		}
		else {
			lights.resize(MAX_LIGHTS, LightOGL::Inactive());
		}
	}
#endif
}

void GameRenderer::updateLights(SCENE_SYSTEM::Scene& scene) {
	auto lightMatrices = SceneRenderData::findLightData(scene, &mLightObjectIds);
	if (lightMatrices.empty()) {
		lightMatrices.push_back(LightOGL::Inactive());
	}
#if !defined(IKIGAI_GL_HAS_SSBO)
	PadLightsForEsUbo(lightMatrices);
#endif
	mContext.render->updateStorageBuffer(mLightSSBO, lightMatrices);
	mLights = std::move(lightMatrices);
}

void GameRenderer::updateLightsInFrustum(SCENE_SYSTEM::Scene& scene, const Frustum& frustum) {
	auto lightMatrices = SceneRenderData::findLightDataInFrustum(scene, frustum, &mLightObjectIds);
	if (lightMatrices.empty()) {
		lightMatrices.push_back(LightOGL::Inactive());
	}
#if !defined(IKIGAI_GL_HAS_SSBO)
	PadLightsForEsUbo(lightMatrices);
#endif
	mContext.render->updateStorageBuffer(mLightSSBO, lightMatrices);
	mLights = std::move(lightMatrices);
}

const RenderGraphPipeline& GameRenderer::getCurrentPipeline() const {
	if (!mRenderPipeline) {
		throw std::runtime_error("Render pipeline is not ready");
	}
	return *mRenderPipeline;
}

#ifdef USE_EDITOR
void GameRenderer::shadersReloaded(const std::vector<const ShaderInterface*>& shaders) noexcept {
	if (!mRenderPipeline || shaders.empty()) {
		return;
	}
	auto& pipeline = *mRenderPipeline;
	const auto updated = [&](const ShaderInterface* shader) { return shader && std::ranges::find(shaders, shader) != shaders.end(); };
	const auto refresh = [&](PipelineStage& stage) {
		stage.mExecuted = false;
		stage.mRefreshAfterShaderReload = true;
		if (stage.mName == "CloudShadowMap") {
			mCloudShadowNeedsUpdate = true;
		}
	};
	const auto refreshVariants = [&](const PipelineStage& stage, const ShaderInterface& shader, bool baseChanged) {
		const auto id = reinterpret_cast<ShaderInterface::Id>(stage.mMaterial.get());
		auto it = mPbrPassMaterials.lower_bound({ id, 0, 0 });
		bool changed = false;
		while (it != mPbrPassMaterials.end() && std::get<0>(it->first) == id) {
			auto current = it++;
			if (!baseChanged) {
				changed |= current->second && updated(current->second->getShader().get());
				continue;
			}
			if (std::get<1>(current->first) == shader.generation()) {
				continue;
			}
			// Preserve a live layered shader even if its draft exists only in memory.
			// Reuse only the variants belonging to the resolved pass.
			auto entry = mPbrPassMaterials.extract(current);
			if (stage.mResolved.Shader.get() == &shader && std::get<1>(entry.key()) == stage.mResolved.Generation) {
				std::get<1>(entry.key()) = shader.generation();
				mPbrPassMaterials.insert(std::move(entry));
			}
		}
		return changed;
	};
	const auto visit = [&](RenderGraphPipeline::StagesArr& stages) {
		bool changed = false;
		for (auto& stage : stages) {
			const auto shader = stage->mMaterial ? stage->mMaterial->getShader() : nullptr;
			const bool baseChanged = updated(shader.get());
			const bool variantChanged = shader && stage->mDescriptor.OverrideMaterial && refreshVariants(*stage, *shader, baseChanged);
			if (baseChanged && stage->mResolved.Shader == shader) {
				// Apply validates fixed slots and buffer layouts. Keep the resolved resources and overrides.
				if (stage->mCompute) {
					for (auto* dispatch : { &stage->mCompute->BufferShader, &stage->mCompute->TextureWrite }) {
						if (*dispatch && (*dispatch)->Shader.lock() == shader && (*dispatch)->Generation == stage->mResolved.Generation) {
							(*dispatch)->Generation = shader->generation();
						}
					}
				}
				stage->mResolved.Generation = shader->generation();
			}
			if (baseChanged || variantChanged || updated(stage->mVgShadowShader.get())
				|| (stage->mDrawContent == DrawContent::VIRTUAL_GEOMETRY_VISIBILITY && updated(pipeline.mVgVisibilityShader.get()))) {
				refresh(*stage);
				changed = true;
			}
		}
		return changed;
	};
	const auto readsUpdatedOutput = [](const PipelineStage& consumer, const RenderGraphPipeline::StagesArr& producers) {
		return std::ranges::any_of(producers, [&](const auto& source) {
			if (!source->mRefreshAfterShaderReload || !source->mFrameBuffer) {
				return false;
			}
			const auto& targets = source->mFrameBuffer->getTextures();
			return std::ranges::any_of(consumer.mResolved.Textures, [&](const auto& input) {
				return *input.Slot && (*input.Slot == source->mFrameBuffer->getDepth() || std::ranges::find(targets, *input.Slot) != targets.end());
			});
		});
	};
	const bool startupChanged = visit(pipeline.mStartStages);
	if (startupChanged) {
		pipeline.mIsInitialized = false;
		// Startup passes run in declaration order. A changed bake can feed another Once pass.
		for (auto& stage : pipeline.mStartStages) {
			if (!stage->mRefreshAfterShaderReload && readsUpdatedOutput(*stage, pipeline.mStartStages)) {
				refresh(*stage);
			}
		}
	}
	bool stagesChanged = visit(pipeline.mStages);
	for (auto& [name, pass] : pipeline.mLightPasses) {
		bool changed = visit(pass.InitStages);
		changed |= visit(pass.CaptureStages);
		changed |= visit(pass.PrepareStages);
		changed |= visit(pass.ResolveStages);
		if (changed) {
			for (auto& stage : pipeline.mStages) {
				if (stage->mDrawContent == DrawContent::LIGHT_ACCUMULATION && stage->mDescriptor.LightPass == name) {
					refresh(*stage);
					stagesChanged = true;
				}
			}
		}
	}
	if (startupChanged || stagesChanged) {
		for (const auto& pass : pipeline.mGraphPlan.Schedule) {
			auto& stage = *pipeline.mStageIndex[pass.Id];
			if (stage.mRefreshAfterShaderReload) {
				continue;
			}
			const bool dependencyChanged = std::ranges::any_of(pass.Barriers,
				[&](const auto& barrier) { return barrier.Before && pipeline.mStageIndex[barrier.Before->Pass]->mRefreshAfterShaderReload; });
			if (dependencyChanged || (startupChanged && readsUpdatedOutput(stage, pipeline.mStartStages))
				|| (stagesChanged && readsUpdatedOutput(stage, pipeline.mStages))) {
				refresh(stage);
			}
		}
	}
	// Scene materials can contribute to temporal history without being stage materials.
	resetTemporalHistory(HistoryReason::ResourceUpdate);
}
#endif

void GameRenderer::setPipeline(std::unique_ptr<RenderGraphPipeline>&& renderPipeline) {
#if defined(IKIGAI_USE_GPU_DRIVEN)
	// Releasing bindless slots can synchronize with the driver. Keep the old graph alive until it succeeds.
	if (mGpuSceneMaterials) {
		mGpuSceneMaterials->clear(*mContext.render);
		mGpuSceneMaterials.reset();
	}
#endif
	mActiveStage = nullptr;
	mOverrideMaterial.reset();
	mPreviousCamera = nullptr;
	mRayScene.reset();
	mRayTopLevels.clear();
	mRayTriangles.reset();
	mRayInstances.reset();
	mRayLightSSBO.reset();
	mRayLights.clear();
	mRayTopologyHash = 0;
	mRayMaterialHash = 0;
	mRayDynamicHash = 0;
	mRaySample = 0;
	mSkinningPoses.clear();
	mRayAlbedoMaps.clear();
	mRayWhite.reset();
	mRayFrameUbo.reset();
	mRaySceneChanged = true;
	if (mRenderPipeline) {
		mRetiredHistoryCounters.add(mRenderPipeline->mHistory.counters());
	}
	if (renderPipeline) {
		renderPipeline->mHistory.invalidate(HistoryReason::PipelineReload);
	}
	mRenderPipeline = std::move(renderPipeline);
	++mPipelineRevision;
	mLatestInspection.reset();
	mGpuProfiler.reset();
#if defined(IKIGAI_USE_GPU_DRIVEN)
	mGpuSceneStage = nullptr;
	mGpuScene.reset();
	if (mRenderPipeline->mDescriptor.Execution.DrivenMode.value_or(SubmissionMode::CPU) != SubmissionMode::CPU) {
		const auto geometry = std::ranges::find_if(mRenderPipeline->mStages, [](const auto& stage) {
			return stage->mDrawContent == DrawContent::DEFERRED && stage->mName == "Geometry" && stage->mDescriptor.OverrideMaterial
				&& stage->mMaterial && SupportsGpuSceneInstancing(*stage->mMaterial, OrdinaryGeometryShader, OrdinaryEmissiveGeometryShader);
		});
		if (geometry != mRenderPipeline->mStages.end()) {
			mGpuSceneStage = geometry->get();
		}
		else {
			std::cout << "GPU_SCENE_FALLBACK requires the portable Geometry pass\n";
		}
	}
	if (mGpuSceneStage && mRenderPipeline->mDescriptor.Execution.GpuMaterialTable
		&& DriverInterface::settings.backend == RenderSettings::Backend::DIRECTX12
		&& mGpuSceneStage->mMaterial->getShader()->mPath == OrdinaryGeometryShader) {
		const auto capabilities = mContext.render->getDriver()->bindlessCapabilities();
		if (capabilities.sampledTextures && capabilities.storageBuffers && capabilities.nonUniformIndexing
			&& capabilities.maxSampledTextures >= 128) {
			try {
				mGpuSceneMaterials = std::make_unique<GpuSceneMaterials>(*mContext.render, *mGpuSceneStage->mMaterial);
			} catch (const std::exception& error) {
				std::cerr << "GPU_SCENE_MATERIAL_FALLBACK " << error.what() << '\n';
			}
			if (mGpuSceneMaterials && mRenderPipeline->mDescriptor.Execution.GpuGeometryPool) {
				try {
					mGpuSceneMaterials->loadGeometryPass(*mContext.render, *mGpuSceneStage->mMaterial);
				} catch (const std::exception& error) {
					std::cerr << "GPU_SCENE_GEOMETRY_FALLBACK " << error.what() << '\n';
				}
			}
		}
	}
#else
	if (mRenderPipeline->mDescriptor.Execution.DrivenMode == SubmissionMode::GPU) {
		std::cout << "GPU_SCENE_FALLBACK ordinary GPU submission is disabled in this build\n";
	}
#endif
	mCloudShadowAnchorValid = false;
	mCloudShadowNeedsUpdate = true;
	mAtmosphereCache = {};
	mAtmosphereTransmittanceStage = nullptr;
	mAtmosphereSkyViewStage = nullptr;
	mAtmosphereAerialStage = nullptr;
	for (auto& stage : mRenderPipeline->mStartStages) {
		if (stage->mName == "AtmosphereTransmittance") {
			mAtmosphereTransmittanceStage = stage.get();
		}
		else if (stage->mName == "AtmosphereSkyView") {
			mAtmosphereSkyViewStage = stage.get();
		}
		else if (stage->mName == "AtmosphereAerial") {
			mAtmosphereAerialStage = stage.get();
		}
	}
	mPbrPassMaterials.clear();
}

#ifdef OCULUS
void GameRenderer::renderSceneOculus(XrCompositionLayerProjectionView& layerView, render_target_t& rtarget, XrPosef& stagePose, uint32_t viewID) {
	(void)stagePose;

	const auto input = mContext.sceneInput();
	if (input.loading || !input.scene) {
		const auto& rect = layerView.subImage.imageRect;
#ifdef VULKAN_BACKEND
		mContext.render->resetFrameBuffer();
		mContext.render->setViewport({ { 0, 0 }, { float(rect.extent.width), float(rect.extent.height) } });
		mContext.render->resetScissor();
		mContext.render->setClearColor(0.f, 0.f, 0.f, mContext.window->passthroughActive() ? 0.f : 1.f);
		mContext.render->clear(true, true, false);
#else
		glBindFramebuffer(GL_FRAMEBUFFER, rtarget.fbo_id);
		glViewport(rect.offset.x, rect.offset.y, rect.extent.width, rect.extent.height);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glClearColor(0.f, 0.f, 0.f, mContext.window->passthroughActive() ? 0.f : 1.f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
#endif
		if (auto* loading = input.scene) {
			uboData.ViewportSize = { float(rect.extent.width), float(rect.extent.height) };
			uboData.Time = static_cast<float>(TIME::Timer::GetInstance().getTimeSinceStart().count());
			mContext.render->updateUniformBuffer(mEngineUbo, uboData);
			renderGui(*loading);
		}
#ifndef VULKAN_BACKEND
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
#endif
		return;
	}

	auto& scene = *input.scene;
	auto mainCamera = scene.findMainCamera();
	if (!mainCamera) {
		return;
	}

	ECS::CameraComponent* cameraComp = mainCamera.get();
	if (auto* vrCamera = dynamic_cast<ECS::VrCameraComponent*>(cameraComp)) {
		auto eyeObject = (viewID == 0) ? vrCamera->left : vrCamera->right;
		if (eyeObject) {
			if (auto eyeCamera = eyeObject->getComponent<ECS::CameraComponent>()) {
				cameraComp = eyeCamera.get();
			}
		}
	}

	auto& window = *mContext.window;
	const int view_x = layerView.subImage.imageRect.offset.x;
	const int view_y = layerView.subImage.imageRect.offset.y;
	const int view_w = layerView.subImage.imageRect.extent.width;
	const int view_h = layerView.subImage.imageRect.extent.height;
	window.setSize(static_cast<unsigned int>(view_w), static_cast<unsigned int>(view_h));

#ifdef VULKAN_BACKEND
	mContext.render->resetFrameBuffer();
	mContext.render->setViewport({ { float(view_x), float(view_y) }, { float(view_w), float(view_h) } });
	mContext.render->resetScissor();
	mContext.render->setClearColor(window.passthroughActive() ? MATH::Vector4f { 0, 0, 0, 0 } : MATH::Vector4f { 0.05f, 0.05f, 0.08f, 1.f });
	mContext.render->clear(true, true, false);
#else
	glBindFramebuffer(GL_FRAMEBUFFER, rtarget.fbo_id);
	glViewport(view_x, view_y, view_w, view_h);
	glEnable(GL_DEPTH_TEST);
	if (window.passthroughActive()) {
		glClearColor(0, 0, 0, 0);
	}
	else {
		glClearColor(0.05f, 0.05f, 0.08f, 1.0f);
	}
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

#endif
	// renderScene converts GL depth to [0,1] and DriverVk flips the viewport once.
	XrMatrix4x4f matP {};
	XrMatrix4x4f matV {};
	XrMatrix4x4f matC {};
	XrMatrix4x4f_CreateProjectionFov(&matP, GRAPHICS_OPENGL_ES, layerView.fov, cameraComp->getNear(), cameraComp->getFar());

	const XrVector3f scale = { 1.0f, 1.0f, 1.0f };
	XrMatrix4x4f_CreateTranslationRotationScale(&matC, &layerView.pose.position, &layerView.pose.orientation, &scale);
	XrMatrix4x4f_InvertRigidBody(&matV, &matC);

	auto toMat4 = [](const XrMatrix4x4f& from) {
		MATH::Matrix4f to(from.m[0], from.m[1], from.m[2], from.m[3], from.m[4], from.m[5], from.m[6], from.m[7], from.m[8], from.m[9], from.m[10],
			from.m[11], from.m[12], from.m[13], from.m[14], from.m[15]);
		return MATH::Matrix4f::Transpose(to);
	};
	cameraComp->getCamera().cacheViewMatrix(toMat4(matV));
	cameraComp->getCamera().cacheProjectionMatrix(toMat4(matP));
#ifdef VULKAN_BACKEND
	if (const auto* second = window.secondView()) {
		XrMatrix4x4f_CreateProjectionFov(&matP, GRAPHICS_OPENGL_ES, second->fov, cameraComp->getNear(), cameraComp->getFar());
		XrMatrix4x4f_CreateTranslationRotationScale(&matC, &second->pose.position, &second->pose.orientation, &scale);
		XrMatrix4x4f_InvertRigidBody(&matV, &matC);
		auto correction = MATH::Matrix4f::Identity;
		correction(2, 2) = .5f;
		correction(2, 3) = .5f;
		uboData.RightViewProjection = MATH::Matrix4f::Transpose(correction * toMat4(matP) * toMat4(matV));
	}
#endif

	renderScene(scene, *cameraComp, input.sourcePath, viewID);

#ifndef VULKAN_BACKEND
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
#endif
}
#endif
} // namespace IKIGAI::RENDER

namespace IKIGAI::RENDER {
// Validate resolved capture settings before a reload can mutate stages/resources.
static void ValidateShadowSettings(const RenderGraphPipeline::Descriptor& desc) {
	for (const auto& stage : desc.StartStages) {
		if (stage.ShadowType == "pointCube") {
			throw std::runtime_error("Point cube capture must run every frame, not in StartStages");
		}
	}
	std::map<std::string, std::set<int>> faces;
	std::map<std::string, std::tuple<int, float, float>> contracts;
	for (const auto* stages : { &desc.StartStages, &desc.Stages }) {
		for (const auto& stage : *stages) {
			if (stage.VirtualShadowMap.Enabled
				&& (stages == &desc.StartStages || stage.Draw != DrawContent::SHADOW || stage.ShadowType != "directional"
					|| stage.SingleDirectionalCascade || stage.Once || stage.UpdateInterval != 1 || !stage.ClearColor || !stage.ClearDepth
					|| stage.ClearValue.x != 1.f || !stage.VirtualShadowMap.MaxPages
					|| stage.VirtualShadowMap.MaxPages > VirtualShadowPages::Capacity)) {
				throw std::runtime_error("VirtualShadowMap requires a cleared per-frame directional CSM stage with 1 to 16 pages: " + stage.Name);
			}
			if (stage.ShadowType == "directional") {
				const auto& filter = stage.ShadowFilter;
				const auto splits = filter.CascadeFractions;
				const auto within = [](float x, float low, float high) { return x >= low && x <= high; };
				if (!std::isfinite(stage.ShadowRange) || stage.ShadowRange <= .1f
					|| !(splits.x > 0 && splits.x < splits.y && splits.y < splits.z && splits.z < 1) || !within(filter.BlendFraction, 0, .5f)
					|| !within(filter.BiasTexels, 0, 16) || !within(filter.NormalBiasTexels, 0, 16) || !within(filter.SlopeBiasTexels, 0, 16)
					|| filter.PcssCascades < 0 || filter.PcssCascades > 4 || !within(filter.AngularRadiusDegrees, 0, 45)
					|| !within(filter.MaxRadiusTexels, 1, 64)) {
					throw std::runtime_error("Invalid directional shadow settings: " + stage.Name);
				}
			}
			if (stage.ShadowType != "pointCube") {
				continue;
			}
			auto fail = [&] { throw std::runtime_error("Invalid pointCube contract: " + stage.Name); };
			const auto frame
				= std::find_if(desc.FrameBuffers.begin(), desc.FrameBuffers.end(), [&](const auto& f) { return f.Name == stage.FrameBuffer; });
			if (stage.Draw != DrawContent::SHADOW || stage.Once || stage.UpdateInterval != 1 || !stage.Enabled || !stage.ClearColor
				|| !stage.ClearDepth || stage.ClearValue.x != 1 || stage.ShadowFace < 0 || stage.ShadowFace > 5 || frame == desc.FrameBuffers.end()
				|| frame->Layer != stage.ShadowFace || frame->Mip != 0 || frame->Textures.size() != 1 || frame->Depth.empty()) {
				fail();
			}
			const auto color = std::find_if(desc.Textures.begin(), desc.Textures.end(), [&](const auto& t) { return t.Name == frame->Textures[0]; });
			const auto depth = std::find_if(desc.Textures.begin(), desc.Textures.end(), [&](const auto& t) { return t.Name == frame->Depth; });
			if (color == desc.Textures.end() || depth == desc.Textures.end()) {
				fail();
			}
			const auto& r = color->Resource;
			const auto& d = depth->Resource;
			if (!color->Path.empty() || !depth->Path.empty() || r.texType != TextureType::TEXTURE_CUBE || r.pixelType != PixelFormat::R_FLOAT
				|| r.width <= 0 || r.height != r.width || r.depth != 6 || r.mipMapCount != 1 || r.useMipmap || r.minFilter != MinMagFilter::NEAREST
				|| r.magFilter != MinMagFilter::NEAREST || d.texType != TextureType::DEPTH || d.width != r.width || d.height != r.height) {
				fail();
			}
			auto loaded = UTILS::FromJson<MaterialResource>(stage.Material);
			if (loaded.isErr()) {
				fail();
			}
			auto uniforms = loaded.unwrap().Uniforms;
			for (const auto& [name, value] : stage.Uniforms) {
				std::visit([&](const auto& v) { uniforms[name] = v; }, value);
			}
			auto scalar = [&](const std::string& name) {
				if (!uniforms.contains(name) || !std::holds_alternative<float>(uniforms.at(name))) {
					fail();
					return 0.f;
				}
				return std::get<float>(uniforms.at(name));
			};
			const float nearPlane = scalar("data_UBONear"), farPlane = scalar("data_UBOFar");
			if (!std::isfinite(nearPlane) || !std::isfinite(farPlane) || nearPlane <= 0 || farPlane <= nearPlane) {
				fail();
			}
			const auto contract = std::make_tuple(stage.ShadowLightId, nearPlane, farPlane);
			if (contracts.contains(color->Name) && contracts.at(color->Name) != contract) {
				fail();
			}
			contracts[color->Name] = contract;
			if (!faces[color->Name].insert(stage.ShadowFace).second) {
				fail();
			}
		}
	}
	if (faces.size() > 1) {
		throw std::runtime_error("Only one shadowed point cubemap is supported");
	}
	if (!faces.empty()) {
		for (const auto& stage : desc.Stages) {
			if (stage.ShadowType == "point") {
				throw std::runtime_error("Point atlas and cube captures cannot share one shadow light slot");
			}
		}
	}
	for (const auto& [name, written] : faces) {
		if (written.size() != 6) {
			throw std::runtime_error("Point cubemap requires six capture stages: " + name);
		}
	}
}
static RenderGraphPipeline::Descriptor ResolvePipelineSettings(const RenderGraphPipeline::Descriptor& descriptor) {
	auto resolved = descriptor;
#ifdef OCULUS
	// Direct forward graphs can target the acquired eye instead of foveating only a final copy.
	if (resolved.DirectXrOutput) {
		if (resolved.Stages.size() < 2 || resolved.Stages.back().Draw != DrawContent::QUAD || !resolved.Stages.back().FrameBuffer.empty()
			|| resolved.FrameBuffers.size() != 1) {
			throw std::invalid_argument("DirectXrOutput requires a single target followed by a present quad");
		}
		resolved.Stages.pop_back();
		for (auto& stage : resolved.Stages) {
			if (stage.FrameBuffer != resolved.FrameBuffers.front().Name
				|| (stage.Draw != DrawContent::FORWARD && stage.Draw != DrawContent::GUI && stage.Draw != DrawContent::VECTOR_WORLD
					&& stage.Draw != DrawContent::CLEAR)) {
				throw std::invalid_argument("Unsupported direct XR stage: " + stage.Name);
			}
			stage.FrameBuffer.clear();
		}
		resolved.FrameBuffers.clear();
		resolved.Textures.clear();
	}
#endif
	RenderGraphPipeline::SettingsDescriptor merged;
	auto apply = [&](RenderGraphPipeline::SettingsDescriptor settings) {
		if (settings.MaterialAnisotropy) {
			const int level = *settings.MaterialAnisotropy;
			if (level < 1 || level > 16 || (level & (level - 1)) != 0) {
				throw std::invalid_argument("MaterialAnisotropy must be 1, 2, 4, 8 or 16");
			}
			resolved.Settings.MaterialAnisotropy = level;
		}
		for (const auto& group : settings.Groups) {
			for (const auto& path : group.Materials) {
				for (const auto& [name, value] : group.Uniforms) {
					const auto alias = group.Rename.find(path);
					const auto key = alias != group.Rename.end() && alias->second.contains(name) ? alias->second.at(name) : name;
					settings.Materials[path][key] = value;
				}
			}
		}
		for (const auto& [path, uniforms] : settings.Materials) {
			for (const auto& [name, value] : uniforms) {
				merged.Materials[path][name] = value;
			}
		}
		for (const auto& replacement : settings.Textures) {
			auto target = std::find_if(resolved.Textures.begin(), resolved.Textures.end(), [&](const auto& t) { return t.Name == replacement.Name; });
			if (target == resolved.Textures.end()) {
				throw std::runtime_error("Pipeline settings reference unknown texture: " + replacement.Name);
			}
			*target = replacement;
		}
	};
	apply(descriptor.Settings);
	if (!descriptor.SettingsAsset.empty()) {
		auto result = UTILS::FromJson<RenderGraphPipeline::SettingsDescriptor>(descriptor.SettingsAsset);
		if (result.isErr()) {
			throw std::runtime_error("Pipeline settings asset: " + result.unwrapErr().text);
		}
		apply(result.unwrap());
	}
	RenderGraphPipeline::configureProjectedDecals(resolved);
	std::vector<std::vector<PipelineStage::Descriptor>*> groups = { &resolved.StartStages, &resolved.Stages };
	for (auto& pass : resolved.LightPasses) {
		groups.push_back(&pass.InitStages);
		groups.push_back(&pass.CaptureStages);
		groups.push_back(&pass.PrepareStages);
		groups.push_back(&pass.ResolveStages);
	}
	for (auto* stages : groups) {
		for (auto& stage : *stages) {
			if (!merged.Materials.contains(stage.Material)) {
				continue;
			}
			auto uniforms = merged.Materials.at(stage.Material);
			// Explicit stage values (face, roughness, quality) take precedence.
			for (const auto& [name, value] : stage.Uniforms) {
				uniforms[name] = value;
			}
			stage.Uniforms = std::move(uniforms);
		}
	}
	ResolveScreenProbes(resolved);
	ResolveTemporalDenoisers(resolved);
	auto validation = resolved;
	for (const auto& pass : resolved.LightPasses) {
		if (pass.ShadowBudget < -1 || pass.VolumeLightLimit < -1) {
			throw std::runtime_error("Invalid light pass budget");
		}
		for (const auto* children : { &pass.InitStages, &pass.CaptureStages, &pass.PrepareStages, &pass.ResolveStages }) {
			for (const auto& child : *children) {
				if (child.Draw == DrawContent::LIGHT_ACCUMULATION || child.Once || child.UpdateInterval != 1 || !child.Enabled) {
					throw std::runtime_error("Invalid light pass child: " + child.Name);
				}
			}
		}
		validation.Stages.insert(validation.Stages.end(), pass.CaptureStages.begin(), pass.CaptureStages.end());
		int point = 0, spot = 0, directional = 0;
		for (const auto& capture : pass.CaptureStages) {
			if (capture.Draw != DrawContent::SHADOW || capture.ShadowLightId >= 0 || !capture.OverrideMaterial) {
				throw std::runtime_error("Managed capture must use the current light: " + capture.Name);
			}
			if (capture.ShadowType == "pointCube") {
				++point;
			}
			else if (capture.ShadowType == "spot") {
				++spot;
			}
			else if (capture.ShadowType == "directional") {
				++directional;
			}
			else {
				throw std::runtime_error("Unsupported managed shadow type: " + capture.Name);
			}
			if (capture.ShadowType != "pointCube" && (!std::isfinite(capture.ShadowRange) || capture.ShadowRange <= .1f)) {
				throw std::runtime_error("Invalid projected shadow range: " + capture.Name);
			}
		}
		if (point != 6 || spot != 1 || directional != 1) {
			throw std::runtime_error("Managed lights require six point faces, spot and directional capture");
		}
		for (const auto& resolve : pass.ResolveStages) {
			if (resolve.Draw != DrawContent::QUAD || !resolve.Additive || resolve.ClearColor || resolve.ClearDepth) {
				throw std::runtime_error("Per-light resolve must accumulate without clearing: " + resolve.Name);
			}
		}
	}
	for (const auto& stage : resolved.Stages) {
		if (stage.Draw == DrawContent::LIGHT_ACCUMULATION
			&& std::count_if(resolved.LightPasses.begin(), resolved.LightPasses.end(), [&](const auto& p) { return p.Name == stage.LightPass; })
				!= 1) {
			throw std::runtime_error("Unknown light pass: " + stage.LightPass);
		}
	}
	ValidateShadowSettings(validation);
	auto rejectFG = [](const auto& stages) {
		for (const auto& stage : stages) {
			if (stage.Draw == DrawContent::FRAME_GENERATION) {
				throw std::runtime_error("FRAME_GENERATION is allowed only in the main per-frame stage list");
			}
		}
	};
	rejectFG(resolved.StartStages);
	for (const auto& pass : resolved.LightPasses) {
		rejectFG(pass.InitStages);
		rejectFG(pass.CaptureStages);
		rejectFG(pass.PrepareStages);
		rejectFG(pass.ResolveStages);
	}
	std::set<std::string> produced, fgInputs;
	unsigned fgCount = 0;
	for (const auto& stage : resolved.Stages) {
		if (!stage.Enabled) {
			continue;
		}
		std::set<std::string> writes(stage.Writes.begin(), stage.Writes.end());
		if (!stage.DispatchTexture.empty()) {
			writes.insert(stage.DispatchTexture);
		}
		if (!stage.FrameBuffer.empty()) {
			const auto frame = std::find_if(
				resolved.FrameBuffers.begin(), resolved.FrameBuffers.end(), [&](const auto& f) { return f.Name == stage.FrameBuffer; });
			if (frame != resolved.FrameBuffers.end()) {
				writes.insert(frame->Textures.begin(), frame->Textures.end());
				if (!frame->Depth.empty()) {
					writes.insert(frame->Depth);
				}
			}
		}
		for (const auto& output : writes) {
			if (fgInputs.contains(output)) {
				throw std::runtime_error("FG input is overwritten after FRAME_GENERATION: " + output);
			}
		}
		if (stage.Draw == DrawContent::FRAME_GENERATION) {
			if (++fgCount > 1) {
				throw std::runtime_error("Only one main FRAME_GENERATION stage is allowed");
			}
			if (!writes.empty() || !stage.Material.empty() || !stage.Program.empty()) {
				throw std::runtime_error("FRAME_GENERATION must not write a framebuffer or use a shader material");
			}
			for (const char* key : { "Color", "Depth", "MotionVectors", "UI" }) {
				if (!stage.Bindings.contains(key)) {
					throw std::runtime_error("Missing FG input: " + std::string(key));
				}
				const auto& name = stage.Bindings.at(key);
				const auto resource = std::find_if(resolved.Textures.begin(), resolved.Textures.end(), [&](const auto& t) { return t.Name == name; });
				const bool scene = std::string_view(key) == "Color" || std::string_view(key) == "UI";
				const auto format = scene			   ? PixelFormat::RGBA_INT
					: std::string_view(key) == "Depth" ? PixelFormat::DEPTH32_FLOAT
													   : PixelFormat::RG_FLOAT;
				const auto size = scene ? RenderGraphPipeline::TextureDesc::SizeBase::DISPLAY : RenderGraphPipeline::TextureDesc::SizeBase::RENDER;
				if (resource == resolved.Textures.end() || resource->Resource.pixelType != format || resource->Size != size || resource->Scale != 1
					|| resource->Resource.width || resource->Resource.height) {
					throw std::runtime_error("Invalid FG texture format/size: " + name);
				}
				if (!produced.contains(name)) {
					throw std::runtime_error("FG texture must be produced each frame before the FG stage: " + name);
				}
				fgInputs.insert(name);
			}
		}
		if (!stage.Once && stage.UpdateInterval == 1) {
			produced.insert(writes.begin(), writes.end());
		}
	}
	ValidateGeometryOcclusionPostOrder(resolved.Stages);
	return resolved;
}

static void ValidateGraphMaterial(const PipelineStage& stage, const PipelineStage::Descriptor& descriptor) {
	if (!stage.mMaterial) {
		return;
	}
	using Access = GRAPH::Access;
	using UniformType = ShaderReflection::UniformType;
	const auto& reflection = stage.mMaterial->getShader()->getReflection();
	const auto require = [&](const std::string& binding, const std::string& resource, bool bufferBinding) {
		const auto id = reflection.mNameToUniforms.identifier(binding);
		if (!reflection.mNameToUniforms.contains(id)) {
			throw std::invalid_argument(descriptor.Name + " has no shader binding " + binding);
		}
		const auto& uniform = reflection.mUniforms.at(reflection.mNameToUniforms.at(id));
		if (bufferBinding != (uniform.mType == UniformType::UNIFORM_BUFFER || uniform.mType == UniformType::STORAGE_BUFFER)) {
			throw std::invalid_argument(descriptor.Name + " uses the wrong binding kind for " + binding);
		}
		Access access;
		switch (uniform.mType) {
		case UniformType::SAMPLER_2D:
		case UniformType::SAMPLER_3D:
		case UniformType::SAMPLER_CUBE:
		case UniformType::SAMPLER_2D_ARRAY:
			access = Access::SAMPLED;
			break;
		case UniformType::UNIFORM_BUFFER:
			access = Access::UNIFORM;
			break;
		case UniformType::IMAGE_2D:
		case UniformType::IMAGE_3D:
		case UniformType::IMAGE_2D_ARRAY:
		case UniformType::IMAGE_CUBE:
		case UniformType::STORAGE_BUFFER:
			access = uniform.mReadOnly ? Access::STORAGE_READ : Access::STORAGE_WRITE;
			break;
		default:
			throw std::invalid_argument(descriptor.Name + " has an unsupported graph binding " + binding);
		}
		if (std::none_of(descriptor.ResourceUses.begin(), descriptor.ResourceUses.end(),
				[&](const auto& use) { return use.Resource == resource && use.Mode == access; })) {
			throw std::invalid_argument(descriptor.Name + " graph access disagrees with shader binding " + binding);
		}
	};
	for (const auto& [binding, value] : descriptor.Uniforms) {
		if (const auto* resource = std::get_if<std::string>(&value)) {
			require(binding, *resource, false);
		}
	}
	for (const auto& [binding, resource] : descriptor.BufferLinks) {
		if (resource != "Lights") {
			require(binding, resource, true);
		}
	}
}

static PipelineStage::ResolvedBindings ResolveStageBindings(
	const RenderGraphPipeline& pipeline, const PipelineStage& stage, const PipelineStage::Descriptor& descriptor) {
	PipelineStage::ResolvedBindings result;
	if (!descriptor.Enabled || !stage.mMaterial || (stage.mCompute && stage.mCompute->Bypassed)) {
		return result;
	}
	result.Shader = stage.mMaterial->getShader();
	result.Generation = result.Shader->generation();
	const auto& reflection = result.Shader->getReflection();
	if (stage.mUsesClusteredLighting) {
		ClusteredLighting::validateBindings(reflection);
	}
	using UniformType = ShaderReflection::UniformType;
	const auto findUniform = [&](const std::string& name) -> const ShaderReflection::Uniform& {
		const auto id = reflection.mNameToUniforms.identifier(name);
		if (!reflection.mNameToUniforms.contains(id)) {
			throw std::invalid_argument(descriptor.Name + ": unknown shader binding " + name);
		}
		return reflection.mUniforms.at(reflection.mNameToUniforms.at(id));
	};
	if (reflection.mNameToUniforms.contains("engine_LocalLighting")) {
		const auto& buffer = findUniform("engine_LocalLighting");
		if (buffer.mType != UniformType::UNIFORM_BUFFER || buffer.mSet != 0 || buffer.mSize != 45 * 16) {
			throw std::invalid_argument(descriptor.Name + ": invalid local lighting buffer");
		}
		result.LocalLightingBinding = buffer.mBind;
		for (size_t i = 0; i < result.ReflectionBindings.size(); ++i) {
			const auto& sampler = findUniform("engine_Reflection" + std::to_string(i));
			if (sampler.mType != UniformType::SAMPLER_2D || sampler.mSet != 0) {
				throw std::invalid_argument(descriptor.Name + ": invalid reflection atlas");
			}
			result.ReflectionBindings[i] = sampler.mBind;
		}
	}
	if (reflection.mNameToUniforms.contains("engine_Decals")) {
		const auto& uniform = findUniform("engine_Decals");
		if (uniform.mType != UniformType::UNIFORM_BUFFER || uniform.mSet != 0) {
			throw std::invalid_argument(descriptor.Name + ": invalid projected decal buffer");
		}
		result.ProjectedDecalsBinding = uniform.mBind;
	}
	for (const auto& [name, value] : descriptor.Uniforms) {
		if (const auto* texture = std::get_if<std::string>(&value)) {
			const auto& uniform = findUniform(name);
			switch (uniform.mType) {
			case UniformType::SAMPLER_2D:
			case UniformType::SAMPLER_3D:
			case UniformType::SAMPLER_CUBE:
			case UniformType::SAMPLER_2D_ARRAY:
			case UniformType::IMAGE_2D:
			case UniformType::IMAGE_3D:
			case UniformType::IMAGE_CUBE:
			case UniformType::IMAGE_2D_ARRAY:
				break;
			default:
				throw std::invalid_argument(descriptor.Name + ": texture requires a sampler or image binding " + name);
			}
			const auto slot = pipeline.mTextures.find(*texture);
			if (slot == pipeline.mTextures.end()) {
				throw std::invalid_argument(descriptor.Name + ": unknown texture resource " + *texture);
			}
			result.Textures.push_back({ uniform.mBind, &slot->second });
		}
		else {
			auto key = name;
			std::erase(key, '.');
			std::visit(
				[&](const auto& constant) {
					using T = std::decay_t<decltype(constant)>;
					if constexpr (!std::is_same_v<T, std::string>) {
						result.Constants.emplace_back(key, constant);
					}
				},
				value);
		}
	}
	for (const auto& [name, buffer] : descriptor.BufferLinks) {
		const auto& uniform = findUniform(name);
		if (uniform.mType == UniformType::UNIFORM_BUFFER) {
			const auto slot = pipeline.mUniformBuffers.find(buffer);
			if (slot == pipeline.mUniformBuffers.end()) {
				throw std::invalid_argument(descriptor.Name + ": unknown uniform buffer " + buffer);
			}
			result.UniformBuffers.push_back({ uniform.mBind, &slot->second });
		}
		else if (uniform.mType == UniformType::STORAGE_BUFFER) {
			if (buffer == "Lights") {
				result.Lights.push_back(uniform.mBind);
			}
			else {
				const auto slot = pipeline.mStorageBuffers.find(buffer);
				if (slot == pipeline.mStorageBuffers.end()) {
					throw std::invalid_argument(descriptor.Name + ": unknown storage buffer " + buffer);
				}
				result.StorageBuffers.push_back({ uniform.mBind, &slot->second });
			}
		}
		else {
			throw std::invalid_argument(descriptor.Name + ": BufferLinks requires a buffer binding " + name);
		}
	}
	for (const auto& [bufferName, members] : descriptor.BufferOverrides) {
		const auto& uniform = findUniform(bufferName);
		if (uniform.mType != UniformType::UNIFORM_BUFFER) {
			throw std::invalid_argument(descriptor.Name + ": BufferOverrides requires a uniform buffer " + bufferName);
		}
		auto& resolved = result.Overrides.emplace_back();
		resolved.Binding = uniform.mBind;
		resolved.Bytes.resize(uniform.mSize);
		for (const auto& [name, value] : members) {
			const auto member
				= std::find_if(uniform.mMembers.begin(), uniform.mMembers.end(), [&](const auto& field) { return field.mName == name; });
			if (member == uniform.mMembers.end() || member->mArraySize > 1) {
				throw std::invalid_argument(descriptor.Name + ": invalid buffer member " + name);
			}
			std::visit(
				[&](const auto& constant) {
					using T = std::decay_t<decltype(constant)>;
					if constexpr (std::is_same_v<T, std::string>) {
						throw std::invalid_argument("Textures cannot be buffer members");
					}
					else {
						using Packed = std::conditional_t<std::is_same_v<T, bool>, int32_t, T>;
						if (member->mOffset < 0 || member->mSize < sizeof(Packed)
							|| static_cast<size_t>(member->mOffset) + sizeof(Packed) > resolved.Bytes.size()) {
							throw std::invalid_argument(descriptor.Name + ": buffer member size mismatch " + name);
						}
						const auto packed = static_cast<Packed>(constant);
						std::memcpy(resolved.Bytes.data() + member->mOffset, &packed, sizeof(packed));
					}
				},
				value);
		}
	}
	return result;
}

namespace {
	struct VgVisibilityPair {
		std::string Ids;
		bool CompatibleGBuffer = false;
	};

	VgVisibilityPair ConfigureVgVisibility(RenderGraphPipeline::Descriptor& pipeline, bool canAllocate) {
		using Stage = PipelineStage::Descriptor;
		const auto isVisibility = [](const Stage& stage) { return stage.Draw == DrawContent::VIRTUAL_GEOMETRY_VISIBILITY; };
		const auto isResolve = [](const Stage& stage) { return stage.Draw == DrawContent::VIRTUAL_GEOMETRY_RESOLVE; };
		const auto hasVisibilityStages = [&](const std::vector<Stage>& stages) {
			return std::ranges::any_of(stages, [&](const Stage& stage) { return isVisibility(stage) || isResolve(stage); });
		};
		if (hasVisibilityStages(pipeline.StartStages) || std::ranges::any_of(pipeline.LightPasses, [&](const auto& pass) {
				return hasVisibilityStages(pass.InitStages) || hasVisibilityStages(pass.CaptureStages) || hasVisibilityStages(pass.PrepareStages)
					|| hasVisibilityStages(pass.ResolveStages);
			})) {
			throw std::invalid_argument("Virtual geometry visibility stages must be per-frame main pipeline stages");
		}
		const auto visibility = std::ranges::find_if(pipeline.Stages, isVisibility);
		const auto resolve = std::ranges::find_if(pipeline.Stages, isResolve);
		if (visibility == pipeline.Stages.end() && resolve == pipeline.Stages.end()) {
			return {};
		}
		const auto invalid = [] { throw std::invalid_argument("Invalid virtual geometry visibility/resolve stage pair"); };
		const auto geometry = std::ranges::find_if(
			pipeline.Stages, [](const Stage& stage) { return stage.Name == "Geometry" && stage.Draw == DrawContent::DEFERRED; });
		if (std::ranges::count_if(pipeline.Stages, isVisibility) != 1 || std::ranges::count_if(pipeline.Stages, isResolve) != 1
			|| geometry == pipeline.Stages.end() || visibility != geometry + 1 || resolve != visibility + 1 || !geometry->Enabled || geometry->Once
			|| geometry->UpdateInterval != 1 || !geometry->ClearDepth || !visibility->Enabled || !resolve->Enabled || visibility->Once
			|| resolve->Once || visibility->UpdateInterval != 1 || resolve->UpdateInterval != 1 || visibility->ClearColor || visibility->ClearDepth
			|| resolve->ClearColor || resolve->ClearDepth || !visibility->Material.empty() || !resolve->Material.empty()
			|| !visibility->Program.empty() || !resolve->Program.empty() || std::ranges::any_of(pipeline.Stages, [](const Stage& stage) {
				   return stage.Enabled && (stage.Draw == DrawContent::VIRTUAL_GEOMETRY_POST || stage.Draw == DrawContent::GPU_SCENE_OCCLUSION_POST);
			   })) {
			invalid();
		}
		const auto frame = [&](const Stage& stage) {
			return std::ranges::find_if(pipeline.FrameBuffers, [&](const auto& descriptor) { return descriptor.Name == stage.FrameBuffer; });
		};
		const auto geometryFrame = frame(*geometry);
		const auto visibilityFrame = frame(*visibility);
		const auto resolveFrame = frame(*resolve);
		if (geometryFrame == pipeline.FrameBuffers.end() || visibilityFrame == pipeline.FrameBuffers.end()
			|| resolveFrame == pipeline.FrameBuffers.end() || visibilityFrame->Textures.size() != 1 || geometryFrame->Depth.empty()
			|| visibilityFrame->Depth != geometryFrame->Depth || !resolveFrame->Depth.empty() || resolveFrame->Textures != geometryFrame->Textures
			|| geometryFrame->Mip || visibilityFrame->Mip || resolveFrame->Mip || geometryFrame->Layer || visibilityFrame->Layer
			|| resolveFrame->Layer) {
			invalid();
		}
		const auto ids = visibilityFrame->Textures.front();
		const auto texture = std::ranges::find_if(pipeline.Textures, [&](const auto& value) { return value.Name == ids; });
		const auto depth = std::ranges::find_if(pipeline.Textures, [&](const auto& value) { return value.Name == geometryFrame->Depth; });
		const auto binding = resolve->Bindings.find("Visibility");
		if (binding == resolve->Bindings.end() || binding->second != ids || texture == pipeline.Textures.end() || depth == pipeline.Textures.end()
			|| texture->Resource.pixelType != PixelFormat::RG32_INT || texture->Resource.texType != TextureType::TEXTURE_2D
			|| texture->Resource.useMipmap || texture->FullMipChain || texture->Resource.minFilter != MinMagFilter::NEAREST
			|| texture->Resource.magFilter != MinMagFilter::NEAREST || texture->Size != depth->Size || texture->Scale != depth->Scale
			|| texture->Resource.width != depth->Resource.width || texture->Resource.height != depth->Resource.height || texture->History
			|| texture->Transient || depth->History || ids == geometryFrame->Depth
			|| std::ranges::find(geometryFrame->Textures, ids) != geometryFrame->Textures.end()
			|| std::ranges::count_if(pipeline.Textures, [&](const auto& value) { return value.Name == ids; }) != 1 || !texture->Path.empty()) {
			invalid();
		}
		const auto protectedTarget = [&](const std::string& name) {
			return name == ids || name == geometryFrame->Depth || std::ranges::find(geometryFrame->Textures, name) != geometryFrame->Textures.end();
		};
		for (auto stage = resolve + 1; stage != pipeline.Stages.end(); ++stage) {
			if (!stage->Enabled) {
				continue;
			}
			if (std::ranges::any_of(stage->Writes, protectedTarget) || std::ranges::any_of(stage->ResourceUses, [&](const auto& use) {
					return GRAPH::IsWrite(use.Mode) && protectedTarget(use.Resource);
				})) {
				invalid();
			}
			const auto laterFrame = frame(*stage);
			if (laterFrame == pipeline.FrameBuffers.end()) {
				continue;
			}
			const bool stockTransparent = stage->Draw == DrawContent::TRANSPARENT_GEOMETRY && stage->OverrideMaterial && !stage->ClearDepth
				&& stage->Material == "/materials/render/portable/forwardTransparent.mat";
			if (std::ranges::any_of(laterFrame->Textures, protectedTarget) || (laterFrame->Depth == geometryFrame->Depth && !stockTransparent)) {
				invalid();
			}
		}
		if (!canAllocate) {
			if (pipeline.Graph.Enabled) {
				throw std::invalid_argument("Explicit visibility graph requires RG32_INT attachment support");
			}
			const auto rasterName = visibility->FrameBuffer;
			const auto resolveName = resolve->FrameBuffer;
			std::erase_if(pipeline.Stages, [&](const Stage& stage) { return isVisibility(stage) || isResolve(stage); });
			std::erase_if(pipeline.FrameBuffers, [&](const auto& value) { return value.Name == rasterName || value.Name == resolveName; });
			std::erase_if(pipeline.Textures, [&](const auto& value) { return value.Name == ids; });
			return {};
		}
		return { ids, geometryFrame->Textures == std::vector<std::string> { "Velocity", "Normals", "Albedo", "Roughness" } };
	}

	void ValidateVgVisibilitySchedule(const RenderGraphPipeline::Descriptor& pipeline, const GRAPH::Plan& plan) {
		if (!pipeline.Graph.Enabled) {
			return;
		}
		const auto visibility
			= std::ranges::find_if(pipeline.Stages, [](const auto& stage) { return stage.Draw == DrawContent::VIRTUAL_GEOMETRY_VISIBILITY; });
		if (visibility == pipeline.Stages.end()) {
			return;
		}
		const auto id = static_cast<GRAPH::PassId>(visibility - pipeline.Stages.begin());
		const auto scheduled = std::ranges::find(plan.Schedule, id, &GRAPH::ScheduledPass::Id);
		if (scheduled == plan.Schedule.end() || scheduled == plan.Schedule.begin() || scheduled + 1 == plan.Schedule.end()
			|| (scheduled - 1)->Id != id - 1 || (scheduled + 1)->Id != id + 1) {
			throw std::invalid_argument("Visibility graph must schedule Geometry, visibility, and resolve consecutively");
		}
	}
}

PreparedPipeline PreparePipeline(const RenderGraphPipeline::Descriptor& source, RenderSettings::Backend backend) {
	PreparedPipeline result;
	result.descriptor = ResolvePipelineSettings(source);
	if (const auto frames = result.descriptor.Execution.FramesInFlight;
		frames && *frames != static_cast<int>(DriverInterface::settings.framesInFlight)) {
		throw std::invalid_argument("Pipeline Execution.FramesInFlight must match the startup pipeline; select this pipeline at launch");
	}
	const auto visibility
		= ConfigureVgVisibility(result.descriptor, backend == RenderSettings::Backend::VULKAN || backend == RenderSettings::Backend::DIRECTX12);
	result.visibilityIds = visibility.Ids;
	result.compatibleGBuffer = visibility.CompatibleGBuffer;
	result.plan = CompilePipelineGraph(result.descriptor, backend);
	ValidateVgVisibilitySchedule(result.descriptor, result.plan);
	return result;
}

RenderGraphPipeline::RenderGraphPipeline(const Descriptor& descriptor, Renderer& renderer, const std::string& pipelineAsset)
	: mSourceDescriptor(descriptor)
	, mPipelineAsset(pipelineAsset) {
	auto prepared = PreparePipeline(descriptor, DriverInterface::settings.backend);
	mDescriptor = std::move(prepared.descriptor);
	mGraphPlan = std::move(prepared.plan);
	if (!mPipelineAsset.empty()) {
		mPipelineWriteTime = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().lastWriteTime(mPipelineAsset);
	}
	if (!descriptor.SettingsAsset.empty()) {
		mSettingsWriteTime = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().lastWriteTime(descriptor.SettingsAsset);
	}
	for (const auto& texture : mDescriptor.Textures) {
		if (texture.Size == TextureDesc::SizeBase::RENDER && !texture.Resource.width && !texture.Resource.height) {
			mSupportsRenderScale = true;
		}
		mTextures.try_emplace(texture.Name);
		if (texture.History) {
			mTextures.try_emplace(texture.Name + "Previous");
		}
	}
	if (!mSupportsRenderScale && DriverInterface::settings.upscaler.resolution.scale != 1.f) {
		std::cout << "Render scale fixed at 1 (no RENDER targets): " << mPipelineAsset << '\n';
	}
	if (!prepared.visibilityIds.empty()) {
		mVgVisibilityIds = &mTextures.at(prepared.visibilityIds);
		if (prepared.compatibleGBuffer && renderer.gpuFeatures().FragmentPrimitiveId) {
			try {
				mVgVisibilityShader = RESOURCES::ShaderLoader::Create("/shaders/virtualGeometry/vgVisibility.shader");
			} catch (const std::exception& error) {
				std::cerr << "VG_VISIBILITY_FALLBACK " << error.what() << '\n';
			}
		}
	}
	CreatePipelineBuffers(*this, renderer);
	CreateScreenProbeBuffer(*this, renderer);
	CreateTemporalDenoiseBuffers(*this, renderer);
	mStartStages = loadStages(mDescriptor.StartStages);
	for (const auto& descriptor : mDescriptor.LightPasses) {
		if (mLightPasses.contains(descriptor.Name)) {
			throw std::runtime_error("Duplicate light pass: " + descriptor.Name);
		}
		auto& pass = mLightPasses[descriptor.Name];
		pass.Descriptor = descriptor;
		pass.InitStages = loadStages(descriptor.InitStages);
		pass.CaptureStages = loadStages(descriptor.CaptureStages);
		pass.PrepareStages = loadStages(descriptor.PrepareStages);
		pass.ResolveStages = loadStages(descriptor.ResolveStages);
	}
	mStages = loadStages(mDescriptor.Stages);
	mClusteredLighting = ClusteredLighting::create(*this, renderer);
	mStageIndex.reserve(mStages.size());
	for (const auto& stage : mStages) {
		if (mDescriptor.Graph.Enabled) {
			ValidateGraphMaterial(*stage, stage->mDescriptor);
		}
		if (stage->mUsesClusteredLighting) {
			stage->mResolved = ResolveStageBindings(*this, *stage, stage->mDescriptor);
		}
		mStageIndex.push_back(stage.get());
		mPostProcess.resolve(*stage);
	}
	mGraphBarriers = resolveGraphBarriers(mDescriptor, mGraphPlan);
}

void GameRenderer::applyPipelineGraph(const RenderGraphPipeline::Descriptor& source) {
	auto& renderer = *mContext.render;
	if (!mRenderPipeline || renderer.hasActiveFrame()) {
		throw std::logic_error("Apply graph requires an active pipeline between frames");
	}
	const auto size = presentationSize();
	if (size.x <= 0 || size.y <= 0) {
		throw std::runtime_error("Restore the viewport before applying a graph");
	}

	// Present/replay may still own snapshots of the previous passes and their ImGui textures.
	renderer.waitForPendingPresent();
	auto* driver = renderer.getDriver();
	driver->waitForCompletion(driver->completion().lastSubmitted());

	auto descriptor = source;
	if (!mRenderPipeline->mSettingsOverrideAsset.empty()) {
		descriptor.SettingsAsset = mRenderPipeline->mSettingsOverrideAsset;
	}
	auto candidate = std::make_unique<RenderGraphPipeline>(descriptor, renderer, mRenderPipeline->mPipelineAsset);
	candidate->mSettingsOverrideAsset = mRenderPipeline->mSettingsOverrideAsset;
	candidate->mAccelerationStructures = mRenderPipeline->mAccelerationStructures;
	const auto validateStage = [&](const PipelineStage& stage) {
		const auto& desc = stage.mDescriptor;
		if (desc.Draw == DrawContent::LIGHT_ACCUMULATION && !candidate->mLightPasses.contains(desc.LightPass)) {
			throw std::invalid_argument("Unknown light pass in " + desc.Name);
		}
		for (const auto& [output, input] : desc.Bypass) {
			if (!candidate->mTextures.contains(output) || !candidate->mTextures.contains(input)) {
				throw std::invalid_argument("Unknown bypass texture in " + desc.Name);
			}
		}
		if (!desc.Enabled) {
			return;
		}
		if (desc.UpdateInterval < 1) {
			throw std::invalid_argument("Invalid stage update interval: " + desc.Name);
		}
		if (desc.Draw == DrawContent::QUAD && !stage.mMaterial) {
			throw std::invalid_argument("Fullscreen stage requires Material: " + desc.Name);
		}
		if (desc.Draw == DrawContent::COMPUTE && !stage.mCompute && desc.Program.empty()
			&& (!stage.mMaterial || desc.DispatchTexture.empty() || !candidate->mTextures.contains(desc.DispatchTexture))) {
			throw std::invalid_argument("Compute requires material and a valid DispatchTexture: " + desc.Name);
		}
	};
	for (const auto& stage : candidate->mStartStages) {
		validateStage(*stage);
	}
	for (const auto& pass : candidate->mGraphPlan.Schedule) {
		validateStage(*candidate->mStageIndex.at(pass.Id));
	}
	for (const auto& [name, light] : candidate->mLightPasses) {
		const auto& provider = light.Descriptor.ShadowProviderStage;
		if (!provider.empty() && std::ranges::none_of(light.PrepareStages, [&](const auto& stage) { return stage->mName == provider; })) {
			throw std::invalid_argument("Unknown shadow provider " + provider + " in " + name);
		}
		for (const auto* group : { &light.InitStages, &light.PrepareStages, &light.CaptureStages, &light.ResolveStages }) {
			for (const auto& stage : *group) {
				validateStage(*stage);
			}
		}
	}
	// These allocations normally happen lazily in renderScene. An invalid target must fail before publication.
	candidate->prepareUpscaler(renderer, size.x, size.y);
	candidate->resize(renderer, size.x, size.y);
	setPipeline(std::move(candidate));
}

void GameRenderer::reloadPipelineSettings(const std::string& asset) {
	if (mRenderPipeline) {
		mRenderPipeline->reloadSettings(*mContext.render, asset);
	}
}

void GameRenderer::enableGpuProfiling(bool enabled) {
	mGpuProfiler.setEnabled(enabled);
}
void GameRenderer::resetGpuProfile() {
	mGpuProfiler.reset();
}
PROFILER::GpuProfileSnapshot GameRenderer::gpuProfile() const {
	return mGpuProfiler.snapshot();
}
void GameRenderer::printGpuProfile() const {
	const auto profile = gpuProfile();
	std::cout << "GPU_PROFILE supported=" << profile.Supported << " enabled=" << profile.Enabled << " pending=" << profile.PendingSamples
			  << " dropped=" << profile.DroppedSamples << " query_pairs=" << profile.AllocatedQueryPairs << std::endl;
	for (const auto& stage : profile.Stages) {
		std::cout << "LIGHTING_GPU_STAGE " << stage.Name << " mean_ms=" << stage.MeanMilliseconds << " samples=" << stage.Samples
				  << " median_ms=" << stage.MedianMilliseconds << " p95_ms=" << stage.Percentile95Milliseconds << std::endl;
	}
}

void RenderGraphPipeline::pollSettings(Renderer& renderer) {
	auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	const auto pipelineTime = mPipelineAsset.empty() ? std::filesystem::file_time_type {} : files.lastWriteTime(mPipelineAsset);
	const auto settingsTime
		= mSourceDescriptor.SettingsAsset.empty() ? std::filesystem::file_time_type {} : files.lastWriteTime(mSourceDescriptor.SettingsAsset);
	if (pipelineTime == mPipelineWriteTime && settingsTime == mSettingsWriteTime) {
		return;
	}
	try {
		reloadSettings(renderer);
	} catch (const std::exception& error) {
		std::cerr << "Pipeline settings reload failed: " << error.what() << std::endl;
	}
	// Invalid JSON is reported once per edit; the existing settings remain active.
	mPipelineWriteTime = pipelineTime;
	// A successful reload may have selected a different settings asset.
	mSettingsWriteTime
		= mSourceDescriptor.SettingsAsset.empty() ? std::filesystem::file_time_type {} : files.lastWriteTime(mSourceDescriptor.SettingsAsset);
}

void RenderGraphPipeline::reloadSettings(Renderer& renderer, const std::string& asset) {
	auto source = mSourceDescriptor;
	if (!mPipelineAsset.empty()) {
		auto result = UTILS::FromJson<Descriptor>(mPipelineAsset);
		if (result.isErr()) {
			throw std::runtime_error("Render pipeline: " + result.unwrapErr().text);
		}
		source = result.unwrap();
		auto structure = source, previous = mSourceDescriptor;
		structure.Settings = {};
		previous.Settings = {};
		structure.SettingsAsset.clear();
		previous.SettingsAsset.clear();
		if (UTILS::ToJson(structure).unwrap() != UTILS::ToJson(previous).unwrap()) {
			throw std::runtime_error("Pipeline structure changed. Use Apply graph in Render Graph Editor to rebuild passes and resources.");
		}
	}
	const auto overrideAsset = asset.empty() ? mSettingsOverrideAsset : asset;
	if (!overrideAsset.empty()) {
		source.SettingsAsset = overrideAsset;
	}
	auto prepared = PreparePipeline(source, DriverInterface::settings.backend);
	auto& candidate = prepared.descriptor;
	auto& graphPlan = prepared.plan;
	auto graphBarriers = resolveGraphBarriers(candidate, graphPlan);
	if (candidate.Graph.Enabled) {
		for (size_t i = 0; i < candidate.Stages.size(); ++i) {
			ValidateGraphMaterial(*mStageIndex[i], candidate.Stages[i]);
		}
	}
	std::map<const PipelineStage*, PipelineStage::ResolvedBindings> bindings;
	const auto prepareBindings = [&](const StagesArr& stages, const auto& descriptors) {
		auto descriptor = descriptors.begin();
		for (const auto& stage : stages) {
			bindings.emplace(stage.get(), ResolveStageBindings(*this, *stage, *descriptor++));
		}
	};
	prepareBindings(mStartStages, candidate.StartStages);
	prepareBindings(mStages, candidate.Stages);
	for (const auto& descriptor : candidate.LightPasses) {
		const auto& pass = mLightPasses.at(descriptor.Name);
		prepareBindings(pass.InitStages, descriptor.InitStages);
		prepareBindings(pass.CaptureStages, descriptor.CaptureStages);
		prepareBindings(pass.PrepareStages, descriptor.PrepareStages);
		prepareBindings(pass.ResolveStages, descriptor.ResolveStages);
	}

	std::set<std::string> changedTextures, dirty;
	for (size_t i = 0; i < candidate.Textures.size(); ++i) {
		if (UTILS::ToJson(candidate.Textures[i]).unwrap() != UTILS::ToJson(mDescriptor.Textures[i]).unwrap()) {
			changedTextures.insert(candidate.Textures[i].Name);
		}
	}
	dirty = changedTextures;
	bool changed = !dirty.empty();
	auto updateStages = [&](StagesArr& stages, const auto& descriptors) {
		auto descriptor = descriptors.begin();
		for (auto& stage : stages) {
			const auto& next = *descriptor++;
			bool update = UTILS::ToJson(next).unwrap() != UTILS::ToJson(stage->mDescriptor).unwrap();
			std::set<std::string> outputs;
			if (!next.FrameBuffer.empty()) {
				const auto frame = std::find_if(
					candidate.FrameBuffers.begin(), candidate.FrameBuffers.end(), [&](const auto& f) { return f.Name == next.FrameBuffer; });
				outputs.insert(frame->Textures.begin(), frame->Textures.end());
			}
			if (!next.DispatchTexture.empty()) {
				outputs.insert(next.DispatchTexture);
			}
			outputs.insert(next.Writes.begin(), next.Writes.end());
			for (const auto& name : outputs) {
				if (dirty.contains(name)) {
					update = true;
				}
			}
			for (const auto& [name, value] : next.Uniforms) {
				if (const auto* texture = std::get_if<std::string>(&value); texture && dirty.contains(*texture)) {
					update = true;
				}
			}
			stage->mDescriptor = next;
			stage->mResolved = std::move(bindings.at(stage.get()));
			if (update) {
				stage->mExecuted = false;
				dirty.insert(outputs.begin(), outputs.end());
				changed = true;
			}
		}
	};
	updateStages(mStartStages, candidate.StartStages);
	updateStages(mStages, candidate.Stages);
	for (const auto& descriptor : candidate.LightPasses) {
		auto& pass = mLightPasses.at(descriptor.Name);
		pass.Descriptor = descriptor;
		updateStages(pass.InitStages, descriptor.InitStages);
		updateStages(pass.CaptureStages, descriptor.CaptureStages);
		updateStages(pass.PrepareStages, descriptor.PrepareStages);
		updateStages(pass.ResolveStages, descriptor.ResolveStages);
	}
	mDescriptor = std::move(candidate);
	mGraphPlan = std::move(graphPlan);
	mGraphBarriers = std::move(graphBarriers);
	mSourceDescriptor = std::move(source);
	mSettingsOverrideAsset = overrideAsset;
	if (changed) {
		mHistory.invalidate(HistoryReason::PipelineReload);
		mIsInitialized = false;
		if ((!changedTextures.empty() || mDescriptor.Graph.Aliasing) && mSize.x > 0 && mSize.y > 0) {
			for (const auto& name : changedTextures) {
				mAllocatedTextures.erase(name);
				mTextureRevisions.erase(name);
			}
			const auto size = mSize;
			mSize = { 0, 0 };
			resize(renderer, size.x, size.y);
		}
		std::cout << "Pipeline settings updated: " << mPipelineAsset << "; SettingsAsset=" << mSourceDescriptor.SettingsAsset << std::endl;
	}
	auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	mSettingsWriteTime
		= mSourceDescriptor.SettingsAsset.empty() ? std::filesystem::file_time_type {} : files.lastWriteTime(mSourceDescriptor.SettingsAsset);
	if (!mPipelineAsset.empty()) {
		mPipelineWriteTime = files.lastWriteTime(mPipelineAsset);
	}
}

void RenderGraphPipeline::invalidateResources(const std::vector<std::string>& resources, bool resetHistory, HistoryReason reason) {
	std::set<std::string> dirty(resources.begin(), resources.end());
	for (auto* stages : stageGroups()) {
		for (auto& stage : *stages) {
			const auto& descriptor = stage->mDescriptor;
			std::set<std::string> outputs;
			if (!descriptor.FrameBuffer.empty()) {
				const auto frame = std::find_if(mDescriptor.FrameBuffers.begin(), mDescriptor.FrameBuffers.end(),
					[&](const auto& f) { return f.Name == descriptor.FrameBuffer; });
				outputs.insert(frame->Textures.begin(), frame->Textures.end());
			}
			if (!descriptor.DispatchTexture.empty()) {
				outputs.insert(descriptor.DispatchTexture);
			}
			bool update = false;
			for (const auto& name : outputs) {
				if (dirty.contains(name)) {
					update = true;
				}
			}
			for (const auto& [name, value] : descriptor.Uniforms) {
				if (const auto* texture = std::get_if<std::string>(&value); texture && dirty.contains(*texture)) {
					update = true;
				}
			}
			if (update) {
				stage->mExecuted = false;
				dirty.insert(outputs.begin(), outputs.end());
			}
		}
	}
	if (resetHistory) {
		mHistory.invalidate(reason, HistoryResourceEffects);
	}
	mIsInitialized = false;
}

void RenderGraphPipeline::pollResourceUpdates() {
	std::vector<std::string> changed;
	for (const auto& texture : mDescriptor.Textures) {
		if (texture.Persistent && mAllocatedTextures.contains(texture.Name)) {
			const auto revision = mAllocatedTextures.at(texture.Name)->getRevision();
			auto [found, inserted] = mTextureRevisions.emplace(texture.Name, revision);
			if (!inserted && found->second != revision) {
				changed.push_back(texture.Name);
				found->second = revision;
			}
		}
	}
	if (!changed.empty()) {
		invalidateResources(changed, true, HistoryReason::ResourceUpdate);
	}
}

void RenderGraphPipeline::prepareUpscaler(Renderer& renderer, int width, int height, std::optional<double> gpuMilliseconds) {
	if (width <= 0 || height <= 0) {
		return;
	}
	const auto settings = DriverInterface::settings.upscaler;
	if (!std::isfinite(settings.sharpness) || settings.sharpness < 0 || settings.sharpness > 1) {
		throw std::runtime_error("Upscaler sharpness must be in [0,1]");
	}
	auto* upscaleStage = static_cast<PipelineStage*>(nullptr);
	for (auto& stage : mStages) {
		if (stage->mDescriptor.Enabled && stage->mDrawContent == DrawContent::UPSCALE) {
			if (upscaleStage) {
				throw std::runtime_error("A pipeline can have only one active UPSCALE stage");
			}
			upscaleStage = stage.get();
		}
	}
	const bool changed
		= !mUpscalerSettingsLoaded || settings.technology != mUpscalerSettings.technology || settings.quality != mUpscalerSettings.quality;
	const bool resetScale = changed || mSize.x != width || mSize.y != height || settings.resolution != mUpscalerSettings.resolution;
	const float scale = mScaleController.update(settings.resolution, gpuMilliseconds, resetScale);
	const auto scaled = [scale](MATH::Vector2i nominal, MATH::Vector2i minimum) {
		const float factor = std::max({ scale, float(minimum.x) / nominal.x, float(minimum.y) / nominal.y });
		return MATH::Vector2i { std::clamp(int(std::round(nominal.x * factor)), minimum.x, nominal.x),
			std::clamp(int(std::round(nominal.y * factor)), minimum.y, nominal.y) };
	};
	const MATH::Vector2i display { width, height };
	mRenderSize = mSupportsRenderScale ? scaled(display, { 1, 1 }) : display;
	mUpscalerSettings = settings;
	if (changed) {
		mUpscalerSettingsLoaded = true;
		mUpscalerFailed = false;
		mUpscaler.reset();
		mHistory.invalidate(HistoryReason::PipelineReload);
	}
	if (mUpscalerFailed) {
		if (mUpscaler) {
			mHistory.invalidate(HistoryReason::PipelineReload);
		}
		mUpscaler.reset();
	}
	if (settings.technology == UpscalerType::OFF || !upscaleStage) {
		if (settings.technology != UpscalerType::OFF && !upscaleStage && changed) {
			std::cerr << "UPSCALER_FALLBACK pipeline has no enabled UPSCALE stage\n";
		}
		mUpscaler.reset();
		mUpscalerStatus = { false, false, UpscalerType::OFF, "Native AA", {} };
		return;
	}
	if (mUpscalerFailed) {
		return;
	}
	try {
		if (!mUpscaler) {
			if (settings.technology == UpscalerType::AUTO) {
				try {
					mUpscaler = renderer.getDriver()->createUpscaler(UpscalerType::DLSS);
				} catch (const UnsupportedUpscaler&) {
					mUpscaler = renderer.getDriver()->createUpscaler(UpscalerType::FSR);
				}
			}
			else {
				mUpscaler = renderer.getDriver()->createUpscaler(settings.technology);
			}
		}
		auto render = mUpscaler->renderSize(display, settings.quality);
		if (render.x <= 0 || render.y <= 0 || render.x > width || render.y > height) {
			throw UnsupportedUpscaler("SDK returned invalid render size");
		}
		const auto minimum = mUpscaler->minimumRenderSize();
		if (minimum.x < 1 || minimum.y < 1 || minimum.x > render.x || minimum.y > render.y) {
			throw UnsupportedUpscaler("SDK returned invalid render range");
		}
		// Keep the context at the quality preset's ceiling. Supply the actual extent per dispatch.
		mUpscaler->configure(render, display, settings.quality, settings.resolution.dynamic || settings.resolution.scale < 1);
		mRenderSize = scaled(render, minimum);
		mUpscalerStatus = mUpscaler->capabilities();
	} catch (const UnsupportedUpscaler& error) {
		mUpscaler.reset();
		mUpscalerFailed = true;
		mHistory.invalidate(HistoryReason::PipelineReload);
		mUpscalerStatus = { false, false, settings.technology, {}, error.what() };
		if (upscaleStage->mDescriptor.Unsupported == "ERROR") {
			throw;
		}
		std::cerr << "UPSCALER_FALLBACK " << error.what() << '\n';
	}
}

namespace {
	struct TransientTargets {
		std::map<std::string, std::shared_ptr<TextureInterface>> Textures;
		std::map<GRAPH::PassId, std::vector<std::shared_ptr<TextureInterface>>> Activations;
		std::set<std::string> Names;
		uint64_t AllocationBytes = 0;
		uint64_t SavedBytes = 0;
	};

	TransientTargets AllocateTransientTargets(Renderer& renderer, const GRAPH::Plan& plan, const std::map<std::string, TextureResource>& resources) {
		auto lifetimes = plan.TransientLifetimes;
		std::stable_sort(lifetimes.begin(), lifetimes.end(), [](const auto& a, const auto& b) { return a.First < b.First; });
		using Compatibility = std::tuple<int, int, PixelFormat>;
		using Group = std::vector<const GRAPH::Plan::TransientLifetime*>;
		std::map<Compatibility, std::vector<Group>> groups;
		for (const auto& lifetime : lifetimes) {
			const auto& descriptor = resources.at(lifetime.Name);
			auto& compatible = groups[{ descriptor.width, descriptor.height, descriptor.pixelType }];
			const auto free
				= std::find_if(compatible.begin(), compatible.end(), [&](const auto& group) { return group.back()->Last < lifetime.First; });
			if (free == compatible.end()) {
				compatible.push_back({ &lifetime });
			}
			else {
				free->push_back(&lifetime);
			}
		}
		TransientTargets result;
		for (const auto& [key, compatible] : groups) {
			for (const auto& group : compatible) {
				if (group.size() < 2) {
					continue;
				}
				std::vector<TextureResource> descriptors;
				descriptors.reserve(group.size());
				for (const auto* lifetime : group) {
					descriptors.push_back(resources.at(lifetime->Name));
				}
				auto targets = renderer.getDriver()->createAliasedRenderTargets(descriptors);
				if (targets.Textures.empty()) {
					continue;
				}
				if (targets.Textures.size() != group.size()) {
					throw std::logic_error("Incomplete native render graph alias allocation");
				}
				result.AllocationBytes += targets.AllocationBytes;
				result.SavedBytes += targets.AllocationBytes * (group.size() - 1);
				for (size_t index = 0; index < group.size(); ++index) {
					const auto& lifetime = *group[index];
					result.Activations[plan.Schedule[lifetime.First].Id].push_back(targets.Textures[index]);
					result.Textures.emplace(lifetime.Name, std::move(targets.Textures[index]));
					result.Names.insert(lifetime.Name);
				}
			}
		}
		return result;
	}
}

void RenderGraphPipeline::resize(Renderer& renderer, int width, int height) {
	if (width <= 0 || height <= 0 || (mSize.x == width && mSize.y == height && mAllocatedRenderSize == mRenderSize)) {
		return;
	}
	if (mRenderSize.x <= 0 || mRenderSize.y <= 0) {
		mRenderSize = { width, height };
	}
	std::map<std::string, TextureResource> resources;
	for (const auto& t : mDescriptor.Textures) {
		if (t.Name.empty() || resources.contains(t.Name) || !(t.Scale > 0)) {
			throw std::runtime_error("Invalid/duplicate pipeline texture: " + t.Name);
		}
		auto resource = t.Resource;
		if (t.Size == TextureDesc::SizeBase::FIXED && (!resource.width || !resource.height)) {
			throw std::runtime_error("FIXED texture needs explicit dimensions: " + t.Name);
		}
		const auto base = t.Size == TextureDesc::SizeBase::RENDER ? mRenderSize : MATH::Vector2i { width, height };
		if (!resource.width) {
			resource.width = std::max(1, static_cast<int>(base.x * t.Scale));
		}
		if (!resource.height) {
			resource.height = std::max(1, static_cast<int>(base.y * t.Scale));
		}
		if (t.FullMipChain) {
			if (resource.useMipmap || resource.texType != TextureType::TEXTURE_2D || !t.Path.empty() || t.History) {
				throw std::runtime_error("FullMipChain needs a 2D render texture with UseMipmap false: " + t.Name);
			}
			resource.mipMapCount = static_cast<int>(std::floor(std::log2(std::max(resource.width, resource.height)))) + 1;
		}
		resources.emplace(t.Name, std::move(resource));
	}
	auto transient = mDescriptor.Graph.Aliasing ? AllocateTransientTargets(renderer, mGraphPlan, resources) : TransientTargets {};
	auto textures = std::move(transient.Textures);
	for (const auto& t : mDescriptor.Textures) {
		if (transient.Names.contains(t.Name)) {
			continue;
		}
		if (textures.contains(t.Name)) {
			throw std::runtime_error("Duplicate pipeline texture: " + t.Name);
		}
		const bool fixedExtent = t.Size == TextureDesc::SizeBase::FIXED || (t.Resource.width && t.Resource.height);
		const bool scaleOnly = mSize.x == width && mSize.y == height && !mDescriptor.Graph.Aliasing;
		// Main-view scale changes do not invalidate fixed shadow maps or display-size allocations.
		// History validity is still reset below, including when the backing images are reused.
		if (mAllocatedTextures.contains(t.Name)
			&& ((t.Persistent && fixedExtent) || (scaleOnly && (fixedExtent || t.Size == TextureDesc::SizeBase::DISPLAY)))) {
			textures[t.Name] = mAllocatedTextures.at(t.Name);
			if (t.History) {
				textures[t.Name + "Previous"] = mAllocatedTextures.at(t.Name + "Previous");
			}
			continue;
		}
		auto create = [&]() {
			return t.Path.empty() ? renderer.createTexture(resources.at(t.Name))
								  : RESOURCES::ServiceManager::Get<RESOURCES::TextureLoader>().loadResource(t.Path);
		};
		textures[t.Name] = create();
		if (!textures[t.Name]) {
			throw std::runtime_error("Cannot allocate pipeline texture: " + t.Name);
		}
		if (t.History) {
			if (!t.Path.empty()) {
				throw std::runtime_error("History textures must be render targets");
			}
			textures[t.Name + "Previous"] = create();
		}
	}
	for (auto& [name, texture] : textures) {
		mTextures.at(name) = std::move(texture);
	}
	mAllocatedTextures = mTextures;
	mAliasActivations = std::move(transient.Activations);
	mAliasedTextures = std::move(transient.Names);
	mAliasAllocationBytes = transient.AllocationBytes;
	mAliasSavedBytes = transient.SavedBytes;
	if (mDescriptor.Graph.Aliasing) {
		std::cout << "Render graph aliasing: targets=" << mAliasedTextures.size() << " shared_bytes=" << mAliasAllocationBytes
				  << " saved_bytes=" << mAliasSavedBytes << std::endl;
	}
	mSize = { width, height };
	mAllocatedRenderSize = mRenderSize;
	mHistory.invalidate(HistoryReason::Resize);
	mIsInitialized = false;
	rebuildFrameBuffers(renderer);
	const bool history = std::any_of(mDescriptor.Textures.begin(), mDescriptor.Textures.end(), [](const auto& t) { return t.History; });
	if (history) {
		auto current = std::move(mFrameBuffers);
		for (const auto& t : mDescriptor.Textures) {
			if (t.History) {
				std::swap(mAllocatedTextures.at(t.Name), mAllocatedTextures.at(t.Name + "Previous"));
			}
		}
		rebuildFrameBuffers(renderer);
		mAlternateFrameBuffers = std::move(mFrameBuffers);
		mFrameBuffers = std::move(current);
		for (const auto& t : mDescriptor.Textures) {
			if (t.History) {
				std::swap(mAllocatedTextures.at(t.Name), mAllocatedTextures.at(t.Name + "Previous"));
			}
		}
		for (auto* stages : stageGroups()) {
			for (auto& stage : *stages) {
				stage->mFrameBuffer = stage->mDescriptor.FrameBuffer.empty() ? nullptr : mFrameBuffers.at(stage->mDescriptor.FrameBuffer);
			}
		}
	}
}

void RenderGraphPipeline::rebuildFrameBuffers(Renderer& renderer) {
	mFrameBuffers.clear();
	for (const auto& f : mDescriptor.FrameBuffers) {
		if (mFrameBuffers.contains(f.Name)) {
			throw std::runtime_error("Duplicate framebuffer: " + f.Name);
		}
		std::vector<std::shared_ptr<TextureInterface>> colors;
		for (const auto& name : f.Textures) {
			colors.push_back(mAllocatedTextures.at(name));
		}
		auto depth = f.Depth.empty() ? nullptr : mAllocatedTextures.at(f.Depth);
		if (colors.empty() && !depth) {
			throw std::runtime_error("Empty framebuffer: " + f.Name);
		}
		const auto w = std::max<size_t>(1, (depth ? depth->getWidth() : colors.front()->getWidth()) >> f.Mip);
		const auto h = std::max<size_t>(1, (depth ? depth->getHeight() : colors.front()->getHeight()) >> f.Mip);
		if (depth && f.Mip) {
			throw std::runtime_error("Depth attachment mip views are not supported");
		}
		for (const auto& texture : colors) {
			if (f.Mip >= texture->getMipCount() || (texture->getType() == TextureType::TEXTURE_CUBE ? f.Layer >= 6 : f.Layer != 0)) {
				throw std::runtime_error("Invalid framebuffer subresource: " + f.Name);
			}
			if (std::max<size_t>(1, texture->getWidth() >> f.Mip) != w || std::max<size_t>(1, texture->getHeight() >> f.Mip) != h) {
				throw std::runtime_error("Framebuffer size mismatch: " + f.Name);
			}
		}
		mFrameBuffers[f.Name] = renderer.createFrameBuffer(colors, depth, f.Mip, f.Layer);
	}
	for (auto* stages : stageGroups()) {
		for (auto& stage : *stages) {
			stage->mFrameBuffer = stage->mDescriptor.FrameBuffer.empty() ? nullptr : mFrameBuffers.at(stage->mDescriptor.FrameBuffer);
		}
	}
}

std::vector<RenderGraphPipeline::StagesArr*> RenderGraphPipeline::stageGroups() {
	std::vector<StagesArr*> groups = { &mStartStages, &mStages };
	for (auto& [name, pass] : mLightPasses) {
		groups.push_back(&pass.InitStages);
		groups.push_back(&pass.CaptureStages);
		groups.push_back(&pass.PrepareStages);
		groups.push_back(&pass.ResolveStages);
	}
	return groups;
}

GameRenderer::RayFrameData GameRenderer::rayFrameData() const {
	const auto& history = mRenderPipeline->mHistory;
	const auto flag = [](bool value) { return value ? 1.f : 0.f; };
	RayFrameData data;
	data.State = { static_cast<float>(mRaySample), flag(history.allValid(HistoryRayTracedEffects)), static_cast<float>(mFrameCount),
		mRaySceneChanged ? 0.f : 1.f };
	data.Motion = { flag(history.sceneMoved()), flag(history.isValid(HistoryEffect::GlobalIllumination)),
		flag(history.isValid(HistoryEffect::Reflections)), flag(history.isValid(HistoryEffect::Shadows)) };
	return data;
}

HistoryCounters GameRenderer::historyCounters() const {
	auto total = mRetiredHistoryCounters;
	if (mRenderPipeline) {
		total.add(mRenderPipeline->mHistory.counters());
	}
	return total;
}

void GameRenderer::logHistoryCounters(bool force) {
	const auto total = historyCounters();
	if (!force && total == mLoggedHistoryCounters) {
		return;
	}
	mLoggedHistoryCounters = total;
	for (size_t effect = 0; effect < HistoryEffectCount; ++effect) {
		const auto* prefix = historyEffectLogPrefix(static_cast<HistoryEffect>(effect));
		for (size_t reason = 0; reason < HistoryReasonCount; ++reason) {
			const auto* name = historyReasonName(static_cast<HistoryReason>(reason));
			// GI lines are always printed (including zero counts) so tests can assert them.
			if (total.Resets[effect][reason] != 0 || effect == static_cast<size_t>(HistoryEffect::GlobalIllumination)) {
				std::cout << prefix << "_HISTORY_RESET reason=" << name << " count=" << total.Resets[effect][reason] << " frame=" << mFrameCount
						  << '\n';
			}
			if (total.Kept[effect][reason] != 0 && effect != static_cast<size_t>(HistoryEffect::Presentation)
				&& effect != static_cast<size_t>(HistoryEffect::Upscaler)) {
				std::cout << prefix << "_HISTORY_KEPT reason=" << name << " count=" << total.Kept[effect][reason] << " frame=" << mFrameCount << '\n';
			}
		}
	}
	std::cout.flush();
}

GameRenderer::~GameRenderer() {
	logHistoryCounters(true);
}

void RenderGraphPipeline::advanceHistory(Renderer& renderer) {
	bool changed = false;
	for (const auto& texture : mDescriptor.Textures) {
		if (texture.History) {
			std::swap(mAllocatedTextures.at(texture.Name), mAllocatedTextures.at(texture.Name + "Previous"));
			changed = true;
		}
	}
	mHistory.markValid(HistoryRayTracedEffects);
	if (changed) {
		std::swap(mFrameBuffers, mAlternateFrameBuffers);
		for (auto* stages : stageGroups()) {
			for (auto& stage : *stages) {
				stage->mFrameBuffer = stage->mDescriptor.FrameBuffer.empty() ? nullptr : mFrameBuffers.at(stage->mDescriptor.FrameBuffer);
			}
		}
	}
}

RenderGraphPipeline::StagesArr RenderGraphPipeline::loadStages(const std::vector<PipelineStage::Descriptor>& descriptors) {
	StagesArr result;
	std::set<std::string> names;
	for (const auto& desc : descriptors) {
		if (!names.insert(desc.Name).second) {
			throw std::runtime_error("Duplicate pipeline stage: " + desc.Name);
		}
		auto stage = std::make_unique<PipelineStage>();
		if (desc.Draw == DrawContent::FRAME_GENERATION) {
			if (desc.Once || desc.UpdateInterval != 1 || !desc.PresentationSink) {
				throw std::runtime_error("FRAME_GENERATION must be a per-frame presentation sink");
			}
			if (desc.Unsupported != "BYPASS" && desc.Unsupported != "ERROR") {
				throw std::runtime_error("Invalid FRAME_GENERATION unsupported policy");
			}
			for (const char* key : { "Color", "Depth", "MotionVectors", "UI" }) {
				if (!desc.Bindings.contains(key)) {
					throw std::runtime_error("Missing FRAME_GENERATION binding: " + std::string(key));
				}
			}
		}
		if (desc.Draw == DrawContent::VIRTUAL_GEOMETRY_POST || desc.Draw == DrawContent::GPU_SCENE_OCCLUSION_POST) {
			ValidateGeometryOcclusionPostStage(desc);
		}
		if (desc.DrawParticles.value_or(false) && desc.Draw != DrawContent::QUAD && desc.Draw != DrawContent::TRANSPARENT_GEOMETRY
			&& desc.Draw != DrawContent::FORWARD) {
			throw std::invalid_argument("DrawParticles requires a color stage (QUAD, TRANSPARENT_GEOMETRY or FORWARD): " + desc.Name);
		}
		stage->mDescriptor = desc;
		stage->mName = desc.Name;
		stage->mDrawContent = desc.Draw;
		if (desc.Draw == DrawContent::UPSCALE) {
			if (desc.Once || desc.UpdateInterval != 1 || !desc.Program.empty()) {
				throw std::runtime_error("UPSCALE must execute once each frame: " + desc.Name);
			}
			if (desc.Unsupported != "ERROR" && desc.Unsupported != "BYPASS") {
				throw std::runtime_error("Unknown UPSCALE Unsupported policy");
			}
			for (const char* key : { "Color", "Depth", "MotionVectors", "Output" }) {
				if (!desc.Bindings.contains(key)) {
					throw std::runtime_error("Missing UPSCALE binding: " + std::string(key));
				}
			}
			if (desc.Material.empty() || desc.FrameBuffer.empty()) {
				throw std::runtime_error("UPSCALE needs fallback Material/FrameBuffer");
			}
			const auto output = desc.Bindings.at("Output");
			const auto resource
				= std::find_if(mDescriptor.Textures.begin(), mDescriptor.Textures.end(), [&](const auto& t) { return t.Name == output; });
			if (resource == mDescriptor.Textures.end() || !resource->Resource.storage || resource->Size != TextureDesc::SizeBase::DISPLAY) {
				throw std::runtime_error("UPSCALE output must be a DISPLAY storage texture");
			}
			if (resource->Scale != 1 || resource->Resource.width || resource->Resource.height) {
				throw std::runtime_error("UPSCALE output must follow the complete display extent");
			}
			const auto frame = std::find_if(
				mDescriptor.FrameBuffers.begin(), mDescriptor.FrameBuffers.end(), [&](const auto& f) { return f.Name == desc.FrameBuffer; });
			if (frame == mDescriptor.FrameBuffers.end() || frame->Textures != std::vector<std::string> { output } || !frame->Depth.empty()) {
				throw std::runtime_error("UPSCALE fallback framebuffer must contain its output only");
			}
		}
		if (desc.Draw == DrawContent::RAY_TRACE || (desc.Draw == DrawContent::COMPUTE && !desc.Program.empty() && !desc.Compute.usesExtensions())) {
			if (desc.Program.empty() || !desc.Material.empty()) {
				throw std::runtime_error("RAY_TRACE requires Program and does not accept Material: " + desc.Name);
			}
			if (desc.LaunchX <= 0 || desc.LaunchY <= 0 || desc.LaunchZ <= 0 || desc.RaygenRecord < 0 || desc.HitGroupOffset < 0) {
				throw std::runtime_error("Invalid RT launch/record: " + desc.Name);
			}
			if (desc.Unsupported != "ERROR" && desc.Unsupported != "BYPASS") {
				throw std::runtime_error("Unknown RT Unsupported policy: " + desc.Name);
			}
			auto& renderer = RESOURCES::ServiceManager::Get<Renderer>();
			if (desc.Enabled) {
				try {
					const auto caps = renderer.getDriver()->rayTracingCapabilities();
					if (desc.Draw == DrawContent::COMPUTE ? !caps.RayQuery : !caps.Pipeline) {
						throw UnsupportedRayTracing("required ray tracing capability unavailable on selected backend/GPU");
					}
					stage->mRayTracingProgram = LoadRayTracingProgram(renderer, desc.Program);
					if (stage->mRayTracingProgram->isRayQuery() != (desc.Draw == DrawContent::COMPUTE)) {
						throw std::runtime_error("RT program kind disagrees with Draw: " + desc.Name);
					}
				} catch (const UnsupportedRayTracing& error) {
					if (desc.Unsupported == "ERROR") {
						throw std::runtime_error("RAY_TRACE stage " + desc.Name + ": " + error.what());
					}
					for (const auto& output : desc.Writes) {
						if (!desc.Bypass.contains(output)) {
							throw std::runtime_error("Unsupported RT stage needs explicit Bypass for output " + output);
						}
					}
					std::cout << "RAY_TRACING_FALLBACK " << desc.Name << ": " << error.what() << "\n";
				}
			}
		}
		if (BypassUnsupportedComputeStageBeforeLoad(*this, *stage)) {
			result.push_back(std::move(stage));
			continue;
		}
		if (!desc.Material.empty()) {
			try {
				stage->mMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(desc.Material);
			} catch (const std::exception& error) {
				std::cerr << "Pipeline stage " << desc.Name << " (" << desc.Material << "): " << error.what() << std::endl;
				throw;
			}
			if (!stage->mMaterial || !stage->mMaterial->hasShader()) {
				throw std::runtime_error("Invalid stage material: " + desc.Material);
			}
			for (const auto& uniform : stage->mMaterial->getShader()->getReflection().mUniforms) {
				if (stage->mMaterial->isEngineUniform(uniform.mName)) {
					continue;
				}
				if (uniform.mMembers.empty()) {
					if (const auto* value = stage->mMaterial->findUniform(uniform.mName)) {
						stage->mDefaults[uniform.mName] = *value;
					}
				}
				else {
					for (const auto& member : uniform.mMembers) {
						const auto key = uniform.mName + member.mName;
						if (const auto* value = stage->mMaterial->findUniform(key)) {
							stage->mDefaults[key] = *value;
						}
					}
				}
			}
		}
		if (desc.Compute.usesExtensions()) {
			LoadComputeStage(*this, *stage);
		}
		stage->mResolved = ResolveStageBindings(*this, *stage, desc);
		if (desc.VirtualGeometryShadows.Enabled) {
			VG::ValidateVirtualGeometryShadowSettings(desc.VirtualGeometryShadows);
			if (desc.Draw != DrawContent::SHADOW || desc.ShadowType != "directional" || !desc.OverrideMaterial || !stage->mMaterial
				|| stage->mMaterial->getShader()->mPath != "/shaders/render/portable/shadow.shader" || stage->mMaterial->isBlendable()
				|| !desc.Uniforms.empty() || !desc.BufferOverrides.empty() || !desc.BufferLinks.empty()) {
				throw std::invalid_argument("VirtualGeometryShadows requires the stock directional shadow stage: " + desc.Name);
			}
			const auto* passAlpha = stage->mMaterial->findUniform("data_UBOu_Albedo");
			const auto* color = passAlpha ? std::get_if<MATH::Vector4f>(passAlpha) : nullptr;
			const auto* passTexture = stage->mMaterial->findUniform("u_AlbedoMap");
			const auto* texture = passTexture ? std::get_if<std::shared_ptr<TextureInterface>>(passTexture) : nullptr;
			if (desc.Enabled && color && color->w >= 0.5f && (!passTexture || (texture && !*texture)) && VG::IsVirtualGeometryGpuPathSupported()) {
				try {
					stage->mVgShadowShader = RESOURCES::ShaderLoader::Create("/shaders/virtualGeometry/vgDirectionalShadow.shader");
				} catch (const std::exception& error) {
					std::cerr << "VG_SHADOW_FALLBACK " << desc.Name << ": " << error.what() << '\n';
				}
			}
		}
		result.push_back(std::move(stage));
	}
	return result;
}

void GameRenderer::setDrawStage(PipelineStage& stage) {
	mOverrideMaterial = stage.mDescriptor.OverrideMaterial ? stage.mMaterial : nullptr;
	mOverrideDefaults = stage.mDefaults;
	mActiveStage = &stage;
	for (const auto& [name, value] : stage.mResolved.Constants) {
		mOverrideDefaults[name] = value;
	}
}

void GameRenderer::bindStage(PipelineStage& stage) {
	auto& renderer = *mContext.render;
	auto material = stage.mMaterial;
	const auto shader = material->getShader();
	if (stage.mResolved.Shader != shader || stage.mResolved.Generation != shader->generation()) {
		if (mRenderPipeline->mDescriptor.Graph.Enabled) {
			ValidateGraphMaterial(stage, stage.mDescriptor);
		}
		stage.mResolved = ResolveStageBindings(*mRenderPipeline, stage, stage.mDescriptor);
	}
	const auto& reflection = shader->getReflection();
	for (const auto& [name, value] : stage.mDefaults) {
		material->set(name, value);
	}
	for (const auto& [name, value] : stage.mResolved.Constants) {
		material->set(name, value);
	}
	renderer.setShader(shader);
	renderer.setDepth({ material->isDepthTest() ? material->getDepthFunc() : DepthFunction::ALWAYS, material->isDepthWriting() });
	renderer.setCull(material->isBackfaceCulling() ? CullFace::BACK : CullFace::NONE);
	if (stage.mDescriptor.Additive) {
		renderer.setBlending({ BlendMode::ONE, BlendMode::ONE });
	}
	else if (material->isBlendable()) {
		renderer.setBlending({ BlendMode::SRC_ALPHA, BlendMode::ONE_MINUS_SRC_ALPHA });
	}
	else {
		renderer.resetBlending();
	}
	material->bind(mEmptyTexture, true);
	for (const auto& texture : stage.mResolved.Textures) {
		renderer.setTexture(texture.Binding, *texture.Slot);
	}
	for (const auto& buffer : stage.mResolved.UniformBuffers) {
		renderer.setUniformBuffer(buffer.Binding, *buffer.Slot);
	}
	for (const auto& buffer : stage.mResolved.StorageBuffers) {
		renderer.setStorageBuffer(buffer.Binding, *buffer.Slot);
	}
	for (const auto binding : stage.mResolved.Lights) {
		renderer.setStorageBuffer(binding, mLightSSBO);
	}
	for (auto& buffer : stage.mResolved.Overrides) {
		if (!buffer.Buffer) {
			buffer.Buffer = renderer.createUniformBuffer(buffer.Bytes.data(), buffer.Bytes.size());
		}
		renderer.setUniformBuffer(buffer.Binding, buffer.Buffer);
	}
	for (const auto& [name, buffer] :
		std::map<std::string, std::shared_ptr<UniformBufferInterface>> { { "engine_RayFrame", mRayFrameUbo }, { "engine_UBO", mEngineUbo },
		{ "engine_Frame", mFrameUbo }, { "engine_ShadowData", mShadowUbo }, { "engine_CurrentShadow", mCurrentShadowUbo } }) {
		if (reflection.mNameToUniforms.contains(name)) {
			renderer.setUniformBuffer(name, buffer);
		}
	}
	if (reflection.mNameToUniforms.contains("engine_Lights")) {
		renderer.setStorageBuffer("engine_Lights", mLightSSBO);
	}
	if (stage.mUsesClusteredLighting) {
		mRenderPipeline->mClusteredLighting->bind(renderer);
	}
	bindEnvironment(renderer, reflection);
	bindLocalLighting(renderer, stage.mResolved);
}

void GameRenderer::renderDirectionalSprites(SCENE_SYSTEM::Scene& scene, bool orthographic) {
	using MATH::Vector3f;
	struct Item {
		ECS::DirectionalSpriteSample sample {};
		Vector3f position {};
		float scaleX = 1;
		float scaleY = 1;
		float depth = 0;
		float modelYaw = 0;
		bool selfShadow = false;
		ECS::SpriteShading shading = ECS::SpriteShading::Lit;
		float roughnessOverride = -1.f;
		float metallicOverride = -1.f;
	};
	auto camera = MATH::Matrix4f::Inverse(MATH::Matrix4f::Transpose(uboData.View));
	const Vector3f right { camera(0, 0), camera(1, 0), camera(2, 0) };
	const Vector3f up { camera(0, 1), camera(1, 1), camera(2, 1) };
	const Vector3f back { camera(0, 2), camera(1, 2), camera(2, 2) };
	std::vector<Item> items;
	auto& components = *scene.getWorld().getComponentManager();
	components.forEach<ECS::DirectionalSpriteComponent>([&](ECS::Entity entity, const ECS::DirectionalSpriteComponent& sprite) {
		const auto& object = sprite.obj.get();
		if (!scene.getObjectIndex(object) || !object.getIsActive() || !object.getIsVisible()) {
			return;
		}
		const auto transform = object.getTransform();
		const auto position = transform->getWorldPosition();
		const auto delta = uboData.ViewPos - position;
		auto view = orthographic ? back : delta;
		if (!orthographic && sprite.getShadowModel()) {
			// A foot pivot stays planted, but the capture direction points at the crown's center.
			const auto center = sprite.getShadowModel()->getBoundingSphere().position;
			const auto offset = transform->getWorldMatrix() * MATH::Vector4f { center.x, center.y, center.z, 0.f };
			view -= Vector3f { offset.x, offset.y, offset.z };
		}
		const auto forward = transform->getWorldForward();
		const float heading = std::atan2(forward.x, forward.z);
		const float yaw = std::atan2(view.x, view.z) - heading;
		const float elevation = std::atan2(view.y, std::hypot(view.x, view.z));
		const auto* animation = components.tryGetComponent<ECS::DirectionalSpriteAnimationComponent>(entity);
		const auto sample = sprite.sampleViews(animation ? animation->clipIndex() : 0, animation ? animation->time() : 0., yaw, elevation);
		if (!sample.first) {
			return;
		}
		const auto scale = transform->getWorldScale();
		items.push_back({ sample, position, scale.x / sprite.pixelsPerUnit(), scale.y / sprite.pixelsPerUnit(), Vector3f::Dot(delta, back),
			sprite.modelYaw(heading), bool(sample.first->selfShadow) && sprite.selfShadowEnabled, sprite.shading,
			sprite.roughnessOverride.value_or(-1.f), sprite.metallicOverride.value_or(-1.f) });
	});
	if (items.empty()) {
		return;
	}
	std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });
	if (!mDirectionalSprites) {
		mDirectionalSprites = std::make_shared<VECTOR::VectorRenderer>();
	}
	if (!mGuiSpriteMaterial) {
		mGuiSpriteMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource("/materials/render/portable/gui.mat");
	}
	mDirectionalSprites->beginFrame(true);
	for (const auto& item : items) {
		const auto& frame = *item.sample.first;
		const auto* next = item.sample.second;
		// World vector canvases display sRGB directly. Forward geometry feeds the
		// scene lighting target and goes through the pipeline's tonemapper.
		const bool sceneLighting = mActiveStage && mActiveStage->mDrawContent != DrawContent::VECTOR_WORLD;
		const bool useSpriteShader = frame.normal || next || sceneLighting;
		if (useSpriteShader && !mLitSpriteMaterial) {
			mLitSpriteMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource("/materials/render/portable/litSprite.mat");
		}
		const auto& material = useSpriteShader ? mLitSpriteMaterial : mGuiSpriteMaterial;
		const MATH::Vector4f surface { std::cos(item.modelYaw), std::sin(item.modelYaw), float(item.shading), sceneLighting ? 1.f : 0.f };
		// Both trimmed rectangles are relative to their own projected pivot.
		// Draw their union once so overlapping opaque pixels remain opaque.
		float left = frame.left;
		float top = frame.top;
		float rightEdge = left + frame.width;
		float bottom = top - frame.height;
		VECTOR::SpriteLighting lighting {};
		if (useSpriteShader) {
			lighting.normal = frame.normal;
			lighting.selfShadow = frame.selfShadow;
			lighting.orm = frame.orm;
			lighting.lights = mLightSSBO;
		}
		if (next) {
			left = std::min(left, next->left);
			top = std::max(top, next->top);
			rightEdge = std::max(rightEdge, next->left + next->width);
			bottom = std::min(bottom, next->top - next->height);
			lighting.nextColor = next->texture;
			lighting.nextNormal = next->normal;
			lighting.nextSelfShadow = next->selfShadow;
			lighting.nextOrm = next->orm;
			const auto bounds = [](const ECS::DirectionalSpriteFrame& f) { return MATH::Vector4f { f.u, f.v + f.dv, f.u + f.du, f.v }; };
			lighting.regions = { bounds(frame), bounds(*next) };
		}
		auto corner = [&](float x, float y) {
			const auto position = item.position + right * (x * item.scaleX) + up * (y * item.scaleY);
			const auto uv = [&](const ECS::DirectionalSpriteFrame& f) {
				return MATH::Vector2f { f.u + (x - f.left) * f.du / f.width, f.v + (f.top - y) * f.dv / f.height };
			};
			Vertex vertex(position, uv(frame));
			if (useSpriteShader) {
				// The shared quad layout carries the unnormalized view vector and material controls.
				vertex.normal = orthographic ? back : uboData.ViewPos - position;
				vertex.tangent = { item.roughnessOverride, item.metallicOverride,
					(frame.orm ? 1.f : (frame.normal ? 0.f : -1.f)) + (item.selfShadow ? 2.f : 0.f) };
				if (next) {
					const auto other = uv(*next);
					vertex.bitangent = { other.x, other.y, item.sample.weight };
				}
			}
			vertex.m_Weights = useSpriteShader ? surface : MATH::Vector4f { 1, 1, 1, 1 };
			return vertex;
		};
		mDirectionalSprites->enqueue({ corner(left, top), corner(rightEdge, top), corner(rightEdge, bottom), corner(left, bottom) },
			{ 0, 1, 2, 2, 3, 0 }, frame.texture, material->getShader(), uboData.View * uboData.Projection,
			Blending(BlendMode::SRC_ALPHA, BlendMode::ONE_MINUS_SRC_ALPHA, BlendMode::ONE, BlendMode::ONE_MINUS_SRC_ALPHA),
			{ DepthFunction::LESS_EQUAL, false }, {}, false, false, {}, std::move(lighting));
	}
	mDirectionalSprites->flush(*mContext.render);
}

void GameRenderer::renderGui(SCENE_SYSTEM::Scene& scene, bool worldVectors) {
	auto& renderer = *mContext.render;
	auto& loader = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>();
	if (!mGuiSpriteMaterial) {
		mGuiSpriteMaterial = loader.loadResource("/materials/render/portable/gui.mat");
	}
	if (!mGuiTextMaterial) {
		mGuiTextMaterial = loader.loadResource("/materials/render/portable/text.mat");
	}
	const auto displaySize = presentationSize();
	const MATH::Vector2f guiSize = worldVectors ? uboData.ViewportSize : MATH::Vector2f(float(displaySize.x), float(displaySize.y));
	if (guiSize.x <= 0 || guiSize.y <= 0) {
		return;
	}
	const MATH::Vector2f targetScale { uboData.ViewportSize.x / guiSize.x, uboData.ViewportSize.y / guiSize.y };
	auto projection = MATH::Matrix4f::CreateOrthographic(0, guiSize.x, guiSize.y, 0, -1, 1);
	if (DriverInterface::settings.backend != RenderSettings::Backend::OPENGL) {
		auto correction = MATH::Matrix4f::Identity;
		correction(2, 2) = .5f;
		correction(2, 3) = .5f;
		projection = correction * projection;
	}
	if (!mVectorRenderer) {
		mVectorRenderer = std::make_shared<VECTOR::VectorRenderer>();
	}
	mVectorRenderer->beginFrame(worldVectors);
#ifdef XR_USE_GRAPHICS_API_VULKAN
	mVectorRenderer->setStereoProjection(uboData.View * uboData.Projection, uboData.RightViewProjection);
#endif
	if (!worldVectors) {
		drawWorld2D(scene, renderer, *mVectorRenderer, guiSize, MATH::Matrix4f::Transpose(projection), *mGuiSpriteMaterial, mLit2DMaterial);
	}
	Scissor guiClip;
	bool guiClipped = false;
	GUI::ClipBounds bounds {};
	std::vector<GUI::DrawClip> layers;
	std::shared_ptr<const ShaderMask> shaderMask;
	bool overflow = false;
	auto submit = [&](std::vector<Vertex> vertices, const std::vector<unsigned>& indices, const std::shared_ptr<TextureInterface>& texture,
					  const std::shared_ptr<MaterialInterface>& material, const MATH::Matrix4f& transform, bool is3D,
					  Blending blend = Blending(BlendMode::SRC_ALPHA, BlendMode::ONE_MINUS_SRC_ALPHA, BlendMode::ONE, BlendMode::ONE_MINUS_SRC_ALPHA),
					  VECTOR::SpriteLighting sampling = {}, bool premultiplied = false) {
		if (!texture || vertices.empty()) {
			return;
		}
		for (auto& v : vertices) {
			auto p = transform * MATH::Vector4f(v.position.x, v.position.y, v.position.z, 1);
			v.position = { p.x, p.y, p.z };
		}
		const bool clip = !is3D && overflow;
		MaskBinding mask {};
		if (!is3D && shaderMask) {
			mask.stack = shaderMask;
			if (material == mGuiTextMaterial) {
				mask.source = MaskSource::Label;
			}
			else if (sampling.projectionPages[0]) {
				mask.source = premultiplied ? MaskSource::SpinePremultiplied : MaskSource::Spine;
			}
			else {
				mask.source = premultiplied ? MaskSource::Premultiplied : MaskSource::Sprite;
			}
		}
		const auto clipped = clip ? clipGuiMesh(vertices, indices, bounds, premultiplied) : std::vector<unsigned> {};
		mVectorRenderer->enqueue(std::move(vertices), clip ? clipped : indices, texture, material->getShader(),
			is3D ? uboData.View * uboData.Projection : MATH::Matrix4f::Transpose(projection), blend, { DepthFunction::ALWAYS, false }, guiClip,
			guiClipped, false, {}, std::move(sampling), std::move(mask));
	};
	auto quad = [](float x, float y, float w, float h, AtlasRect uv, MATH::Vector4f color) {
		std::vector<Vertex> vertices = { Vertex({ x, y, 0 }, { uv.mX, uv.mY }), Vertex({ x + w, y, 0 }, { uv.mX + uv.mW, uv.mY }),
			Vertex({ x + w, y + h, 0 }, { uv.mX + uv.mW, uv.mY + uv.mH }), Vertex({ x, y + h, 0 }, { uv.mX, uv.mY + uv.mH }) };
		for (auto& vertex : vertices) {
			vertex.m_Weights = color;
		}
		return vertices;
	};
	struct Entry {
		std::shared_ptr<ECS::Object> object;
		GUI::CanvasGeometry canvas;
		std::pair<int, std::int64_t> order;
	};
	std::vector<Entry> objects;
	objects.reserve(scene.getObjects().size());
	for (const auto& object : scene.getObjects()) {
		if (!object->getIsActive() || !object->getIsVisible()) {
			continue;
		}
		const auto canvas = GUI::canvasGeometry(*object);
#ifdef OCULUS
		if (canvas.hidden || (canvas.menu && !worldVectors)) {
			continue;
		}
#endif
		if (!worldVectors || canvas.worldSpace) {
			objects.push_back({ object, canvas, GUI::drawOrder(*object, canvas) });
		}
	}
	std::stable_sort(objects.begin(), objects.end(), [](const Entry& a, const Entry& b) { return a.order < b.order; });
	const auto cameraMatrix = MATH::Matrix4f::Transpose(uboData.View * uboData.Projection);
	for (const auto& entry : objects) {
		const auto& object = entry.object;
		const auto& canvasCorrection = entry.canvas.correction;
		const bool world = entry.canvas.worldSpace;
		const auto* camera = worldVectors ? &cameraMatrix : nullptr;
		bounds = GUI::clipBounds(*object, guiSize, camera, &layers);
		if (bounds.empty()) {
			continue;
		}
		shaderMask = prepareShaderMask(layers);
		overflow = !layers.empty() && !shaderMask;
		if (overflow) {
			bounds = GUI::meshClipBounds(*object, guiSize, camera);
		}
		if (bounds.empty()) {
			continue;
		}
		guiClipped = bounds.clipped;

		guiClip = { { bounds.minimum.x * targetScale.x, bounds.minimum.y * targetScale.y },
			{ (bounds.maximum.x - bounds.minimum.x) * targetScale.x, (bounds.maximum.y - bounds.minimum.y) * targetScale.y } };
		if (!worldVectors && (object->getComponent<ECS::ParticleSystem2DComponent>() || object->getComponent<ECS::SpriteParticleComponent>())) {
			mVectorRenderer->flushPending(renderer);
			if (!mParticleRenderer) {
				mParticleRenderer = std::make_shared<ParticleRenderer>();
			}
			mParticleRenderer->drawScreen(*object, renderer, MATH::Matrix4f::Transpose(projection), guiClip, guiClipped, canvasCorrection);
		}
		const auto& transform = object->getTransform()->getTransform();
		auto matrix = canvasCorrection * transform.getWorldMatrix();
		auto animatedSprite = object->getComponent<ECS::SpriteAnimateComponent>();
		auto plainSprite = object->getComponent<ECS::SpriteComponent>();
		ECS::SpriteComponent* sprite = plainSprite ? plainSprite.get() : nullptr;
		if (!sprite && animatedSprite) {
			sprite = animatedSprite.get();
		}
		if (!worldVectors && sprite && sprite->mTexture) {
			const auto resolved = GUI::layoutSize(*object);
			const auto size = resolved.value_or(transform.getLocalSize());
			auto uv = sprite->mTexture->getPieceUV(sprite->mTexturePiece);
			if (animatedSprite) {
				animatedSprite->updateAnim();
				uv = animatedSprite->mUVRect;
			}
			// Image decoders store images bottom-up; GUI coordinates grow downwards.
			uv.mY = 1 - uv.mY;
			uv.mH = -uv.mH;
			if (auto nine = object->getComponent<ECS::NineSliceComponent>()) {
				const auto& settings = nine->settings();
				const auto target = resolved.value_or(
					MATH::Vector2f { settings.Size.x > 0 ? settings.Size.x : size.x, settings.Size.y > 0 ? settings.Size.y : size.y });
				const auto pixels
					= MATH::Vector2f { std::abs(uv.mW) * sprite->mTexture->getWidth(), std::abs(uv.mH) * sprite->mTexture->getHeight() };
				for (const auto& patch : DRAW2D::slice(target, { uv.mX, uv.mY, uv.mW, uv.mH }, pixels, settings.Margins, settings.Fill)) {
					const auto& b = patch.box;
					const auto& t = patch.uv;
					submit(quad(b.x, b.y, b.z, b.w, { t.x, t.y, t.z, t.w }, sprite->mColor), { 0, 1, 2, 2, 3, 0 }, sprite->mTexture,
						mGuiSpriteMaterial, sprite->mIs3D ? transform.getWorldMatrix() : matrix, sprite->mIs3D);
				}
			}
			else {
				submit(quad(0, 0, size.x, size.y, uv, sprite->mColor), { 0, 1, 2, 2, 3, 0 }, sprite->mTexture, mGuiSpriteMaterial,
					sprite->mIs3D ? transform.getWorldMatrix() : matrix, sprite->mIs3D);
			}
		}
		if (auto label = object->getComponent<ECS::LabelComponent>(); !worldVectors && label && label->mFont && label->mFont->texture) {
			std::vector<Vertex> vertices;
			std::vector<unsigned> indices;
			float x = 0;
			for (char c : label->mLabel) {
				const auto found = label->mFont->Characters.find(c);
				if (found == label->mFont->Characters.end()) {
					continue;
				}
				const auto& ch = found->second;
				const float width = static_cast<float>(label->mFont->texture->getWidth()),
							height = static_cast<float>(label->mFont->texture->getHeight());
				auto v = quad(x + ch.Bearing.x, -ch.Bearing.y, ch.Size.x, ch.Size.y,
					{ ch.Start.x / width, ch.Start.y / height, ch.Size.x / width, ch.Size.y / height }, label->color);
				const auto base = static_cast<unsigned>(vertices.size());
				vertices.insert(vertices.end(), v.begin(), v.end());
				for (unsigned index : { 0, 1, 2, 2, 3, 0 }) {
					indices.push_back(base + index);
				}
				x += ch.Advance / 64.0f;
			}
			submit(vertices, indices, label->mFont->texture, mGuiTextMaterial, label->mIs3D ? transform.getWorldMatrix() : matrix, label->mIs3D);
		}
		if (auto component = object->getComponent<ECS::SpineComponent>();
			!worldVectors && component && component->spine && component->spine->_drawable) {
			auto* skeleton = component->spine->_drawable;
			auto spineMatrix = component->mIs3D ? transform.getWorldMatrix() : matrix;
			if (auto directional = object->getComponent<ECS::SpineDirectionalComponent>()) {
				if (directional->enabled && directional->bind(component->spine)) {
					spineMatrix = directional->prepareView(
						MATH::Matrix4f::Transpose(uboData.View), uboData.Projection(3, 3) != 0.f, component->mIs3D, spineMatrix);
					skeleton = directional->project(component->spine);
				}
			}
			skeleton->submit = [&](const std::vector<SPINE::SpineVertex>& source, const SPINE::SpineRenderState& state) {
				std::vector<Vertex> vertices;
				std::vector<unsigned> indices;
				vertices.reserve(source.size());
				indices.reserve(source.size());
				VECTOR::SpriteLighting sampling {};
				sampling.streamVertices = true;
				const bool mixed = state.otherPages[0] != nullptr;
				if (mixed) {
					if (!mSpineBlendMaterial) {
						mSpineBlendMaterial = loader.loadResource("/materials/render/portable/spineBlend.mat");
					}
					for (size_t i = 0; i < state.otherPages.size(); ++i) {
						if (state.otherPages[i]) {
							sampling.projectionPages[i] = SPINE::SpineTextureLoader::getTexture(state.otherPages[i]);
						}
					}
				}
				for (const auto& v : source) {
					Vertex vertex({ v.x, -v.y, 0 }, { v.u, v.v });
					if (mixed) {
						vertex.normal = { v.otherU[0], v.otherV[0], v.weights[0] };
						vertex.tangent = { v.otherU[1], v.otherV[1], v.weights[1] };
						vertex.bitangent = { v.otherU[2], v.otherV[2], v.weights[2] };
					}
					const float alpha = skeleton->getUsePremultipliedAlpha() ? v.a : 1.0f;
					vertex.m_Weights = { v.r * alpha, v.g * alpha, v.b * alpha, v.a };
					indices.push_back(static_cast<unsigned>(vertices.size()));
					vertices.push_back(vertex);
				}
				submit(std::move(vertices), indices, SPINE::SpineTextureLoader::getTexture(state.texture),
					mixed ? mSpineBlendMaterial : mGuiSpriteMaterial, spineMatrix, component->mIs3D, { state.blendSrc, state.blendDst },
					std::move(sampling), skeleton->getUsePremultipliedAlpha());
			};
			skeleton->draw();
			skeleton->submit = {};
		}
		if (world != worldVectors) {
			continue;
		}
		float pixelScale = 1;
		if (world) {
			auto camera = MATH::Matrix4f::Transpose(uboData.View * uboData.Projection);
			auto project = [&](MATH::Vector4f p) {
				auto v = camera * (matrix * p);
				if (v.w <= 1e-4f) {
					return MATH::Vector2f {};
				}
				return MATH::Vector2f(v.x / v.w * uboData.ViewportSize.x * .5f, v.y / v.w * uboData.ViewportSize.y * .5f);
			};
			auto origin = project({ 0, 0, 0, 1 }), x = project({ 1, 0, 0, 1 }) - origin, y = project({ 0, 1, 0, 1 }) - origin;
			pixelScale = std::max(std::sqrt(x.x * x.x + x.y * x.y), std::sqrt(y.x * y.x + y.y * y.y));
		}
		else {
			pixelScale = std::max(std::sqrt(matrix(0, 0) * matrix(0, 0) + matrix(1, 0) * matrix(1, 0)),
				std::sqrt(matrix(0, 1) * matrix(0, 1) + matrix(1, 1) * matrix(1, 1)));
		}
		for (auto draw : mVectorRenderer->prepare(*object, pixelScale, renderer)) {
			if (!draw.mesh || draw.mesh->indices.empty()) {
				continue;
			}
			auto& material = draw.sdf ? mSdfMaterial : mVectorMaterial;
			if (!material) {
				material = loader.loadResource(draw.sdf ? "/materials/render/portable/sdfText.mat" : "/materials/render/portable/vector.mat");
			}
			std::vector<Vertex> vertices;
			vertices.reserve(draw.mesh->vertices.size());
			for (auto& v : draw.mesh->vertices) {
				auto p = matrix * MATH::Vector4f(v.position.x, world ? -v.position.y : v.position.y, 0, 1);
				Vertex vertex({ p.x, p.y, p.z }, { v.uv.x, v.uv.y });
				vertex.m_Weights = { v.color.r, v.color.g, v.color.b, v.color.a };
				vertex.normal = { v.uvMin.x, v.uvMin.y, 0 };
				vertex.tangent = { v.uvMax.x, v.uvMax.y, 0 };
				vertices.push_back(vertex);
			}
			const auto clipped = overflow ? clipGuiMesh(vertices, draw.mesh->indices, bounds) : std::vector<unsigned> {};
			mVectorRenderer->enqueue(std::move(vertices), overflow ? clipped : draw.mesh->indices, draw.texture, material->getShader(),
				world ? uboData.View * uboData.Projection : MATH::Matrix4f::Transpose(projection), { BlendMode::ONE, BlendMode::ONE_MINUS_SRC_ALPHA },
				{ world && entry.canvas.depthTest ? DepthFunction::LESS_EQUAL : DepthFunction::ALWAYS, false }, guiClip, guiClipped, draw.sdf,
				draw.effects, {}, shaderMask ? MaskBinding { shaderMask, draw.sdf ? MaskSource::Sdf : MaskSource::Vector } : MaskBinding {});
		}
	}
#ifdef OCULUS
	if (worldVectors) {
		// A crossed ribbon is visible from either eye, including near-vertical rays.
		guiClipped = false;
		for (int hand = 0; hand < 2; ++hand) {
			const auto& pointer = mContext.window->guiPointer(hand == 1);
			if (!pointer.visible) {
				continue;
			}
			const auto delta = pointer.end - pointer.origin;
			const float length = delta.magnitude();
			if (length < .001f) {
				continue;
			}
			const auto dir = delta / length;
			const auto axis = std::abs(dir.y) < .95f ? MATH::Vector3f { 0, 1, 0 } : MATH::Vector3f { 1, 0, 0 };
			auto side = dir.cross(axis);
			side = side / side.magnitude();
			const auto up = dir.cross(side);
			const auto color = pointer.held ? MATH::Vector4f { 1, .7f, .1f, 1 }
				: pointer.hit				? MATH::Vector4f { .2f, 1, .85f, 1 }
											: MATH::Vector4f { .65f, .8f, 1, .48f };
			std::vector<Vertex> vertices;
			std::vector<unsigned> indices;
			auto add = [&](MATH::Vector3f point) {
				Vertex vertex(point, { .5f, .5f });
				vertex.m_Weights = color;
				vertices.push_back(vertex);
			};
			for (auto direction : { side, up }) {
				const auto offset = direction * .001f;
				const unsigned base = static_cast<unsigned>(vertices.size());
				add(pointer.origin - offset);
				add(pointer.origin + offset);
				add(pointer.end + offset);
				add(pointer.end - offset);
				indices.insert(indices.end(), { base, base + 1, base + 2, base + 2, base + 3, base });
			}
			if (pointer.hit) {
				const auto center = pointer.end - dir * .002f;
				const float radius = std::clamp(length * .005f, .003f, .025f);
				const unsigned base = static_cast<unsigned>(vertices.size());
				add(center);
				for (unsigned j = 0; j <= 20; ++j) {
					const float angle = j * .314159265f;
					add(center + (side * std::cos(angle) + up * std::sin(angle)) * radius);
					if (j) {
						indices.insert(indices.end(), { base, base + j, base + j + 1 });
					}
				}
			}
			submit(std::move(vertices), std::move(indices), mEmptyTexture, mGuiSpriteMaterial, MATH::Matrix4f::Identity, true);
		}
	}
#endif
	mVectorRenderer->flush(renderer);
}
}
