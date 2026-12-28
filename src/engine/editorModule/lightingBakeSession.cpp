#include "lightingBakeSession.h"
#ifdef USE_EDITOR
#include "commandHistory.h"
#include "coreModule/config.h"
#include "lightingBakeApply.h"
#include "lightingBakeProcess.h"
#include "lightingBakeScene.h"
#include "renderModule/backends/driverFactory.h"
#include "renderModule/backends/interface/resourceStruct.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/fileSystem/storage.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <set>
#include <stdexcept>

namespace IKIGAI::EDITOR {
namespace {
	namespace fs = std::filesystem;
	namespace storage = RESOURCES::STORAGE;
	using Scene = SCENE_SYSTEM::Scene;
	using Json = nlohmann::json;
	using Clock = std::chrono::steady_clock;
	constexpr auto profile = "/renderPipeline/lighting-demo-lite.json";

	struct BakeSource {
		std::string Pipeline {};
		template <class C> static void serde(C& context, BakeSource& source) {
			serde::serde_struct(context, source).field(&BakeSource::Pipeline, "Pipeline");
		}
	};

	auto& files() {
		return RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	}

	void require(bool condition, const std::string& message) {
		if (!condition) {
			throw std::runtime_error(message);
		}
	}

	std::string readAsset(const std::string& path) {
		auto file = files().getLiveFile(path);
		require(file && file->isValid(), "Missing lighting resource: " + path);
		return file->readStr();
	}

	template <class T> T readResult(const fs::path& path) {
		const auto data = storage::Read(path);
		auto parsed = UTILS::FromJsonStr<T>(std::string(data.begin(), data.end()));
		if (parsed.isErr()) {
			throw std::runtime_error(storage::Utf8(path.filename()) + ": " + parsed.unwrapErr().text);
		}
		return parsed.unwrap();
	}

	template <class T> std::string encode(const T& data) {
		return serde::serialize<Json>(data).dump();
	}

	fs::path scriptPath() {
		for (auto root : { fs::absolute(fs::u8path(Config::ROOT.empty() ? "." : Config::ROOT)), fs::current_path() }) {
			while (!root.empty()) {
				auto candidate = root / "utils/assets/bake_scene_lighting.py";
				if (fs::is_regular_file(candidate) && fs::is_regular_file(root / "CMakePresets.json")) {
					return candidate;
				}
				if (root == root.parent_path()) {
					break;
				}
				root = root.parent_path();
			}
		}
		throw std::runtime_error("Open the editor from a project checkout containing utils/assets/bake_scene_lighting.py.");
	}

	const Json& named(const Json& list, const std::string& name) {
		auto found = std::ranges::find_if(list, [&](const Json& item) { return item.value("Name", "") == name; });
		require(found != list.end(), "Missing " + name + " in render pipeline. Select the compatible deferred profile.");
		return *found;
	}

	void validatePipeline(const std::string& source) {
		const auto pipeline = Json::parse(source);
		const auto& geometry = named(pipeline.at("Stages"), "Geometry");
		const auto& lighting = named(pipeline.at("Stages"), "Lighting");
		const auto& textures = pipeline.at("Textures");
		require(!pipeline.value("Graph", Json::object()).value("Enabled", false)
				&& geometry.value("Material", "") == "/materials/render/portable/gbuffer.mat" && geometry.value("OverrideMaterial", false)
				&& lighting.value("Material", "") == "/materials/render/portable/streamedIndirect.mat"
				&& named(textures, "Velocity").at("Resource").value("PixelType", "") == "RGBA_FLOAT",
			"Expected a linear deferred pipeline with gbuffer.mat override, streamedIndirect.mat and RGBA_FLOAT Velocity. Select the compatible "
			"profile.");
		for (const auto& t : textures) {
			const auto name = t.value("Name", "");
			require(name != "ProbeAtlas" && name != "BakedLightmap", "Already baked. Select the compatible deferred profile to start a new version.");
		}
		for (const auto* path : { "/materials/render/baked/geometry.mat", "/materials/render/baked/indirect.mat",
			 "/shaders/render/baked/geometry.shader", "/shaders/render/baked/indirect.shader" }) {
			require(files().isFileExist(path), std::string("Missing baked lighting resource: ") + path);
		}
	}

	void validateSettings(const LightingBakeJob& job, const LightingBakeScene& scene) {
		require(job.Grid || job.Lightmaps || !job.Reflections.empty(), "Enable probes, lightmaps or reflection captures.");
		require(job.Samples >= 1 && job.Samples <= 4096, "Cycles samples must be in 1..4096.");
		if (job.Grid) {
			const auto& n = job.Count;
			require(n.x > 0 && n.y > 0 && n.z > 0 && n.x <= 4096 && n.y <= 682 && n.z <= 682 && 6 * n.y * n.z <= 4096
					&& int64_t(n.x) * n.y * n.z <= 32768,
				"Grid must fit 32,768 probes and a 4096 x 4096 atlas.");
			const auto& o = job.Origin;
			const auto& s = job.Spacing;
			require(std::isfinite(o.x) && std::isfinite(o.y) && std::isfinite(o.z) && s.x > 0 && s.y > 0 && s.z > 0 && std::isfinite(o.x + s.x * n.x)
					&& std::isfinite(o.y + s.y * n.y) && std::isfinite(o.z + s.z * n.z),
				"Use a finite grid with positive spacing.");
		}
		if (job.Lightmaps) {
			require(!job.Objects.empty(), "Select at least one static mesh for lightmaps.");
			require(job.Size >= 16 && job.Size <= 8192 && job.Margin >= 0 && job.Margin < job.Size / 2, "Invalid lightmap size or UV margin.");
		}
		std::set<int> selected;
		for (int id : job.Objects) {
			const auto it = std::ranges::find(scene.Objects, id, &LightingBakeObject::Id);
			require(
				it != scene.Objects.end() && selected.insert(id).second && it->Excluded.empty(), "Invalid static instance #" + std::to_string(id));
			if (!job.Lightmaps) {
				continue;
			}
			require(it->LightmapExcluded.empty(), it->Name + ": " + it->LightmapExcluded);
			require(job.Unwrap || std::ranges::all_of(it->Meshes, &LightingBakeMesh::HasUv2),
				it->Name + ": missing UV2. Enable automatic unwrap or deselect this instance.");
		}
		selected.clear();
		for (int id : job.Reflections) {
			require(selected.insert(id).second && std::ranges::find(scene.Reflections, id, &LightingBakeReflection::Id) != scene.Reflections.end(),
				"Invalid reflection probe #" + std::to_string(id));
		}
		if (!job.Reflections.empty()) {
			require(job.Height >= 2 && job.Height <= 256 && job.FilterSamples >= 8 && job.FilterSamples <= 4096 && std::isfinite(job.Exposure)
					&& std::abs(job.Exposure) <= 32,
				"Invalid reflection resolution, filter samples or exposure.");
			require(job.Images.empty() || job.Images.size() == 1 || job.Images.size() == 6, "Choose capture, one panorama or six cube faces.");
		}
	}

	std::string rootPath(const LightingBakeJob& job) {
		return "/lighting/" + job.Name + "/";
	}

	void validateResult(const fs::path& folder, const LightingBakeJob& job, const LightingBakeResult& result) {
		const auto root = rootPath(job);
		std::set<int> objects;
		if (job.Lightmaps) {
			objects.insert(job.Objects.begin(), job.Objects.end());
		}
		for (const auto& item : result.Lightmaps) {
			const auto& uv = item.ScaleOffset;
			require(
				objects.erase(item.Id) == 1 && uv.x > 0 && uv.y > 0 && uv.z >= 0 && uv.w >= 0 && uv.x + uv.z <= 1.00001f && uv.y + uv.w <= 1.00001f,
				"Invalid or duplicate lightmap region for #" + std::to_string(item.Id));
			const auto path = "models/" + std::to_string(item.Id) + ".glb";
			require(job.Unwrap ? (item.Model == root + path && fs::file_size(folder / path) > 12) : item.Model.empty(),
				"Invalid derived model for #" + std::to_string(item.Id));
		}
		require(objects.empty(), "Missing lightmap instance bindings.");
		std::set<int> reflections(job.Reflections.begin(), job.Reflections.end());
		for (const auto& probe : result.Reflections) {
			const auto path = "reflections/" + std::to_string(probe.Id) + ".texture";
			require(reflections.erase(probe.Id) == 1 && probe.Atlas == root + path && probe.Clipped >= 0, "Invalid reflection probe result.");
			auto r = readResult<RENDER::TextureResource>(folder / path);
			require(r.width == 2 * job.Height + 2 && r.height == 6 * job.Height && r.channels == 4
					&& r.colorData.size() == size_t(4 * r.width * r.height),
				"Invalid RGBM atlas.");
		}
		require(reflections.empty(), "Missing reflection probe results.");
		const auto atlas = [&](std::string name, int w, int h) {
			const auto base = "textures/" + job.Name + "/" + name;
			auto resource = readResult<RENDER::TextureResource>(folder / (base + ".texture"));
			require(resource.width == w && resource.height == h && resource.channels == 4
					&& resource.pathTexture == std::vector<std::string> { root + base + ".png" } && fs::file_size(folder / (base + ".png")) > 24,
				"Invalid " + name + " texture.");
		};
		if (job.Grid) {
			atlas("ProbeAtlas", job.Count.x, 6 * job.Count.y * job.Count.z);
		}
		if (job.Lightmaps) {
			atlas("BakedLightmap", job.Size, job.Size);
		}
	}
}

std::vector<LightingBakeTarget> LightingBakeTargets(const std::string& scenePath) {
	const auto source = scenePath.empty() ? std::optional<std::string> {} : files().getAbsolutePath(scenePath);
	std::vector<LightingBakeTarget> targets;
	for (const auto& mount : files().mounts()) {
		if (mount.readOnly || mount.alias != "/" || mount.source.empty()) {
			continue;
		}
		std::error_code error;
		auto directory = fs::canonical(fs::u8path(mount.source), error);
		if (error || !fs::is_directory(directory)) {
			continue;
		}
		if (directory.filename().empty()) {
			directory = directory.parent_path();
		}
		if (!fs::is_regular_file(directory / "pack.json") && directory.parent_path().filename() != "assets") {
			continue;
		}
		const bool local
			= source && fs::equivalent(fs::u8path(*source), directory / fs::u8path(RESOURCES::FileSystem::normalizePath(scenePath).substr(1)), error);
		targets.push_back({ storage::Utf8(directory.filename()), directory, local });
	}
	std::ranges::stable_sort(targets, std::greater<>(), &LightingBakeTarget::sceneRoot);
	return targets;
}

std::string LightingBakePipeline(const Scene& scene, bool useProfile) {
	if (useProfile) {
		return profile;
	}
	auto path = scene.renderPipelineAsset.empty() ? RENDER::DriverInterface::settings.defaultPipeline : scene.renderPipelineAsset;
	if (path.starts_with("/lighting/")) {
		const auto manifest = fs::path(path).parent_path().parent_path().generic_string() + "/source.json";
		if (files().isFileExist(manifest)) {
			auto source = UTILS::FromJsonStr<BakeSource>(readAsset(manifest));
			if (source.isErr()) {
				throw std::runtime_error(source.unwrapErr().text);
			}
			path = source.unwrap().Pipeline;
		}
	}
	return path;
}

struct LightingBakeSession::State {
	LightingBakeJob settings {};
	LightingBakeResult output {};
	LightingBakeTarget target {};
	std::weak_ptr<void> lifetime {};
	uint64_t revision = 0;
	uint64_t mounts = 0;
	std::string source {};
	std::string scenePipeline {};
	std::string basePipeline {};
	std::string pipelineBytes {};
	std::string status {};
	std::string pipelinePath {};
	std::string indirectPath {};
	fs::path scratch {};
	fs::path version {};
	std::map<fs::path, fs::file_time_type> written {};
	std::vector<fs::file_time_type> images {};
	Clock::time_point started {};
	double elapsed = 0;
	bool validateOnly = false;
	bool cancelled = false;
	bool outdated = false;
	bool pipelineChanged = false;
	bool committed = false;
	bool pending = false;
	std::unique_ptr<LightingBakeProcess> process {};
	std::unique_ptr<LightingBakeApply> prepared {};
	std::unique_ptr<LightingBakeApply> indirect {};

	~State() {
		process.reset();
		clearTemporary();
		release();
	}
	void clearTemporary() noexcept {
		if (!scratch.empty()) {
			std::error_code ec;
			fs::remove_all(scratch, ec);
			if (!ec) {
				scratch.clear();
			}
		}
	}
	void release() noexcept {
		indirect.reset();
		prepared.reset();
		if (version.empty()) {
			return;
		}
		// Only remove files staged by this job. External edits and committed versions belong to the user.
		for (const auto& [path, time] : written) {
			if (committed && path.filename() != "preview.json") {
				continue;
			}
			std::error_code ec;
			if (fs::last_write_time(path, ec) != time || ec) {
				continue;
			}
			fs::remove(path, ec);
			for (auto dir = path.parent_path(); dir != version && dir != dir.root_path(); dir = dir.parent_path()) {
				if (!fs::remove(dir, ec)) {
					break;
				}
			}
		}
		if (!committed) {
			std::error_code ec;
			fs::remove(version, ec);
		}
		written.clear();
		version.clear();
	}

	bool matches(Scene& scene) const {
		if (lifetime.lock() != scene.lifetime || scene.renderPipelineAsset != scenePipeline || mounts != files().generation()) {
			return false;
		}
		if (!basePipeline.empty() && readAsset(basePipeline) != pipelineBytes) {
			return false;
		}
		for (size_t i = 0; i < settings.Images.size(); ++i) {
			if (fs::last_write_time(fs::u8path(settings.Images[i])) != images.at(i)) {
				return false;
			}
		}
		return encode(CaptureLightingBakeScene(scene)) == source;
	}

	void stage(Scene& scene) {
		output = readResult<LightingBakeResult>(scratch / "result.json");
		const auto folder = scratch / "output" / "lighting" / settings.Name;
		validateResult(folder, settings, output);
		const auto root = rootPath(settings);
		if (settings.Grid || settings.Lightmaps) {
			const auto path = "renderPipeline/" + settings.Name + ".json";
			pipelinePath = root + path;
			auto pipeline = Json::parse(storage::Read(folder / path));
			const auto& lighting = named(pipeline.at("Stages"), "Lighting");
			require(lighting.at("Material") == "/materials/render/baked/indirect.mat"
					&& named(pipeline.at("Stages"), "Geometry").at("Material") == "/materials/render/baked/geometry.mat",
				"Unexpected lighting pipeline.");
			for (const auto& entry : { "BakedLightmap", "ProbeAtlas" }) {
				const auto binding = lighting.at("Uniforms").at(entry).get<std::string>();
				require((binding == "BakedLightmap" || binding == "ProbeAtlas")
						&& named(pipeline.at("Textures"), binding).at("Path") == root + "textures/" + settings.Name + "/" + binding + ".texture",
					"Incorrect baked texture binding.");
			}
			storage::WriteTextAtomic(folder / "source.json", encode(BakeSource { basePipeline }));
			// The streamed lighting pass already writes diffuse indirect to its third MRT.
			const auto& outputs = named(pipeline.at("FrameBuffers"), lighting.at("FrameBuffer").get<std::string>()).at("Textures");
			if (outputs.size() >= 3 && outputs.at(2) == "EnvironmentDiffuse") {
				for (auto& pass : pipeline.at("Stages")) {
					if (pass.value("Name", "") == "Present" && pass.value("Material", "") == "/materials/render/portable/copy.mat") {
						pass["Uniforms"]["Scene"] = outputs.at(2);
						indirectPath = root + "preview.json";
						storage::WriteTextAtomic(folder / "preview.json", pipeline.dump());
						break;
					}
				}
			}
		}

		// A unique native version is visible to the existing VFS without remounting, which would invalidate other resource handles.
		const auto destination = storage::Child(target.directory, "lighting/" + settings.Name);
		require(!files().isValid(root), "Lighting version already exists.");
		fs::create_directories(destination.parent_path());
		require(fs::create_directory(destination), "Cannot allocate a new lighting version.");
		version = destination;
		for (const auto& file : fs::recursive_directory_iterator(folder)) {
			require(!file.is_symlink(), "Unexpected link in bake output.");
			if (file.is_directory()) {
				continue;
			}
			require(file.is_regular_file() && file.file_size() > 0, "Invalid bake output file.");
			const auto relative = storage::Utf8(file.path().lexically_relative(folder));
			const auto path = storage::Child(version, relative);
			fs::create_directories(path.parent_path());
			fs::copy_file(file.path(), path);
			written.emplace(path, fs::last_write_time(path));
			const auto native = files().getAbsolutePath(root + relative);
			require(native && fs::equivalent(path, fs::u8path(*native)), "Lighting resource not visible in this mount: " + relative);
		}
		prepared = std::make_unique<LightingBakeApply>(scene, output, pipelinePath);
		if (!indirectPath.empty()) {
			indirect = std::make_unique<LightingBakeApply>(scene, output, indirectPath);
		}
	}
};

LightingBakeSession::LightingBakeSession()
	: mState(std::make_unique<State>()) { }
LightingBakeSession::~LightingBakeSession() = default;

void LightingBakeSession::start(Scene& scene, const LightingBakeJob& job, const LightingBakeTarget& target, const fs::path& blender, bool useProfile,
	bool validateOnly, uint64_t revision) {
	require(!running(), "A bake is already running.");
	require(!ready(), "Apply or discard the current preview first.");
	const auto targets = LightingBakeTargets({});
	require(std::ranges::find(targets, target.directory, &LightingBakeTarget::directory) != targets.end(), "Select a writable mounted scene pack.");
	const auto script = scriptPath();
	auto next = std::make_unique<State>();
	next->settings = job;
	auto& options = next->settings;
	if (options.Reflections.empty()) {
		options.Images.clear();
	}
	next->started = Clock::now();
	options.Name = "bake_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
	next->target = target;
	next->revision = revision;
	next->lifetime = scene.lifetime;
	next->mounts = files().generation();
	next->scenePipeline = scene.renderPipelineAsset;
	next->validateOnly = validateOnly;
	if (options.Grid || options.Lightmaps) {
		require(!RENDER::HasCliRenderPipelineOverride(), "A command-line pipeline override prevents scene lighting changes.");
		next->basePipeline = LightingBakePipeline(scene, useProfile);
		require(!next->basePipeline.empty(), "No scene pipeline. Select the compatible deferred profile.");
		next->pipelineBytes = readAsset(next->basePipeline);
		validatePipeline(next->pipelineBytes);
	}
	else if (!options.Reflections.empty()) {
		LightingBakeApply::checkActiveReflections();
	}
	const auto scratch = fs::temp_directory_path() / ("ikigai_" + options.Name);
	require(fs::create_directory(scratch), "Cannot allocate a temporary lighting job.");
	next->scratch = scratch;
	// Verify actual write access before launching a potentially long Cycles render.
	const auto test = storage::Child(target.directory, "." + options.Name);
	require(fs::create_directory(test), "Cannot write to the selected pack.");
	fs::remove(test);
	auto snapshot = CaptureLightingBakeScene(scene, scratch);
	validateSettings(options, snapshot);
	next->source = encode(snapshot);
	for (auto& image : options.Images) {
		auto path = fs::u8path(image);
		require(path.is_absolute() && fs::is_regular_file(path), "Choose an existing absolute panorama or cube face path.");
		next->images.push_back(fs::last_write_time(path));
	}
	storage::WriteTextAtomic(scratch / "scene.json", next->source);
	storage::WriteTextAtomic(scratch / "job.json", encode(options));
	if (!next->pipelineBytes.empty()) {
		storage::WriteTextAtomic(scratch / "pipeline.json", next->pipelineBytes);
	}
	next->process = std::make_unique<LightingBakeProcess>();
	next->process->start(blender, script, scratch / "job.json", validateOnly);
	next->pending = true;
	next->status = validateOnly ? "Validating in Blender..." : "Baking in Blender...";
	mState = std::move(next);
}

void LightingBakeSession::poll(Scene* scene, uint64_t revision) {
	auto& s = *mState;
	if (!s.pending && !s.prepared) {
		return;
	}
	try {
		if (!scene || s.lifetime.lock() != scene->lifetime || files().generation() != s.mounts) {
			if (s.pending) {
				cancel();
			}
			s.outdated = true;
			s.release();
			s.status = "Lighting job invalidated by a scene or mount change.";
		}
		if (s.pending) {
			s.process->poll();
			if (s.process->running()) {
				return;
			}
			s.pending = false;
			s.elapsed = std::chrono::duration<double>(Clock::now() - s.started).count();
			if (s.cancelled) {
				if (!s.outdated) {
					s.status = "Cancelled. Scene unchanged.";
				}
			}
			else if (s.process->exitCode() != 0) {
				s.status = "Blender failed. See the job log.";
			}
			else if (!scene || !s.matches(*scene)) {
				s.outdated = true;
				s.status = "Scene inputs changed during the job. Bake again.";
			}
			else if (s.validateOnly) {
				s.status = "Validation passed. Scene unchanged.";
			}
			else {
				s.stage(*scene);
				s.status = "Preview ready. Apply to record a scene edit.";
				s.revision = revision;
			}
			s.clearTemporary();
		}
		const bool pipelineChanged = scene && s.scenePipeline != scene->renderPipelineAsset;
		if (s.prepared && scene && (s.revision != revision || s.pipelineChanged != pipelineChanged)) {
			s.revision = revision;
			s.pipelineChanged = pipelineChanged;
			s.outdated = !s.matches(*scene);
			s.status = s.outdated ? "Out of date. Revert this result and bake again." : "Preview ready.";
		}
	} catch (const std::exception& error) {
		cancel();
		if (!s.pending) {
			s.clearTemporary();
		}
		s.release();
		s.status = error.what();
	}
}
void LightingBakeSession::cancel() {
	if (running() && !mState->cancelled) {
		mState->process->cancel();
		mState->cancelled = true;
		mState->status = "Cancelling Blender...";
	}
}
void LightingBakeSession::discard() {
	if (running()) {
		cancel();
		return;
	}
	mState = std::make_unique<State>();
}
void LightingBakeSession::commit(Scene& scene, CommandHistory& history) {
	auto& s = *mState;
	require(s.prepared && !s.outdated && !s.committed, "No current bake is ready.");
	if (!s.matches(scene)) {
		s.outdated = true;
		s.status = "Lighting inputs changed. Revert and bake again.";
		throw std::runtime_error(s.status);
	}
	for (const auto& [path, time] : s.written) {
		require(fs::last_write_time(path) == time, "A generated lighting file changed before Apply.");
	}
	s.prepared->commit(history);
	s.committed = true;
	s.release();
	s.status = "Applied. Save the scene to persist the new lighting.";
}
void LightingBakeSession::preview(Scene& scene, LightingPreview mode) {
	auto& s = *mState;
	if (!s.prepared || s.outdated || mode == LightingPreview::Original) {
		return;
	}
	if (mode == LightingPreview::Indirect) {
		require(bool(s.indirect), "The current pipeline does not expose a diffuse output for inspection.");
		s.indirect->preview(scene, s.indirectPath);
	}
	else {
		s.prepared->preview(scene, s.pipelinePath);
	}
}
void LightingBakeSession::restore() noexcept {
	if (mState->prepared) {
		mState->prepared->restore();
	}
	if (mState->indirect) {
		mState->indirect->restore();
	}
}
bool LightingBakeSession::running() const {
	return mState->pending;
}
bool LightingBakeSession::ready() const {
	return bool(mState->prepared);
}
bool LightingBakeSession::hasIndirectPreview() const {
	return bool(mState->indirect);
}
bool LightingBakeSession::stale() const {
	return mState->outdated;
}
double LightingBakeSession::seconds() const {
	return running() ? std::chrono::duration<double>(Clock::now() - mState->started).count() : mState->elapsed;
}
const std::string& LightingBakeSession::status() const {
	return mState->status;
}
const std::string& LightingBakeSession::log() const {
	static const std::string empty;
	return mState->process ? mState->process->output() : empty;
}
const LightingBakeResult& LightingBakeSession::result() const {
	return mState->output;
}
const LightingBakeJob& LightingBakeSession::job() const {
	return mState->settings;
}
std::string LightingBakeSession::pipeline() const {
	return mState->pipelinePath;
}
std::string LightingBakeSession::texture(const std::string& name) const {
	return rootPath(job()) + "textures/" + job().Name + "/" + name + ".texture";
}
}
#endif
