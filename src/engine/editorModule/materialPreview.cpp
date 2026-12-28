#include "materialEditor.h"

#ifdef USE_EDITOR
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/object.h"
#include "editorRender.h"
#include "environmentModule/environment.h"
#include "imgui.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "renderModule/gameRendererInterface.h"
#include "renderModule/instanceBatch.h"
#include "renderModule/light.h"
#include "renderModule/render.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/textureManager.h"
#include "shaderGraph.h"
#include "shaderGraphPreview.h"
#include "shaderPreview.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <numbers>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using namespace RENDER;
	using Vec = MATH::Vector3f;
	using Mat = MATH::Matrix4f;
	using Texture = std::shared_ptr<TextureInterface>;
	using Target = std::shared_ptr<FrameBufferInterface>;
	using Mesh = std::shared_ptr<MeshInterface>;
	using Material = std::shared_ptr<MaterialInterface>;
	constexpr int resolution = 512;
	constexpr float nearPlane = .05f;
	constexpr float farPlane = 25.f;

	bool bottomUp() {
		return DriverInterface::settings.backend == RenderSettings::Backend::OPENGL;
	}

	void validateGraphStage(ShaderType stage, const std::string& source, const std::map<uint32_t, uint32_t>& nodeLines) {
		try {
			if (CompileGlslToSpirv(stage, source, {}).empty()) {
				throw std::runtime_error("Generated shader produced no SPIR-V.");
			}
		} catch (const std::exception& exception) {
			const std::string log = exception.what();
			std::string message = stage == ShaderType::VERTEX ? "Vertex shader" : "Fragment shader";
			constexpr std::string_view prefix = "ERROR: 0:";
			for (size_t pos = log.find(prefix); pos != std::string::npos; pos = log.find(prefix, pos + prefix.size())) {
				uint32_t line = 0;
				const auto parsed = std::from_chars(log.data() + pos + prefix.size(), log.data() + log.size(), line);
				if (parsed.ec == std::errc {}) {
					if (const auto node = nodeLines.find(line); node != nodeLines.end()) {
						message += " (Node " + std::to_string(node->second) + ")";
						break;
					}
				}
			}
			throw std::runtime_error(message + ": " + log);
		}
	}

	Mesh sphereMesh() {
		constexpr unsigned rings = 48;
		constexpr unsigned columns = 96;
		std::vector<Vertex> vertices;
		std::vector<unsigned> indices;
		for (unsigned row = 0; row <= rings; ++row) {
			const float v = float(row) / rings;
			const float latitude = (v - .5f) * std::numbers::pi_v<float>;
			const float y = std::sin(latitude);
			const float radius = std::cos(latitude);
			for (unsigned column = 0; column <= columns; ++column) {
				const float u = float(column) / columns;
				const float longitude = (u - .5f) * 2.f * std::numbers::pi_v<float>;
				const float x = std::sin(longitude);
				const float z = std::cos(longitude);
				const Vec point { x * radius, y, z * radius };
				vertices.emplace_back(point, MATH::Vector2f { u, v }, point, Vec { z, 0, -x }, Vec { -x * y, radius, -z * y });
				if (row < rings && column < columns) {
					const unsigned a = row * (columns + 1) + column;
					const unsigned b = a + columns + 1;
					if (row) {
						indices.insert(indices.end(), { a, a + 1, b });
					}
					if (row + 1 < rings) {
						indices.insert(indices.end(), { a + 1, b + 1, b });
					}
				}
			}
		}
		return CreateMesh(vertices, indices);
	}

	Mesh planeMesh() {
		const Vec normal { 0, 0, 1 };
		const Vec tangent { 1, 0, 0 };
		const Vec bitangent { 0, 1, 0 };
		return CreateMesh({ Vertex({ -1, -1, 0 }, { 0, 0 }, normal, tangent, bitangent), Vertex({ 1, -1, 0 }, { 1, 0 }, normal, tangent, bitangent),
						  Vertex({ 1, 1, 0 }, { 1, 1 }, normal, tangent, bitangent), Vertex({ -1, 1, 0 }, { 0, 1 }, normal, tangent, bitangent) },
			{ 0, 1, 2, 0, 2, 3 });
	}

	std::shared_ptr<ModelInterface> selectedModel() {
		const auto object = EditorRender::GlobalState.mSelectObject;
		if (object && object->isAlive()) {
			if (const auto renderer = object->getComponent<ECS::ModelRenderer>()) {
				return renderer->getModel();
			}
		}
		return {};
	}

	struct FrameData {
		Mat inverseViewProjection = Mat::Identity;
		Mat previousViewProjection = Mat::Identity;
		Mat previousModel = Mat::Identity;
		MATH::Vector4f cameraParams {};
		MATH::Vector4f frameState {};
	};
	static_assert(sizeof(FrameData) == 224);

	struct PreviewView {
		EngineUBO camera {};
		FrameData frame {};
		Mat model = Mat::Identity;
		std::vector<Mesh> meshes {};
	};

	void beginTarget(Renderer& renderer, const Target& target, bool deferred) {
		renderer.setFrameBuffer(target);
		renderer.setViewport({ { 0, 0 }, { resolution, resolution } });
		renderer.resetScissor();
		renderer.resetStencil();
		renderer.resetBlending();
		renderer.setDepth({ DepthFunction::LESS, true });
		if (deferred) {
			renderer.setClearColor(0, 0, 0, 0);
		}
		else {
			renderer.setClearColor(.115f, .134f, .165f, 1);
		}
		renderer.clear(true, true, false);
	}

	void endTarget(Renderer& renderer) {
		renderer.setFrameBuffer(nullptr);
		renderer.resetViewport();
		renderer.resetScissor();
		renderer.resetDepth();
		renderer.resetBlending();
		renderer.setCull(CullFace::BACK);
	}

	TextureResource attachment() {
		TextureResource descriptor {};
		descriptor.width = resolution;
		descriptor.height = resolution;
		descriptor.channels = 4;
		descriptor.useMipmap = false;
		return descriptor;
	}

	constexpr const char* environmentMaps[] = { "engine_AtmosphereTransmittance", "engine_AtmosphereSkyView", "engine_AtmosphereAerial",
		"engine_CloudShadowMapTexture", "engine_CloudCurl" };
	constexpr const char* cloudVolumes[] = { "engine_CloudShape", "engine_CloudDetail" };

	void validateShader(const ShaderInterface& shader) {
		using Type = ShaderReflection::UniformType;
		const auto& reflection = shader.getReflection();
		if (shader.bindingMode() != ShaderBindingMode::Bound || shader.vertexFetchMode() != VertexFetchMode::Attributes) {
			throw std::runtime_error("Preview needs a mesh shader with bound resources and vertex attributes.");
		}
		const auto count = reflection.mOutputParam.size();
		if (count != 1 && count != 4 && count != 5) {
			throw std::runtime_error("Expected one color output or the engine G-buffer (4 or 5 outputs).");
		}
		for (const auto& binding : reflection.mUniforms) {
			const auto& name = binding.mName;
			if (binding.mRuntimeArray || binding.mDescriptorCount > 1) {
				throw std::runtime_error("Unsupported descriptor array: " + name);
			}
			if (binding.mType == Type::PUSH_CONSTANT) {
				if (name != "engine_Model" || binding.mSize != sizeof(Mat)) {
					throw std::runtime_error("Unsupported push constant: " + name);
				}
			}
			else if (binding.mType == Type::STORAGE_BUFFER) {
				if (name != "engine_InstanceTransforms" && name != "engine_MorphDeltas" && name != "engine_Lights") {
					throw std::runtime_error("Preview has no storage buffer for " + name);
				}
			}
			else if (binding.mType == Type::UNIFORM_BUFFER) {
				if (name.starts_with("engine_") || name.starts_with("Engine")) {
					if (name != "engine_UBO" && name != "engine_Frame" && name != "engine_Bones" && name != "engine_PreviousBones"
						&& name != "engine_Surface" && name != "engine_Environment" && name != "engine_InstanceMeta" && name != "engine_MorphWeights"
						&& name != "engine_SurfaceWeather" && name != "engine_Interactions" && name != "engine_ShadowData") {
						throw std::runtime_error("Preview has no engine binding for " + name);
					}
				}
			}
			else if (binding.mType == Type::SAMPLER_3D && std::ranges::find(cloudVolumes, name) != std::end(cloudVolumes)) {
				continue;
			}
			else if (binding.mType != Type::SAMPLER_2D
				|| ((name.starts_with("engine_") || name.starts_with("Engine"))
					&& std::ranges::find(environmentMaps, name) == std::end(environmentMaps))) {
				throw std::runtime_error("Unsupported preview resource: " + name);
			}
		}
	}

	void validateMeshPreview(const ShaderInterface& shader) {
		validateShader(shader);
		const auto& stages = shader.mShaderPaths;
		const auto& inputs = shader.getReflection().mInputParams;
		if ((!stages.empty() && (stages.size() != 2 || !stages.contains(ShaderType::VERTEX) || !stages.contains(ShaderType::FRAGMENT)))
			|| inputs.empty()) {
			throw std::runtime_error("Mesh preview requires vertex and fragment stages with mesh inputs.");
		}
		constexpr std::array components { 3u, 2u, 3u, 3u, 3u, 4u, 4u };
		for (const auto& input : inputs) {
			const auto type = input.mLocation == 5 ? VertexScalarType::Int : VertexScalarType::Float;
			if (input.mLocation >= components.size() || input.mBitWidth != 32 || input.mScalarType != type
				|| input.mComponents != components[input.mLocation]) {
				throw std::runtime_error("Unsupported mesh attribute: " + input.mName);
			}
		}
		using Type = ShaderReflection::UniformType;
		for (const auto& binding : shader.getReflection().mUniforms) {
			if (binding.mType != Type::UNIFORM_BUFFER) {
				continue;
			}
			const auto& name = binding.mName;
			const auto checkSize = [&](size_t bytes) {
				if (binding.mSize > bytes) {
					throw std::runtime_error("Preview buffer too small for " + name);
				}
			};
			if (name == "engine_UBO") {
				checkSize(sizeof(EngineUBO));
			}
			else if (name == "engine_Frame") {
				checkSize(sizeof(FrameData));
			}
			else if (name == "engine_Bones" || name == "engine_PreviousBones") {
				checkSize(sizeof(BonesUBO));
			}
			else if (name == "engine_Surface") {
				checkSize(sizeof(SurfaceGpu));
			}
			else if (name == "engine_Environment") {
				checkSize(sizeof(ENVIRONMENT::GpuState));
			}
			else if (name == "engine_InstanceMeta") {
				checkSize(sizeof(InstanceMetaGpu));
			}
			else if (!name.starts_with("engine_")) {
				for (const auto& member : binding.mMembers) {
					if (member.mArraySize || member.mType == Type::NONE || member.mOffset < 0 || member.mSize <= 0
						|| size_t(member.mOffset) + size_t(member.mSize) > binding.mSize) {
						throw std::runtime_error("Unsupported material binding: " + name + member.mName);
					}
				}
			}
		}
	}

	struct Buffers {
		std::shared_ptr<UniformBufferInterface> camera {};
		std::shared_ptr<UniformBufferInterface> frame {};
		std::shared_ptr<UniformBufferInterface> bones {};
		std::shared_ptr<UniformBufferInterface> surface {};
		std::shared_ptr<UniformBufferInterface> environment {};
		std::shared_ptr<UniformBufferInterface> instances {};
		std::shared_ptr<StorageBufferInterface> transforms {};
		std::shared_ptr<StorageBufferInterface> morph {};
		std::shared_ptr<StorageBufferInterface> lights {};
		std::shared_ptr<UniformBufferInterface> shadows {};
		std::map<size_t, std::shared_ptr<UniformBufferInterface>> neutral {};

		explicit Buffers(Renderer& renderer) {
			camera = renderer.createUniformBuffer(EngineUBO {});
			frame = renderer.createUniformBuffer(FrameData {});
			bones = renderer.createUniformBuffer(BonesUBO {});
			surface = renderer.createUniformBuffer(SurfaceGpu {});
			environment = renderer.createUniformBuffer(ENVIRONMENT::GpuState {});
			instances = renderer.createUniformBuffer(InstanceMetaGpu {});
			const InstanceTransform identity {};
			transforms = renderer.createStorageBuffer(&identity, 1, sizeof(identity));
			const MorphVertexDelta empty {};
			morph = renderer.createStorageBuffer(&empty, 1, sizeof(empty));
		}

		void prepare(Renderer& renderer, const ShaderReflection& reflection) {
			for (const auto& binding : reflection.mUniforms) {
				if (binding.mName == "engine_Lights" && !lights) {
					lights = renderer.createStorageBuffer(LightOGL::Inactive());
				}
				if (binding.mName == "engine_ShadowData") {
					// Forward shaders index shadows by light. No scene shadow atlas belongs to this view.
					std::vector<std::byte> data(binding.mSize);
					for (const auto& member : binding.mMembers) {
						if (member.mName == "LightIndices" && member.mOffset >= 0 && size_t(member.mOffset) + 16 <= data.size()) {
							const MATH::Vector4f none { -1, -1, -1, 0 };
							std::memcpy(data.data() + member.mOffset, &none, sizeof(none));
						}
					}
					shadows = renderer.createUniformBuffer(data.data(), data.size());
				}
				if (binding.mName != "engine_Interactions" && binding.mName != "engine_MorphWeights" && binding.mName != "engine_SurfaceWeather") {
					continue;
				}
				// Empty simulation state, including the weather grid and morph counts.
				if (!neutral.contains(binding.mSize)) {
					std::vector<std::byte> data(binding.mSize);
					neutral.emplace(binding.mSize, renderer.createUniformBuffer(data.data(), data.size()));
				}
			}
		}

		void bind(Renderer& renderer, const ShaderReflection& reflection, const PreviewView& view, const MaterialResource& draft, unsigned shells,
			const MATH::Vector4f& key) {
			const auto& names = reflection.mNameToUniforms;
			auto bindUniform = [&](const char* name, const auto& buffer) {
				if (names.contains(name)) {
					renderer.setUniformBuffer(name, buffer);
				}
			};
			renderer.updateUniformBuffer(camera, view.camera);
			renderer.updateUniformBuffer(frame, view.frame);
			bindUniform("engine_UBO", camera);
			bindUniform("engine_Frame", frame);
			bindUniform("engine_Bones", bones);
			bindUniform("engine_PreviousBones", bones);
			bindUniform("engine_ShadowData", shadows);
			if (names.contains("engine_Lights")) {
				LightOGL light {};
				light.type = static_cast<int>(Light::Type::DIRECTIONAL) - 1;
				light.forward[0] = -key.x;
				light.forward[1] = -key.y;
				light.forward[2] = -key.z;
				light.color[0] = 1.f;
				light.color[1] = .95f;
				light.color[2] = .9f;
				light.intensity = key.w * 3.8f;
				renderer.updateStorageBuffer(lights, &light, 1, sizeof(light));
				renderer.setStorageBuffer("engine_Lights", lights);
			}
			if (names.contains("engine_Surface")) {
				renderer.updateUniformBuffer(surface, surfaceGpu(draft.Deformation, shells));
				renderer.setUniformBuffer("engine_Surface", surface);
			}
			if (names.contains("engine_Environment")) {
				ENVIRONMENT::GpuState state {};
				state.Timing.x = view.camera.Time;
				state.Wind = { .6f, .2f, .1f, 0 };
				renderer.updateUniformBuffer(environment, state);
				renderer.setUniformBuffer("engine_Environment", environment);
			}
			if (names.contains("engine_InstanceMeta")) {
				InstanceMetaGpu meta {};
				meta.Parameters.y = float(shells);
				renderer.updateUniformBuffer(instances, meta);
				renderer.setUniformBuffer("engine_InstanceMeta", instances);
			}
			if (names.contains("engine_InstanceTransforms")) {
				renderer.setStorageBuffer("engine_InstanceTransforms", transforms);
			}
			if (names.contains("engine_MorphDeltas")) {
				renderer.setStorageBuffer("engine_MorphDeltas", morph);
			}
			for (const char* name : { "engine_Interactions", "engine_MorphWeights", "engine_SurfaceWeather" }) {
				if (names.contains(name)) {
					renderer.setUniformBuffer(name, neutral.at(reflection.mUniforms.at(names.at(name)).mSize));
				}
			}
			if (names.contains("engine_Model")) {
				const auto model = bottomUp() ? view.model : Mat::Transpose(view.model);
				renderer.setPushConstant(ShaderType::VERTEX, 0, sizeof(Mat), &model);
			}
		}
	};

	struct PreviewScene {
		Buffers buffers;
		Texture output {};
		Texture depth {};
		Texture white {};
		Texture volume {};
		Target colorTarget {};
		std::vector<Texture> attachments {};
		Target geometryTarget {};
		Mesh sphere {};
		Mesh plane {};
		Mesh fullscreen {};
		Material lighting {};
		Material material {};
		std::string error {};
		float lightAngle = -35.f;
		float exposure = 1.f;
		float time = 0.f;
		int frame = 0;
		bool animate = true;
		bool ready = false;

		explicit PreviewScene(Renderer& renderer)
			: buffers(renderer) {
			auto color = attachment();
			output = renderer.createTexture(color);
			auto z = color;
			z.channels = 1;
			z.texType = TextureType::DEPTH;
			z.pixelType = PixelFormat::DEPTH32_FLOAT;
			z.isFloat = true;
			z.minFilter = MinMagFilter::NEAREST;
			z.magFilter = MinMagFilter::NEAREST;
			depth = renderer.createTexture(z);
			colorTarget = renderer.createFrameBuffer({ output }, depth);
			color.width = 1;
			color.height = 1;
			color.colorData = { 255, 255, 255, 255 };
			white = renderer.createTexture(color);
			color.texType = TextureType::TEXTURE_3D;
			color.depth = 1;
			color.colorData = { 0, 0, 0, 0 };
			volume = renderer.createTexture(color);
		}

		PreviewView makeView(int shape, float pitch, float yaw, float zoom) {
			PreviewView view;
			if (shape == 2) {
				const auto model = selectedModel();
				if (!model || model->getMeshes().empty() || !(model->getBoundingSphere().radius > 1e-6f)) {
					throw std::runtime_error("Select an object with a loaded ModelRenderer.");
				}
				const auto& bounds = model->getBoundingSphere();
				const float scale = 1.f / bounds.radius;
				view.model = Mat::Scaling({ scale, scale, scale }) * Mat::Translation(-bounds.position);
				view.meshes = model->getMeshes();
			}
			else if (shape == 1) {
				if (!plane) {
					plane = planeMesh();
				}
				view.meshes.push_back(plane);
			}
			else {
				if (!sphere) {
					sphere = sphereMesh();
				}
				view.meshes.push_back(sphere);
			}
			const Vec eye = Vec { std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) } * 3.6f;
			const auto cameraView = Mat::CreateView(eye, Vec {}, Vec { 0, 1, 0 });
			auto projection = Mat::CreatePerspective(40.f / zoom, 1.f, nearPlane, farPlane);
			const float flip = bottomUp() ? 0.f : 1.f;
			if (flip) {
				auto correction = Mat::Identity;
				correction(2, 2) = .5f;
				correction(2, 3) = .5f;
				projection = correction * projection;
			}
			view.camera.View = Mat::Transpose(cameraView);
			view.camera.Projection = Mat::Transpose(projection);
			view.camera.ViewPos = eye;
			view.camera.ViewportSize = { resolution, resolution };
			view.camera.Time = time;
			view.camera.FrameCount = frame;
			view.camera.FPS = ImGui::GetIO().Framerate;
			const auto vp = projection * cameraView;
			view.frame.inverseViewProjection = Mat::Transpose(Mat::Inverse(vp));
			view.frame.previousViewProjection = Mat::Transpose(vp);
			view.frame.previousModel = Mat::Transpose(view.model);
			view.frame.cameraParams = { nearPlane, farPlane, flip, flip };
			return view;
		}

		void prepareLighting(Renderer& renderer, size_t count) {
			if (!lighting) {
				MaterialResource resolve {};
				resolve.ShaderPath = "/shaders/editor/materialPreview.shader";
				resolve.DepthTest = false;
				resolve.DepthWriting = false;
				resolve.BackfaceCulling = false;
				lighting = renderer.createMaterial(resolve);
				if (!lighting || !lighting->hasShader()) {
					throw std::runtime_error("Cannot load the editor lighting shader.");
				}
			}
			if (!fullscreen) {
				fullscreen
					= CreateMesh({ Vertex({ -1, -1, 0 }, { 0, 0 }), Vertex({ 3, -1, 0 }, { 2, 0 }), Vertex({ -1, 3, 0 }, { 0, 2 }) }, { 0, 1, 2 });
			}
			if (count != attachments.size()) {
				auto color = attachment();
				// The GL texture factory rejects half-float render targets.
				color.pixelType = bottomUp() ? PixelFormat::RGBA_FLOAT : PixelFormat::RGBA16_FLOAT;
				color.isFloat = true;
				color.minFilter = MinMagFilter::NEAREST;
				color.magFilter = MinMagFilter::NEAREST;
				std::vector<Texture> textures;
				for (size_t i = 0; i < count; ++i) {
					textures.push_back(renderer.createTexture(color));
				}
				geometryTarget = renderer.createFrameBuffer(textures, depth);
				attachments = std::move(textures);
			}
			lighting->set("preview_Normal", attachments[1]);
			lighting->set("preview_Albedo", attachments[2]);
			lighting->set("preview_Surface", attachments[3]);
			lighting->set("preview_Emission", count == 5 ? attachments[4] : white);
		}
		void prepareMaterial(Renderer& renderer, const Material& replacement) {
			const auto shader = replacement->getShader();
			validateShader(*shader);
			const auto& reflection = shader->getReflection();
			buffers.prepare(renderer, reflection);
			if (reflection.mOutputParam.size() > 1) {
				prepareLighting(renderer, reflection.mOutputParam.size());
			}
			material = replacement;
		}
		void renderMaterial(Renderer& renderer, const PreviewView& view, const MaterialResource& descriptor);
	};
}

struct MaterialEditor::Preview : PreviewScene {
	nlohmann::json snapshot {};
	std::string path {};
	std::string buildError {};
	uint64_t generation = 0;
	using PreviewScene::PreviewScene;

	void updateMaterial(Renderer& renderer, const MaterialEditor& editor) {
		const auto& document = editor.document();
		if (snapshot == document.current() && path == document.path() && (!material || generation == material->getShader()->generation())) {
			return;
		}
		snapshot = document.current();
		path = document.path();
		buildError.clear();
		try {
			const auto& descriptor = editor.mDraft;
			if (!editor.mShaderError.empty()) {
				throw std::runtime_error(editor.mShaderError);
			}
			for (const auto& [name, value] : descriptor.Uniforms) {
				const auto* texture = std::get_if<std::string>(&value);
				if (texture && !texture->empty() && !RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().isFileExist(*texture)) {
					throw std::runtime_error("Missing texture " + name + ": " + *texture);
				}
			}
			auto replacement = renderer.createMaterial(descriptor);
			if (!replacement || !replacement->hasShader()) {
				throw std::runtime_error("Could not build preview material.");
			}
			prepareMaterial(renderer, replacement);
			generation = replacement->getShader()->generation();
		} catch (const std::exception& exception) {
			buildError = exception.what();
			material.reset();
		}
	}

	void drawInputs(MaterialEditor& editor) const {
		if (!material || path != editor.document().path() || snapshot != editor.document().current()
			|| !ImGui::CollapsingHeader("Unassigned shader inputs")) {
			return;
		}
		ImGui::BeginDisabled(editor.busy());
		ImGui::TextWrapped("Drop a texture onto a sampler. Add other inputs here, then edit them under Uniforms.");
		auto& values = editor.mDraft.Uniforms;
		const auto& reflection = material->getShader()->getReflection();
		using Type = ShaderReflection::UniformType;
		bool changed = false;
		for (const auto& uniform : reflection.mUniforms) {
			const auto& name = uniform.mName;
			if (name.starts_with("engine_") || name.starts_with("Engine") || name.starts_with("pbr_")) {
				continue;
			}
			if (uniform.mType == Type::SAMPLER_2D && !values.contains(name)) {
				ImGui::Button(name.c_str(), { -1, 0 });
				if (ImGui::BeginDragDropTarget()) {
					if (const auto* payload = ImGui::AcceptDragDropPayload("DND_TEXTURE_PATH"); payload && payload->DataSize > 1) {
						values[name] = std::string(static_cast<const char*>(payload->Data), payload->DataSize - 1);
						changed = true;
					}
					ImGui::EndDragDropTarget();
				}
			}
			if (uniform.mType != Type::UNIFORM_BUFFER) {
				continue;
			}
			for (const auto& member : uniform.mMembers) {
				const auto key = name + member.mName;
				if (member.mArraySize || values.contains(key)) {
					continue;
				}
				const auto add = [&](auto initial) {
					if (ImGui::SmallButton(("+ " + key).c_str())) {
						values[key] = initial;
						changed = true;
					}
				};
				switch (member.mType) {
				case Type::FLOAT:
					add(0.f);
					break;
				case Type::BOOL:
					add(false);
					break;
				case Type::INT:
					add(0);
					break;
				case Type::VEC2:
					add(MATH::Vector2f {});
					break;
				case Type::VEC3:
					add(MATH::Vector3f {});
					break;
				case Type::VEC4:
					add(MATH::Vector4f {});
					break;
				default:
					break;
				}
			}
		}
		ImGui::EndDisabled();
		if (changed) {
			editor.mDocument.record(serde::serialize<nlohmann::json>(editor.mDraft));
		}
	}

	void render(Renderer& renderer, const MaterialEditor& editor) {
		ready = false;
		error.clear();
		if (animate) {
			time += ImGui::GetIO().DeltaTime;
			++frame;
		}
		const auto view = makeView(editor.mShape, editor.mPitch, editor.mYaw, editor.mZoom);
		if (editor.mCheckedShader != editor.mDraft.ShaderPath) {
			error = "Finish editing the shader path to preview it.";
			return;
		}
		updateMaterial(renderer, editor);
		if (!material) {
			error = buildError;
			return;
		}
		renderMaterial(renderer, view, editor.mDraft);
	}
};

void PreviewScene::renderMaterial(Renderer& renderer, const PreviewView& view, const MaterialResource& descriptor) {
	const auto shader = material->getShader();
	const auto& reflection = shader->getReflection();
	const bool deferred = reflection.mOutputParam.size() > 1;
	const unsigned shells = descriptor.Deformation.Mode == DeformationMode::Fur ? descriptor.Deformation.FurShells : 1;
	const float angle = lightAngle * std::numbers::pi_v<float> / 180.f;
	const MATH::Vector4f key { std::sin(angle), .8f, std::cos(angle), exposure };
	if (deferred) {
		const auto emission = descriptor.Emissive.radiance();
		lighting->set("preview_StateLight", key);
		lighting->set("preview_StateCamera", MATH::Vector4f { view.camera.ViewPos.x, view.camera.ViewPos.y, view.camera.ViewPos.z, 1.f });
		lighting->set("preview_StateGlow", MATH::Vector4f { emission.x, emission.y, emission.z, attachments.size() == 5 ? 1.f : 0.f });
	}
	try {
		beginTarget(renderer, deferred ? geometryTarget : colorTarget, deferred);
		renderer.setDepth({ material->isDepthTest() ? material->getDepthFunc() : DepthFunction::ALWAYS, material->isDepthWriting() });
		renderer.setCull(material->isBackfaceCulling() ? CullFace::BACK : material->isFrontFaceCulling() ? CullFace::FRONT : CullFace::NONE);
		if (material->isBlendable() && !deferred) {
			renderer.setBlending({ BlendMode::SRC_ALPHA, BlendMode::ONE_MINUS_SRC_ALPHA });
		}
		renderer.setShader(shader);
		material->bind(white, true);
		for (const auto* name : environmentMaps) {
			if (reflection.mNameToUniforms.contains(name)) {
				renderer.setTexture(name, white);
			}
		}
		for (const auto* name : cloudVolumes) {
			if (reflection.mNameToUniforms.contains(name)) {
				renderer.setTexture(name, volume);
			}
		}
		buffers.bind(renderer, reflection, view, descriptor, shells, key);
		for (const auto& mesh : view.meshes) {
			if (mesh) {
				renderer.draw(mesh, PrimitiveMode::TRIANGLES, shells);
			}
		}
		material->unbind();
		if (deferred) {
			renderer.setFrameBuffer(nullptr);
			beginTarget(renderer, colorTarget, false);
			renderer.setCull(CullFace::NONE);
			renderer.setDepth({ DepthFunction::ALWAYS, false });
			renderer.setShader(lighting->getShader());
			lighting->bind(white, true);
			renderer.setUniformBuffer("engine_Frame", buffers.frame);
			renderer.draw(fullscreen, PrimitiveMode::TRIANGLES, 1);
			lighting->unbind();
		}
	} catch (...) {
		endTarget(renderer);
		throw;
	}
	endTarget(renderer);
	ready = true;
}

void MaterialEditor::beginFrame() {
	mPreviewRequested = false;
	if (!mVisible) {
		mPreview.reset();
	}
}

void MaterialEditor::renderPreview(RENDER::Renderer& renderer) {
	if (!std::exchange(mPreviewRequested, false) || mDocument.empty() || !mVisible) {
		return;
	}
	try {
		if (!mPreview) {
			mPreview = std::make_shared<Preview>(renderer);
		}
		mPreview->render(renderer, *this);
	} catch (const std::exception& exception) {
		if (mPreview) {
			mPreview->error = exception.what();
		}
		else {
			mStatus = std::string("Preview unavailable. ") + exception.what();
		}
	}
}

void MaterialEditor::drawPreview() {
	if (mDocument.empty()) {
		return;
	}
	ImGui::SetNextItemWidth(-1);
	ImGui::Combo("##shape", &mShape, "Sphere\0Plane\0Selected model\0");
	const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
	const float size = std::min(width, float(resolution));
	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - size) * .5f);
	const auto origin = ImGui::GetCursorScreenPos();
	const ImVec2 end { origin.x + size, origin.y + size };
	ImGui::InvisibleButton("##orbit", { size, size });
	if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
		const auto delta = ImGui::GetIO().MouseDelta;
		mYaw -= delta.x * .012f;
		mPitch = std::clamp(mPitch + delta.y * .012f, -1.55f, 1.55f);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
		mZoom = std::clamp(mZoom * std::pow(1.1f, ImGui::GetIO().MouseWheel), .4f, 3.f);
	}
	mPreviewRequested = ImGui::IsItemVisible();
	auto* draw = ImGui::GetWindowDrawList();
	if (mPreview && mPreview->ready) {
		const bool flip = bottomUp();
		draw->AddImage(reinterpret_cast<ImTextureID>(mPreview->output->getImguiId()), origin, end, flip ? ImVec2 { 0, 1 } : ImVec2 { 0, 0 },
			flip ? ImVec2 { 1, 0 } : ImVec2 { 1, 1 });
	}
	else {
		draw->AddRectFilled(origin, end, ImGui::GetColorU32(ImGuiCol_ChildBg));
		draw->AddText({ origin.x + 12, origin.y + 12 }, ImGui::GetColorU32(ImGuiCol_Text),
			mPreview && !mPreview->error.empty() ? "Preview unavailable" : "Preparing GPU preview...");
	}
	if (ImGui::SmallButton("Reset view")) {
		mYaw = mShape == 1 ? 0.f : .45f;
		mPitch = mShape == 1 ? 0.f : .25f;
		mZoom = 1.f;
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Refresh") && mPreview) {
		mPreview->snapshot = nullptr;
		checkShader();
	}
	ImGui::TextDisabled("Drag to orbit / wheel to zoom");
	if (!mPreview) {
		return;
	}
	if (!mPreview->error.empty()) {
		ImGui::TextWrapped("%s", mPreview->error.c_str());
	}
	if (mPreview->material
		&& (mPreview->material->getShader()->getReflection().mOutputParam.size() > 1
			|| mPreview->material->getShader()->getReflection().mNameToUniforms.contains("engine_Lights"))) {
		ImGui::SliderFloat("Light angle", &mPreview->lightAngle, -180, 180, "%.0f deg");
		ImGui::SliderFloat("Exposure", &mPreview->exposure, .1f, 4.f, "%.2f");
	}
	ImGui::Checkbox("Animate", &mPreview->animate);
	mPreview->drawInputs(*this);
	ImGui::TextWrapped("Preview uses the draft. Apply to All updates shared users in memory. Save also writes the asset.");
}

namespace {
	Material makePreviewMaterial(Renderer& renderer, const MaterialResource& settings, const std::shared_ptr<ShaderInterface>& shader) {
		// Bootstrap only the backend object. The program being edited can be absent or invalid on disk.
		auto descriptor = settings;
		descriptor.path.clear();
		descriptor.parentPath.clear();
		descriptor.NeedFileWatch = false;
		descriptor.ShaderPath = "/shaders/editor/materialPreview.shader";
		descriptor.Uniforms.clear();
		descriptor.PbrLayers = {};
		auto material = renderer.createMaterial(descriptor);
		if (!material) {
			throw std::runtime_error("Could not create the preview material.");
		}
		material->setShader(shader);
		return material;
	}

	void setPreviewInputs(MaterialInterface& material, const MaterialResource& settings, bool strict) {
		auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
		auto& textures = RESOURCES::ServiceManager::Get<RESOURCES::TextureLoader>();
		for (const auto& [name, value] : settings.Uniforms) {
			const auto* reflected = material.findUniform(name);
			if (!reflected) {
				if (strict) {
					throw std::runtime_error("Generated material binding missing in shader reflection: " + name);
				}
				continue;
			}
			std::visit(
				[&](const auto& entry) {
					using Value = std::decay_t<decltype(entry)>;
					if constexpr (std::is_same_v<Value, std::string>) {
						if (entry.empty()) {
							return;
						}
						if (!std::holds_alternative<Texture>(*reflected) || !files.isFileExist(entry)) {
							throw std::runtime_error("Invalid preview texture " + name + ": " + entry);
						}
						auto texture = entry.ends_with(".texture") ? textures.createFromResource(entry) : textures.createFromFile(entry, true);
						if (!texture || texture->getPath().empty() || texture->getType() != TextureType::TEXTURE_2D) {
							throw std::runtime_error("Expected a 2D preview texture: " + entry);
						}
						material.set(name, texture);
					}
					else {
						if constexpr (std::is_same_v<Value, int>) {
							if (std::holds_alternative<float>(*reflected)) {
								material.set(name, static_cast<float>(entry));
								return;
							}
						}
						if constexpr (std::is_same_v<Value, bool>) {
							if (std::holds_alternative<int>(*reflected)) {
								material.set(name, entry ? 1 : 0);
								return;
							}
						}
						if (!std::holds_alternative<Value>(*reflected)) {
							throw std::runtime_error("Incompatible preview uniform: " + name);
						}
						material.set(name, entry);
					}
				},
				value);
		}
	}

	struct PreviewControls {
		std::unique_ptr<PreviewScene> scene {};
		// The current ImGui draw list may still reference the preceding frame's target.
		std::unique_ptr<PreviewScene> retiringScene {};
		std::string error {};
		bool requested = false;
		bool attempted = false;
		bool currentReady = false;
		int shape = 0;
		float yaw = .45f;
		float pitch = .25f;
		float zoom = 1.f;
		bool animate = true;

		void drawSurface(bool allowSelectedModel);
		void renderSurface(Renderer& renderer, const MaterialResource& settings);
		void invalidate();
	};
}

struct ShaderGraphPreview::State : PreviewControls {
	MaterialResource material;
	nlohmann::json attemptedMaterial;
	std::string attemptedVertex;
	std::string attemptedFragment;
};

ShaderGraphPreview::ShaderGraphPreview()
	: mState(std::make_unique<State>()) { }

ShaderGraphPreview::~ShaderGraphPreview() = default;

void ShaderGraphPreview::beginFrame(bool visible) {
	mState->requested = false;
	mState->retiringScene.reset();
	if (!visible) {
		mState->scene.reset();
		invalidate();
	}
}

void ShaderGraphPreview::invalidate() {
	mState->invalidate();
}

void ShaderGraphPreview::reset() {
	auto previous = std::move(mState);
	mState = std::make_unique<State>();
	mState->retiringScene = previous->scene ? std::move(previous->scene) : std::move(previous->retiringScene);
}

bool ShaderGraphPreview::currentReady() const {
	return mState->currentReady;
}

const std::string& ShaderGraphPreview::error() const {
	return mState->error;
}

void ShaderGraphPreview::render(Renderer& renderer, const SHADER_GRAPH::CompileResult& result) {
	auto& state = *mState;
	if (!std::exchange(state.requested, false)) {
		return;
	}
	if (!result.succeeded()) {
		state.currentReady = false;
		state.error = "Fix graph compile errors to update this preview.";
		return;
	}
	try {
		const auto snapshot = serde::serialize<nlohmann::json>(result.material);
		const bool changed = !state.attempted || snapshot != state.attemptedMaterial || result.vertexSource != state.attemptedVertex
			|| result.fragmentSource != state.attemptedFragment;
		if (changed) {
			state.currentReady = false;
			state.attempted = true;
			state.attemptedMaterial = snapshot;
			state.attemptedVertex = result.vertexSource;
			state.attemptedFragment = result.fragmentSource;
			ShaderResource resource {};
			resource.sources = { { ShaderType::VERTEX, result.vertexSource }, { ShaderType::FRAGMENT, result.fragmentSource } };
			// Collect stage/node diagnostics before a backend starts linking. The engine's
			// SPIR-V compiler cache makes the corresponding source-backed build reusable.
			validateGraphStage(ShaderType::VERTEX, result.vertexSource, {});
			validateGraphStage(ShaderType::FRAGMENT, result.fragmentSource, result.fragmentNodeLines);
			auto shader = renderer.createShader(resource);
			if (!shader) {
				throw std::runtime_error("Could not compile the generated shader on this backend.");
			}
			auto material = makePreviewMaterial(renderer, result.material, shader);
			setPreviewInputs(*material, result.material, true);
			auto replacement = std::make_unique<PreviewScene>(renderer);
			replacement->prepareMaterial(renderer, material);
			replacement->renderMaterial(renderer, replacement->makeView(state.shape, state.pitch, state.yaw, state.zoom), result.material);
			state.material = result.material;
			state.retiringScene = std::move(state.scene);
			state.scene = std::move(replacement);
			state.currentReady = true;
			state.error.clear();
		}
		else {
			state.renderSurface(renderer, state.material);
		}
	} catch (const std::exception& exception) {
		state.currentReady = false;
		state.error = exception.what();
	}
}

void PreviewControls::invalidate() {
	attempted = false;
	currentReady = false;
	error.clear();
}

void PreviewControls::renderSurface(Renderer& renderer, const MaterialResource& settings) {
	if (currentReady && scene) {
		if (animate) {
			scene->time += ImGui::GetIO().DeltaTime;
			++scene->frame;
		}
		scene->renderMaterial(renderer, scene->makeView(shape, pitch, yaw, zoom), settings);
	}
}

void PreviewControls::drawSurface(bool allowSelectedModel) {
	ImGui::SetNextItemWidth(-1);
	const auto shapes = allowSelectedModel ? "Sphere\0Plane\0Selected model\0" : "Sphere\0Plane\0";
	if (ImGui::Combo("##PreviewShape", &shape, shapes) && !currentReady) {
		invalidate();
	}
	const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
	const float size = std::min(width, float(resolution));
	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - size) * .5f);
	const auto origin = ImGui::GetCursorScreenPos();
	const ImVec2 end { origin.x + size, origin.y + size };
	ImGui::InvisibleButton("##PreviewOrbit", { size, size });
	if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
		const auto delta = ImGui::GetIO().MouseDelta;
		yaw -= delta.x * .012f;
		pitch = std::clamp(pitch + delta.y * .012f, -1.55f, 1.55f);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
		zoom = std::clamp(zoom * std::pow(1.1f, ImGui::GetIO().MouseWheel), .4f, 3.f);
	}
	requested = ImGui::IsItemVisible();
	auto* draw = ImGui::GetWindowDrawList();
	if (scene && scene->ready) {
		const bool flip = bottomUp();
		draw->AddImage(reinterpret_cast<ImTextureID>(scene->output->getImguiId()), origin, end, flip ? ImVec2 { 0, 1 } : ImVec2 { 0, 0 },
			flip ? ImVec2 { 1, 0 } : ImVec2 { 1, 1 });
	}
	else {
		draw->AddRectFilled(origin, end, ImGui::GetColorU32(ImGuiCol_ChildBg));
		draw->AddText({ origin.x + 12, origin.y + 12 }, ImGui::GetColorU32(ImGuiCol_Text),
			error.empty() ? "Preparing GPU preview..." : "GPU preview unavailable");
	}
	if (ImGui::SmallButton("Refresh")) {
		invalidate();
	}
	ImGui::SameLine();
	ImGui::Checkbox("Animate", &animate);
}

void ShaderGraphPreview::draw() {
	auto& state = *mState;
	state.drawSurface(true);
	if (!state.currentReady && state.scene) {
		ImGui::TextDisabled("Last successful graph preview");
	}
	if (!state.error.empty()) {
		ImGui::TextWrapped("%s", state.error.c_str());
	}
}

struct ShaderPreview::State : PreviewControls {
	std::shared_ptr<ShaderInterface> shader {};
	MaterialResource settings {};
	std::map<std::string, MaterialInterface::UniformData> prepared {};
	bool usingDraft = false;
	bool hasPreparedInputs = false;
};

ShaderPreview::ShaderPreview()
	: mState(std::make_unique<State>()) { }

ShaderPreview::~ShaderPreview() = default;

void ShaderPreview::beginFrame() {
	mState->requested = false;
	mState->retiringScene.reset();
}

void ShaderPreview::reset() {
	auto previous = std::move(mState);
	mState = std::make_unique<State>();
	mState->retiringScene = previous->scene ? std::move(previous->scene) : std::move(previous->retiringScene);
}

void ShaderPreview::setShader(std::shared_ptr<ShaderInterface> shader, const MaterialEditor& editor) {
	auto& state = *mState;
	if (state.scene) {
		state.retiringScene = std::move(state.scene);
	}
	state.invalidate();
	state.shader = std::move(shader);
	state.settings = {};
	state.prepared.clear();
	state.usingDraft = false;
	state.hasPreparedInputs = false;
	if (!state.shader) {
		return;
	}
	const auto& draft = editor.draft();
	const auto& preview = editor.mPreview;
	const bool matching = editor.mVisible && !editor.document().empty()
		&& RESOURCES::FileSystem::normalizePath(draft.ShaderPath) == RESOURCES::FileSystem::normalizePath(state.shader->mPath)
		&& draft.PbrLayers.Layers.size() == state.shader->compiledPbrLayerCount();
	state.hasPreparedInputs = matching && preview && preview->material && preview->path == editor.document().path()
		&& preview->snapshot == editor.document().current() && preview->material->getShader()->mPath == state.shader->mPath;
	state.usingDraft = matching && (state.hasPreparedInputs || draft.PbrLayers.Layers.empty());
	if (state.usingDraft) {
		state.settings = draft;
	}
	if (state.hasPreparedInputs) {
		// Copy generated layer bindings and texture references while the draft still matches.
		const auto copy = [&](const std::string& name) {
			if (const auto* value = preview->material->findUniform(name)) {
				state.prepared.emplace(name, *value);
			}
		};
		for (const auto& binding : state.shader->getReflection().mUniforms) {
			if (binding.mType == ShaderReflection::UniformType::SAMPLER_2D) {
				copy(binding.mName);
			}
			for (const auto& member : binding.mMembers) {
				copy(binding.mName + member.mName);
			}
		}
	}
	else {
		auto& inputs = state.settings.Uniforms;
		inputs.try_emplace("data_UBOu_Albedo", MATH::Vector4f { .75f, .75f, .75f, 1.f });
		inputs.try_emplace("data_UBOu_Roughness", .5f);
		inputs.try_emplace("data_UBOu_TextureTiling", MATH::Vector2f { 1.f, 1.f });
		if (state.shader->supportsPbrLayers()) {
			inputs.try_emplace("pbr_LayersAlpha", MATH::Vector4f { .5f, 1.f, 0.f, 0.f });
			inputs.try_emplace("pbr_LayersBase", MATH::Vector4f { 0.f, 0.f, 1.f, 1.f });
		}
	}
}

void ShaderPreview::draw() {
	auto& state = *mState;
	if (!state.shader) {
		ImGui::TextDisabled("Compile a mesh shader for preview.");
		return;
	}
	ImGui::TextDisabled("%s", state.usingDraft ? "Material draft at compilation" : "Neutral material");
	state.drawSurface(false);
	if (!state.error.empty()) {
		ImGui::TextWrapped("%s", state.error.c_str());
	}
}

void ShaderPreview::render(Renderer& renderer) {
	auto& state = *mState;
	if (!std::exchange(state.requested, false) || !state.shader) {
		return;
	}
	try {
		if (state.attempted) {
			state.renderSurface(renderer, state.settings);
			return;
		}
		state.attempted = true;
		validateMeshPreview(*state.shader);
		auto material = makePreviewMaterial(renderer, state.settings, state.shader);
		for (const auto& [name, value] : state.prepared) {
			const auto* input = material->findUniform(name);
			if (!input || input->index() != value.index()) {
				throw std::runtime_error("Incompatible preview uniform: " + name);
			}
			material->set(name, value);
		}
		if (!state.hasPreparedInputs) {
			setPreviewInputs(*material, state.settings, false);
		}
		auto replacement = std::make_unique<PreviewScene>(renderer);
		replacement->prepareMaterial(renderer, material);
		replacement->renderMaterial(renderer, replacement->makeView(state.shape, state.pitch, state.yaw, state.zoom), state.settings);
		if (state.scene) {
			state.retiringScene = std::move(state.scene);
		}
		state.scene = std::move(replacement);
		state.currentReady = true;
		state.error.clear();
	} catch (const std::exception& exception) {
		state.currentReady = false;
		state.error = exception.what();
	}
}
}
#endif
