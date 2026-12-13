#include "spineDrawable.h"

#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/render.h"
#include "utilsModule/serviceManager.h"
#include <map>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <mutex>
#include <utility>

using namespace IKIGAI;
using namespace spine;
using namespace IKIGAI::RENDER::SPINE;

#ifndef SPINE_MESH_VERTEX_COUNT_MAX
#define SPINE_MESH_VERTEX_COUNT_MAX 1000
#endif

SpineBlendMode blend_normal = SpineBlendMode(RENDER::BlendMode::SRC_ALPHA, RENDER::BlendMode::ONE_MINUS_SRC_ALPHA);
SpineBlendMode blend_additive = SpineBlendMode(RENDER::BlendMode::SRC_ALPHA, RENDER::BlendMode::ONE);
SpineBlendMode blend_multiply = SpineBlendMode(RENDER::BlendMode::DST_COLOR, RENDER::BlendMode::ONE_MINUS_SRC_ALPHA);
SpineBlendMode blend_screen = SpineBlendMode(RENDER::BlendMode::ONE, RENDER::BlendMode::ONE_MINUS_SRC_COLOR);

SpineBlendMode blend_normalPma = SpineBlendMode(RENDER::BlendMode::ONE, RENDER::BlendMode::ONE_MINUS_SRC_ALPHA);
SpineBlendMode blend_additivePma = SpineBlendMode(RENDER::BlendMode::ONE, RENDER::BlendMode::ONE);
SpineBlendMode blend_multiplyPma = SpineBlendMode(RENDER::BlendMode::DST_COLOR, RENDER::BlendMode::ONE_MINUS_SRC_ALPHA);
SpineBlendMode blend_screenPma = SpineBlendMode(RENDER::BlendMode::ONE, RENDER::BlendMode::ONE_MINUS_SRC_COLOR);

spine::SkeletonData* SpineController::spineReadSkeletonJsonData(const spine::String& filename, spine::Atlas* atlas, float scale) {
	spine::SkeletonJson json(atlas);
	json.setScale(scale);
	auto skeletonData = json.readSkeletonDataFile(filename);
	if (!skeletonData) {
		// LOG_ERROR("readSkeletonDataFile failed: %s\n", json.getError().buffer());
		return nullptr;
	}
	return skeletonData;
}

SpineController::SpineController(const std::string& pathSkel, const std::string& pathAtlas, float scale)
	: path(pathSkel) {
	create(pathSkel, pathAtlas, scale);
}

SpineController::~SpineController() {
	spineDestroy();
}

void SpineController::setSkin(const std::string& name) {
	spine::Skeleton* skeleton = _drawable->getSkeleton();
	skeleton->setSkin(name.c_str());
	skeleton->updateWorldTransform(spine::Physics_Update);
	currentSkin = name;
}
bool SpineController::setAnimation(const std::string& name, bool loop, int trackIndex,
	std::function<void(AnimationState* state, EventType type, TrackEntry* entry, Event* event)> cb) {

	if (!_drawable) {
		return false;
	}
	spine::Animation* animation = _skeletonData->findAnimation(name.c_str());
	if (animation == nullptr) {
		// LOG_ERROR("Failed to find animation: %s", animationName);
		return false;
	}
	auto entry = _drawable->getState()->setAnimation(trackIndex, animation, loop);
	if (entry) {
		entry->setListener(cb);
	}
	currentAnimation = name;
	isPlaying = true;
	return true;
}

bool SpineController::setMixForAnimations(const std::string& name1, const std::string& name2, float mix) {
	spine::Animation* animation1 = _skeletonData->findAnimation(name1.c_str());
	if (animation1 == nullptr) {
		// LOG_ERROR("Failed to find animation: %s", animationName);
		return false;
	}
	spine::Animation* animation2 = _skeletonData->findAnimation(name2.c_str());
	if (animation2 == nullptr) {
		// LOG_ERROR("Failed to find animation: %s", animationName);
		return false;
	}

	_drawable->getState()->getData()->setMix(name1.c_str(), name2.c_str(), mix);
	return true;
}
void SpineController::setDefaultMix(float mix) {
	_drawable->getState()->getData()->setDefaultMix(mix);
}

bool SpineController::hasAnimation(const std::string& name) {
	if (!_skeletonData) {
		return false;
	}
	spine::Animation* animation = _skeletonData->findAnimation(name.c_str());
	if (animation == nullptr) {
		return false;
	}
	return true;
}

float SpineController::getAnimationDuration(const std::string& name) const {
	spine::Animation* animation = _skeletonData->findAnimation(name.c_str());
	if (animation == nullptr) {
		return 0.0f;
	}
	return animation->getDuration();
}

void SpineController::setPos(float x, float y) {
	spine::Skeleton* skeleton = _drawable->getSkeleton();
	skeleton->setPosition(x, y);
	skeleton->updateWorldTransform(spine::Physics_Update);
}

void SpineController::setPMA(bool use) {
	_drawable->setUsePremultipliedAlpha(use);
}

void SpineController::setTimeScale(float scale) {
	timeScale = scale;
	_drawable->setTimeScale(timeScale);
}

bool SpineController::create(const std::string& pathSkel, const std::string& pathAtlas, float scale) {
	if (pathSkel.empty() || pathAtlas.empty()) {
		return false;
	}
	auto textureLoader = std::make_unique<SpineTextureLoader>();
	auto atlas = std::make_unique<spine::Atlas>(pathAtlas.c_str(), textureLoader.get());
	if (atlas->getPages().size() == 0) {
		// LOG_ERROR("Failed to load atlas");
		return false;
	}

	std::unique_ptr<spine::SkeletonData> skeletonData(spineReadSkeletonJsonData(pathSkel.c_str(), atlas.get(), scale));
	if (!skeletonData) {
		return false;
	}

	auto drawable = std::make_unique<SkeletonDrawable>(skeletonData.get());
	drawable->setTimeScale(timeScale);
	drawable->setUsePremultipliedAlpha(true);

	spine::Skeleton* skeleton = drawable->getSkeleton();
	skeleton->setPosition(0.0f, 0.0f);
	skeleton->setSkin("default");
	skeleton->updateWorldTransform(spine::Physics_Update);

	spineDestroy();
	_textureLoader = textureLoader.release();
	_atlas = atlas.release();
	_skeletonData = skeletonData.release();
	_drawable = drawable.release();
	return true;
}

void SpineController::spineDraw(float dt) {
	if (_drawable) {
		_drawable->update(dt);
		_drawable->draw();
	}
}

void SpineController::spineDestroy() {
	delete std::exchange(_drawable, nullptr);
	delete std::exchange(_skeletonData, nullptr);
	delete std::exchange(_atlas, nullptr);
	delete std::exchange(_textureLoader, nullptr);
	isPlaying = false;
}

void SpineController::stop() {
	_drawable->getState()->clearTracks();
	isPlaying = false;
}

void SpineController::update(float dt) {
	if (!isPlaying) {
		return;
	}
	if (_drawable) {
		_drawable->update(dt);
	}
}

SkeletonDrawable::SkeletonDrawable(spine::SkeletonData* skeletonData, spine::AnimationStateData* stateData)
	: timeScale(1)
	, vertexArray()
	, _blendMode(blend_normal)
	, worldVertices()
	, clipper() {
	// vertexArray.reserve(skeletonData->getBones().size() * 4, SpineVertex());

	spine::Bone::setYDown(true);
	worldVertices.ensureCapacity(SPINE_MESH_VERTEX_COUNT_MAX);
	skeleton = new (__FILE__, __LINE__) spine::Skeleton(skeletonData);
	tempUvs.ensureCapacity(16);
	tempColors.ensureCapacity(16);

	ownsAnimationStateData = stateData == 0;
	if (ownsAnimationStateData)
		stateData = new (__FILE__, __LINE__) AnimationStateData(skeletonData);

	state = new (__FILE__, __LINE__) AnimationState(stateData);

	quadIndices.add(0);
	quadIndices.add(1);
	quadIndices.add(2);
	quadIndices.add(2);
	quadIndices.add(3);
	quadIndices.add(0);
}

SkeletonDrawable::~SkeletonDrawable() {
	vertexArray.clear();
	if (ownsAnimationStateData)
		delete state->getData();
	delete state;
	delete skeleton;
}

void SkeletonDrawable::update(float deltaTime) {
	// skeleton->update(deltaTime);
	state->update(deltaTime * timeScale);
	state->apply(*skeleton);
	skeleton->updateWorldTransform(spine::Physics_Update);
}

namespace {
struct ImageRect {
	float left = 0.f;
	float bottom = 0.f;
	float right = 0.f;
	float top = 0.f;
};
ImageRect imageRect(RegionAttachment& image) {
	// Undo the baked bone rotation. All trimmed images now share a plane
	// centered on the joint, even when their atlas rectangles differ.
	const float angle = -image.getRotation() * std::numbers::pi_v<float> / 180.f;
	const float c = std::cos(angle), s = std::sin(angle);
	const auto& p = image.getOffset();
	return { c * p[0] - s * p[1], s * p[0] + c * p[1], c * p[4] - s * p[5], s * p[4] + c * p[5] };
}
struct ImagePlane {
	float x, y, a, b, c, d;
	ImagePlane(Bone& bone, float angle) {
		const float t = -angle * std::numbers::pi_v<float> / 180.f;
		const float co = std::cos(t), si = std::sin(t);
		x = bone.getWorldX();
		y = bone.getWorldY();
		a = bone.getA() * co + bone.getB() * si;
		b = bone.getB() * co - bone.getA() * si;
		c = bone.getC() * co + bone.getD() * si;
		d = bone.getD() * co - bone.getC() * si;
	}
	void transform(const float* input, float* output) const {
		for (int i = 0; i < 8; i += 2) {
			output[i] = x + a * input[i] + b * input[i + 1];
			output[i + 1] = y + c * input[i] + d * input[i + 1];
		}
	}
};
}
void ProjectionBlend::corners(Slot& slot, int image, float* output) const {
	auto r = imageRect(*images[image].attachment);
	const float points[] = { r.left, r.bottom, r.left, r.top, r.right, r.top, r.right, r.bottom };
	ImagePlane(slot.getBone(), angle).transform(points, output);
}
void SkeletonDrawable::drawProjection(Slot& slot, const ProjectionBlend& blend, SpineVertex color) {
	// Split the union at trim edges. A cell has a constant set of contributing
	// images, so the shader never samples a neighboring packed region. Slots
	// sharing pages can still batch without per-slot uniforms.
	ImagePlane plane(slot.getBone(), blend.angle);
	std::array<ImageRect, 4> rects {};
	std::array<float, 8> xs {}, ys {};
	for (int i = 0; i < blend.count; ++i) {
		auto& image = *blend.images[i].attachment;
		auto r = imageRect(image);
		rects[i] = r;
		xs[2 * i] = r.left;
		xs[2 * i + 1] = r.right;
		ys[2 * i] = r.bottom;
		ys[2 * i + 1] = r.top;
		auto* page = static_cast<AtlasRegion*>(image.getRegion())->page;
		auto* texture = static_cast<RENDER::TextureInterface*>(page->texture);
		if (i == 0) {
			_states.texture = texture;
		}
		else {
			_states.otherPages[i - 1] = texture;
		}
		if (i < 3) {
			color.weights[i] = blend.images[i].weight;
		}
	}
	auto sortEdges = [&](auto& edges) {
		auto end = edges.begin() + 2 * blend.count;
		std::sort(edges.begin(), end);
		return std::unique(edges.begin(), end) - edges.begin();
	};
	const auto nx = sortEdges(xs), ny = sortEdges(ys);
	for (int ix = 1; ix < nx; ++ix) {
		for (int iy = 1; iy < ny; ++iy) {
			float l = xs[ix - 1], r = xs[ix], b = ys[iy - 1], t = ys[iy];
			unsigned mask = 0;
			for (int i = 0; i < blend.count; ++i) {
				const auto& box = rects[i];
				if (l >= box.left && r <= box.right && b >= box.bottom && t <= box.top) {
					mask |= 1u << i;
				}
			}
			if (!mask) {
				continue;
			}
			float local[] = { r, b, l, b, l, t, r, t };
			float world[8] {};
			plane.transform(local, world);
			const float* points = world;
			const float* coordinates = local;
			const unsigned short* indices = quadIndices.buffer();
			size_t count = quadIndices.size();
			if (clipper.isClipping()) {
				clipper.clipTriangles(world, quadIndices.buffer(), quadIndices.size(), local, 2);
				points = clipper.getClippedVertices().buffer();
				coordinates = clipper.getClippedUVs().buffer();
				indices = clipper.getClippedTriangles().buffer();
				count = clipper.getClippedTriangles().size();
			}
			for (size_t k = 0; k < count; ++k) {
				int index = 2 * indices[k];
				auto v = color;
				v.x = points[index];
				v.y = points[index + 1];
				v.u = -1.f;
				v.otherU.fill(-1.f);
				for (int i = 0; i < blend.count; ++i) {
					if (!(mask & (1u << i))) {
						continue;
					}
					auto& box = rects[i];
					const float fx = (coordinates[index] - box.left) / (box.right - box.left);
					const float fy = (coordinates[index + 1] - box.bottom) / (box.top - box.bottom);
					// Spine orders UVs bottom right, bottom left, top left, top right.
					const auto& uv = blend.images[i].attachment->getUVs();
					const float u = uv[2] + fx * (uv[0] - uv[2]) + fy * (uv[4] - uv[2]);
					const float w = 1.f - (uv[3] + fx * (uv[1] - uv[3]) + fy * (uv[5] - uv[3]));
					if (i == 0) {
						v.u = u;
						v.v = w;
					}
					else {
						v.otherU[i - 1] = u;
						v.otherV[i - 1] = w;
					}
				}
				vertexArray.push_back(v);
			}
		}
	}
	drawOpengl();
	vertexArray.clear();
}

void SkeletonDrawable::draw() {
	vertexArray.clear();

	// Early out if skeleton is invisible
	if (skeleton->getColor().a == 0) {
		return;
	}

	SpineVertex vertex;
	RENDER::TextureInterface* texture = nullptr;
	for (unsigned i = 0; i < skeleton->getSlots().size(); ++i) {
		Slot& slot = *skeleton->getDrawOrder()[i];
		Attachment* attachment = slot.getAttachment();
		if (!attachment)
			continue;

		// Early out if the slot color is 0 or the bone is not active
		if (slot.getColor().a == 0 || !slot.getBone().isActive()) {
			clipper.clipEnd(slot);
			continue;
		}

		Vector<float>* vertices = &worldVertices;
		int verticesCount = 0;
		Vector<float>* uvs = nullptr;
		Vector<unsigned short>* indices = nullptr;
		int indicesCount = 0;
		spine::Color* attachmentColor;

		if (attachment->getRTTI().isExactly(RegionAttachment::rtti)) {
			auto* regionAttachment = (RegionAttachment*)attachment;
			attachmentColor = &regionAttachment->getColor();

			// Early out if the slot color is 0
			if (attachmentColor->a == 0) {
				clipper.clipEnd(slot);
				continue;
			}

			worldVertices.setSize(8, 0);
			regionAttachment->computeWorldVertices(slot, worldVertices, 0, 2);
			verticesCount = 4;
			uvs = &regionAttachment->getUVs();
			indices = &quadIndices;
			indicesCount = 6;
			texture = (RENDER::TextureInterface*)((AtlasRegion*)regionAttachment->getRegion())->page->texture;
		}
		else if (attachment->getRTTI().isExactly(MeshAttachment::rtti)) {
			auto* mesh = (MeshAttachment*)attachment;
			attachmentColor = &mesh->getColor();

			// Early out if the slot color is 0
			if (attachmentColor->a == 0) {
				clipper.clipEnd(slot);
				continue;
			}

			worldVertices.setSize(mesh->getWorldVerticesLength(), 0);
			texture = (RENDER::TextureInterface*)((AtlasRegion*)mesh->getRegion())->page->texture;
			mesh->computeWorldVertices(slot, 0, mesh->getWorldVerticesLength(), worldVertices, 0, 2);
			verticesCount = mesh->getWorldVerticesLength() >> 1;
			uvs = &mesh->getUVs();
			indices = &mesh->getTriangles();
			indicesCount = mesh->getTriangles().size();
		}
		else if (attachment->getRTTI().isExactly(ClippingAttachment::rtti)) {
			auto* clip = (ClippingAttachment*)slot.getAttachment();
			clipper.clipStart(slot, clip);
			continue;
		}
		else
			continue;

		float r = skeleton->getColor().r * slot.getColor().r * attachmentColor->r;
		float g = skeleton->getColor().g * slot.getColor().g * attachmentColor->g;
		float b = skeleton->getColor().b * slot.getColor().b * attachmentColor->b;
		float a = skeleton->getColor().a * slot.getColor().a * attachmentColor->a;
		vertex.r = r;
		vertex.g = g;
		vertex.b = b;
		vertex.a = a;

		spine::Color light;
		light.r = r;
		light.g = g;
		light.b = b;
		light.a = a;

		if (!usePremultipliedAlpha) {
			switch (slot.getData().getBlendMode()) {
			case BlendMode_Normal:
				_blendMode = blend_normal;
				break;
			case BlendMode_Additive:
				_blendMode = blend_additive;
				break;
			case BlendMode_Multiply:
				_blendMode = blend_multiply;
				break;
			case BlendMode_Screen:
				_blendMode = blend_screen;
				break;
			default:
				_blendMode = blend_normal;
			}
		}
		else {
			switch (slot.getData().getBlendMode()) {
			case BlendMode_Normal:
				_blendMode = blend_normalPma;
				break;
			case BlendMode_Additive:
				_blendMode = blend_additivePma;
				break;
			case BlendMode_Multiply:
				_blendMode = blend_multiplyPma;
				break;
			case BlendMode_Screen:
				_blendMode = blend_screenPma;
				break;
			default:
				_blendMode = blend_normalPma;
			}
		}

		_states.texture = texture;
		_states.blendSrc = _blendMode.src;
		_states.blendDst = _blendMode.dst;
		_states.otherPages = {};
		const auto slotIndex = slot.getData().getIndex();
		if (slotIndex < projections.size() && projections[slotIndex].count > 1) {
			drawProjection(slot, projections[slotIndex], vertex);
			clipper.clipEnd(slot);
			continue;
		}

		if (clipper.isClipping()) {
			clipper.clipTriangles(worldVertices, *indices, *uvs, 2);
			vertices = &clipper.getClippedVertices();
			verticesCount = clipper.getClippedVertices().size() >> 1;
			uvs = &clipper.getClippedUVs();
			indices = &clipper.getClippedTriangles();
			indicesCount = clipper.getClippedTriangles().size();
		}

		for (int ii = 0; ii < indicesCount; ++ii) {
			int index = (*indices)[ii] * 2;
			vertex.x = (*vertices)[index];
			vertex.y = (*vertices)[index + 1];
			vertex.u = (*uvs)[index];
			vertex.v = 1.0f - (*uvs)[index + 1];
			vertexArray.push_back(vertex);
		}
		drawOpengl();
		vertexArray.clear();
		clipper.clipEnd(slot);
	}
	drawOpengl();
	clipper.clipEnd();
}
void SkeletonDrawable::drawOpengl() {
	if (submit && !vertexArray.empty())
		submit(vertexArray, _states);
}

namespace {
struct SpinePageTexture {
	std::string path {};
	std::shared_ptr<RENDER::TextureInterface> texture {};
	size_t pages = 0;
};
std::mutex pageMutex;
std::map<RENDER::TextureInterface*, SpinePageTexture> textures;
bool attachPage(AtlasPage& page, const std::string& path) {
	for (auto& [key, entry] : textures) {
		if (entry.path != path) {
			continue;
		}
		++entry.pages;
		page.texture = key;
		page.width = entry.texture->getWidth();
		page.height = entry.texture->getHeight();
		return true;
	}
	return false;
}
}

void SpineTextureLoader::load(AtlasPage& page, const String& path) {
	const std::string name(path.buffer(), path.length());
	{
		std::lock_guard lock(pageMutex);
		if (attachPage(page, name)) {
			return;
		}
	}
	// Do not hold the registry lock during a GPU upload.
	auto texture = RESOURCES::ServiceManager::Get<RENDER::Renderer>().createTexture(name, true);
	if (!texture) {
		return;
	}
	std::lock_guard lock(pageMutex);
	if (attachPage(page, name)) {
		return;
	}
	page.texture = texture.get();
	page.width = texture->getWidth();
	page.height = texture->getHeight();
	auto& entry = textures[texture.get()];
	entry.path = name;
	entry.texture = texture;
	++entry.pages;
}

void SpineTextureLoader::unload(void* texture) {
	std::shared_ptr<RENDER::TextureInterface> released;
	{
		std::lock_guard lock(pageMutex);
		auto it = textures.find(static_cast<RENDER::TextureInterface*>(texture));
		if (it != textures.end() && --it->second.pages == 0) {
			released = std::move(it->second.texture);
			textures.erase(it);
		}
	}
}

std::shared_ptr<RENDER::TextureInterface> SpineTextureLoader::getTexture(RENDER::TextureInterface* texture) {
	std::lock_guard lock(pageMutex);
	const auto found = textures.find(texture);
	return found == textures.end() ? nullptr : found->second.texture;
}
