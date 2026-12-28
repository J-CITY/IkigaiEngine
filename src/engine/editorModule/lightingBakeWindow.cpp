#include "lightingBakeWindow.h"
#ifdef USE_EDITOR
#include "editorRender.h"
#include "lightingBakeProcess.h"
#include "lightingBakeScene.h"
#include "lightingBakeSession.h"
#include "lightingBakeViewport.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderModule/gameRenderer.h"
#include "renderModule/render.h"
#include "resourceModule/fileSystem/storage.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/textureManager.h"
#include "sceneModule/sceneManager.h"
#include "sceneModule/sceneStreaming.h"
#include <algorithm>
#include <cmath>
#include <imgui.h>
#include <map>
#include <misc/cpp/imgui_stdlib.h>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	namespace fs = std::filesystem;
	using RESOURCES::ServiceManager;
	using SCENE_SYSTEM::Scene;

	auto& history() {
		return EditorRender::GlobalState.mCommandHistory;
	}
	auto& manager() {
		return ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
	}
	Scene* editable() {
		auto& scenes = manager();
		return scenes.hasCurrentScene() && scenes.isAuthoring() && !scenes.isEditingLocked() && !scenes.isPreparingLoadingScene()
			? &scenes.getCurrentScene()
			: nullptr;
	}

	bool selected(const std::vector<int>& ids, int id) {
		return std::ranges::find(ids, id) != ids.end();
	}
	void include(std::vector<int>& ids, int id) {
		bool enabled = selected(ids, id);
		if (ImGui::Checkbox("##include", &enabled)) {
			if (enabled) {
				ids.push_back(id);
			}
			else {
				std::erase(ids, id);
			}
		}
		ImGui::SameLine();
	}
	void vectorText(const char* name, const MATH::Vector3f& v) {
		ImGui::Text("%s    %.3g, %.3g, %.3g", name, v.x, v.y, v.z);
	}
	bool canBind(Scene& scene, int id) {
		const auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
		return object && !scene.prefabFor(id) && (!scene.streaming() || !scene.streaming()->owns(*object));
	}
}

struct LightingBakeWindow::State {
	LightingBakeSession session {};
	LightingBakeScene snapshot {};
	LightingBakeJob job {};
	std::weak_ptr<void> lifetime {};
	std::vector<LightingBakeTarget> destinations {};
	size_t destination = 0;
	std::string blender {};
	std::string error {};
	LightingPreview mode = LightingPreview::Original;
	bool profile = false;
	bool overlay = true;
	bool showResults = false;
	bool showLog = false;
	bool retireTextures = false;
	bool initialized = false;
	bool refresh = false;
	bool wasPreview = false;
	std::map<std::string, std::shared_ptr<RENDER::TextureInterface>> textures {};

	template <class F> void attempt(F&& action) {
		error.clear();
		try {
			action();
		} catch (const std::exception& e) {
			error = e.what();
		}
	}

	void scan(Scene& scene, bool reset) {
		auto data = CaptureLightingBakeScene(scene);
		auto targets = LightingBakeTargets(manager().getCurrentSceneSourcePath());
		if (reset) {
			job = {};
			destination = 0;
			profile = false;
			mode = LightingPreview::Original;
		}
		else if (destination < destinations.size()) {
			const auto match = std::ranges::find(targets, destinations[destination].directory, &LightingBakeTarget::directory);
			destination = match == targets.end() ? 0 : size_t(match - targets.begin());
		}
		destinations = std::move(targets);
		snapshot = std::move(data);
		std::erase_if(job.Objects, [&](int id) {
			const auto it = std::ranges::find(snapshot.Objects, id, &LightingBakeObject::Id);
			return it == snapshot.Objects.end() || !it->Excluded.empty();
		});
		std::erase_if(job.Reflections, [&](int id) {
			return std::ranges::find(snapshot.Reflections, id, &LightingBakeReflection::Id) == snapshot.Reflections.end() || !canBind(scene, id);
		});
		if (reset) {
			selectObjects();
		}
		lifetime = scene.lifetime;
		initialized = true;
	}

	void selectObjects() {
		job.Objects.clear();
		for (const auto& item : snapshot.Objects) {
			if (item.Excluded.empty() && (!job.Lightmaps || item.LightmapExcluded.empty())) {
				job.Objects.push_back(item.Id);
			}
		}
	}

	void sceneTab() {
		if (ImGui::Button("Select static")) {
			selectObjects();
		}
		ImGui::SameLine();
		if (ImGui::Button("None")) {
			job.Objects.clear();
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%zu of %zu objects", job.Objects.size(), snapshot.Objects.size());
		ImGui::SeparatorText("Environment and lights");
		vectorText("Sky radiance", snapshot.World);
		if (ImGui::TreeNode("Lights", "%zu light sources", snapshot.Lights.size())) {
			for (const auto& light : snapshot.Lights) {
				ImGui::PushID(&light);
				if (ImGui::TreeNode("Light", "#%d  %s  |  %s", light.Id, light.Name.c_str(), light.Type.c_str())) {
					vectorText("Position", light.Position);
					vectorText("Direction", light.Direction);
					vectorText("Color", light.Color);
					ImGui::Text("Intensity    %.3g", light.Intensity);
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
			ImGui::TreePop();
		}
		ImGui::SeparatorText("Geometry");
		for (const auto& item : snapshot.Objects) {
			ImGui::PushID(item.Id);
			const auto& reason = !item.Excluded.empty() ? item.Excluded : item.LightmapExcluded;
			ImGui::BeginDisabled(!item.Excluded.empty());
			include(job.Objects, item.Id);
			ImGui::EndDisabled();
			if (ImGui::TreeNode("Mesh", "#%d  %s", item.Id, item.Name.c_str())) {
				ImGui::TextWrapped("%s", item.Model.c_str());
				vectorText("Position", item.Position);
				ImGui::Text("Quaternion   %.2f, %.2f, %.2f, %.2f", item.Rotation.x, item.Rotation.y, item.Rotation.z, item.Rotation.w);
				vectorText("Scale", item.Scale);
				for (const auto& mesh : item.Meshes) {
					ImGui::TextWrapped(
						"Slot %d  |  %u triangles  |  %s\n%s", mesh.Slot, mesh.Indices / 3, mesh.HasUv2 ? "UV2" : "No UV2", mesh.Material.c_str());
					vectorText("Albedo", mesh.Albedo);
					vectorText("Emission", mesh.Emission);
				}
				ImGui::TreePop();
			}
			if (!reason.empty()) {
				ImGui::TextDisabled("%s%s", item.Excluded.empty() ? "Probes only: " : "Excluded: ", reason.c_str());
			}
			ImGui::PopID();
		}
	}

	void fit() {
		MATH::Vector3f low {};
		MATH::Vector3f high {};
		bool first = true;
		for (const auto& object : snapshot.Objects) {
			if (!selected(job.Objects, object.Id)) {
				continue;
			}
			if (first) {
				low = object.Min;
				high = object.Max;
				first = false;
			}
			for (int i = 0; i < 3; ++i) {
				low[i] = std::min(low[i], object.Min[i]);
				high[i] = std::max(high[i], object.Max[i]);
			}
		}
		if (first) {
			return;
		}
		const int count[] = { job.Count.x, job.Count.y, job.Count.z };
		for (int i = 0; i < 3; ++i) {
			const auto span = std::max(.1f, high[i] - low[i]);
			job.Spacing[i] = span * 1.05f / std::max(1, count[i] - 1);
			job.Origin[i] = count[i] == 1 ? (high[i] + low[i]) * .5f : low[i] - .025f * span;
		}
	}

	void probes() {
		ImGui::Checkbox("Bake diffuse probes", &job.Grid);
		ImGui::BeginDisabled(!job.Grid);
		ImGui::InputFloat3("Origin", &job.Origin.x, "%.3f");
		ImGui::DragFloat3("Spacing", &job.Spacing.x, .025f, .001f, 100000.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::InputInt3("Count", &job.Count.x);
		ImGui::BeginDisabled(job.Objects.empty());
		if (ImGui::Button("Fit selected geometry")) {
			fit();
		}
		ImGui::EndDisabled();
		const auto& n = job.Count;
		const auto rows = 6.0 * n.y * n.z;
		const auto total = static_cast<double>(n.x) * n.y * n.z;
		if (n.x < 1 || n.y < 1 || n.z < 1 || n.x > 4096 || rows > 4096 || total > 32768) {
			ImGui::TextColored({ 1, .5f, .3f, 1 }, "Maximum 32,768 probes and 4096 x 4096 texels.");
		}
		else {
			ImGui::Text("%.0f probes    |    %d x %.0f linear RGBA8", total, n.x, rows);
			auto lower = job.Origin;
			auto upper = job.Origin;
			for (int i = 0; i < 3; ++i) {
				if (n[i] == 1) {
					lower[i] -= .5f * job.Spacing[i];
				}
				upper[i] += n[i] == 1 ? .5f * job.Spacing[i] : (n[i] - 1) * job.Spacing[i];
			}
			vectorText("Minimum", lower);
			vectorText("Maximum", upper);
		}
		ImGui::TextWrapped("The six faces of each probe store diffuse radiance. Outside the grid the renderer uses environment lighting.");
		ImGui::EndDisabled();
	}

	void lightmaps() {
		ImGui::Checkbox("Bake lightmaps for selected objects", &job.Lightmaps);
		ImGui::BeginDisabled(!job.Lightmaps);
		ImGui::Checkbox("Generate UV2 in derived models", &job.Unwrap);
		ImGui::InputInt("Atlas resolution", &job.Size, 64, 256);
		ImGui::InputInt("Margin (px)", &job.Margin);
		ImGui::TextWrapped("Each selected instance receives its own atlas region. Existing UV2 must fit inside [0, 1] without overlaps. Animated "
						   "geometry uses probes.");
		for (const auto& item : snapshot.Objects) {
			if (!selected(job.Objects, item.Id)) {
				continue;
			}
			if (!item.LightmapExcluded.empty() || (!job.Unwrap && !std::ranges::all_of(item.Meshes, &LightingBakeMesh::HasUv2))) {
				ImGui::TextColored({ 1, .6f, .35f, 1 }, "#%d  %s  |  %s", item.Id, item.Name.c_str(),
					item.LightmapExcluded.empty() ? "Missing UV2" : item.LightmapExcluded.c_str());
			}
		}
		ImGui::EndDisabled();
	}

	void reflections(Scene& scene) {
		if (snapshot.Reflections.empty()) {
			ImGui::TextWrapped("Add a ReflectionProbeComponent to a visible scene object, then refresh the scene.");
			return;
		}
		if (ImGui::Button("All probes")) {
			job.Reflections.clear();
			for (const auto& probe : snapshot.Reflections) {
				if (canBind(scene, probe.Id)) {
					job.Reflections.push_back(probe.Id);
				}
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("None")) {
			job.Reflections.clear();
		}
		ImGui::SameLine();
		if (ImGui::Button("Reflections only")) {
			job.Grid = job.Lightmaps = false;
		}
		for (const auto& probe : snapshot.Reflections) {
			ImGui::PushID(probe.Id);
			const bool supported = canBind(scene, probe.Id);
			ImGui::BeginDisabled(!supported);
			include(job.Reflections, probe.Id);
			if (ImGui::TreeNode("Probe", "#%d  %s   |   %s", probe.Id, probe.Name.c_str(), probe.Sphere ? "Sphere" : "Box")) {
				vectorText("Center", probe.Position);
				vectorText("Half extent", probe.HalfExtent);
				ImGui::Text("Blend %.2f   Priority %d   Intensity %.2f", probe.BlendDistance, probe.Priority, probe.Intensity);
				ImGui::TextWrapped("%s", probe.Atlas.empty() ? "No atlas" : probe.Atlas.c_str());
				if (ImGui::SmallButton("Select only this probe")) {
					job.Reflections = { probe.Id };
				}
				ImGui::TreePop();
			}
			ImGui::EndDisabled();
			if (!supported) {
				ImGui::TextDisabled("Prefab or streamed probe");
			}
			ImGui::PopID();
		}
		ImGui::SeparatorText("Reflection input");
		int input = job.Images.empty() ? 0 : job.Images.size() == 1 ? 1 : 2;
		if (ImGui::Combo("Source", &input, "Scene capture\0Panorama (2:1)\0Cube faces\0")) {
			job.Images.assign(input == 0 ? 0 : input == 1 ? 1 : 6, {});
		}
		constexpr const char* faces[] = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };
		for (size_t i = 0; i < job.Images.size(); ++i) {
			ImGui::InputTextWithHint(input == 1 ? "Panorama" : faces[i], "Absolute file path", &job.Images[i]);
		}
		ImGui::InputInt("Face height", &job.Height);
		ImGui::InputInt("GGX samples", &job.FilterSamples);
		ImGui::DragFloat("Exposure (EV)", &job.Exposure, .1f, -32, 32);
	}

	void atlas(const std::string& name, const std::string& path) {
		ImGui::SeparatorText(name.c_str());
		auto& texture = textures[path];
		if (!texture) {
			attempt([&] {
				texture = ServiceManager::Get<RESOURCES::TextureLoader>().createFromResource(path);
				if (!texture) {
					throw std::runtime_error("Cannot preview " + path);
				}
			});
		}
		if (!texture) {
			return;
		}
		const float w = float(texture->getWidth());
		const float h = float(texture->getHeight());
		ImGui::TextDisabled("%.0f x %.0f", w, h);
		const float scale = std::min(ImGui::GetContentRegionAvail().x / w, 250.f / h);
		ImGui::Image(reinterpret_cast<ImTextureID>(texture->getImguiId()), { std::max(1.f, w * scale), std::max(1.f, h * scale) });
		ImGui::SetItemTooltip("%s", path.c_str());
	}

	void results() {
		if (!session.ready()) {
			ImGui::TextWrapped("Bake to inspect atlases and compare lighting in the viewport.");
			return;
		}
		const auto& baked = session.job();
		if (baked.Grid) {
			atlas("Probe atlas", session.texture("ProbeAtlas"));
		}
		if (baked.Lightmaps) {
			atlas("Diffuse lightmap", session.texture("BakedLightmap"));
			for (const auto& item : session.result().Lightmaps) {
				const auto& uv = item.ScaleOffset;
				ImGui::Text("#%d  Scale %.3g, %.3g    Offset %.3g, %.3g", item.Id, uv.x, uv.y, uv.z, uv.w);
			}
		}
		for (const auto& item : session.result().Reflections) {
			atlas("Reflection #" + std::to_string(item.Id), item.Atlas);
			if (item.Clipped > 0) {
				ImGui::TextColored({ 1, .58f, .25f, 1 }, "%d texels exceed RGBM range. Reduce exposure.", item.Clipped);
			}
		}
	}

	void launch(Scene& scene, bool validateOnly) {
		attempt([&] {
			if (destination >= destinations.size()) {
				throw std::runtime_error("Select a writable content pack.");
			}
			session.start(scene, job, destinations[destination], fs::u8path(blender), profile, validateOnly, history().revision());
			showLog = true;
			mode = LightingPreview::Original;
		});
	}

	void settings(const Scene& scene) {
		ImGui::SetNextItemWidth(-1);
		ImGui::InputTextWithHint("##blender", "Blender executable (absolute path)", &blender);
		ImGui::SetItemTooltip("Blender executable. Auto-detected on first open, or set IKIGAI_BLENDER.");
		ImGui::SetNextItemWidth(-1);
		if (ImGui::BeginCombo("##pack", destination < destinations.size() ? destinations[destination].name.c_str() : "No writable content pack")) {
			for (size_t i = 0; i < destinations.size(); ++i) {
				const auto& target = destinations[i];
				if (ImGui::Selectable((target.name + (target.sceneRoot ? "   (scene)" : "")).c_str(), destination == i)) {
					destination = i;
				}
				ImGui::SetItemTooltip("%s", RESOURCES::STORAGE::Utf8(target.directory).c_str());
			}
			ImGui::EndCombo();
		}
		if (job.Grid || job.Lightmaps) {
			ImGui::Checkbox("Use compatible deferred profile", &profile);
			auto path = profile ? "/renderPipeline/lighting-demo-lite.json" : scene.renderPipelineAsset;
			ImGui::TextWrapped("Pipeline   %s", path.empty() ? "Project default" : path.c_str());
		}
		ImGui::SetNextItemWidth(136);
		ImGui::InputInt("Cycles samples", &job.Samples);
	}

	void controls(Scene& scene) {
		if (!session.running() && !session.ready()) {
			settings(scene);
		}
		else if (destination < destinations.size()) {
			ImGui::TextDisabled("%s   |   %d Cycles samples", destinations[destination].name.c_str(), session.job().Samples);
			ImGui::SetItemTooltip("%s", RESOURCES::STORAGE::Utf8(destinations[destination].directory).c_str());
		}
		if (session.running()) {
			if (ImGui::Button("Cancel bake")) {
				session.cancel();
			}
		}
		else if (session.ready()) {
			ImGui::BeginDisabled(session.stale());
			if (ImGui::RadioButton("Original", mode == LightingPreview::Original)) {
				mode = LightingPreview::Original;
			}
			ImGui::SameLine();
			if (ImGui::RadioButton("Baked", mode == LightingPreview::Baked)) {
				mode = LightingPreview::Baked;
			}
			if (session.hasIndirectPreview()) {
				ImGui::SameLine();
				if (ImGui::RadioButton("Indirect only", mode == LightingPreview::Indirect)) {
					mode = LightingPreview::Indirect;
				}
			}
			if (ImGui::Button("Apply to scene")) {
				attempt([&] {
					session.commit(scene, history());
					mode = LightingPreview::Original;
					refresh = true;
					retireTextures = true;
				});
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (ImGui::Button("Revert")) {
				session.discard();
				error.clear();
				retireTextures = true;
				mode = LightingPreview::Original;
				refresh = true;
			}
		}
		else {
			if (ImGui::Button("Refresh scene")) {
				attempt([&] { scan(scene, false); });
			}
			ImGui::SameLine();
			if (ImGui::Button("Validate")) {
				launch(scene, true);
			}
			ImGui::SameLine();
			if (ImGui::Button("Bake")) {
				launch(scene, false);
			}
		}
		if (session.seconds() > 0) {
			ImGui::SameLine();
			ImGui::TextDisabled("%.1f s", session.seconds());
		}
		if (!error.empty()) {
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, .58f, .35f, 1));
			ImGui::TextWrapped("%s", error.c_str());
			ImGui::PopStyleColor();
		}
		if (!session.status().empty()) {
			ImGui::TextWrapped("%s", session.status().c_str());
		}
		if (session.running()) {
			const auto& log = session.log();
			if (const auto pos = log.rfind("[Stage]"); pos != std::string::npos) {
				ImGui::TextWrapped("%s", log.substr(pos, log.find_first_of("\r\n", pos) - pos).c_str());
			}
		}
	}

	void panel(Scene& scene) {
		controls(scene);
		ImGui::Checkbox("Show bounds in viewport", &overlay);
		ImGui::SameLine();
		ImGui::Checkbox("Job log", &showLog);
		const float logHeight = showLog ? std::clamp(ImGui::GetContentRegionAvail().y * .32f, 86.f, 200.f) : 0.f;
		if (ImGui::BeginTabBar("Lighting tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
			auto tab = [&](const char* title, auto draw, bool output = false) {
				if (ImGui::BeginTabItem(title, nullptr, output && showResults ? ImGuiTabItemFlags_SetSelected : 0)) {
					if (output) {
						showResults = false;
					}
					ImGui::PushID(title);
					if (ImGui::BeginChild(
							"Section", { 0.f, std::max(100.f, ImGui::GetContentRegionAvail().y - logHeight - ImGui::GetStyle().ItemSpacing.y) })) {
						ImGui::BeginDisabled(!output && (session.running() || session.ready()));
						draw();
						ImGui::EndDisabled();
					}
					ImGui::EndChild();
					ImGui::PopID();
					ImGui::EndTabItem();
				}
			};
			tab("Scene", [&] { sceneTab(); });
			tab("Probes", [&] { probes(); });
			tab("Lightmaps", [&] { lightmaps(); });
			tab("Reflections", [&] { reflections(scene); });
			tab("Results", [&] { results(); }, true);
			ImGui::EndTabBar();
		}
		if (showLog) {
			if (ImGui::BeginChild("Job log", { 0.f, logHeight }, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
				const bool follow = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.f;
				ImGui::TextUnformatted(session.log().empty() ? "Blender output appears here." : session.log().c_str());
				if (follow) {
					ImGui::SetScrollHereY(1.f);
				}
			}
			ImGui::EndChild();
		}
	}
};

LightingBakeWindow::LightingBakeWindow() {
	mIsOpen = false;
}
LightingBakeWindow::~LightingBakeWindow() = default;
void LightingBakeWindow::shutdown() noexcept {
	mState.reset();
}

void LightingBakeWindow::update() {
	if (!mState && !mIsOpen) {
		return;
	}
	if (!mState) {
		mState = std::make_unique<State>();
		mState->attempt([&] { mState->blender = RESOURCES::STORAGE::Utf8(LightingBakeProcess::findBlender()); });
	}
	auto& s = *mState;
	auto* scene = editable();
	const bool previous = s.session.ready();
	s.session.poll(scene, history().revision());
	if (!previous && s.session.ready()) {
		s.showResults = true;
		s.showLog = false;
		s.mode = LightingPreview::Baked;
	}
	if (s.retireTextures || (previous && !s.session.ready())) {
		s.textures.clear();
		s.retireTextures = false;
	}
	if (!scene || !mIsOpen) {
		return;
	}
	if (!s.initialized || s.lifetime.lock() != scene->lifetime || s.refresh) {
		s.attempt([&] {
			const bool reset = s.lifetime.lock() != scene->lifetime;
			s.scan(*scene, reset);
			if (reset && !s.job.Objects.empty()) {
				s.fit();
			}
		});
		s.refresh = false;
	}
}

void LightingBakeWindow::draw() {
	if (!mIsOpen) {
		return;
	}
	auto* scene = editable();
	if (!mState) {
		update();
	}
	auto& s = *mState;
	const auto size = ImGui::GetMainViewport()->WorkSize;
	ImGui::SetNextWindowSize({ std::min(510.f, size.x * .9f), std::min(760.f, size.y * .9f) }, ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Lighting Bake", &mIsOpen)) {
		if (!scene) {
			ImGui::TextWrapped("Lighting Bake is available while editing a loaded scene.");
		}
		else if (!s.initialized || s.lifetime.lock() != scene->lifetime) {
			ImGui::TextWrapped("%s", s.error.c_str());
		}
		else {
			s.panel(*scene);
		}
	}
	ImGui::End();
	if (scene && s.overlay && mIsOpen && s.lifetime.lock() == scene->lifetime) {
		DrawLightingBakeViewport(*scene, s.job, s.snapshot, !s.session.running() && !s.session.ready());
	}
}

void LightingBakeWindow::beginPreview() {
	if (!mState) {
		return;
	}
	auto& s = *mState;
	auto* scene = editable();
	const bool active = mIsOpen && scene && s.session.ready() && !s.session.stale() && s.mode != LightingPreview::Original;
	if (active != s.wasPreview) {
		if (auto* game = dynamic_cast<RENDER::GameRenderer*>(&ServiceManager::Get<RENDER::GameRendererInterface>())) {
			game->resetTemporalHistory(RENDER::HistoryReason::ResourceUpdate);
		}
		s.wasPreview = active;
	}
	if (active) {
		try {
			s.session.preview(*scene, s.mode);
		} catch (const std::exception& e) {
			s.error = e.what();
			s.mode = LightingPreview::Original;
		}
	}
}
void LightingBakeWindow::endPreview() noexcept {
	if (mState) {
		mState->session.restore();
	}
}
}
#endif
