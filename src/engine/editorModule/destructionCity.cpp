#include "destructionCity.h"
#if defined(USE_EDITOR) && USE_PHYSICS_3D
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/gpuParticleSystem3DComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/object.h"
#include "coreModule/ecs/sceneSimulationHost.h"
#include "coreModule/ecs/systems/structuralDamageSystem.h"
#include "coreModule/ecs/systems/surfaceDamageSystem.h"
#include "destructionModule/destructionRuntime.h"
#include "imgui.h"
#include "sceneModule/scene.h"
#include "scenePicking.h"
#include "utilsModule/time/time.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>
namespace IKIGAI::EDITOR {
namespace {
	using Scene = SCENE_SYSTEM::Scene;
	using Vec3 = MATH::Vector3f;
	using Mode = ECS::ImpactKind;
	using Material = ECS::StructuralMaterial;
	template <class Emitter = ECS::ParticleSystem3DComponent> struct BurstPool {
		std::vector<std::weak_ptr<ECS::Object>> emitters {};
		unsigned sequence = 0;
		void bind(Scene& scene, const char* tag, unsigned capacity) {
			for (const auto& object : scene.findObjectsByTag(tag)) {
				if (emitters.size() >= capacity) {
					break;
				}
				emitters.push_back(object);
			}
		}
		void play(Vec3 point) {
			if (emitters.empty()) {
				return;
			}
			if (auto object = emitters[sequence % emitters.size()].lock()) {
				if (auto emitter = object->getComponent<Emitter>()) {
					object->tryGetTransform()->setLocalPosition(point);
					emitter->restart(++sequence);
				}
			}
		}
		void clear() {
			for (auto& ref : emitters) {
				if (auto object = ref.lock()) {
					if (auto emitter = object->getComponent<Emitter>()) {
						emitter->stop(true);
					}
				}
			}
		}
	};
	struct Car {
		ECS::Entity body {};
		std::vector<ECS::Entity> glass {};
	};
	const char* label(Material type) {
		switch (type) {
		case Material::Brick:
			return "Brick";
		case Material::Concrete:
			return "Concrete";
		case Material::Glass:
			return "Glass";
		default:
			return "Scenery";
		}
	}
	void navigate(ECS::CameraComponent& camera) {
		const auto& io = ImGui::GetIO();
		auto transform = camera.obj->tryGetTransform();
		auto rotation = transform->getLocalRotationDeg();
		rotation.x = std::clamp(rotation.x + io.MouseDelta.y * .2f, -89.f, 89.f);
		rotation.y -= io.MouseDelta.x * .2f;
		transform->setLocalRotationDeg(rotation);
		const auto axis = [](ImGuiKey positive, ImGuiKey negative) { return float(ImGui::IsKeyDown(positive)) - float(ImGui::IsKeyDown(negative)); };
		// CreateView uses up cross (eye - target) for screen right.
		const auto move = transform->getLocalForward() * axis(ImGuiKey_W, ImGuiKey_S) - transform->getLocalRight() * axis(ImGuiKey_D, ImGuiKey_A)
			+ Vec3 { 0, axis(ImGuiKey_E, ImGuiKey_Q), 0 };
		const float dt = std::min(.1f, float(TIME::Timer::GetInstance().getDeltaTimeUnscaled().count()));
		transform->translateLocal(move * ((io.KeyShift ? 15.f : 5.f) * dt));
	}
}
struct DestructionCity::State {
	std::weak_ptr<void> lifetime {};
	ECS::SurfaceDamageSystem surfaces {};
	ECS::StructuralDamageSystem structure {};
	BurstPool<> dust {};
	BurstPool<> glass {};
	BurstPool<> chips {};
	BurstPool<> rubble {};
	BurstPool<> flash {};
	BurstPool<ECS::GpuParticleSystem3DComponent> glints {};
	std::vector<Car> cars {};
	std::optional<ECS::Entity> lastSurface {};
	std::optional<Vec3> focusPosition {};
	Vec3 focusRotation {};
	std::array<float, 3> strengths {};
	Mode mode = Mode::Bullet;
	const char* hover = "Street";
	const char* result = "Ready";
	double previousScale = TIME::Timer::GetInstance().getTimeScale();
	double nextClick = 0;
	double nextHover = 0;
	bool paused = false;
	bool slow = false;

	explicit State(Scene& scene)
		: lifetime(scene.lifetime) {
		structure.bind(scene, "/destructibles/city/structure.json");
		const auto& profile = structure.profile();
		const auto& defaults = profile.strengthDefaults;
		strengths = { defaults.bullet * 100.f, defaults.impact * 100.f, defaults.rocket * 100.f };
		dust.bind(scene, "CityDust", profile.dustPoolSize);
		rubble.bind(scene, "CityRubble", profile.rubblePoolSize);
		chips.bind(scene, "CityChips", profile.particlePoolSize);
		glass.bind(scene, "CityGlassBurst", profile.particlePoolSize);
		flash.bind(scene, "CityFlash", profile.particlePoolSize);
		glints.bind(scene, "CityGlints", profile.glintPoolSize);
		const auto windows = scene.findObjectsByTag("CityGlass");
		for (const auto& car : scene.findObjectsByTag("CityCar")) {
			auto& group = cars.emplace_back();
			group.body = car->getID();
			const auto prefix = car->getName() + ".Glass.";
			for (const auto& pane : windows) {
				if (pane->getName().starts_with(prefix)) {
					group.glass.push_back(pane->getID());
				}
			}
		}
	}
	~State() {
		if (paused || slow) {
			TIME::Timer::GetInstance().setScale(previousScale);
		}
	}
	void reset(Scene& scene, bool all) {
		if (all) {
			surfaces.reset(scene);
			structure.reset(scene);
		}
		else {
			const auto target = lastSurface ? lastSurface : structure.lastTarget();
			const auto car = std::ranges::find_if(cars,
				[&](const Car& item) { return target && (item.body == *target || std::ranges::find(item.glass, *target) != item.glass.end()); });
			if (car != cars.end()) {
				surfaces.reset(scene, car->body);
				for (auto id : car->glass) {
					structure.resetPane(scene, id);
				}
			}
			else if (lastSurface) {
				surfaces.reset(scene, lastSurface);
			}
			else {
				structure.resetLast(scene);
			}
		}
		for (auto* pool : { &dust, &glass, &chips, &flash, &rubble }) {
			pool->clear();
		}
		glints.clear();
		lastSurface.reset();
		focusPosition.reset();
		result = "Restored";
	}
	void pick(Scene& scene, const SceneRay& ray, bool apply) {
		auto hit = PHYSICS::QUERY::raycast(scene.physics3d(), ray.origin, ray.direction * ray.length,
			{ .layer = ~0u, .mask = ~ECS::SurfaceDamageSystem::proxyLayer, .staticsOnly = false });
		auto surface = surfaces.raycast(scene, ray.origin, ray.direction, hit ? hit.distance : ray.length);
		if (surface) {
			hit = { .point = surface->point, .normal = surface->normal };
			hover = surface->road						   ? "Asphalt"
				: surface->part == ECS::VehiclePart::Wheel ? "Wheel"
				: surface->part == ECS::VehiclePart::Panel ? "Panel"
														   : "Bodywork";
		}
		else if (hit) {
			hover = label(structure.material(scene, hit.body));
		}
		else {
			hover = "Sky";
			return;
		}
		const float strength = strengths[static_cast<size_t>(mode)] * .01f;
		if (!apply || strength <= 0) {
			return;
		}
		const auto point = hit.point + hit.normal * .06f;
		const auto detachedBefore = surfaces.detachedCount();
		bool deformed = false;
		if (mode == Mode::Rocket) {
			deformed = surfaces.blast(scene, hit.point, ECS::impactRadius(strength), strength) > 0;
			flash.play(point);
			dust.play(point);
		}
		else if (surface) {
			deformed = surfaces.apply(scene, *surface, strength, mode);
		}
		const auto material = structure.apply(scene, hit, ray.direction, mode, strength);
		if (deformed && surface) {
			(surface->road ? chips : flash).play(point);
		}
		if (material == Material::None && !deformed && mode != Mode::Rocket) {
			result = "No change";
			return;
		}
		lastSurface = surface ? std::optional { surface->group } : std::nullopt;
		result = surfaces.detachedCount() > detachedBefore		  ? "Part detached"
			: mode == Mode::Rocket								  ? "Area impact"
			: surface && surface->part == ECS::VehiclePart::Wheel ? "Wheel hit"
			: deformed											  ? "Deformed"
																  : "Contact";
		focusPosition = hit.point - ray.direction * (surface ? 2.4f : 4.f);
		focusRotation
			= { -std::asin(std::clamp(ray.direction.y, -1.f, 1.f)) * 57.29578f, std::atan2(ray.direction.x, ray.direction.z) * 57.29578f, 0 };
	}
	void panel(Scene& scene, ECS::CameraComponent& camera, MATH::Vector2f origin) {
		ImGui::SetNextWindowPos({ origin.x + 15, origin.y + 3.f * ImGui::GetFrameHeight() + 6 }, ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowBgAlpha(.93f);
		if (ImGui::Begin("Destruction City", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
			const float width = ImGui::GetFontSize() * 5.3f;
			const auto choice = [&](const char* title, Mode value) {
				const bool selected = mode == value;
				if (selected) {
					ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
				}
				if (ImGui::Button(title, { width, 0 })) {
					mode = value;
				}
				if (selected) {
					ImGui::PopStyleColor();
				}
			};
			choice("Bullet", Mode::Bullet);
			ImGui::SameLine();
			choice("Impact", Mode::Impact);
			ImGui::SameLine();
			choice("Rocket", Mode::Rocket);
			auto& strength = strengths[static_cast<size_t>(mode)];
			ImGui::SetNextItemWidth(width * 2.1f);
			ImGui::SliderFloat("Strength", &strength, 0, 100, "%.0f%%", ImGuiSliderFlags_AlwaysClamp);
			if (ImGui::Button("Light", { width, 0 })) {
				strength = 20;
			}
			ImGui::SameLine();
			if (ImGui::Button("Medium", { width, 0 })) {
				strength = 50;
			}
			ImGui::SameLine();
			if (ImGui::Button("Heavy", { width, 0 })) {
				strength = 90;
			}
			ImGui::Separator();
			ImGui::Text("Target  %s", hover);
			ImGui::Text("Last    %s", result);
			ImGui::Text("Loose %zu    Debris %zu", structure.looseCount(), structure.debrisCount());
			ImGui::Text("Detached car parts  %zu", surfaces.detachedCount());
			if (!surfaces.lastError().empty()) {
				ImGui::TextWrapped("%s", surfaces.lastError().c_str());
			}
			const auto& profile = structure.profile();
			ImGui::TextDisabled("%s   Depth %u   Auto %u", profile.name.c_str(), profile.maximumDepth, profile.automaticLevels);
			if (const auto& runtime = ECS::SceneDestructionRuntime(scene); runtime && profile.prefractureDepth) {
				const auto& stats = runtime->statistics;
				ImGui::TextDisabled("Cached %u   Used %u", stats.hierarchyNodes, stats.hierarchyHits);
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("Prepared cuts %.2f / %u MiB\nRuntime fallbacks %u", double(stats.hierarchyBytes) / 1048576.,
						profile.prefractureMemoryMiB, stats.hierarchyMisses);
				}
			}
			if (!structure.lastError().empty()) {
				ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width * 3.f);
				ImGui::TextWrapped("%s", structure.lastError().c_str());
				ImGui::PopTextWrapPos();
			}
			bool timeChanged = ImGui::Checkbox("Pause", &paused);
			ImGui::SameLine();
			timeChanged |= ImGui::Checkbox("Slow motion", &slow);
			if (timeChanged) {
				TIME::Timer::GetInstance().setScale(paused ? 0. : slow ? .2 : previousScale);
			}
			ImGui::BeginDisabled(!focusPosition);
			if (ImGui::Button("Reset target")) {
				reset(scene, false);
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (ImGui::Button("Reset all")) {
				reset(scene, true);
			}
			ImGui::SeparatorText("Camera");
			const auto pose = [&](Vec3 position, Vec3 rotation) {
				auto transform = camera.obj->tryGetTransform();
				transform->setLocalPosition(position);
				transform->setLocalRotationDeg(rotation);
			};
			if (ImGui::Button("Street", { width, 0 })) {
				pose({ 3, 2.2f, -18 }, { -7, -24, 0 });
			}
			ImGui::SameLine();
			if (ImGui::Button("Car", { width, 0 })) {
				pose({ -1.7f, 1.3f, -7.3f }, { 8, -67, 0 });
			}
			ImGui::SameLine();
			if (ImGui::Button("Wall", { width, 0 })) {
				pose({ -5.7f, 3.f, -14.1f }, { -9, -78, 0 });
			}
			ImGui::BeginDisabled(!focusPosition);
			if (ImGui::Button("Focus last hit") && focusPosition) {
				pose(*focusPosition, focusRotation);
			}
			ImGui::EndDisabled();
			ImGui::TextDisabled("LMB  Apply    Hold RMB to fly\nWASD  Move     Q/E  Height");
		}
		ImGui::End();
	}
};
DestructionCity::DestructionCity() = default;
DestructionCity::~DestructionCity() = default;
void DestructionCity::releaseExpired() {
	if (mState && mState->lifetime.expired()) {
		mState.reset();
	}
}
void DestructionCity::draw(Scene& scene, MATH::Vector2f origin, MATH::Vector2f extent, bool allowInput) {
	if (!mState || mState->lifetime.lock() != scene.lifetime) {
		mState.reset();
		mState = std::make_unique<State>(scene);
	}
	auto& state = *mState;
	state.surfaces.prepare(scene, "CityRoad", "CityCar", "/destructibles/city/vehicles.json");
	state.structure.update(scene);
	std::vector<Vec3> plumes {};
	for (const auto& effect : state.structure.takeEffects()) {
		const auto point = effect.point + effect.normal * .06f;
		if (effect.material == Material::Glass) {
			state.glass.play(point);
			if (effect.detached || effect.fragmented) {
				state.glints.play(point);
			}
		}
		else {
			state.chips.play(point);
			// Long-lived visual chips only settle on street-level horizontal
			// surfaces. A floor higher up can still collapse in the next tick.
			if (effect.landed && effect.point.y < .35f && effect.point.y > -.2f) {
				state.rubble.play(effect.point + Vec3 { 0, .018f, 0 });
			}
			if ((effect.landed || effect.detached || effect.fragmented || effect.strength > .3f)
				&& std::ranges::none_of(plumes, [&](Vec3 position) { return (point - position).squareMagnitude() < 1.4f; })) {
				plumes.push_back(point);
				state.dust.play(point);
			}
		}
	}
	auto camera = scene.findMainCamera();
	if (!camera) {
		return;
	}
	state.panel(scene, *camera, origin);
	const auto now = ImGui::GetTime();
	const auto mouse = ImGui::GetMousePos();
	if (!allowInput || extent.x <= 0 || extent.y <= 0 || mouse.x < origin.x || mouse.y < origin.y || mouse.x >= origin.x + extent.x
		|| mouse.y >= origin.y + extent.y) {
		return;
	}
	if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
		navigate(*camera);
		return;
	}
	const bool pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	const bool apply
		= !state.paused && (pressed || (state.mode == Mode::Bullet && ImGui::IsMouseDown(ImGuiMouseButton_Left) && now >= state.nextClick));
	if (!apply && now < state.nextHover) {
		return;
	}
	state.nextHover = now + .12;
	if (apply) {
		state.nextClick = now + .16;
	}
	const auto& optics = camera->getCamera();
	const auto inverse = MATH::Matrix4f::Inverse(optics.getProjectionMatrix() * optics.getViewMatrix());
	const auto ray = unprojectSceneRay(inverse, { (mouse.x - origin.x) * 2.f / extent.x - 1.f, 1.f - (mouse.y - origin.y) * 2.f / extent.y });
	if (ray.length > 0) {
		state.pick(scene, ray, apply);
	}
}
}
#endif
