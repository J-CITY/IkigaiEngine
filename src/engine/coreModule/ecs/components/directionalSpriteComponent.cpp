#include "directionalSpriteComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/object.h"
#include "coreModule/ecs/surface/foliageImpostor.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/textureManager.h"
#include "utilsModule/log/logger.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <unordered_map>

namespace IKIGAI::ECS {
namespace {
	constexpr float radians = std::numbers::pi_v<float> / 180.f;
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<DirectionalSpriteComponent>();
	using FileMap = std::map<std::string, std::string>;
	struct View {
		float yaw {};
		float elevation {};
		int ring {};
		int direction {};
		std::vector<float> pivot {};
		template <class C> static void serde(C& context, View& value) {
			serde::serde_struct(context, value)
				.field(&View::yaw, "yaw")
				.field(&View::elevation, "elevation")
				.field(&View::ring, "ring")
				.field(&View::direction, "direction")
				.field(&View::pivot, "pivot");
		}
	};
	struct Page {
		std::string image {};
		std::string albedo {};
		std::string normal {};
		std::string orm {};
		std::string selfShadow {};
		int width {};
		int height {};
		template <class C> static void serde(C& context, Page& value) {
			serde::serde_struct(context, value)
				.field(&Page::image, "image")
				.field(&Page::width, "width")
				.field(&Page::height, "height")
				.field(&Page::albedo, "albedo", serde::attribute::default_ { std::string {} })
				.field(&Page::normal, "normal", serde::attribute::default_ { std::string {} })
				.field(&Page::selfShadow, "selfShadow", serde::attribute::default_ { std::string {} })
				.field(&Page::orm, "orm", serde::attribute::default_ { std::string {} });
		}
	};
	struct Frame {
		std::string name {};
		std::string clip {};
		int view {};
		int frame {};
		double duration {};
		std::string image {};
		std::vector<int> offset {};
		std::vector<int> rect {};
		template <class C> static void serde(C& context, Frame& value) {
			serde::serde_struct(context, value)
				.field(&Frame::name, "name")
				.field(&Frame::clip, "clip")
				.field(&Frame::view, "view")
				.field(&Frame::frame, "frame")
				.field(&Frame::duration, "duration")
				.field(&Frame::image, "image")
				.field(&Frame::offset, "offset")
				.field(&Frame::rect, "rect");
		}
	};
	struct Manifest {
		int version {};
		std::string format {};
		std::vector<int> size {};
		std::vector<View> views {};
		std::string mode {};
		double turnFps {};
		float worldWidth = 0;
		std::vector<Frame> frames {};
		std::vector<Page> pages {};
		std::string generator {};
		std::string viewTable {};
		FileMap files {};
		std::vector<int> grid {};
		template <class C> static void serde(C& context, Manifest& value) {
			serde::serde_struct(context, value)
				.field(&Manifest::worldWidth, "worldWidth", serde::attribute::default_ { 0.0f })
				.field(&Manifest::version, "version")
				.field(&Manifest::format, "format")
				.field(&Manifest::size, "size")
				.field(&Manifest::views, "views")
				.field(&Manifest::mode, "mode")
				.field(&Manifest::turnFps, "turnFps")
				.field(&Manifest::frames, "frames")
				.field(&Manifest::pages, "pages")
				.field(&Manifest::generator, "generator")
				.field(&Manifest::viewTable, "viewTable", serde::attribute::default_ { std::string {} })
				.field(&Manifest::files, "files")
				.field(&Manifest::grid, "grid", serde::attribute::default_ { std::vector<int> {} });
		}
	};
	void require(bool condition, const std::string& message) {
		if (!condition) {
			throw std::runtime_error(message);
		}
	}
	struct Timeline {
		std::vector<double> ends;
		std::vector<DirectionalSpriteFrame> frames;
	};
	using Clip = std::vector<Timeline>;
	constexpr float turn = 2.f * std::numbers::pi_v<float>;
	float wrapYaw(float angle) {
		const float wrapped = std::fmod(angle, turn);
		return wrapped < 0.f ? wrapped + turn : wrapped;
	}
	size_t frameIndex(const Timeline& track, double time) {
		const double length = track.ends.back();
		const double phase = std::fmod(time, length);
		const auto it = std::upper_bound(track.ends.begin(), track.ends.end(), phase < 0 ? phase + length : phase);
		return it == track.ends.end() ? 0 : size_t(it - track.ends.begin());
	}
}
struct DirectionalSpriteData {
	bool hasOrm = false;
	std::string viewTable {};
	bool staticCapture = false;
	float unitsPerPixel = 0;
	// Angles need not be uniformly spaced or ordered in the manifest.
	std::map<float, std::map<float, size_t>> rings;
	std::vector<MATH::Vector3f> directions;
	std::unordered_map<std::string, size_t> names;
	std::vector<Clip> clips;
};

namespace {
	std::shared_ptr<const DirectionalSpriteData> load(const std::string& path) {
		auto& fs = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
		auto file = fs.getFile(path);
		require(bool(file), "cannot open manifest");
		const auto source = DATA::readDescriptor<Manifest>(nlohmann::json::parse(file->readStr()));
		require(source.version == 1 && (source.format == "ikigai" || source.format == "grid"), "expected Sprite Baker v1 ikigai or grid export");
		require(source.size.size() == 2 && source.size[0] > 0 && source.size[1] > 0 && !source.views.empty() && !source.frames.empty(),
			"missing size, views or frames");
		auto data = std::make_shared<DirectionalSpriteData>();
		data->staticCapture = source.mode == "static";
		data->unitsPerPixel = source.worldWidth / source.size[0];
		require(!source.pages.empty(), "missing atlas pages");
		data->hasOrm = !source.pages.front().orm.empty();
		for (const auto& view : source.views) {
			require(view.pivot.size() == 2 && std::isfinite(view.pivot[0]) && std::isfinite(view.pivot[1]) && std::isfinite(view.yaw)
					&& std::abs(view.elevation) <= 90,
				"invalid view");
			const float yaw = view.yaw * radians;
			const float elevation = view.elevation * radians;
			data->rings[elevation].try_emplace(wrapYaw(yaw), data->directions.size());
			data->directions.emplace_back(std::sin(yaw) * std::cos(elevation), std::sin(elevation), std::cos(yaw) * std::cos(elevation));
		}
		auto& loader = RESOURCES::ServiceManager::Get<RESOURCES::TextureLoader>();
		struct Textures {
			std::shared_ptr<RENDER::TextureInterface> color;
			std::shared_ptr<RENDER::TextureInterface> normal;
			std::shared_ptr<RENDER::TextureInterface> orm;
			std::shared_ptr<RENDER::TextureInterface> selfShadow;
		};
		std::unordered_map<std::string, Textures> textures;
		const auto folder = path.substr(0, path.find_last_of('/') + 1);
		if (!source.viewTable.empty()) {
			require(source.viewTable.find_first_of("/\\:") == std::string::npos && source.pages.size() == 1, "invalid GPU view table");
			data->viewTable = folder + source.viewTable;
		}
		for (const auto& page : source.pages) {
			require(
				!page.image.empty() && page.image.find_first_of("/\\:") == std::string::npos && page.width > 0 && page.height > 0, "invalid page");
			require(page.albedo.empty() == page.normal.empty(), "albedo and normal must be supplied together");
			require(page.normal.empty() == source.pages.front().normal.empty(), "inconsistent surface maps across pages");
			require(page.orm.empty() || !page.normal.empty(), "ORM requires albedo and normal");
			require(!page.orm.empty() == data->hasOrm, "inconsistent ORM maps across pages");
			auto readPage = [&](const std::string& filename) {
				require(filename.find_first_of("/\\:") == std::string::npos, "invalid texture name");
				const auto image = folder + filename;
				require(fs.isFileExist(image), "missing texture " + image);
				auto texture = loader.createFromFile(image, data->staticCapture && data->unitsPerPixel > 0);
				require(texture && texture->getWidth() == size_t(page.width) && texture->getHeight() == size_t(page.height),
					"texture size mismatch " + image);
				return texture;
			};
			Textures maps;
			maps.color = readPage(page.albedo.empty() ? page.image : page.albedo);
			if (!page.normal.empty()) {
				maps.normal = readPage(page.normal);
			}
			require(page.selfShadow.empty() == source.pages.front().selfShadow.empty(), "inconsistent visibility pages");
			if (!page.selfShadow.empty()) {
				require(!page.normal.empty(), "visibility requires surface maps");
				maps.selfShadow = readPage(page.selfShadow);
			}
			if (!page.orm.empty()) {
				maps.orm = readPage(page.orm);
			}
			require(textures.emplace(page.image, std::move(maps)).second, "duplicate page");
		}
		for (const auto& frame : source.frames) {
			require(!frame.clip.empty() && size_t(frame.view) < source.views.size() && frame.duration > 0 && std::isfinite(frame.duration),
				"invalid clip, view or duration");
			require(textures.contains(frame.image) && frame.rect.size() == 4 && frame.offset.size() == 2, "invalid frame region");
			const auto& maps = textures.at(frame.image);
			const auto& texture = maps.color;
			const int width = int(texture->getWidth());
			const int height = int(texture->getHeight());
			for (int axis = 0; axis < 2; ++axis) {
				const int extent = frame.rect[axis + 2];
				require(extent > 0 && frame.rect[axis] >= 0 && frame.rect[axis] <= (axis ? height : width) - extent && frame.offset[axis] >= 0
						&& frame.offset[axis] <= source.size[axis] - extent,
					"frame outside page or source canvas");
			}
			auto [entry, added] = data->names.emplace(frame.clip, data->clips.size());
			if (added) {
				data->clips.emplace_back(source.views.size());
			}
			auto& track = data->clips[entry->second][frame.view];
			const auto& pivot = source.views[frame.view].pivot;
			const auto& rect = frame.rect;
			track.ends.push_back((track.ends.empty() ? 0. : track.ends.back()) + frame.duration);
			// The baker uses top-left pixels. World up and texture V both increase upwards.
			track.frames.push_back(
				{ texture, maps.normal, maps.orm, frame.offset[0] - pivot[0], pivot[1] - frame.offset[1], float(rect[2]), float(rect[3]),
				float(rect[0]) / width, 1.f - float(rect[1]) / height, float(rect[2]) / width, -float(rect[3]) / height, maps.selfShadow });
		}
		for (const auto& clip : data->clips) {
			for (const auto& track : clip) {
				require(!track.ends.empty() && track.ends == clip.front().ends && std::isfinite(track.ends.back()),
					"every view must have the same clip timing");
			}
		}
		return data;
	}

	// Actors share immutable timelines while any instance is alive. Keep the
	// playback clock, world scale and heading correction on each actor.
	std::shared_ptr<const DirectionalSpriteData> sharedData(const std::string& path) {
		static std::mutex mutex;
		static std::unordered_map<std::string, std::weak_ptr<const DirectionalSpriteData>> cache;
		{
			std::lock_guard lock(mutex);
			if (auto found = cache.find(path); found != cache.end()) {
				if (auto data = found->second.lock()) {
					return data;
				}
			}
		}
		auto data = load(path);
		std::lock_guard lock(mutex);
		std::erase_if(cache, [](const auto& entry) { return entry.second.expired(); });
		cache[path] = data;
		return data;
	}
}
std::shared_ptr<FoliageImpostor> loadFoliageImpostor(const std::string& manifest, const MATH::Vector3f& center) {
	auto data = sharedData(manifest);
	require(data->staticCapture && data->clips.size() == 1 && data->unitsPerPixel > 0 && std::isfinite(data->unitsPerPixel),
		"Expected a static Sprite Baker atlas with worldWidth: " + manifest);
	auto atlas = std::make_shared<FoliageImpostor>();
	for (const auto& [elevation, ring] : data->rings) {
		for (const auto& [yaw, index] : ring) {
			const auto& frames = data->clips.front()[index].frames;
			require(frames.size() == 1 && frames.front().normal, "Foliage impostors require one albedo/normal pair per view: " + manifest);
			atlas->addView(yaw, elevation, data->unitsPerPixel, frames.front());
		}
	}
	if (!data->viewTable.empty()) {
		auto table = RESOURCES::ServiceManager::Get<RESOURCES::TextureLoader>().createFromFile(data->viewTable, false);
		require(table && table->getHeight() == data->rings.size() && table->getWidth() == 2 + 8 * data->rings.begin()->second.size(),
			"invalid GPU view table size");
		atlas->buildGpuView(table, center);
	}
	return atlas;
}
DirectionalSpriteComponent::DirectionalSpriteComponent(UTILS::Ref<ECS::Object> owner)
	: DirectionalSpriteComponent(owner, Descriptor {}) { }
DirectionalSpriteComponent::DirectionalSpriteComponent(UTILS::Ref<ECS::Object> owner, const Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(descriptor) {
	__NAME__ = "DirectionalSpriteComponent";
	mSettings.Type = GetType<DirectionalSpriteComponent>();
	if (mSettings.Manifest.empty()) {
		return;
	}
	try {
		require(std::isfinite(mSettings.PixelsPerUnit) && mSettings.PixelsPerUnit > 0 && std::isfinite(mSettings.YawOffset), "invalid scale or yaw");
		mData = sharedData(mSettings.Manifest);
		if (!descriptor.ShadowModel.empty()) {
			shadowModel = RESOURCES::ServiceManager::Get<RESOURCES::ModelLoader>().loadResource(descriptor.ShadowModel,
				descriptor.ShadowModel.ends_with(".model") ? RESOURCES::ELoadingType::RESOURCE : RESOURCES::ELoadingType::FILE);
			require(bool(shadowModel), "Cannot load shadow model: " + descriptor.ShadowModel);
			shadowMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(ImpostorShadowMaterial);
			require(bool(shadowMaterial), "Cannot load impostor shadow material");
		}
	} catch (const std::exception& e) {
		LOG_ERROR << "Directional sprite " << mSettings.Manifest << ": " << e.what();
	}
}
DirectionalSpriteComponent::Descriptor DirectionalSpriteComponent::getDescriptor() const {
	return mSettings;
}
std::optional<size_t> DirectionalSpriteComponent::findClip(const std::string& name) const {
	if (!mData) {
		return {};
	}
	if (name.empty()) {
		return 0;
	}
	auto found = mData->names.find(name);
	if (found == mData->names.end()) {
		return {};
	}
	return found->second;
}
double DirectionalSpriteComponent::duration(size_t clip) const {
	return mData && clip < mData->clips.size() ? mData->clips[clip].front().ends.back() : 0.;
}
float DirectionalSpriteComponent::modelYaw(float heading) const {
	return heading - mSettings.YawOffset * radians;
}
bool DirectionalSpriteComponent::hasOrm() const {
	return mData && mData->hasOrm;
}
const DirectionalSpriteFrame* DirectionalSpriteComponent::sample(size_t clip, double time, float yaw, float elevation) const {
	if (!mData || clip >= mData->clips.size() || !std::isfinite(time)) {
		return nullptr;
	}
	yaw += mSettings.YawOffset * radians;
	const MATH::Vector3f direction { std::sin(yaw) * std::cos(elevation), std::sin(elevation), std::cos(yaw) * std::cos(elevation) };
	size_t nearest = 0;
	float best = -2.f;
	for (size_t i = 0; i < mData->directions.size(); ++i) {
		const float score = MATH::Vector3f::Dot(direction, mData->directions[i]);
		if (score > best) {
			best = score;
			nearest = i;
		}
	}
	const auto& track = mData->clips[clip][nearest];
	return &track.frames[frameIndex(track, time)];
}
DirectionalSpriteSample DirectionalSpriteComponent::sampleViews(size_t clip, double time, float yaw, float elevation) const {
	if (!blendViews()) {
		return { sample(clip, time, yaw, elevation) };
	}
	if (!mData || clip >= mData->clips.size() || !std::isfinite(time) || !std::isfinite(yaw) || !std::isfinite(elevation)) {
		return {};
	}
	const auto& rings = mData->rings;
	auto ring = rings.lower_bound(elevation);
	if (ring != rings.begin() && (ring == rings.end() || elevation - std::prev(ring)->first <= ring->first - elevation)) {
		--ring;
	}
	const auto& views = ring->second;
	const float angle = wrapYaw(yaw + mSettings.YawOffset * radians);
	auto next = views.upper_bound(angle);
	if (next == views.end()) {
		next = views.begin();
	}
	const auto previous = std::prev(next == views.begin() ? views.end() : next);
	const auto& tracks = mData->clips[clip];
	// Every view shares the validated timeline. Sample the same pose on both sides.
	const size_t index = frameIndex(tracks.front(), time);
	const auto* first = &tracks[previous->second].frames[index];
	if (previous == next) {
		return { first };
	}
	const float weight = wrapYaw(angle - previous->first) / wrapYaw(next->first - previous->first);
	const auto* second = &tracks[next->second].frames[index];
	if (weight <= 0.00001f) {
		return { first };
	}
	if (weight >= 0.99999f) {
		return { second };
	}
	return { first, second, weight };
}
}
