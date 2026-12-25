#include "particleEditor.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/object.h"
#include "editorRender.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "renderModule/particles/particleRenderer.h"
#include "renderModule/render.h"
#include "resourceModule/particleManager.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#endif
#include "misc/cpp/imgui_stdlib.h"
#include "particleModule/particles.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/particleDefinition.h"
#include "resourceModule/serviceManager.h"
#include <algorithm>
#include <array>

#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace IKIGAI::EDITOR {
namespace {
	using Json = ResourceDocument::Json;
	using Files = RESOURCES::FileSystem;

	// Edit the source document so untouched modules, named parameters and optional
	// properties survive a round trip. Only the engine loader compiles it for use.
	struct Form {
		bool changed = false;

		bool toggle(Json& parent, const char* key, bool fallback = false) {
			bool value = parent.value(key, fallback);
			if (ImGui::Checkbox(key, &value)) {
				parent[key] = value;
				changed = true;
			}
			return value;
		}

		void number(Json& parent, const char* key, float fallback = 0) {
			float value = parent.value(key, fallback);
			if (ImGui::InputFloat(key, &value, 0, 0, "%.5g") && std::isfinite(value)) {
				parent[key] = value;
				changed = true;
			}
		}

		void integer(Json& parent, const char* key, int fallback) {
			int value = parent.value(key, fallback);
			if (ImGui::InputInt(key, &value)) {
				parent[key] = value;
				changed = true;
			}
		}

		void text(Json& parent, const char* key) {
			auto value = parent.value(key, std::string {});
			if (ImGui::InputText(key, &value)) {
				parent[key] = value;
				changed = true;
			}
		}

		void choice(Json& parent, const char* key, std::initializer_list<const char*> options) {
			auto value = parent.value(key, std::string(*options.begin()));
			if (ImGui::BeginCombo(key, value.c_str())) {
				for (const char* option : options) {
					if (ImGui::Selectable(option, value == option)) {
						parent[key] = option;
						changed = true;
					}
				}
				ImGui::EndCombo();
			}
		}

		void property(Json& item, const char* key, unsigned depth = 0) {
			if (item.is_number()) {
				float value = item.get<float>();
				if (ImGui::InputFloat(key, &value, 0, 0, "%.5g") && std::isfinite(value)) {
					item = value;
					changed = true;
				}
			}
			else if (item.is_string()) {
				changed |= ImGui::InputText(key, &item.get_ref<std::string&>());
			}
			else if (item.is_boolean()) {
				changed |= ImGui::Checkbox(key, &item.get_ref<bool&>());
			}
			else if (item.is_array() && item.size() >= 2 && item.size() <= 4
				&& std::all_of(item.begin(), item.end(), [](const Json& value) { return value.is_number(); })) {
				std::array<float, 4> values {};
				for (size_t i = 0; i < item.size(); ++i) {
					values[i] = item[i].get<float>();
				}
				if (ImGui::InputScalarN(key, ImGuiDataType_Float, values.data(), int(item.size()), nullptr, nullptr, "%.5g")
					&& std::all_of(values.begin(), values.end(), [](float value) { return std::isfinite(value); })) {
					for (size_t i = 0; i < item.size(); ++i) {
						item[i] = values[i];
					}
					changed = true;
				}
			}
			else if (depth < 10 && ImGui::TreeNode(key)) {
				if (item.is_array()) {
					for (size_t i = 0; i < item.size(); ++i) {
						property(item[i], std::to_string(i).c_str(), depth + 1);
					}
				}
				else {
					for (auto& [name, value] : item.items()) {
						property(value, name.c_str(), depth + 1);
					}
				}
				ImGui::TreePop();
			}
		}

		void simulation(Json& emitter, bool spatial) {
			// Large imported grids stay in place while the inspector is open.
			Json defaults = Json::object();
			auto& effects = emitter.contains("Effects") ? emitter.at("Effects") : defaults;
			if (toggle(effects, "Collision")) {
				if (spatial) {
					choice(effects, "CollisionSource", { "plane", "heightfield" });
				}
				choice(effects, "CollisionResponse", { "bounce", "kill" });
				if (effects.value("CollisionSource", "plane") == "plane") {
					number(effects, "PlaneHeight");
				}
				number(effects, "Radius");
				if (effects.value("CollisionResponse", "bounce") == "bounce") {
					number(effects, "Restitution", .4f);
					number(effects, "Friction", .25f);
					integer(effects, "MaxBounces", 3);
					number(effects, "KillBelowSpeed");
				}
			}
			ImGui::Separator();
			if (spatial && toggle(effects, "Wind")) {
				number(effects, "WindStrength", 1);
			}
			if (toggle(effects, "Vortex")) {
				number(effects, "VortexStrength", 1);
			}
			if (toggle(effects, "Attraction")) {
				number(effects, "AttractionStrength", 1);
			}
			if (toggle(effects, "Turbulence")) {
				number(effects, "TurbulenceStrength", 1);
			}
			if (spatial && toggle(effects, "VectorField")) {
				choice(effects, "FieldType", { "vortex", "curl", "grid" });
				number(effects, "FieldStrength", 1);
				number(effects, "FieldSize", 10);
				integer(effects, "FieldResolution", 16);
				toggle(effects, "FieldRepeat");
				toggle(effects, "FollowFlow");
				if (effects.value("FieldType", "vortex") == "grid") {
					ImGui::TextWrapped("Use Edit JSON to set FieldSamples to resolution cubed vectors, X varying fastest.");
				}
			}
			number(effects, "Frequency", 1);
			Json center = effects.value("Center", Json::array({ 0, 0, 0 }));
			property(center, "Center");
			if (center != effects.value("Center", Json::array({ 0, 0, 0 }))) {
				effects["Center"] = center;
			}
			ImGui::Separator();
			if (spatial && toggle(effects, "DistanceEmission")) {
				number(effects, "RatePerMeter", 1);
				ImGui::TextWrapped("Distance emission requires world space.");
			}
			number(effects, "Prewarm");
			ImGui::Separator();
			integer(effects, "ParticleBudget", 0);
			ImGui::TextDisabled("0 uses the full emitter capacity.");
			if (spatial) {
				number(effects, "LodStart");
				number(effects, "LodEnd");
				ImGui::TextDisabled("Set LodEnd to 0 to disable emission LOD.");
			}
			if (!defaults.empty()) {
				emitter["Effects"] = std::move(defaults);
			}
		}

		void appearance(Json& renderer, bool spatial) {
			const bool billboard = renderer.at("Type") == "billboard3D";
			ImGui::TextUnformatted(renderer.at("Type").get_ref<const std::string&>().c_str());
			choice(renderer, "Blend", { "alpha", "additive", "premultiplied" });
			if (billboard) {
				choice(renderer, "Alignment", { "camera", "velocity", "axisLocked" });
			}
			toggle(renderer, "DepthTest", spatial || renderer.value("RenderSpace", "screen") == "world");
			if (renderer.value("Atlas", std::string {}).empty()) {
				text(renderer, "Texture");
			}
			if (renderer.value("Texture", std::string {}).empty()) {
				text(renderer, "Atlas");
			}
			text(renderer, "Piece");
			text(renderer, "Material");
			if (renderer.at("Type") == "mesh3D") {
				text(renderer, "Mesh");
				integer(renderer, "MeshIndex", 0);
			}
			if (!spatial) {
				return;
			}
			ImGui::Separator();
			if (toggle(renderer, "ImpactDecal")) {
				ImGui::TextWrapped("Enable Collision in Effects to generate marks on impact.");
				number(renderer, "DecalLifetime", 3);
				number(renderer, "DecalSize", .25f);
				integer(renderer, "DecalLimit", 128);
				text(renderer, "DecalTexture");
			}
			if (billboard && toggle(renderer, "Ribbon")) {
				number(renderer, "RibbonWidth", 1);
				number(renderer, "TileLength");
				number(renderer, "BreakDistance");
				integer(renderer, "MaxPoints", 256);
				toggle(renderer, "WorldUp");
				ImGui::TextWrapped("Ribbon needs the built-in material. Disable lighting, soft particles, distortion, culling and distance fade.");
			}
			if (billboard) {
				if (toggle(renderer, "SoftParticles")) {
					number(renderer, "SoftDistance", .35f);
				}
				if (toggle(renderer, "Distortion")) {
					number(renderer, "DistortionStrength", .01f);
				}
			}
			choice(renderer, "Lighting", { "unlit", "ambient", "directional", "local" });
			toggle(renderer, "FrustumCulling");
			toggle(renderer, "SortByDepth", true);
			number(renderer, "MaxDistance");
			number(renderer, "FadeStart");
		}
	};

	std::string uniqueId(const Json& list, std::string_view prefix) {
		for (size_t index = 1;; ++index) {
			const auto id = std::string(prefix) + std::to_string(index);
			if (std::none_of(list.begin(), list.end(), [&](const Json& item) { return item.at("Id") == id; })) {
				return id;
			}
		}
	}

	Json constant(const Json& value) {
		return Json { { "Mode", "constant" }, { "Value", value } };
	}

	Json newEmitter(const std::string& name, bool spatial) {
		const auto size = spatial ? .1 : 6.;
		const auto velocity = spatial ? Json::array({ 0, 2, 0 }) : Json::array({ 0, -90 });
		Json init { { "Id", "init" }, { "Type", "Initialize" }, { "Lifetime", constant(1) }, { "Velocity", constant(velocity) },
			{ "Size", constant(Json::array({ size, size })) }, { "Color", constant(Json::array({ 1, 1, 1, 1 })) } };
		Json integrate { { "Id", "motion" }, { "Type", "IntegrateMotion" } };
		return Json { { "Id", name }, { "Timing", { { "Loops", 0 } } }, { "Emission", { { "Rate", constant(20) } } },
			{ "Spawn", Json::array({ init }) }, { "Update", Json::array({ integrate }) },
			{ "Renderer", { { "Type", spatial ? "billboard3D" : "sprite2D" } } } };
	}

	Json newModule(std::string_view type, const Json& emitter, bool spatial) {
		const bool mesh = emitter.at("Renderer").at("Type") == "mesh3D";
		Json result { { "Id",
					  uniqueId(emitter.at(type == "Shape" || type == "RadialVelocity" || type == "DirectionalVelocity" ? "Spawn" : "Update"), type) },
			{ "Type", std::string(type) } };
		if (type == "Shape") {
			result["Shape"] = spatial ? "sphere" : "circle";
			result["Radius"] = spatial ? .25f : 20.f;
		}
		else if (type == "RadialVelocity" || type == "DirectionalVelocity") {
			result["Speed"] = constant(1);
		}
		else if (type != "IntegrateMotion") {
			Json value = 1;
			if (type == "Acceleration" || type == "VelocityOverLife" || type == "PositionOffsetOverLife" || type == "PositionOverLife") {
				value = spatial ? Json::array({ 0, -1, 0 }) : Json::array({ 0, 1 });
			}
			else if (type == "OrientationOverLife" || type == "AngularVelocity3D") {
				value = Json::array({ 0, 1, 0 });
			}
			else if (type == "ColorOverLife") {
				value = Json::array({ 1, 1, 1, 1 });
			}
			else if (type == "SizeOverLife") {
				value = mesh ? Json::array({ 1, 1, 1 }) : Json::array({ 1, 1 });
			}
			result["Value"] = constant(value);
		}
		return result;
	}

	void modules(Form& form, Json& emitter, bool spawning, bool spatial) {
		const char* key = spawning ? "Spawn" : "Update";
		auto& list = emitter.at(key);
		const bool mesh = emitter.at("Renderer").at("Type") == "mesh3D";
		if (ImGui::BeginCombo("Add module", "Select type")) {
			auto add = [&](std::string_view type) {
				if (!ImGui::Selectable(type.data())) {
					return;
				}
				auto module = newModule(type, emitter, spatial);
				auto before = list.end();
				if (type == "Acceleration" || type == "Drag" || type == "VelocityOverLife") {
					before = std::find_if(list.begin(), list.end(), [](const Json& m) { return m.at("Type") == "IntegrateMotion"; });
				}
				if (type == "Shape") {
					before = list.begin();
				}
				list.insert(before, module);
				form.changed = true;
			};
			if (spawning) {
				add("Shape");
				add("RadialVelocity");
				if (!spatial) {
					add("DirectionalVelocity");
				}
			}
			else {
				for (const auto* name : { "Acceleration", "Drag", "VelocityOverLife", "IntegrateMotion", "SizeOverLife", "ColorOverLife",
					 "AlphaOverLife", "PositionOffsetOverLife", "PositionOverLife", "Flipbook" }) {
					add(name);
				}
				add(mesh ? "AngularVelocity3D" : "AngularVelocity");
				add(mesh ? "OrientationOverLife" : "RotationOverLife");
			}
			ImGui::EndCombo();
		}
		for (size_t i = 0; i < list.size(); ++i) {
			auto& item = list[i];
			ImGui::PushID(int(i));
			const bool init = item.at("Type") == "Initialize"
				&& std::count_if(list.begin(), list.end(), [](const Json& entry) { return entry.at("Type") == "Initialize"; }) == 1;
			ImGui::BeginDisabled(init);
			form.toggle(item, "Enabled", true);
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!i);
			const bool up = ImGui::SmallButton("Up");
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(i + 1 == list.size());
			const bool down = ImGui::SmallButton("Down");
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(init);
			const bool remove = ImGui::SmallButton("Remove");
			ImGui::EndDisabled();
			if (ImGui::TreeNode("Module", "%s / %s", item.at("Type").get_ref<const std::string&>().c_str(),
					item.at("Id").get_ref<const std::string&>().c_str())) {
				for (auto& [field, value] : item.items()) {
					if (field != "Enabled" && field != "Type") {
						form.property(value, field.c_str());
					}
				}
				ImGui::TreePop();
			}
			ImGui::Separator();
			ImGui::PopID();
			if (up || down || remove) {
				if (remove) {
					list.erase(i);
				}
				else {
					item.swap(list[up ? i - 1 : i + 1]);
				}
				form.changed = true;
				break;
			}
		}
	}

	void routes(Form& form, Json& emitter, const Json& emitters) {
		if (ImGui::Button("Add event route")) {
			if (!emitter.contains("Events")) {
				emitter["Events"] = Json::array();
			}
			auto& events = emitter["Events"];
			const auto target = std::find_if(emitters.begin(), emitters.end(), [&](const Json& other) { return &other != &emitter; });
			events.push_back(Json { { "Id", uniqueId(events, "route") }, { "On", "collision" },
				{ "Emitter", target != emitters.end() ? target->at("Id") : emitter.at("Id") } });
			form.changed = true;
		}
		if (!emitter.contains("Events")) {
			return;
		}
		auto& events = emitter["Events"];
		for (size_t i = 0; i < events.size(); ++i) {
			ImGui::PushID(int(i));
			auto& route = events[i];
			form.text(route, "Id");
			form.choice(route, "On", { "birth", "death", "collision" });
			if (ImGui::BeginCombo("Emitter", route.at("Emitter").get_ref<const std::string&>().c_str())) {
				for (const auto& other : emitters) {
					if (ImGui::Selectable(other.at("Id").get_ref<const std::string&>().c_str(), route.at("Emitter") == other.at("Id"))) {
						route["Emitter"] = other.at("Id");
						form.changed = true;
					}
				}
				ImGui::EndCombo();
			}
			form.integer(route, "Count", 1);
			form.number(route, "Probability", 1);
			form.number(route, "InheritVelocity");
			form.toggle(route, "InheritColor");
			const bool remove = ImGui::Button("Remove route");
			ImGui::Separator();
			ImGui::PopID();
			if (remove) {
				events.erase(i);
				form.changed = true;
				break;
			}
		}
	}

	constexpr auto viewPath = "/ui/windows/particle-editor.json";
	constexpr auto windowTitle = "Particle Editor###json-view/particle_editor";

	std::string effectPath(const std::string& path) {
		auto normalized = Files::normalizePath(path);
		if (!normalized.ends_with(".particle.json")) {
			throw std::invalid_argument("Expected a .particle.json asset path");
		}
		return normalized;
	}

	auto prepare(std::shared_ptr<const PARTICLES::Definition> definition) {
		auto asset = RESOURCES::ServiceManager::Get<RESOURCES::ParticleLoader>().createInline(std::move(definition));
		for (const auto& resources : asset->renderers) {
			if (!resources.texture || !resources.material || !resources.material->hasShader()) {
				throw std::runtime_error("Particle texture or material unavailable");
			}
		}
		return asset;
	}

	struct RenderTarget {
		static constexpr int resolution = 512;
		std::shared_ptr<RENDER::TextureInterface> output {};
		std::shared_ptr<RENDER::FrameBufferInterface> target {};
		RENDER::ParticleRenderer particles {};

		explicit RenderTarget(RENDER::Renderer& renderer) {
			using namespace RENDER;
			TextureResource color {};
			color.width = resolution;
			color.height = resolution;
			color.channels = 4;
			color.useMipmap = false;
			output = renderer.createTexture(color);
			auto depth = color;
			depth.channels = 1;
			depth.texType = TextureType::DEPTH;
			depth.pixelType = PixelFormat::DEPTH32_FLOAT;
			depth.isFloat = true;
			depth.minFilter = MinMagFilter::NEAREST;
			depth.magFilter = MinMagFilter::NEAREST;
			target = renderer.createFrameBuffer({ output }, renderer.createTexture(depth));
		}

		template <int D>
		void render(RENDER::Renderer& renderer, const PARTICLES::Runtime<D>& runtime, const RESOURCES::ParticleAsset& asset, float translation,
			const MATH::Matrix4f& view, const MATH::Matrix4f& projection) {
			using namespace RENDER;
			const auto finish = [&] {
				renderer.setFrameBuffer(nullptr);
				renderer.resetViewport();
				renderer.resetScissor();
				renderer.resetDepth();
				renderer.resetBlending();
				renderer.setCull(CullFace::BACK);
			};
			try {
				renderer.setFrameBuffer(target);
				renderer.setViewport({ { 0, 0 }, { resolution, resolution } });
				renderer.resetScissor();
				renderer.resetStencil();
				renderer.resetBlending();
				renderer.setDepth({ DepthFunction::LESS, true });
				renderer.setClearColor(.063f, .086f, .125f, 1);
				renderer.clear(true, true, false);
				particles.drawPreview(runtime, asset, renderer, MATH::Matrix4f::Translation({ translation, 0, 0 }), view, projection);
			} catch (...) {
				finish();
				throw;
			}
			finish();
		}
	};
	struct Preview {
		std::unique_ptr<PARTICLES::Runtime<2>> flat {};
		std::unique_ptr<PARTICLES::Runtime<3>> volume {};
		bool paused = false;
		bool overhead = false;
		bool arrows = false;
		bool moving = false;
		float windX = 1;
		float cameraDistance = 0;
		float elapsed = 0;
		float zoom = 55;
		ImVec2 pan {};

		int mode = 0;
		bool requested = false;
		bool ready = false;
		std::string error {};
		ImVec2 viewport {};
		float translation = 0;
		std::unique_ptr<RenderTarget> target {};
		std::shared_ptr<RESOURCES::ParticleAsset> asset {};
		std::shared_ptr<const PARTICLES::Definition> definition {};

		void invalidate() {
			requested = false;
			ready = false;
			error.clear();
			asset.reset();
			definition.reset();
			flat.reset();
			volume.reset();
		}
		void render(RENDER::Renderer& renderer) {
			if (!std::exchange(requested, false) || !definition || !error.empty()) {
				return;
			}
			ready = false;
			try {
				if (!asset) {
					asset = prepare(definition);
				}
				if (!target) {
					target = std::make_unique<RenderTarget>(renderer);
				}
				// Orthographic view in the same pixel coordinates as the diagnostic overlay.
				using Matrix = MATH::Matrix4f;
				auto camera = Matrix::Identity;
				if (volume && overhead) {
					camera(1, 1) = 0;
					camera(2, 2) = 0;
					camera(1, 2) = 1;
					camera(2, 1) = -1;
				}
				auto projection = Matrix::Identity;
				projection(0, 0) = 2 * zoom / viewport.x;
				projection(1, 1) = 2 * zoom / viewport.y;
				projection(0, 3) = 2 * pan.x / viewport.x;
				projection(1, 3) = -2 * pan.y / viewport.y;
				projection(2, 2) = -.0001f;
				projection(2, 3) = .5f;
				const auto view = Matrix::Transpose(camera);
				const auto vp = view * Matrix::Transpose(projection);
				if (flat) {
					target->render(renderer, *flat, *asset, translation, view, vp);
				}
				if (volume) {
					target->render(renderer, *volume, *asset, translation, view, vp);
				}
				ready = true;
			} catch (const std::exception& exception) {
				error = exception.what();
			}
		}
		void reset(std::shared_ptr<const PARTICLES::Definition> next) {
			invalidate();
			definition = std::move(next);
			elapsed = 0;
			if (definition->dimension == 2) {
				flat = std::make_unique<PARTICLES::Runtime<2>>(definition);
			}
			else {
				volume = std::make_unique<PARTICLES::Runtime<3>>(definition);
			}
		}

		void drawForces(ImDrawList& draw, const PARTICLES::EmitterDefinition& emitter, ImVec2 top, ImVec2 end, ImVec2 origin,
			const MATH::Vector3f& wind, int axis, bool planar) const {
			const auto& effects = emitter.effects;
			const float sign = emitter.renderer.screen ? 1.f : -1.f;
			constexpr float spacing = 32.f;
			for (float y = top.y + spacing * .5f; y < end.y; y += spacing) {
				for (float x = top.x + spacing * .5f; x < end.x; x += spacing) {
					auto position = effects.center;
					position.x = (x - origin.x) / zoom;
					position[axis] = (y - origin.y) / zoom * sign;
					const auto force = effects.acceleration(position, {}, wind, elapsed, planar);
					const float magnitude = std::hypot(force.x, force[axis]);
					if (!std::isfinite(magnitude) || magnitude < .001f) {
						continue;
					}
					const float dx = force.x / magnitude;
					const float dy = sign * force[axis] / magnitude;
					const float length = 4 + 9 * std::min(magnitude, 1.f);
					const ImVec2 tip { x + dx * length, y + dy * length };
					const ImVec2 base { tip.x - 4 * dx, tip.y - 4 * dy };
					const auto color = IM_COL32(82, 172, 186, 178);
					draw.AddLine({ x, y }, base, color);
					draw.AddTriangleFilled(tip, { base.x - 2 * dy, base.y + 2 * dx }, { base.x + 2 * dy, base.y - 2 * dx }, color);
				}
			}
		}

		template <int D> void draw(PARTICLES::Runtime<D>& runtime, size_t selected) {
			if (ImGui::Button(paused ? "Play" : "Pause")) {
				paused = !paused;
			}
			ImGui::SameLine();
			if (ImGui::Button("Restart")) {
				runtime.restart(1);
				elapsed = 0;
			}
			ImGui::SameLine();
			if (ImGui::Button("Emit 8")) {
				runtime.emit(selected, 8);
			}
			ImGui::SameLine();
			const bool step = ImGui::Button("Step");
			if (step) {
				paused = true;
			}
			const bool advance = !paused || step;
			const auto& active = runtime.definition().emitters[selected];
			PARTICLES::ParticleEnvironment environment {};
			if constexpr (D == 3) {
				ImGui::SameLine();
				ImGui::Checkbox("XZ", &overhead);
				ImGui::Checkbox("Move emitter", &moving);
				if (active.effects.wind) {
					ImGui::SliderFloat("Preview wind X", &windX, -10, 10);
				}
				environment.wind.x = windX;
				if (active.effects.lodEnd > 0) {
					ImGui::SliderFloat("Preview distance", &cameraDistance, 0, active.effects.lodEnd);
				}
			}
			if (active.effects.hasForces()) {
				ImGui::Checkbox("Force arrows at zero velocity", &arrows);
			}
			const float dt = step ? float(PARTICLES::Runtime<D>::Step) : std::min(ImGui::GetIO().DeltaTime, .1f);
			if (advance && runtime.isComplete()) {
				runtime.restart(1);
				elapsed = 0;
			}
			if (advance) {
				elapsed += dt;
			}
			translation = D == 3 && moving ? 2 * std::sin(elapsed) : 0;
			if constexpr (D == 3) {
				environment.camera = MATH::Vector3f { translation, 0, cameraDistance };
			}
			if (advance) {
				runtime.update(dt, MATH::Matrix4f::Translation({ translation, 0, 0 }), environment);
			}
			const auto& state = runtime.emitters()[selected];
			ImGui::Text("%.2f s  /  %zu live  /  %llu dropped", elapsed, state.particles.size(), static_cast<unsigned long long>(state.dropped));

			ImGui::SetNextItemWidth(-1);
			ImGui::Combo("##renderMode", &mode, "CPU / seed 1\0Engine / seed 1\0Compare / CPU left, engine right\0");
			if (mode && !error.empty()) {
				ImGui::TextWrapped("%s", error.c_str());
				if (ImGui::Button("Retry render")) {
					asset.reset();
					error.clear();
				}
			}
			ImGui::TextDisabled("Drag to pan, scroll to zoom, double click to reset");
			const auto top = ImGui::GetCursorScreenPos();
			const auto room = ImGui::GetContentRegionAvail();
			const float width = std::max(room.x, 1.f);
			const ImVec2 size { mode == 2 ? std::max(1.f, (width - 4) * .5f) : width, std::max(room.y, 1.f) };
			viewport = size;
			ImGui::InvisibleButton("Preview", { width, size.y });
			if (ImGui::IsItemActive()) {
				pan.x += ImGui::GetIO().MouseDelta.x;
				pan.y += ImGui::GetIO().MouseDelta.y;
			}
			if (ImGui::IsItemHovered()) {
				ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
				zoom = std::clamp(zoom * std::pow(1.12f, ImGui::GetIO().MouseWheel), .01f, 5000.f);
				if (ImGui::IsMouseDoubleClicked(0)) {
					pan = {};
					zoom = D == 3 ? 55.f : 1.f;
				}
			}
			auto* draw = ImGui::GetWindowDrawList();
			if (mode != 0) {
				requested = ImGui::IsItemVisible();
				const ImVec2 start { top.x + (mode == 2 ? size.x + 4 : 0), top.y };
				const ImVec2 corner { start.x + size.x, start.y + size.y };
				if (ready && target) {
					const bool flip = RENDER::DriverInterface::settings.backend == RENDER::RenderSettings::Backend::OPENGL;
					draw->AddImage(reinterpret_cast<ImTextureID>(target->output->getImguiId()), start, corner,
						flip ? ImVec2 { 0, 1 } : ImVec2 { 0, 0 }, flip ? ImVec2 { 1, 0 } : ImVec2 { 1, 1 });
				}
				else {
					draw->AddRectFilled(start, corner, ImGui::GetColorU32(ImGuiCol_ChildBg));
					draw->AddText({ start.x + 8, start.y + 8 }, ImGui::GetColorU32(ImGuiCol_Text),
						error.empty() ? "Preparing preview..." : "Preview unavailable");
				}
				if (mode == 1) {
					return;
				}
			}
			const ImVec2 end { top.x + size.x, top.y + size.y };
			const ImVec2 origin { top.x + size.x * .5f + pan.x, top.y + size.y * .5f + pan.y };
			draw->PushClipRect(top, end, true);
			draw->AddRectFilled(top, end, ImGui::GetColorU32(ImGuiCol_ChildBg));
			draw->AddLine({ top.x, origin.y }, { end.x, origin.y }, IM_COL32(105, 74, 76, 255));
			draw->AddLine({ origin.x, top.y }, { origin.x, end.y }, IM_COL32(72, 112, 106, 255));
			const auto axis = D == 3 && overhead ? 2 : 1;
			if (arrows && active.effects.hasForces()) {
				auto localOrigin = origin;
				if (active.local) {
					localOrigin.x += translation * zoom;
				}
				drawForces(*draw, active, top, end, localOrigin, environment.wind, axis, D == 2);
			}
			if (axis == 1 && active.effects.collision && active.effects.collisionSource == PARTICLES::CollisionSource::Plane) {
				const float height = origin.y + active.effects.planeHeight * (active.renderer.screen ? zoom : -zoom);
				draw->AddLine({ top.x, height }, { end.x, height }, IM_COL32(242, 185, 75, 200), 1.5f);
			}
			size_t drawn = 0;
			for (size_t i = 0; i < runtime.emitters().size() && drawn < 4096; ++i) {
				const auto& emitter = runtime.definition().emitters[i];
				for (const auto& p : runtime.emitters()[i].particles) {
					const auto x = origin.x + (p.position[0] + p.offset[0] + (emitter.local ? translation : 0)) * zoom;
					const auto y = origin.y + (p.position[axis] + p.offset[axis]) * (emitter.renderer.screen ? zoom : -zoom);
					if (!std::isfinite(x) || !std::isfinite(y)) {
						continue;
					}
					const float radius = std::clamp(std::abs(p.size[0]) * zoom * .5f, 1.f, 80.f);
					if (!std::isfinite(radius) || x + radius < top.x || x - radius > end.x || y + radius < top.y || y - radius > end.y) {
						continue;
					}
					const auto& c = p.color;
					draw->AddCircleFilled({ x, y }, radius, ImGui::ColorConvertFloat4ToU32({ c[0], c[1], c[2], c[3] }), 8);
					if (++drawn == 4096) {
						break;
					}
				}
			}
			draw->PopClipRect();
		}
	};

}
struct ParticleEditor::State {
	UI::ViewHost* host = nullptr;
	bool visible = false;
	Json document {};
	size_t selected = 0;
	std::string path = "/particles/fountain3d.particle.json";
	std::string validation {};
	std::string raw {};
	std::string rawError {};
	std::string rename {};
	std::string folder = "/particles";
	std::vector<Files::DirectoryEntry> entries {};
	Preview preview {};

	void validate(const std::string& source) {
		try {
			preview.reset(RESOURCES::ReadParticleDefinition(document.dump(), source));
			validation.clear();
		} catch (const std::exception& error) {
			preview.invalidate();
			validation = error.what();
		}
	}
	void replace(Json candidate, const std::string& source) {
		auto definition = RESOURCES::ReadParticleDefinition(candidate.dump(), source);
		preview.reset(definition);
		preview.cameraDistance = 0;
		preview.pan = {};
		preview.zoom = definition->dimension == 3 ? 55.f : 1.f;
		selected = 0;
		document = std::move(candidate);
		validation.clear();
	}

	void load(ResourceDocument& history, const std::string& target) {
		auto bytes = ResourceDocument::read(target);
		replace(Json::parse(bytes), target);
		history.reset(target, document, std::move(bytes));
		path = target;
	}
	bool referenced(const Json& id) const {
		for (const auto& emitter : document.at("Emitters")) {
			if (emitter.contains("Events")) {
				for (const auto& route : emitter.at("Events")) {
					if (route.at("Emitter") == id) {
						return true;
					}
				}
			}
		}
		return false;
	}
	bool renameEmitter(const std::string& next) {
		auto& emitters = document.at("Emitters");
		if (next.empty() || std::any_of(emitters.begin(), emitters.end(), [&](const auto& e) { return e.at("Id") == next; })) {
			return false;
		}
		auto& id = emitters.at(selected).at("Id");
		for (auto& emitter : emitters) {
			if (!emitter.contains("Events")) {
				continue;
			}
			for (auto& route : emitter.at("Events")) {
				if (route.at("Emitter") == id) {
					route["Emitter"] = next;
				}
			}
		}
		id = next;
		return true;
	}

	std::string title(const ResourceDocument& history) const {
		if (history.empty()) {
			return "Open a .particle.json asset or create an effect.";
		}
		return (history.path().empty() ? std::string("Untitled effect") : history.path()) + (history.dirty() ? " *" : "");
	}
	void browse(std::string& status) {
		if (ImGui::Button("Browse")) {
			folder = "/particles";
			entries.clear();
			ImGui::OpenPopup("Particle assets");
		}
		if (!ImGui::BeginPopup("Particle assets")) {
			return;
		}
		if (entries.empty()) {
			try {
				entries = RESOURCES::ServiceManager::Get<Files>().listLiveDirectory(folder);
			} catch (const std::exception& error) {
				status = error.what();
				ImGui::CloseCurrentPopup();
			}
		}
		ImGui::TextUnformatted(folder.c_str());
		std::string next {};
		if (folder != "/particles" && ImGui::Selectable("..", false, ImGuiSelectableFlags_NoAutoClosePopups)) {
			next = folder.substr(0, folder.find_last_of('/'));
		}
		for (const auto& entry : entries) {
			if (entry.isDirectory) {
				if (ImGui::Selectable((entry.name + "/").c_str(), false, ImGuiSelectableFlags_NoAutoClosePopups)) {
					next = entry.path;
				}
			}
			else if (entry.name.ends_with(".particle.json") && ImGui::Selectable(entry.name.c_str(), path == entry.path)) {
				path = entry.path;
				status = "Click Open to load the selected asset.";
			}
		}
		if (!next.empty()) {
			folder = std::move(next);
			entries.clear();
		}
		ImGui::EndPopup();
	}

	bool editSource(const std::string& source) {
		bool changed = false;
		if (ImGui::Button("Edit JSON")) {
			raw = document.dump(2);
			rawError.clear();
			ImGui::OpenPopup("Effect source");
		}
		if (ImGui::BeginPopupModal("Effect source", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			const auto display = ImGui::GetMainViewport()->WorkSize;
			ImGui::InputTextMultiline("##source", &raw, ImVec2(display.x * .6f, display.y * .6f), ImGuiInputTextFlags_AllowTabInput);
			if (!rawError.empty()) {
				ImGui::TextWrapped("%s", rawError.c_str());
			}
			if (ImGui::Button("Validate and apply")) {
				try {
					auto next = Json::parse(raw);
					RESOURCES::ReadParticleDefinition(raw, source);
					document = std::move(next);
					selected = 0;
					changed = true;
					ImGui::CloseCurrentPopup();
				} catch (const std::exception& error) {
					rawError = error.what();
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel")) {
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		return changed;
	}
	bool inspect(std::string& status) {
		auto& emitters = document.at("Emitters");
		const bool spatial = document.at("Dimension") == "3D";
		if (ImGui::BeginCombo("Emitter", emitters[selected].at("Id").get_ref<const std::string&>().c_str())) {
			for (size_t i = 0; i < emitters.size(); ++i) {
				ImGui::PushID(int(i));
				if (ImGui::Selectable(emitters[i].at("Id").get_ref<const std::string&>().c_str(), selected == i)) {
					selected = i;
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		const bool add = ImGui::Button("Add emitter");
		ImGui::SameLine();
		const bool eventsOnly = ImGui::Button("Add event emitter");
		if (add || eventsOnly) {
			auto next = newEmitter(uniqueId(emitters, "emitter"), spatial);
			if (eventsOnly) {
				next["Emission"] = Json { { "Mode", "eventsOnly" } };
				if (!spatial) {
					next["Renderer"]["RenderSpace"] = emitters[selected]["Renderer"].value("RenderSpace", "screen");
				}
			}
			emitters.push_back(std::move(next));
			selected = emitters.size() - 1;
			return true;
		}
		ImGui::SameLine();
		if (ImGui::Button("Duplicate")) {
			auto next = emitters[selected];
			next["Id"] = uniqueId(emitters, "emitter");
			emitters.push_back(std::move(next));
			selected = emitters.size() - 1;
			return true;
		}
		ImGui::SameLine();
		const bool linked = referenced(emitters.at(selected).at("Id"));
		ImGui::BeginDisabled(emitters.size() == 1 || linked);
		const bool remove = ImGui::Button("Remove emitter");
		ImGui::EndDisabled();
		if (linked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
			ImGui::SetTooltip("Redirect incoming event routes first.");
		}
		if (remove) {
			ImGui::OpenPopup("Delete emitter?");
		}
		if (ImGui::BeginPopup("Delete emitter?")) {
			if (ImGui::Selectable("Delete selected emitter")) {
				ImGui::EndPopup();
				emitters.erase(selected);
				selected = 0;
				return true;
			}
			ImGui::Selectable("Cancel");
			ImGui::EndPopup();
		}

		auto& emitter = emitters[selected];
		Form form;
		ImGui::PushID(int(selected));
		if (ImGui::BeginTabBar("Settings")) {
			if (ImGui::BeginTabItem("General")) {
				ImGui::Text("Id: %s", emitter.at("Id").get_ref<const std::string&>().c_str());
				ImGui::SameLine();
				if (ImGui::Button("Rename")) {
					rename = emitter.at("Id").get<std::string>();
					ImGui::OpenPopup("Rename emitter");
				}
				if (ImGui::BeginPopup("Rename emitter")) {
					const bool enter = ImGui::InputText("Id", &rename, ImGuiInputTextFlags_EnterReturnsTrue);
					if (ImGui::Button("Rename and update routes") || enter) {
						if (renameEmitter(rename)) {
							form.changed = true;
							ImGui::CloseCurrentPopup();
						}
						else {
							status = "Choose a non-empty, unique emitter Id.";
						}
					}
					ImGui::EndPopup();
				}
				form.integer(emitter, "Capacity", 1024);
				form.choice(emitter, "SimulationSpace", { "world", "local" });
				form.number(emitter, "InheritVelocity");
				auto timing = emitter.value("Timing", Json::object());
				form.number(timing, "Duration", 1);
				form.number(timing, "Delay");
				form.integer(timing, "Loops", 1);
				if (form.changed && !timing.empty()) {
					emitter["Timing"] = timing;
				}
				if (emitter.contains("Emission")) {
					form.property(emitter["Emission"], "Emission");
				}
				if (document.contains("Parameters")) {
					form.property(document["Parameters"], "Parameters");
				}
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Effects")) {
				form.simulation(emitter, spatial);
				ImGui::EndTabItem();
			}
			for (bool spawn : { true, false }) {
				if (ImGui::BeginTabItem(spawn ? "Spawn" : "Update")) {
					modules(form, emitter, spawn, spatial);
					ImGui::EndTabItem();
				}
			}
			if (ImGui::BeginTabItem("Renderer")) {
				form.appearance(emitter.at("Renderer"), spatial);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Events")) {
				routes(form, emitter, emitters);
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
		ImGui::PopID();
		return form.changed;
	}
};

ParticleEditor::ParticleEditor()
	: mState(std::make_unique<State>()) { }
ParticleEditor::~ParticleEditor() = default;
bool ParticleEditor::focused() const {
	return resourceWindowFocused(windowTitle);
}
void ParticleEditor::show() {
	if (mState->visible) {
		return;
	}
	mState->visible = true;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mState->host) {
		mState->host->open(viewPath);
	}
#endif
}
void ParticleEditor::open(std::string path) {
	show();
	run([&] {
		const auto target = effectPath(path);
		if (target == mDocument.path()) {
			return;
		}
		requestReplace([this, target] {
			mState->load(mDocument, target);
			mStatus.clear();
		});
	});
}
void ParticleEditor::newEffect(bool spatial) {
	show();
	requestReplace([this, spatial] {
		mState->replace(
			Json { { "Version", 1 }, { "Dimension", spatial ? "3D" : "2D" }, { "Emitters", Json::array({ newEmitter("main", spatial) }) } },
			"/particles/new.particle.json");
		mDocument.reset({}, mState->document, std::nullopt);
		mState->path = suggestedPath();
		mStatus.clear();
	});
}
void ParticleEditor::reload() {
	if (mDocument.path().empty()) {
		mStatus = "Save or open an effect before reloading.";
		return;
	}
	requestReplace([this] {
		const auto target = mDocument.path();
		mState->load(mDocument, target);
		mStatus = "Reloaded " + target;
	});
}
void ParticleEditor::save(const std::string& path, SaveMode mode) {
	const auto target = effectPath(path);
	if (mode == SaveMode::Copy && target == mDocument.path()) {
		throw std::invalid_argument("Choose a new path for Save As.");
	}
	const auto bytes = mState->document.dump(2);
	RESOURCES::ReadParticleDefinition(bytes, target);
	mDocument.write(target, bytes, mDocument.current());
	mStatus = "Saving...";
}
std::string ParticleEditor::suggestedPath() const {
	if (mDocument.path().empty()) {
		return "/particles/new.particle.json";
	}
	return mDocument.path().substr(0, mDocument.path().size() - std::string_view(".particle.json").size()) + "-copy.particle.json";
}
void ParticleEditor::saved() {
	mState->path = mDocument.path();
	mStatus += ". Use Apply to restart the selected instance.";
}
void ParticleEditor::restored() {
	auto& state = *mState;
	state.document = mDocument.current();
	state.selected = std::min(state.selected, state.document.at("Emitters").size() - 1);
	state.validate(mDocument.path());
	mStatus.clear();
}
void ParticleEditor::apply() {
	if (busy()) {
		return;
	}
	run([&] {
		const auto& selected = EditorRender::GlobalState.mSelectObject;
		if (!selected || EditorRender::GlobalState.mSelection.size() > 1) {
			throw std::runtime_error("Select one object with this particle effect.");
		}
		if (mDocument.path().empty()) {
			throw std::runtime_error("Save or open an effect first.");
		}
		auto definition = RESOURCES::ReadParticleDefinition(mState->document.dump(), mDocument.path());
		const auto replace = [&](const auto& component) {
			if (!component || Files::normalizePath(component->getDescriptor().EffectPath) != mDocument.path()) {
				throw std::runtime_error("Select a ParticleSystem2D or ParticleSystem3D component with this effect.");
			}
			component->replaceEffect(prepare(definition));
		};
		if (definition->dimension == 2) {
			replace(selected->getComponent<ECS::ParticleSystem2DComponent>());
		}
		else {
			replace(selected->getComponent<ECS::ParticleSystem3DComponent>());
		}
		mStatus = "Applied to selected instance only. Timeline effects restart on their next sample.";
	});
}
void ParticleEditor::close() {
	requestReplace([this] {
		auto& state = *mState;
		state.visible = false;
		state.preview.invalidate();
		state.document = {};
		state.validation.clear();
		mDocument = {};
		mStatus.clear();
#if USE_JSON_VIEWS && !defined(OCULUS)
		if (state.host) {
			auto it = state.host->store.windows.find(viewPath);
			if (it != state.host->store.windows.end() && it->second.instance)
				it->second.instance->open = false;
		}
#endif
	});
}
void ParticleEditor::beginFrame() {
	mState->preview.requested = false;
	if (!mState->visible) {
		mState->preview.target.reset();
	}
}
void ParticleEditor::renderPreview(RENDER::Renderer& renderer) {
	if (mState->visible) {
		mState->preview.render(renderer);
	}
}
void ParticleEditor::drawProperties() {
	if (mDocument.empty()) {
		return;
	}
	ImGui::BeginDisabled(busy());
	auto& state = *mState;
	const bool edited = state.editSource(mDocument.path());
	if (state.inspect(mStatus) || edited) {
		mDocument.record(state.document, ImGui::GetActiveID());
		state.validate(mDocument.path());
		mStatus.clear();
	}
	ImGui::EndDisabled();
}
void ParticleEditor::drawPreview() {
	if (mDocument.empty()) {
		return;
	}
	auto& state = *mState;
	if (!state.validation.empty()) {
		ImGui::TextWrapped("%s", state.validation.c_str());
		return;
	}
	auto& preview = state.preview;
	if (preview.flat) {
		preview.draw(*preview.flat, state.selected);
	}
	if (preview.volume) {
		preview.draw(*preview.volume, state.selected);
	}
}

void ParticleEditor::registerView([[maybe_unused]] UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mState->host = &host;
	host.manageWindow(viewPath);
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["particle_editor"] = [controller] { return controller; };
	controller->properties["particle.path"]
		= { UI::ValueType::String, [this] { return mState->path; }, [this](const Json& value) { mState->path = value.get<std::string>(); }, {} };
	controller->properties["particle.title"] = { UI::ValueType::String, [this] { return mState->title(mDocument); }, {}, {} };
	controller->properties["particle.status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	controller->commands["particle.open"] = { {}, [this](const Json&) { open(mState->path); } };
	controller->commands["particle.new2D"] = { {}, [this](const Json&) { newEffect(false); } };
	controller->commands["particle.new3D"] = { {}, [this](const Json&) { newEffect(true); } };
	controller->commands["particle.reload"] = { {}, [this](const Json&) { reload(); } };
	controller->commands["particle.save"] = { {}, [this](const Json&) { dispatch(ResourceAction::Save); } };
	controller->commands["particle.saveAs"] = { {}, [this](const Json&) { dispatch(ResourceAction::SaveAs); } };
	controller->commands["particle.apply"] = { {}, [this](const Json&) { apply(); } };
	controller->commands["particle.undo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Undo); } };
	controller->commands["particle.redo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Redo); } };
	host.registerWidget("particle.browse", [this](const UI::Node&, UI::Controller&) { mState->browse(mStatus); });
	host.registerWidget("particle.properties", [this](const UI::Node&, UI::Controller&) { drawProperties(); });
	host.registerWidget("particle.preview", [this](const UI::Node&, UI::Controller&) { drawPreview(); });
#endif
}
void ParticleEditor::drawToolbar() {
	ImGui::TextUnformatted(mState->title(mDocument).c_str());
	ImGui::InputText("Asset", &mState->path);
	mState->browse(mStatus);
	ImGui::SameLine();
	if (ImGui::Button("Open")) {
		open(mState->path);
	}
	ImGui::SameLine();
	if (ImGui::Button("New 2D")) {
		newEffect(false);
	}
	ImGui::SameLine();
	if (ImGui::Button("New 3D")) {
		newEffect(true);
	}
	ImGui::SameLine();
	if (ImGui::Button("Reload")) {
		reload();
	}
	ImGui::SameLine();
	if (ImGui::Button("Save")) {
		dispatch(ResourceAction::Save);
	}
	ImGui::SameLine();
	if (ImGui::Button("Save As")) {
		dispatch(ResourceAction::SaveAs);
	}
	ImGui::SameLine();
	if (ImGui::Button("Apply to selected")) {
		apply();
	}
	ImGui::SameLine();
	if (ImGui::Button("Undo")) {
		dispatch(ResourceAction::Undo);
	}
	ImGui::SameLine();
	if (ImGui::Button("Redo")) {
		dispatch(ResourceAction::Redo);
	}
	ImGui::TextWrapped("%s", mStatus.c_str());
}
void ParticleEditor::draw() {
	auto& state = *mState;
	bool handled = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (state.host) {
		auto it = state.host->store.windows.find(viewPath);
		if (it != state.host->store.windows.end() && it->second.instance) {
			auto& visible = it->second.instance->open;
			if (visible) {
				state.visible = true;
				state.host->drawWindow(viewPath);
			}
			if (state.visible && !visible) {
				close();
			}
			visible = state.visible;
			handled = true;
		}
	}
#endif
	if (!handled && state.visible) {
		bool visible = true;
		ImGui::SetNextWindowSize({ 1100, 690 }, ImGuiCond_FirstUseEver);
		if (ImGui::Begin(windowTitle, &visible)) {
			drawToolbar();
			if (ImGui::BeginChild("Properties", { ImGui::GetContentRegionAvail().x * .52f, 0 })) {
				drawProperties();
			}
			ImGui::EndChild();
			ImGui::SameLine();
			if (ImGui::BeginChild("Simulation")) {
				drawPreview();
			}
			ImGui::EndChild();
		}
		ImGui::End();
		if (!visible) {
			close();
		}
	}
	if (!ImGui::GetActiveID() && !ImGui::IsMouseDown(0)) {
		mDocument.endGesture();
	}
	drawDialogs();
}
}
#endif
