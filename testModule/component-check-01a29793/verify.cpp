#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/componentReference.h"
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/capsuleColliderComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/components/physics2dComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/pointLight.h"
#include "coreModule/ecs/components/spotLight.h"
#include "editorModule/editorRender.h"
#include "editorModule/resourceDocument.h"
#include "editorModule/sceneEdits.h"
#include "editorModule/sceneTransformTool.h"
#include "imguiViewsModule/viewHost.h"
#include "imgui_internal.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/particleManager.h"
#include "sceneModule/sceneManager.h"
#include "utilsModule/serviceManager.h"
#include <cmath>
#include <filesystem>
#include <iostream>
#include <set>
#include <vector>

using namespace IKIGAI;
using namespace IKIGAI::EDITOR;
using Values = std::vector<float>;

struct CpuParticleLoader : RESOURCES::ParticleLoader {
	using ParticleLoader::registerResource;
};

int passes = 0;
int fails = 0;
void expect(bool success, const std::string& title) {
	std::cout << (success ? "PASS " : "FAIL ") << title << std::endl;
	success ? ++passes : ++fails;
}

bool approx(const Values& a, const Values& b) {
	if (a.size() != b.size()) {
		return false;
	}
	for (size_t i = 0; i < a.size(); ++i) {
		if (!(std::abs(a[i] - b[i]) <= .0001f * std::max({ 1.f, std::abs(a[i]), std::abs(b[i]) }))) {
			return false;
		}
	}
	return true;
}

struct Harness {
	SCENE_SYSTEM::Scene& scene;
	UI::ViewHost& host;
	SceneTransformTool& tool;
	CommandHistory& history;
	std::vector<ImVec2> handles;
	ImVec2 origin { 440, 85 };
	ImVec2 mouse { 1200, 100 };
	bool down = false;
	bool esc = false;
	bool focused = true;

	void frame(ImVec2 point, bool hold = false, bool escape = false) {
		auto& io = ImGui::GetIO();
		io.AddMousePosEvent(point.x, point.y);
		if (hold != down) {
			io.AddMouseButtonEvent(0, hold);
		}
		if (escape != esc) {
			io.AddKeyEvent(ImGuiKey_Escape, escape);
		}
		down = hold;
		esc = escape;
		mouse = point;
		ImGui::NewFrame();
		host.draw();
		ImGui::SetNextWindowPos(origin);
		ImGui::SetNextWindowSize({ 900, 700 });
		ImGui::Begin("Game", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
		auto* game = ImGui::GetCurrentWindow();
		SceneTransformTool::Viewport view { origin, { 900, 700 }, { 1800, 1400 }, ImGui::IsWindowHovered(), ImGui::GetWindowViewport(), focused };
		ImGui::End();
		tool.draw(scene, false, &view, true);
		if (auto* panel = ImGui::FindWindowByName("Scene Editing###json-view/scene_editing")) {
			ImGui::SetWindowPos(panel, { 10, 10 }, ImGuiCond_Always);
		}
		struct Group {
			float x = 0, y = 0;
			int count = 0;
		};
		std::vector<Group> groups;
		for (const auto& vertex : game->DrawList->VtxBuffer) {
			if (vertex.col != IM_COL32(20, 26, 34, 245)) {
				continue;
			}
			auto existing = std::find_if(groups.begin(), groups.end(), [&](const Group& g) {
				float dx = vertex.pos.x - g.x / g.count;
				float dy = vertex.pos.y - g.y / g.count;
				return dx * dx + dy * dy < 13.f * 13.f;
			});
			if (existing == groups.end()) {
				groups.push_back({ vertex.pos.x, vertex.pos.y, 1 });
			}
			else {
				existing->x += vertex.pos.x;
				existing->y += vertex.pos.y;
				++existing->count;
			}
		}
		handles.clear();
		for (const auto& g : groups) {
			if (g.count >= 6) {
				handles.emplace_back(g.x / g.count, g.y / g.count);
			}
		}
		ImGui::Render();
	}

	void select(const std::shared_ptr<ECS::Object>& object) {
		frame({ 1200, 100 });
		SetSelection({ object->getIDInt() });
		frame({ 1200, 100 });
		frame({ 1200, 100 });
	}

	std::set<std::string> exercise(
		const std::shared_ptr<ECS::Object>& object, const std::string& label, std::function<Values()> read, int minHandles = 1) {
		select(object);
		auto initial = read();
		auto positions = handles;
		std::cout << label << " handle centers:";
		for (auto p : positions) {
			std::cout << ' ' << p.x << ',' << p.y;
		}
		std::cout << std::endl;
		expect(int(positions.size()) >= minHandles, label + " handles drawn in Game");
		int edited = 0;
		std::set<std::string> commands;
		for (auto p : positions) {
			const auto beforeTransform = object->tryGetTransform()->getLocalPosition();
			const int historyIndex = history.getCurrentIndex();
			const auto historyRevision = history.revision();
			frame(p);
			frame(p, true);
			frame(p);
			expect(approx(initial, read()) && history.revision() == historyRevision && !tool.active(),
				label + " click without movement creates no edit or history");
			frame(p);
			frame(p, true);
			if (!tool.components.active()) {
				expect(false, label + " handle captures mouse");
				frame(p);
				continue;
			}
			expect(tool.capturesMouse(), label + " priority mouse capture");
			const float delta = label.find("Light") != std::string::npos ? 135.f : 38.f;
			ImVec2 next { p.x + delta, p.y - delta * .72f };
			frame(next, true);
			auto after = read();
			if (approx(initial, after)) {
				next = { p.x - delta, p.y + delta * .72f };
				frame(next, true);
				after = read();
			}
			const bool changed = !approx(initial, after);
			expect(changed, label + " property previews while held");
			frame(next);
			if (!changed) {
				continue;
			}
			++edited;
			expect(!tool.active() && IsSelected(object->getIDInt()) && object->tryGetTransform()->getLocalPosition() == beforeTransform,
				label + " property drag preserves selection and transform");
			expect(history.getCurrentIndex() == historyIndex + 1, label + " single history record");
			if (history.getCurrentIndex() != historyIndex + 1) {
				continue;
			}
			commands.insert(history.getCommands()[history.getCurrentIndex()]->getName());
			std::cout << "  committed " << history.getCommands()[history.getCurrentIndex()]->getName() << std::endl;
			history.undo();
			expect(approx(initial, read()), label + " exact undo");
			history.redo();
			expect(approx(after, read()), label + " exact redo");
			history.undo();
			frame({ 1200, 100 });
			frame(p);
			frame(p, true);
			frame(next, true);
			frame(next, true, true);
			expect(
				approx(initial, read()) && history.getCurrentIndex() == historyIndex && !tool.active(), label + " Esc cancels property and history");
			frame(next, false, false);
		}
		expect(edited >= minHandles, label + " interactive handles verified");
		return commands;
	}
};

int main() {
	try {
		UTILS::RegisterGeneratedReflection();
		ECS::World world;
		UTILS::ServiceManager::Set(&world);
		ECS::ComponentCatalog::instance().applyStorage(world);
		ECS::RegisterSceneComponentReflection();
		RESOURCES::FileSystem fs;
		auto absolute = [](const char* name) { return std::filesystem::absolute(name).string(); };
		fs.mountNative(absolute("build/component-check-01a29793/vfs"));
		fs.mountNative(absolute("assets/engine/fonts"), "/fonts", true);
		fs.mountNative(absolute("assets_packs/editor_ui"), "/", true);
		UTILS::ServiceManager::Set(&fs);
		CpuParticleLoader particleLoader;
		UTILS::ServiceManager::Set<RESOURCES::ParticleLoader>(&particleLoader);
		SCENE_SYSTEM::SceneManager manager;
		UTILS::ServiceManager::Set(&manager);
		manager.enableEditing([](ECS::World& runtime) { ECS::ComponentCatalog::instance().applyStorage(runtime); });
		auto& scene = manager.getCurrentScene();
		auto& history = EditorRender::GlobalState.mCommandHistory;
		auto camera = scene.createObject("Render camera");
		camera->getTransform()->setLocalPosition({ 0, 0, -6 });
		auto lens = camera->addComponent<ECS::CameraComponent>();
		scene.setMainCamera(camera->getID());
		lens->getCamera().cacheMatrices(1800, 1400, { 0, 0, -6 }, MATH::QuaternionF::Identity);
		ImGui::CreateContext();
		auto& io = ImGui::GetIO();
		io.DisplaySize = { 1500, 850 };
		io.DeltaTime = 1.f / 60.f;
		io.ConfigInputTrickleEventQueue = false;
		io.IniFilename = nullptr;
		unsigned char* pixels;
		int width, height;
		io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
		io.Fonts->SetTexID((ImTextureID)1);
		const std::string path = "/ui/windows/scene-editing.json";
		UI::ViewHost host([&] { return std::vector<std::string> { path }; }, [&](const std::string& p) { return ResourceDocument::read(p); });
		SceneTransformTool tool;
		tool.enabled = true;
		tool.registerView(host);
		expect(host.open(path), "open Scene Editing View");
		Harness h { scene, host, tool, history };
		h.frame({ 1200, 100 });
		auto& entry = host.store.windows.at(path);
		expect(entry.instance && entry.error.empty() && !entry.instance->faulted, "ViewHost schema binds without error");
		auto controller = entry.instance->controller;
		expect(controller->get("gizmo.componentHandles") == true, "Component Handles binding default enabled");
		controller->set("gizmo.componentHandles", false);
		expect(!tool.components.editHandles, "Component Handles binding updates tool");
		controller->set("gizmo.componentHandles", true);

		auto point = scene.createObject("Point Light");
		auto pointLight = point->addComponent<ECS::PointLight>();
		pointLight->setIntensity(1);
		pointLight->setConstant(1);
		pointLight->setLinear(0);
		pointLight->setQuadratic(100);
		h.exercise(point, "Point Light",
			[&] { return Values { pointLight->getConstant(), pointLight->getLinear(), pointLight->getQuadratic(), pointLight->getIntensity() }; });
		manager.startPlay();
		{
			auto& runtime = manager.getCurrentScene();
			auto runtimeCamera = runtime.findObjectByName("Render camera");
			auto runtimePoint = runtime.findObjectByName("Point Light");
			runtime.setMainCamera(runtimeCamera->getID());
			runtimeCamera->getComponent<ECS::CameraComponent>()->getCamera().cacheMatrices(1800, 1400, { 0, 0, -6 }, MATH::QuaternionF::Identity);
			Harness play { runtime, host, tool, history };
			play.select(runtimePoint);
			expect(!runtime.isAuthoring() && play.handles.empty(), "Play runtime has no Component Gizmo handles");
		}
		manager.stopPlay();
		expect(&manager.getCurrentScene() == &scene && scene.isAuthoring(), "Stop restores authoring scene");

		auto spot = scene.createObject("Spot Light");
		auto spotLight = spot->addComponent<ECS::SpotLight>();
		spotLight->setIntensity(1);
		spotLight->setConstant(1);
		spotLight->setLinear(0);
		spotLight->setQuadratic(100);
		spotLight->setCutoff(20.f);
		spotLight->setOuterCutoff(35.f);
		h.exercise(spot, "Spot Light", [&] {
			return Values { spotLight->getConstant(), spotLight->getLinear(), spotLight->getQuadratic(), spotLight->getCutoff(),
				spotLight->getOuterCutoff() };
		});

		auto observed = scene.createObject("Observed camera");
		observed->getTransform()->setLocalPosition({ 1, 0, 0 });
		auto observedLens = observed->addComponent<ECS::CameraComponent>();
		observedLens->setNear(.5f);
		observedLens->setFar(3.f);
		observedLens->setFov(55.f);
		auto perspectiveCommands = h.exercise(
			observed, "Perspective Camera",
			[&] { return Values { observedLens->getNear(), observedLens->getFar(), observedLens->getFov(), observedLens->getSize() }; }, 3);
		expect(perspectiveCommands.contains("Near") && perspectiveCommands.contains("Far") && perspectiveCommands.contains("FOV (deg)"),
			"Perspective near, far and FOV are separate commands");
		observedLens->setProjectionMode(RENDER::Camera::ProjectionMode::ORTHOGRAPHIC);
		observedLens->setSize(1.f);
		auto orthoCommands = h.exercise(
			observed, "Orthographic Camera",
			[&] { return Values { observedLens->getNear(), observedLens->getFar(), observedLens->getFov(), observedLens->getSize() }; }, 3);
		expect(orthoCommands.contains("Near") && orthoCommands.contains("Far") && orthoCommands.contains("Ortho half-height"),
			"Orthographic near, far and half-height are separate commands");

		auto physical = scene.createObject("Physics3D");
		auto body = physical->addComponent<ECS::Physics3DComponent>();
		body->settings.HalfSize = { .75f, .5f, .4f };
		h.exercise(physical, "3D collider", [&] {
			auto d = body->settings;
			return Values { d.Radius, d.HalfSize.x, d.HalfSize.y, d.HalfSize.z };
		});
		body->settings.ShapeKind = 0;
		body->settings.Radius = .75f;
		h.exercise(physical, "3D sphere", [&] { return Values { body->settings.Radius }; }, 3);
		body->settings.ShapeKind = 2;
		body->settings.BodyMode = 0;
		ECS::Physics3DComponent::ColliderBox child;
		child.Position = { .8f, 0, 0 };
		child.HalfSize = { .5f, .6f, .5f };
		body->settings.Boxes = { child };
		h.exercise(
			physical, "3D compound box",
			[&] {
				const auto& box = body->settings.Boxes.front();
				return Values { box.HalfSize.x, box.HalfSize.y, box.HalfSize.z, box.Position.x, box.Position.y, box.Position.z };
			},
			4);

		auto planar = scene.createObject("Physics2D");
		auto planarBody = planar->addComponent<ECS::Physics2DComponent>();
		planarBody->settings.HalfSize = { .7f, .9f };
		h.exercise(
			planar, "2D box",
			[&] {
				auto d = planarBody->settings;
				return Values { d.HalfSize.x, d.HalfSize.y };
			},
			2);
		planarBody->settings.ShapeKind = 0;
		planarBody->settings.Radius = .7f;
		h.exercise(planar, "2D circle", [&] { return Values { planarBody->settings.Radius }; });
		planarBody->settings.ShapeKind = 2;
		planarBody->settings.Vertices = { { -.5f, -.5f }, { .7f, -.4f }, { .1f, .9f } };
		h.select(planar);
		expect(h.handles.empty(), "Invalid off-centre polygon has no editable handles");
		planarBody->settings.Vertices = { { -.8f, -.5f }, { .7f, -.4f }, { .1f, .9f } };
		h.exercise(
			planar, "2D polygon",
			[&] {
				Values values;
				for (auto v : planarBody->settings.Vertices) {
					values.push_back(v.x);
					values.push_back(v.y);
				}
				return values;
			},
			2);

		auto capsuleObject = scene.createObject("Capsule");
		auto capsule = capsuleObject->addComponent<ECS::CapsuleColliderComponent>();
		h.exercise(capsuleObject, "Character capsule", [&] { return Values { capsule->settings.Radius, capsule->settings.Height }; });

		auto emitter = scene.createObject("Emitter");
		auto otherEmitter = scene.createObject("Other emitter");
		auto definition = std::make_shared<PARTICLES::Definition>();
		definition->dimension = 3;
		PARTICLES::EmitterDefinition emit;
		emit.id = "emitter";
		emit.renderer.screen = false;
		PARTICLES::Module shape;
		shape.id = 11;
		shape.type = PARTICLES::ModuleType::Shape;
		shape.shape.type = PARTICLES::ShapeType::Sphere;
		shape.shape.radius = .75f;
		emit.spawn.push_back(shape);
		definition->emitters.push_back(emit);
		auto asset = std::make_shared<RESOURCES::ParticleAsset>();
		asset->definition = definition;
		asset->renderers.resize(1);
		particleLoader.registerResource("/verification/sphere.particle.json", asset);
		ECS::ParticleSystem3DComponent::Descriptor emitterDescriptor;
		emitterDescriptor.EffectPath = "/verification/sphere.particle.json";
		auto particles = emitter->addComponent<ECS::ParticleSystem3DComponent>(emitterDescriptor);
		auto otherParticles = otherEmitter->addComponent<ECS::ParticleSystem3DComponent>(emitterDescriptor);
		auto readParticle = [&] {
			auto o = particles->shapeOverride("emitter", 11);
			if (!o) {
				return Values {};
			}
			return Values { o->Radius.value_or(-100), o->Offset ? o->Offset->x : -100.f, o->Offset ? o->Offset->y : -100.f,
				o->Offset ? o->Offset->z : -100.f };
		};
		h.exercise(emitter, "Particle 3D sphere", readParticle);
		expect(!otherParticles->shapeOverride("emitter", 11) && asset->definition->emitters[0].spawn[0].shape.radius == .75f,
			"Particle override does not mutate shared asset or another instance");
		ECS::ParticleShapeOverride override;
		override.EmitterId = "emitter";
		override.ModuleId = 11;
		override.Type = PARTICLES::ShapeType::Sphere;
		override.Radius = 1.5f;
		expect(particles->setShapeOverride(override), "Particle instance explicit override");
		auto encoded = serde::serialize<nlohmann::json>(particles->getDescriptor());
		auto decoded = serde::deserialize<ECS::ParticleSystem3DComponent::Descriptor>(encoded);
		expect(decoded.ShapeOverrides.size() == 1 && decoded.ShapeOverrides.front().Radius == 1.5f && decoded.ShapeOverrides.front().ModuleId == 11,
			"Particle override survives descriptor round trip");
		auto reopenedEmitter = scene.createObject("Reopened emitter");
		auto reopened = reopenedEmitter->addComponent<ECS::ParticleSystem3DComponent>(decoded);
		expect(reopened->asset()->definition->emitters.front().spawn.front().shape.radius == 1.5f
				&& reopened->getDescriptor().EffectPath == emitterDescriptor.EffectPath && reopened->shapeOverride("emitter", 11)->Radius == 1.5f,
			"Reopened component applies persisted override to cached source");
		expect(!otherParticles->shapeOverride("emitter", 11) && asset->definition->emitters[0].spawn[0].shape.radius == .75f,
			"Particle explicit edit retains source asset and other component");

		auto emitter2D = scene.createObject("Emitter2D");
		emitter2D->getTransform()->setLocalPosition({ 900, 700, 0 });
		auto definition2D = std::make_shared<PARTICLES::Definition>(*definition);
		definition2D->dimension = 2;
		definition2D->emitters.front().spawn.front().shape.type = PARTICLES::ShapeType::Ring;
		definition2D->emitters.front().spawn.front().shape.radius = 160.f;
		definition2D->emitters.front().spawn.front().shape.innerRadius = 70.f;
		auto asset2D = std::make_shared<RESOURCES::ParticleAsset>();
		asset2D->definition = definition2D;
		asset2D->renderers.resize(1);
		auto particles2D = emitter2D->addComponent<ECS::ParticleSystem2DComponent>();
		particles2D->replaceEffect(asset2D);
		h.exercise(emitter2D, "Particle 2D ring", [&] {
			const auto o = particles2D->shapeOverride("emitter", 11);
			if (!o) {
				return Values {};
			}
			return Values { o->Radius.value_or(-100), o->InnerRadius.value_or(-100), o->Offset ? o->Offset->x : -100.f,
				o->Offset ? o->Offset->y : -100.f };
		});

		h.select(point);
		auto original = h.handles;
		if (!original.empty()) {
			auto p = original.front();
			const Values initial { pointLight->getConstant(), pointLight->getLinear(), pointLight->getQuadratic() };
			auto value = [&] { return Values { pointLight->getConstant(), pointLight->getLinear(), pointLight->getQuadratic() }; };
			const auto idx = history.getCurrentIndex();
			h.frame(p);
			h.frame(p, true);
			h.frame({ p.x + 150, p.y - 150 }, true);
			if (approx(initial, value())) {
				h.frame({ p.x - 150, p.y + 150 }, true);
			}
			expect(!approx(initial, value()), "Component Handles off scenario starts with live preview");
			controller->set("gizmo.componentHandles", false);
			h.frame(h.mouse, true);
			expect(approx(initial, value()) && idx == history.getCurrentIndex() && !tool.active(),
				"Disabling Component Handles mid-drag restores initial state");
			h.frame(h.mouse);
			controller->set("gizmo.componentHandles", true);
			const auto cancelScenario
				= [&](const std::string& description, const std::function<void()>& trigger, const std::function<void()>& reset) {
					  h.select(point);
					  h.frame(p);
					  h.frame(p, true);
					  h.frame({ p.x + 150, p.y - 150 }, true);
					  if (approx(initial, value())) {
						  h.frame({ p.x - 150, p.y + 150 }, true);
					  }
					  expect(!approx(initial, value()) && tool.components.active(), description + " begins with live component edit");
					  trigger();
					  h.frame(h.mouse, true);
					  expect(approx(initial, value()) && history.getCurrentIndex() == idx && !tool.components.active(),
						  description + " cancels preview without committing");
					  h.frame(h.mouse);
					  reset();
				  };
			cancelScenario("Selection change", [&] { SetSelection({ spot->getIDInt() }); }, [&] { SetSelection({ point->getIDInt() }); });
			cancelScenario("Game loses focus", [&] { h.focused = false; }, [&] { h.focused = true; });
			cancelScenario(
				"Visibility Off", [&] { tool.components.visibility = ComponentGizmos::Visibility::Off; },
				[&] {
					// While Off, another press at the old handle can never change a component.
					h.frame(p);
					h.frame(p, true);
					h.frame(p);
					expect(approx(initial, value()) && !tool.components.active(), "Hidden component handles reject click");
					tool.components.visibility = ComponentGizmos::Visibility::Selected;
				});
		}
		tool.components.editHandles = false;
		h.frame({ 1200, 100 });
		expect(h.handles.empty(), "Edit Handles off removes candidates");
		tool.components.editHandles = true;
		tool.components.visibility = ComponentGizmos::Visibility::Off;
		h.frame({ 1200, 100 });
		expect(h.handles.empty(), "Component Gizmos Off removes candidates");
		tool.components.visibility = ComponentGizmos::Visibility::All;
		SetSelection({});
		h.frame({ 1200, 100 });
		expect(h.handles.empty(), "All visibility does not expose unselected edit handles");
		tool.components.visibility = ComponentGizmos::Visibility::Selected;
		h.select(point);
		point->setVisible(false);
		h.frame({ 1200, 100 });
		expect(h.handles.empty(), "Invisible object has no handles");
		point->setVisible(true);
		h.select(point);
		auto transform = point->tryGetTransform();
		auto before = transform->getLocalPosition();
		h.frame({ 850, 435 });
		h.frame({ 850, 435 }, true);
		h.frame({ 805, 435 }, true);
		h.frame({ 805, 435 });
		expect(transform->getLocalPosition() != before, "Transform remains available off component handle");

		std::cout << passes << " passed / " << fails << " failed" << std::endl;
		SetSelection({});
		history.clear();
		ImGui::DestroyContext();
		return fails ? 1 : 0;
	} catch (const std::exception& e) {
		std::cerr << e.what() << std::endl;
		return 2;
	}
}
