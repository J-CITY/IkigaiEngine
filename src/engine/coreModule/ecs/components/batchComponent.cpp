#include "batchComponent.h"
#include "coreModule/ecs/object.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include "resourceModule/serviceManager.h"
#include "transform.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#ifdef OPENGL_BACKEND
#include "renderModule/backends/gl/materialGl.h"
#include "renderModule/backends/gl/meshGl.h"
#include "renderModule/backends/gl/modelGl.h"
#include "renderModule/backends/gl/textureGl.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include <renderModule/backends/graphicsWrapper.hpp>
#endif

using namespace IKIGAI;
using namespace IKIGAI::ECS;

BatchComponent::BatchComponent(UTILS::Ref<ECS::Object> obj)
	: BatchComponent(obj, Descriptor {}) { }

namespace {
bool supportsBatch(const RENDER::MaterialInterface& material) {
	return !material.isBlendable() && material.getGPUInstances() == 1 && !material.usesSurfaceGeometryShader()
		&& material.deformation().Mode == RENDER::DeformationMode::None && (material.getShader() || material.isDeferred());
}

bool supportsBatch(const RENDER::MeshInterface& mesh) {
	return !mesh.vertexLayout() && mesh.morphTargets().empty() && mesh.getOffset() == 0 && mesh.getVertexCount() != 0;
}

MATH::Vector3f unitDirection(const MATH::Matrix4f& transform, const MATH::Vector3f& direction) {
	const auto result = transform.transformDirection(direction);
	const float length = result.magnitude();
	return length > 0.f ? result / length : MATH::Vector3f::Zero;
}
}

BatchComponent::BatchComponent(UTILS::Ref<ECS::Object> obj, const Descriptor& descriptor)
	: ComponentBase(obj)
	, mSettings(descriptor) {
	__NAME__ = "BatchComponent";
	mSettings.Type = GetType<BatchComponent>();
	if (!std::isfinite(descriptor.HlodDistance) || descriptor.HlodDistance < 0.f) {
		throw std::invalid_argument("BatchComponent.HlodDistance must be finite and nonnegative");
	}
	if (!descriptor.OverrideMaterial.empty()) {
		mOverride = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(descriptor.OverrideMaterial);
		if (!mOverride || !supportsBatch(*mOverride)) {
			throw std::invalid_argument("BatchComponent requires a static opaque OverrideMaterial");
		}
	}
	if (!descriptor.ProxyModel.empty()) {
		if (descriptor.HlodDistance == 0.f || !mOverride) {
			throw std::invalid_argument("BatchComponent.ProxyModel requires a positive HlodDistance and OverrideMaterial");
		}
		mProxy = RESOURCES::ServiceManager::Get<RESOURCES::ModelLoader>().loadResource(
			descriptor.ProxyModel, descriptor.ProxyModel.ends_with(".model") ? RESOURCES::ELoadingType::RESOURCE : RESOURCES::ELoadingType::FILE);
		if (!mProxy || mProxy->getMeshes().empty() || mProxy->getBoneCounter() != 0) {
			throw std::invalid_argument("BatchComponent requires a static ProxyModel");
		}
	}
}

BatchComponent::Descriptor BatchComponent::getDescriptor() const {
	return mSettings;
}

void BatchComponent::invalidate() {
	mSelection.parts.clear();
	mSelection.members.clear();
	mSources.clear();
	mCachedSources.clear();
}

bool BatchComponent::gather(Object& owner, const MATH::Matrix4f& relative) {
	if (!owner.isAlive() || !owner.getIsVisible() || !owner.getIsActive()) {
		// An authored proxy cannot hide individual parts as the source hierarchy changes.
		return !mProxy;
	}
	if (const auto renderer = owner.getComponent<ModelRenderer>()) {
		// Merging meshes or substituting a proxy would discard the per-instance atlas rectangle.
		if (renderer->getLightmapScaleOffset().x != 0.f) {
			return false;
		}
		const auto model = renderer->getModel();
		const auto materials = owner.getComponent<MaterialRenderer>();
		if (!model || !materials || model->getMeshes().empty() || model->getBoneCounter() || owner.getName() == "Skybox"
			|| owner.getComponent<SkeletalComponent>() || owner.getComponent<FacialAnimationComponent>()) {
			return false;
		}
		for (const auto& mesh : model->getMeshes()) {
			if (!mesh || !supportsBatch(*mesh) || mesh->getMaterialIndex() >= materials->getMaterials().size()) {
				return false;
			}
			const auto& material = materials->getMaterials()[mesh->getMaterialIndex()];
			if (!material || !supportsBatch(*material)) {
				return false;
			}
			if (!mProxy) {
				mSources.push_back({ { mesh, mOverride ? mOverride : material }, relative });
			}
		}
		mSelection.members.push_back(owner.getID());
		mSelection.cull &= renderer->getFrustumBehaviour() != EFrustumBehaviour::DISABLED;
	}
	if (mSettings.IncludeChildren || mSettings.HlodDistance > 0.f) {
		for (const auto& child : owner.getChildren()) {
			if (child->getComponent<BatchComponent>()) {
				continue;
			}
			const auto* transform = child->tryGetTransform();
			if (!transform || !gather(*child, relative * transform->getLocalMatrix())) {
				return false;
			}
		}
	}
	return true;
}

bool BatchComponent::bake() {
	// Keep material boundaries unless the author supplied a common material and compatible UVs.
	struct Group {
		std::shared_ptr<RENDER::MaterialInterface> material {};
		std::vector<Vertex> vertices {};
		std::vector<unsigned> indices {};
	};
	std::map<const RENDER::MaterialInterface*, Group> groups;
	for (const auto& source : mSources) {
		groups[source.part.material.get()].material = source.part.material;
	}
	if (groups.size() == mSources.size() && !mOverride) {
		return false;
	}
	for (const auto& source : mSources) {
		auto& group = groups.at(source.part.material.get());
		const auto& mesh = *source.part.mesh;
		const auto& vertices = mesh.rayTracingVertices();
		const auto& indices = mesh.rayTracingIndices();
		const auto indexCount = indices.empty() ? vertices.size() : indices.size();
		const auto determinant = MATH::Matrix4f::Determinant(source.relative);
		if (vertices.size() != mesh.getVertexCount() || indices.size() != mesh.getIndexCount() || indexCount % 3 != 0
			|| vertices.size() > std::numeric_limits<unsigned>::max() - group.vertices.size()
			|| indexCount > std::numeric_limits<int>::max() - group.indices.size() || !std::isfinite(determinant) || determinant <= 0.f) {
			return false;
		}
		const auto base = static_cast<unsigned>(group.vertices.size());
		for (size_t i = 0; i < indexCount; ++i) {
			const auto index = indices.empty() ? static_cast<unsigned>(i) : indices[i];
			if (index >= vertices.size()) {
				return false;
			}
			group.indices.push_back(base + index);
		}
		if (MATH::Matrix4f::AreEquals(source.relative, MATH::Matrix4f::Identity)) {
			group.vertices.insert(group.vertices.end(), vertices.begin(), vertices.end());
			continue;
		}
		const auto normals = MATH::Matrix4f::Transpose(MATH::Matrix4f::Inverse(source.relative));
		for (auto vertex : vertices) {
			vertex.position = source.relative.transform(vertex.position);
			vertex.normal = unitDirection(normals, vertex.normal);
			vertex.tangent = unitDirection(source.relative, vertex.tangent);
			vertex.bitangent = unitDirection(source.relative, vertex.bitangent);
			group.vertices.push_back(vertex);
		}
	}
	for (auto& [key, group] : groups) {
		auto mesh = RENDER::CreateMesh(group.vertices, group.indices);
		if (!mesh) {
			return false;
		}
		mSelection.parts.push_back({ std::move(mesh), group.material });
	}
	return true;
}

const BatchComponent::Selection* BatchComponent::select(float distance) {
	if (distance < mSettings.HlodDistance || !std::isfinite(distance)) {
		return nullptr;
	}
	mSelection.members.clear();
	mSelection.cull = true;
	mSources.clear();
	if ((mOverride && !supportsBatch(*mOverride)) || !gather(obj.get(), MATH::Matrix4f::Identity) || mSelection.members.empty()) {
		invalidate();
		return nullptr;
	}
	if (mProxy) {
		mSelection.parts.clear();
		for (const auto& mesh : mProxy->getMeshes()) {
			if (!mesh || !supportsBatch(*mesh)) {
				return nullptr;
			}
			mSelection.parts.push_back({ mesh, mOverride });
		}
	}
	else if (!std::ranges::equal(mSources, mCachedSources, [](const Source& left, const Source& right) {
				 return left.part.mesh == right.part.mesh && left.part.material == right.part.material
					 && MATH::Matrix4f::AreEquals(left.relative, right.relative);
			 })) {
		mSelection.parts.clear();
		if (!bake()) {
			mSelection.parts.clear();
		}
		mCachedSources.swap(mSources);
	}
	mSources.clear();
	return mSelection.parts.empty() ? nullptr : &mSelection;
}
#ifdef OPENGL_BACKEND
void BatchComponent::init() {
	invalidate();
}
//------------------------------------
struct Rect {
	float x = 0;
	float y = 0;
	float w = 0;
	float h = 0;

	Rect()
		: x(0)
		, y(0)
		, w(0.0f)
		, h(0.0f) { }

	Rect(float _x, float _y, float _w, float _h) {
		x = _x;
		y = _y;
		w = _w;
		h = _h;
	}
};

struct Slot {
	int id;
	int x;
	int y;
	Rect rect;
	bool vacant;
	bool checkedSlot;

	void Occupy() {
		vacant = false;
	}

	void Checked() {
		checkedSlot = true;
	}

	void Uncheck() {
		checkedSlot = false;
	}
};

struct TexturePair {
	std::shared_ptr<RENDER::TextureGl> texID;
	Rect rect;
	bool checkedPlacement = false;
	bool placed = false;

	TexturePair()
		: rect(0, 0, 0, 0)
		, checkedPlacement(false)
		, placed(false) { }

	TexturePair(std::shared_ptr<RENDER::TextureGl> texID, Rect rect)
		: texID(texID)
		, rect(rect)
		, checkedPlacement(false)
		, placed(false) { }
};

struct TextureStPair {
	std::shared_ptr<RENDER::TextureGl> texID;
	Rect uvRect; // Texcoord
	// Rect stRect;//Normalized texCoord

	TextureStPair(std::shared_ptr<RENDER::TextureGl> _texID, Rect _uvRect)
		: texID(_texID)
		, uvRect(_uvRect) { }
};

class SlotBundle {
private:
	Slot currentSlot;
	std::vector<Slot> neighbourSlots;
	std::shared_ptr<RENDER::TextureGl> texture;
	Rect rect; // 0 <-> AtlasWidth

public:
	void AddCurrentSlot(Slot slot) {
		currentSlot = slot;
	}
	void AddNeighbourSlot(Slot slot) {
		neighbourSlots.push_back(slot);
	}
	Slot GetCurrentSlot() {
		return currentSlot;
	}
	std::vector<Slot> GetNeighbourSlots() {
		return neighbourSlots;
	}
	void ClearNeighbourSlots() {
		neighbourSlots.clear();
	}

	void SetTexture(std::shared_ptr<RENDER::TextureGl> _texture) {
		texture = _texture;
	}

	const std::shared_ptr<RENDER::TextureGl> GetTexture() const {
		return texture;
	}

	// Normalized rect for texture to be placed in Atlas
	void CalculateRectForTexture(float textureWidth, float textureHeight, float atlasWidth, float atlasHeight) {
		rect = Rect(currentSlot.rect.x, currentSlot.rect.y, textureWidth, textureHeight);
	}

	const Rect GetRect() const {
		return rect;
	}
};

struct AtlasSizeAndTextureRectPair {
private:
	MATH::Vector2f atlasSize;
	Rect rect;

public:
	AtlasSizeAndTextureRectPair(MATH::Vector2f _textureAtlasSize, Rect _rect) {
		atlasSize = _textureAtlasSize;
		rect = _rect;
	}
	const MATH::Vector2f GetAtlasSize() {
		return atlasSize;
	}
	const Rect GetRect() {
		return rect;
	}
};
//------------------------------------
class TextureAtlas {
public:
	void GetSmallestTextureSize();
	std::shared_ptr<RENDER::TextureGl> mAtlasTexture;

public:
	TextureAtlas();
	TextureAtlas(float width, float height, std::vector<TexturePair> texturePairs);
	~TextureAtlas();

	void OccupySlotsForTexture(TexturePair texturePair);
	void UncheckAllSlots();

	void AddTextureToTextureStPairs(TextureStPair textureStPair);
	void CreateTextureAtlasTexture();

	const std::shared_ptr<RENDER::TextureGl> GetTexture() const {
		return mAtlasTexture;
	}
	const AtlasSizeAndTextureRectPair GetAtlasSizeAndTextureRectPair(uint32_t texID) const;

private:
	Slot* GetSlot(uint32_t x, uint32_t y);
	Slot* GetNextVacantSlotIndex();
	void RemoveSlotFromAvailableSlots(uint32_t slotIndex);

	void AddTextureToAtlas(Rect rect, int channels, std::vector<unsigned char> texData, std::vector<GLubyte>& atlasData);
	GLuint CreateTextureForAtlas(std::vector<SlotBundle> slotBundles, float atlasWidth, float atlasHeight);

private:
	float mAtlasWidth = 0.0f;
	float mAtlasHeight = 0.0f;

	float mSmallestTextureWidth = 0.0f;
	float mSmallestTextureHeight = 0.0f;

	int mNumHorizontalSlots = 0;
	int mNumVerticalSlots = 0;

	SlotBundle mCurrentSlotBundle;

	std::vector<Slot> mAvailableSlots;
	std::vector<SlotBundle> mSlotBundles;
	std::unordered_map<uint32_t, SlotBundle> mSlotBundleMap;
	std::vector<TexturePair> mTexturePairs;
	std::vector<TextureStPair> mTextureStPairs;
};

TextureAtlas::TextureAtlas()
	: mAtlasWidth(0)
	, mAtlasHeight(0)
	, mNumHorizontalSlots(0)
	, mNumVerticalSlots(0)
	, mSmallestTextureWidth(0)
	, mSmallestTextureHeight(0) { }

TextureAtlas::TextureAtlas(float atlasWidth, float atlasHeight, std::vector<TexturePair> texturePairs) {
	mAtlasWidth = atlasWidth;
	mAtlasHeight = atlasHeight;
	mTexturePairs = texturePairs;

	mSmallestTextureWidth = atlasWidth; // Set smallestTextureWidth equal to textureAtlasWidth. It will be recalculated and reset later
	mSmallestTextureHeight = atlasHeight; // Set smallestTextureheight equal to textureAtlasHeight. It will be recalculated and reset later

	GetSmallestTextureSize();

	mNumHorizontalSlots = mAtlasWidth / mSmallestTextureWidth;
	mNumVerticalSlots = mAtlasHeight / mSmallestTextureHeight;

	// Slot creation
	for (uint32_t y = 0; y < mNumVerticalSlots; y++) {
		for (uint32_t x = 0; x < mNumHorizontalSlots; x++) {
			uint32_t id = x + y * mNumHorizontalSlots;
			Rect rect = Rect(x * mSmallestTextureWidth, y * mSmallestTextureHeight, mSmallestTextureWidth, mSmallestTextureHeight);

			Slot slot = Slot();
			slot.id = id;
			slot.x = x;
			slot.y = y;
			slot.rect = rect;
			slot.vacant = true;
			slot.checkedSlot = false;

			mAvailableSlots.push_back(slot);
		}
	}
}

TextureAtlas::~TextureAtlas() { }

void TextureAtlas::GetSmallestTextureSize() {
	for (auto& texturePair : mTexturePairs) {
		if (texturePair.texID->getWidth() < mSmallestTextureWidth) {
			mSmallestTextureWidth = texturePair.texID->getWidth();
		}

		if (texturePair.texID->getHeight() < mSmallestTextureHeight) {
			mSmallestTextureHeight = texturePair.texID->getHeight();
		}
	}
}

void TextureAtlas::OccupySlotsForTexture(TexturePair texturePair) {

	Slot* currentVacantSlotPtr = GetNextVacantSlotIndex();
	mCurrentSlotBundle.AddCurrentSlot(*currentVacantSlotPtr);

	// if (!currentVacantSlotPtr)
	//	TS_CORE_ASSERT("Could not find a vacant slot");

	currentVacantSlotPtr = nullptr;
	delete currentVacantSlotPtr;

	mCurrentSlotBundle.GetCurrentSlot().Checked();

	int requiredHorizontalSlots = texturePair.texID->getWidth() / mSmallestTextureWidth;
	int requiredVerticalSlots = texturePair.texID->getHeight() / mSmallestTextureHeight;

	// First check texture can't be placed in Atlas condition
	if (mCurrentSlotBundle.GetCurrentSlot().rect.x + texturePair.texID->getWidth() > mAtlasWidth
		&& mCurrentSlotBundle.GetCurrentSlot().rect.y + texturePair.texID->getHeight() > mAtlasHeight) {
		texturePair.checkedPlacement = true;
		texturePair.placed = false;
	}
	else {
		if (mCurrentSlotBundle.GetCurrentSlot().rect.x + texturePair.texID->getWidth() <= (float)mAtlasWidth) {
			for (uint32_t y = 0; y < requiredVerticalSlots; y++) {
				for (uint32_t x = 0; x < requiredHorizontalSlots; x++) {
					Slot* neighbourSlotToOccupyPtr = GetSlot(mCurrentSlotBundle.GetCurrentSlot().x + x, mCurrentSlotBundle.GetCurrentSlot().y + y);
					Slot neighbourSlotToOccupy = *neighbourSlotToOccupyPtr;

					if (neighbourSlotToOccupyPtr != nullptr) {
						if (neighbourSlotToOccupy.id != mCurrentSlotBundle.GetCurrentSlot().id) {
							neighbourSlotToOccupy.Checked();
							mCurrentSlotBundle.AddNeighbourSlot(neighbourSlotToOccupy);

							if (!neighbourSlotToOccupy.vacant) {
								//("NeighbourSlotToOccupy at index {0} is not vacant!", neighbourSlotToOccupy.id);

								mCurrentSlotBundle.ClearNeighbourSlots();

								OccupySlotsForTexture(texturePair);
								break;
							}
						}
					}
					else // Out side atlas range
					{
						//("NeighbourSlotToOccupy is outside range!");
						OccupySlotsForTexture(texturePair);
						break;
					}
				}

				if (texturePair.checkedPlacement) {
					//("Placement checked for texture with path {0}", Texture2D::GetTextureFromID(texturePair.texID)->GetPath());
					return;
				}
			}

			// Very important for keeping the texture and ST rect ready for adding the pixels to atlas later
			mCurrentSlotBundle.SetTexture(texturePair.texID);

			mCurrentSlotBundle.CalculateRectForTexture(texturePair.texID->getWidth(), texturePair.texID->getHeight(), mAtlasWidth, mAtlasHeight);

			mSlotBundles.push_back(mCurrentSlotBundle);
			mSlotBundleMap[mCurrentSlotBundle.GetTexture()->id] = mCurrentSlotBundle;

			if (!texturePair.checkedPlacement && !texturePair.placed) {
				// If all the checks are done, occupy slot and the valid neighbouring slots
				mCurrentSlotBundle.GetCurrentSlot().Occupy();
				// AddToFilledSlots(mCurrentSlotBundle.GetCurrentSlot());

				texturePair.rect = Rect(mCurrentSlotBundle.GetCurrentSlot().rect.x, mCurrentSlotBundle.GetCurrentSlot().rect.y,
					mCurrentSlotBundle.GetCurrentSlot().rect.w * requiredHorizontalSlots,
					mCurrentSlotBundle.GetCurrentSlot().rect.h * requiredVerticalSlots);

				RemoveSlotFromAvailableSlots(mCurrentSlotBundle.GetCurrentSlot().id);

				for (auto& validNeighbouringSlot : mCurrentSlotBundle.GetNeighbourSlots()) // validNeighbouringSlots)
				{
					validNeighbouringSlot.Occupy();
					// AddToFilledSlots(validNeighbouringSlot);
					RemoveSlotFromAvailableSlots(validNeighbouringSlot.id);
				}

				// TS_CORE_INFO("Found slots for texture with name {0}, width {1}, height {2}",
				//	Texture2D::GetTextureFromID(texturePair.texID)->GetPath(),
				//	Texture2D::GetTextureFromID(texturePair.texID)->GetWidth(),
				//	Texture2D::GetTextureFromID(texturePair.texID)->GetHeight());

				texturePair.checkedPlacement = true;
				texturePair.placed = true;
				return;
			}
		}
	}
}

void TextureAtlas::UncheckAllSlots() {
	for (auto slot : mAvailableSlots) {
		slot.Uncheck();
	}
}

void TextureAtlas::AddTextureToTextureStPairs(TextureStPair textureStPair) {
	mTextureStPairs.push_back(textureStPair);
}

Slot* TextureAtlas::GetSlot(uint32_t x, uint32_t y) {
	uint32_t index = x + y * mNumHorizontalSlots;

	for (auto& slot : mAvailableSlots) {
		if (slot.id == index) {
			return &slot;
		}
	}

	return nullptr;
}

Slot* TextureAtlas::GetNextVacantSlotIndex() {
	for (auto& slot : mAvailableSlots) {
		if (!slot.checkedSlot) {
			return &slot;
		}
	}

	return nullptr;
}

void TextureAtlas::RemoveSlotFromAvailableSlots(uint32_t slotIndex) {
	for (int i = 0; i < mAvailableSlots.size(); i++) {
		if (mAvailableSlots[i].id == slotIndex) {
			mAvailableSlots.erase(mAvailableSlots.begin() + i);
			// TS_CORE_INFO("Removed slot with index {0} from availableSlots", slotIndex);
		}
	}
}

const AtlasSizeAndTextureRectPair TextureAtlas::GetAtlasSizeAndTextureRectPair(uint32_t texID) const {
	auto it = mSlotBundleMap.find(texID);

	if (it != mSlotBundleMap.end()) {
		SlotBundle slotBundle = it->second;
		return AtlasSizeAndTextureRectPair(MATH::Vector2f(mAtlasWidth, mAtlasHeight), slotBundle.GetRect());
	}
	else {
		// TS_CORE_ERROR("Could not find texture ID: {0}", texID);
	}

	ASSERT("TextureAtlas::GetAtlasSizeAndTextureRectPair bad texID");
	return AtlasSizeAndTextureRectPair(MATH::Vector2f(mAtlasWidth, mAtlasHeight), {});
}

void TextureAtlas::CreateTextureAtlasTexture() {
	mAtlasTexture = std::make_shared<RENDER::TextureGl>();
	GLuint texID = CreateTextureForAtlas(mSlotBundles, mAtlasWidth, mAtlasHeight);
	mAtlasTexture->id = texID;
}
class Writer {
	std::ofstream ofs;

public:
	Writer(const char* filename)
		: ofs(filename, std::ios_base::out | std::ios_base::binary) { }
	void operator()(const void* pbuf, int size) {
		ofs.write(static_cast<const char*>(pbuf), size);
	}
	template <typename T> void operator()(const T& obj) {
		operator()(&obj, sizeof(obj));
	}
};
struct BIH {
	unsigned int sz;
	int width, height;
	unsigned short planes;
	short bits;
	unsigned int compress, szimage;
	int xppm, yppm;
	unsigned int clrused, clrimp;
};
void TextureAtlas::AddTextureToAtlas(Rect rect, int channels, std::vector<unsigned char> texData, std::vector<GLubyte>& atlasData) {
	if (channels == 3) {
		for (int row = 0; row < rect.h; row++) {
			for (int col = 0; col < rect.w; col++) {
				int srcIndex = (row * rect.w + col) * channels;
				int dstIndex = ((rect.y + row) * mAtlasWidth + (rect.x + col)) * 4;

				atlasData[dstIndex + 0] = texData[srcIndex + 0];
				atlasData[dstIndex + 1] = texData[srcIndex + 1];
				atlasData[dstIndex + 2] = texData[srcIndex + 2];
				atlasData[dstIndex + 3] = 255; // Set alpha as 255
			}
		}
	}
	else // 4 Channel
	{
		for (int row = 0; row < rect.h; row++) {
			for (int col = 0; col < rect.w; col++) {
				int srcIndex = (row * rect.w + col) * channels;
				int dstIndex = ((rect.y + row) * mAtlasWidth + (rect.x + col)) * channels;

				atlasData[dstIndex + 0] = texData[srcIndex + 0];
				atlasData[dstIndex + 1] = texData[srcIndex + 1];
				atlasData[dstIndex + 2] = texData[srcIndex + 2];
				atlasData[dstIndex + 3] = texData[srcIndex + 3];
			}
		}
	}
}

GLuint TextureAtlas::CreateTextureForAtlas(std::vector<SlotBundle> slotBundles, float atlasWidth, float atlasHeight) {
	GLuint atlasTexture;
	glGenTextures(1, &atlasTexture);
	glBindTexture(GL_TEXTURE_2D, atlasTexture);

	// Set texture parameters
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

	// Define texture data
	std::vector<GLubyte> atlasData(atlasWidth * atlasHeight * 4, 255);

	// TODO: fix it
	// for (uint32_t i = 0; i < slotBundles.size(); i++)
	//{
	//	Read and decode the texture bytes through the VFS before copying the pixels.
	//	uint32_t channels = slotBundles[i].GetTexture()->getChannels();
	//	Rect rect = slotBundles[i].GetRect();
	//
	//	AddTextureToAtlas(rect, channels, texData, atlasData);
	// }

	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, atlasWidth, atlasHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, atlasData.data());

	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	// glGenerateMipmap(GL_TEXTURE_2D);
	static int i = 0;
	auto fileName = "out" + std::to_string(i) + ".bmp";
	i++;
	Writer w(fileName.c_str());
	;
	w("BM", 2);
	BIH bih = { sizeof(bih) };
	bih.width = atlasWidth;
	bih.height = -atlasHeight;
	bih.planes = 1;
	bih.bits = 32;
	const unsigned int headersize = sizeof(bih) + 14;
	const int szbuf = atlasData.size();
	const unsigned int filesize = static_cast<unsigned int>(headersize + szbuf);
	w(filesize);
	const unsigned short z = 0;
	w(z);
	w(z);
	w(headersize);
	w(bih);
	w(atlasData.data(), szbuf);

	return atlasTexture;
}
//------------------------------------
class TextureAtlasCreator {
public:
	TextureAtlasCreator(float atlasWidth, float atlasHeight, std::vector<std::shared_ptr<RENDER::TextureGl>> textures);
	~TextureAtlasCreator();

	void StartAtlasCreation();

	std::vector<TexturePair> GetTexturePairs();
	const std::vector<TextureAtlas> GetTextureAtlases() const {
		return mAtlases;
	}

private:
	float mAtlasWidth;
	float mAtlasHeight;
	std::vector<std::shared_ptr<RENDER::TextureGl>> mTextures;
	std::vector<TexturePair> mTexturePairs;
	std::vector<TextureAtlas> mAtlases;
	void CreateAtlas();
};

TextureAtlasCreator::TextureAtlasCreator(float atlasWidth, float atlasHeight, std::vector<std::shared_ptr<RENDER::TextureGl>> textures) {
	mAtlasWidth = atlasWidth;
	mAtlasHeight = atlasHeight;
	mTextures = textures;

	StartAtlasCreation();
}

TextureAtlasCreator::~TextureAtlasCreator() { }

void TextureAtlasCreator::StartAtlasCreation() {
	if (mTextures.size() == 0) {
		// TS_CORE_ERROR("No texture assigned for atlasing!");
		return;
	}

	for (auto& texture : mTextures) {
		TexturePair texturePair = TexturePair();
		texturePair.texID = texture;
		// texturePair.texture = texture;
		texturePair.placed = false;
		texturePair.checkedPlacement = false;

		mTexturePairs.push_back(texturePair);
	}

	CreateAtlas();
}

std::vector<TexturePair> TextureAtlasCreator::GetTexturePairs() {
	return mTexturePairs;
}

void TextureAtlasCreator::CreateAtlas() {
	TextureAtlas atlas = TextureAtlas(mAtlasWidth, mAtlasHeight, mTexturePairs);

	std::vector<TexturePair> unplacedTexturePairList = {};

	for (auto& texturePair : mTexturePairs) {
		texturePair.checkedPlacement = false;
		texturePair.placed = false;
		atlas.OccupySlotsForTexture(texturePair);
		atlas.UncheckAllSlots();

		if (!texturePair.placed) {
			unplacedTexturePairList.push_back(texturePair);
		}
		else {
			TextureStPair textureStPair = TextureStPair(texturePair.texID, texturePair.rect);
			atlas.AddTextureToTextureStPairs(textureStPair);
		}
	}

	atlas.CreateTextureAtlasTexture();
	mAtlases.push_back(atlas);
}
//--------------------------

std::map<std::string, std::shared_ptr<TextureAtlasCreator>> mTextureAtlasCreator;

void BatchComponent::CreateAtlases(const MaterialRenderer& material) {
	std::map<std::string, std::vector<std::shared_ptr<RENDER::TextureGl>>> dataForAtlas;

	const auto& ms = material.getMaterials();
	for (const auto& m : ms) {
		if (!m) {
			break;
		}
		auto _m = std::static_pointer_cast<RENDER::MaterialGl>(m);
		// for (const auto& uniform : _m->mUniform) {
		//	if (std::holds_alternative<std::shared_ptr<RENDER::TextureGl>>(uniform.second)) {
		//		dataForAtlas[uniform.first].push_back(std::get<std::shared_ptr<RENDER::TextureGl>>(uniform.second));
		//	}
		// }
	}

	for (auto& atlasData : dataForAtlas) {
		if (atlasData.second.size() > 0 && !atlasData.second[0]) {
			continue;
		}
		mTextureAtlasCreator[atlasData.first] = std::make_shared<TextureAtlasCreator>(2048.0f, 2048.0f, atlasData.second);

		ids.push_back(mTextureAtlasCreator[atlasData.first]->GetTextureAtlases()[0].mAtlasTexture->id);
	}

	// for (auto& textureAtlas : mTextureAtlasCreator->GetTextureAtlases()) {
	//	auto atlasTex = textureAtlas.GetTexture();
	//	mAtlasTextures.push_back(atlasTex);
	// }
}

void BatchComponent::createBuffers(ModelRenderer& model, MaterialRenderer& material) {
	if (&model.obj.get() != &obj.get() || &material.obj.get() != &obj.get()) {
		throw std::invalid_argument("BatchComponent can only bake its own renderers");
	}
	invalidate();
	(void)select(mSettings.HlodDistance);
}
// #include <rttr/registration>
//
// RTTR_REGISTRATION
//{
//	rttr::registration::class_<IKIGAI::ECS::BatchComponent>("BatchComponent")
//	(
//		rttr::metadata(MetaInfo::FLAGS, MetaInfo::SERIALIZABLE)
//	);
// }
#endif

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::BatchComponent>();
	return true;
}();
}
