#include "vectorRenderer.h"
#include "coreModule/ecs/object.h"
#include "coreModule/gui/components/guiStyleComponent.h"
#include "coreModule/gui/components/vectorComponents.h"
#include "guiModule/guiGeometry.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "renderModule/render.h"
#include "resourceModule/fontManager.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/serviceManager.h"
#include "vectorGraphicsModule/vectorContext.h"
#include <bit>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace IKIGAI::VECTOR {
namespace {
	Vec2 vector(MATH::Vector2f v) {
		return { v.x, v.y };
	}
	Color color(MATH::Vector4f v) {
		return { v.x, v.y, v.z, v.w };
	}
	template <class T> Paint paint(const T& c) {
		return { color(c.Color), color(c.GradientColor), vector(c.GradientStart), vector(c.GradientEnd), c.Gradient };
	}
	template <class T> StrokeStyle style(const T& c) {
		return { { color(c.StrokeColor) }, c.StrokeWidth, c.MiterLimit, static_cast<LineCap>(std::clamp(c.Cap, 0, 2)),
			static_cast<LineJoin>(std::clamp(c.Join, 0, 2)) };
	}
	template <class T> std::string key(const T& c) {
		return std::to_string(c.configurationHash());
	}
	bool sameBlend(const RENDER::Blending& a, const RENDER::Blending& b) {
		return a.mColorSrc == b.mColorSrc && a.mColorDst == b.mColorDst && a.mAlphaSrc == b.mAlphaSrc && a.mAlphaDst == b.mAlphaDst
			&& a.mColorFunc == b.mColorFunc && a.mAlphaFunc == b.mAlphaFunc && a.mColorMask == b.mColorMask;
	}
	void hash(uint64_t& h, const void* p, size_t n) {
		auto b = static_cast<const unsigned char*>(p);
		for (size_t i = 0; i < n; ++i) {
			h ^= b[i];
			h *= 1099511628211ull;
		}
	}
}

void VectorRenderer::beginFrame(bool world) {
	++mFrame;
	mWorld = world;
	mBatchOffset = 0;
	mBatches.clear();
	mStatistics = {};
}

std::shared_ptr<RENDER::TextureInterface> VectorRenderer::pageTexture(
	const std::shared_ptr<FontResource>& font, unsigned page, RENDER::Renderer& renderer) {
	auto& cache = mFonts[font.get()];
	cache.font = font;
	cache.seen = mFrame;
	if (cache.generation != font->revision()) {
		cache.pages.clear();
		cache.generation = font->revision();
	}
	if (cache.pages.size() <= page) {
		cache.pages.resize(page + 1);
	}
	auto& entry = cache.pages[page];
	AtlasPage snapshot;
	if (font->snapshotPage(page, entry.revision, snapshot)) {
		RENDER::TextureResource resource;
		resource.width = resource.height = snapshot.size;
		resource.channels = 1;
		resource.pixelType = RENDER::PixelFormat::R_INT;
		resource.useMipmap = false;
		resource.colorData = std::move(snapshot.pixels);
		// Publish a fresh GPU texture rather than mutating a texture referenced
		// by commands from earlier frames. UVs remain fixed within the page.
		entry.texture = renderer.createTexture(resource);
		entry.revision = snapshot.revision;
		++mStatistics.atlasUploads;
	}
	return entry.texture;
}

std::vector<PreparedDraw> VectorRenderer::prepare(ECS::Object& object, float pixelScale, RENDER::Renderer& renderer) {
	std::vector<PreparedDraw> result;
	auto themed = object.getComponent<ECS::GuiStyleComponent>();
	auto styleKey = [&](const auto& component) {
		auto signature = key(component);
		if (themed) {
			const auto tint = themed->color(component.Color);
			for (float channel : { tint.x, tint.y, tint.z, tint.w }) {
				signature += ":" + std::to_string(std::bit_cast<uint32_t>(channel));
			}
		}
		return signature;
	};
	const auto allocated = GUI::layoutSize(object);
	if (allocated && (allocated->x <= 0 || allocated->y <= 0)) {
		return result;
	}
	pixelScale = std::clamp(pixelScale, .001f, 10000.f);
	GeometryOptions options { .35f / pixelScale, 1.f / pixelScale };
	if (!mWhite) {
		RENDER::TextureResource r;
		r.width = r.height = 1;
		r.channels = 4;
		r.pixelType = RENDER::PixelFormat::RGBA_INT;
		r.useMipmap = false;
		r.colorData = { 255, 255, 255, 255 };
		mWhite = renderer.createTexture(r);
	}
	auto geometry = [&](auto component, const Path& path, const std::string& signature) {
		auto& cached = mComponents[component.get()];
		cached.seen = mFrame;
		if (cached.key != signature) {
			VectorContext context(options);
			auto p = paint(*component);
			if (themed) {
				p.color = color(themed->color(component->Color));
			}
			auto s = style(*component);
			context.drawPath(path, component->Filled ? &p : nullptr, component->StrokeWidth > 0 ? &s : nullptr);
			Mesh mesh;
			for (auto& command : context.commands()) {
				mesh.append(command.mesh);
			}
			cached.mesh = std::move(mesh);
			cached.key = signature;
			++mStatistics.geometryBuilds;
			auto b = bounds(cached.mesh);
			if (!allocated) {
				object.getTransform()->getTransform().setLocalSize({ std::max(b.max.x, 0.f), std::max(b.max.y, 0.f) });
			}
		}
		result.push_back({ &cached.mesh, mWhite, false, {} });
	};
	// Invalid editor input should report once and keep the last valid geometry.
	if (auto c = object.getComponent<ECS::VectorShapeComponent>()) {
		auto signature = styleKey(*c) + ":" + std::to_string(pixelScale);
		const auto size = allocated.value_or(c->Size);
		if (allocated) {
			signature += ":" + std::to_string(size.x) + ":" + std::to_string(size.y);
		}
		auto& cache = mComponents[c.get()];
		try {
			if (cache.key != signature) {
				Path path;
				if (c->Shape == 0) {
					path = rectangle(vector(size));
				}
				else if (c->Shape == 1) {
					auto r = c->CornerRadii;
					path = (r.x > 0 || r.y > 0 || r.z > 0 || r.w > 0) ? roundedRectangle(vector(size), { r.x, r.y, r.z, r.w })
																	  : rectangle(vector(size), vector(c->Radii));
				}
				else if (c->Shape == 2) {
					float d = std::min(size.x, size.y);
					path = ellipse({ d, d }, 0, 360, false, options);
				}
				else if (c->Shape == 3) {
					path = ellipse(vector(size), 0, 360, false, options);
				}
				else if (c->Shape == 4) {
					path = ellipse(vector(size), c->StartAngle, c->EndAngle, c->Filled, options);
				}
				else if (c->Shape == 5) {
					path = parsePath(c->Points);
				}
				else {
					throw std::invalid_argument("Unknown vector shape type");
				}
				geometry(c, path, signature);
			}
			else {
				cache.seen = mFrame;
				result.push_back({ &cache.mesh, mWhite });
			}
		} catch (const std::exception& e) {
			if (cache.key != signature) {
				std::cerr << "Vector shape: " << e.what() << '\n';
			}
			cache.key = signature;
			cache.seen = mFrame;
			result.push_back({ &cache.mesh, mWhite });
		}
	}
	if (auto c = object.getComponent<ECS::VectorPathComponent>()) {
		auto signature = styleKey(*c) + ":" + std::to_string(pixelScale);
		auto& cache = mComponents[c.get()];
		if (!c->PathAsset.empty()) {
			auto& fs = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
			if (auto path = fs.getFilePath(c->PathAsset)) {
				std::error_code error;
				auto time = std::filesystem::last_write_time(*path, error);
				if (!error) {
					const auto ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count();
					signature += std::to_string(ticks);
				}
			}
		}
		try {
			if (cache.key != signature) {
				std::string commands = c->Commands;
				if (!c->PathAsset.empty()) {
					auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(c->PathAsset);
					if (!file || !file->isValid()) {
						throw std::runtime_error("Vector path asset not found: " + c->PathAsset);
					}
					auto json = nlohmann::json::parse(file->read());
					commands = json.at("Commands").get<std::string>();
				}
				geometry(c, parsePath(commands), signature);
			}
			else {
				cache.seen = mFrame;
				result.push_back({ &cache.mesh, mWhite });
			}
		} catch (const std::exception& e) {
			if (cache.key != signature) {
				std::cerr << "Vector path: " << e.what() << '\n';
			}
			cache.key = signature;
			cache.seen = mFrame;
			result.push_back({ &cache.mesh, mWhite });
		}
	}
	if (auto c = object.getComponent<ECS::SdfTextComponent>()) {
		auto& cache = mComponents[c.get()];
		cache.seen = mFrame;
		auto signature = styleKey(*c);
		const float textSize = ECS::GuiStyleComponent::textSize(object, c->Size);
		if (themed) {
			signature += ":" + std::to_string(textSize);
		}
		try {
			auto font = RESOURCES::ServiceManager::Get<RESOURCES::FontLoader>().loadResource(c->Font);
			signature += ":" + std::to_string(font->revision());
			if (allocated) {
				signature += ":" + std::to_string(allocated->x);
			}
			if (cache.key != signature) {
				TextOptions o;
				o.size = textSize;
				o.wrapWidth = allocated ? allocated->x : c->WrapWidth;
				o.alignment = static_cast<TextAlign>(std::clamp(c->Alignment, 0, 2));
				o.letterSpacing = c->LetterSpacing;
				o.lineSpacing = c->LineSpacing;
				o.color = color(themed ? themed->color(c->Color) : c->Color);
				auto text = layoutText(*font, c->displayText(), o);
				cache.font = font;
				cache.text = std::move(text);
				cache.key = signature;
				++mStatistics.textLayouts;
				if (!allocated) {
					object.getTransform()->getTransform().setLocalSize({ cache.text.size.x, cache.text.size.y });
				}
			}
			if (cache.font) {
				auto o = cache.font->options();
				float scale = std::max(textSize, .001f) / o.pixelSize;
				float outline = std::clamp(c->OutlineWidth / scale, 0.f, float(o.spread) - 2);
				auto shadow = vector(c->ShadowOffset) * (1.f / scale);
				float maxOffset = std::max(std::abs(shadow.x), std::abs(shadow.y));
				if (maxOffset > float(o.spread) - 2) {
					shadow = shadow * ((o.spread - 2) / maxOffset);
				}
				SdfEffects effects { { float(o.spread), outline, shadow.x / o.pageSize, shadow.y / o.pageSize }, c->OutlineColor, c->ShadowColor };
				for (auto& run : cache.text.runs) {
					result.push_back({ &run.mesh, pageTexture(cache.font, run.page, renderer), true, effects });
				}
			}
		} catch (const std::exception& e) {
			if (cache.key != signature) {
				std::cerr << "SDF text: " << e.what() << '\n';
			}
			cache.key = signature;
		}
	}
	return result;
}

void VectorRenderer::enqueue(std::vector<::IKIGAI::Vertex> vertices, const std::vector<unsigned>& indices,
	std::shared_ptr<RENDER::TextureInterface> texture, std::shared_ptr<RENDER::ShaderInterface> shader, const MATH::Matrix4f& projection,
	RENDER::Blending blend, RENDER::Depth depth, const RENDER::Scissor& clip, bool clipped, bool sdf, SdfEffects effects, SpriteLighting lighting,
	RENDER::MaskBinding mask) {
	if (vertices.empty() || indices.empty() || !texture || !shader) {
		return;
	}
	Batch* batch = nullptr;
	if (!mBatches.empty()) {
		auto& b = mBatches.back();
		if (b.texture == texture && b.shader == shader && b.projection == projection && sameBlend(b.blend, blend) && b.depth.mFunc == depth.mFunc
			&& b.depth.mWriteMask == depth.mWriteMask && b.clipped == clipped
			&& (!clipped || (b.clip.mPosition == clip.mPosition && b.clip.mSize == clip.mSize)) && b.sdf == sdf && b.effects == effects
			&& b.lighting == lighting && b.mask == mask) {
			batch = &b;
		}
	}
	if (!batch) {
		mBatches.emplace_back();
		batch = &mBatches.back();
		batch->texture = std::move(texture);
		batch->shader = std::move(shader);
		batch->projection = projection;
		batch->blend = blend;
		batch->depth = depth;
		batch->clip = clip;
		batch->clipped = clipped;
		batch->sdf = sdf;
		batch->effects = effects;
		batch->lighting = std::move(lighting);
		batch->mask = std::move(mask);
		batch->vertices = std::move(vertices);
		batch->indices = indices;
		return;
	}
	unsigned base = static_cast<unsigned>(batch->vertices.size());
	batch->vertices.insert(batch->vertices.end(), vertices.begin(), vertices.end());
	for (unsigned i : indices) {
		batch->indices.push_back(base + i);
	}
}

void VectorRenderer::flush(RENDER::Renderer& renderer) {
	flushBatches(renderer, true);
}

void VectorRenderer::flushBatches(RENDER::Renderer& renderer, bool last) {
	auto& mBatchCache = mBatchCaches[mWorld ? 1 : 0];
	const auto end = mBatchOffset + mBatches.size();
	if (last || mBatchCache.size() < end) {
		mBatchCache.resize(end);
	}
	for (size_t i = 0; i < mBatches.size(); ++i) {
		auto& b = mBatches[i];
		auto& c = mBatchCache[mBatchOffset + i];
		const bool gl = RENDER::DriverInterface::settings.backend == RENDER::RenderSettings::Backend::OPENGL;
		const bool vk = RENDER::DriverInterface::settings.backend == RENDER::RenderSettings::Backend::VULKAN && renderer.hasActiveFrame();
		if (b.lighting.streamVertices && (gl || vk)) {
			const bool wasStream = !c.streams.empty();
			// GL replaces the VBO store. Vulkan can reuse an allocation only
			// after the submission that last referenced it has completed.
			StreamSlot temporary;
			StreamSlot* slot = nullptr;
			if (gl && wasStream) {
				slot = &c.streams.front();
			}
			else if (vk && wasStream) {
				const auto& completion = renderer.getDriver()->completion();
				for (auto& candidate : c.streams) {
					const auto token = candidate.receipt->token();
					if (token.Value && completion.isComplete(token)) {
						slot = &candidate;
						break;
					}
				}
			}
			if (!slot) {
				slot = c.streams.size() < 4 ? &c.streams.emplace_back() : &temporary;
			}
			const bool mixed = b.mask.stack || b.lighting.projectionPages[0];
			if (slot->mesh && slot->mesh->vertexLayout()->attributes.size() == (mixed ? 6u : 3u) && slot->mesh->getVertexCount() == b.vertices.size()
				&& slot->indices == b.indices) {
				slot->mesh->updateVertexStream(0, std::as_bytes(std::span(b.vertices)), b.vertices.size());
			}
			else {
				using namespace RENDER;
				MeshData data {};
				data.layout = { { { 0, sizeof(::IKIGAI::Vertex) } },
					{ { 0, 0, VertexFormat::Float3, offsetof(::IKIGAI::Vertex, position) },
					{ 1, 0, VertexFormat::Float2, offsetof(::IKIGAI::Vertex, texCoord) },
					{ 2, 0, VertexFormat::Float3, offsetof(::IKIGAI::Vertex, normal) },
					{ 3, 0, VertexFormat::Float3, offsetof(::IKIGAI::Vertex, tangent) },
					{ 4, 0, VertexFormat::Float3, offsetof(::IKIGAI::Vertex, bitangent) },
					{ 6, 0, VertexFormat::Float4, offsetof(::IKIGAI::Vertex, m_Weights) } } };
				if (!mixed) {
					std::erase_if(data.layout.attributes, [](const auto& attribute) { return attribute.location >= 2 && attribute.location <= 4; });
				}
				data.vertexCount = b.vertices.size();
				data.streams = { VertexStreamData::From(0, b.vertices) };
				data.indices = b.indices;
				slot->mesh = CreateMesh(data);
				slot->indices = b.indices;
			}
			if (vk) {
				slot->receipt = renderer.submissionReceipt();
			}
			c.mesh = slot->mesh;
			if (!wasStream || !MATH::Matrix4f::AreEquals(c.streamProjection, b.projection)) {
				c.projection = renderer.createUniformBuffer<MATH::Matrix4f>(b.projection);
				c.streamProjection = b.projection;
			}
			++mStatistics.meshUploads;
		}
		else {
			uint64_t h = 1469598103934665603ull;
			for (auto& v : b.vertices) {
				hash(h, &v.position, sizeof(v.position));
				hash(h, &v.texCoord, sizeof(v.texCoord));
				hash(h, &v.m_Weights, sizeof(v.m_Weights));
				hash(h, &v.normal, sizeof(v.normal));
				hash(h, &v.tangent, sizeof(v.tangent));
				if (b.lighting.lights || b.lighting.projectionPages[0]) {
					hash(h, &v.bitangent, sizeof(v.bitangent));
				}
			}
			hash(h, b.indices.data(), b.indices.size() * sizeof(unsigned));
			hash(h, &b.projection, sizeof(b.projection));
			hash(h, &b.effects, sizeof(b.effects));
			if (b.lighting.lights) {
				hash(h, &b.lighting.regions, sizeof(b.lighting.regions));
			}
			if (!c.mesh || c.hash != h || !c.streams.empty()) {
				c.streams.clear();
				c.mesh = RENDER::CreateMesh(b.vertices, b.indices);
				c.projection = renderer.createUniformBuffer<MATH::Matrix4f>(b.projection);
				if (b.sdf) {
					c.effects = renderer.createUniformBuffer<SdfEffects>(b.effects);
				}
				if (b.lighting.lights) {
					c.regions = renderer.createUniformBuffer<SpriteRegions>(b.lighting.regions);
				}
				c.hash = h;
				++mStatistics.meshUploads;
			}
		}
		if (!c.mesh) {
			throw std::runtime_error("Vector GUI mesh upload unavailable for active backend");
		}
		if (b.mask.stack) {
			if (!mMaskedMaterial) {
				mMaskedMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource("/materials/render/portable/guiMask.mat");
			}
			renderer.setShader(mMaskedMaterial->getShader());
			if (!c.maskBuffer || !(b.mask == c.mask) || !(b.effects == c.maskEffects)) {
				c.maskBuffer = RENDER::createMaskBuffer(renderer, b.mask, b.effects.metrics, b.effects.outline, b.effects.shadow);
				c.mask = b.mask;
				c.maskEffects = b.effects;
			}
			renderer.setUniformBuffer("engine_GuiMask", c.maskBuffer);
			auto texture = b.texture;
			if (!b.mask.stack->images.empty()) {
				auto& atlas = mMaskAtlases[b.mask.stack->images];
				if (!atlas.texture) {
					atlas.texture = RENDER::createMaskAtlas(renderer, b.mask.stack->images);
				}
				atlas.seen = mFrame;
				texture = atlas.texture;
			}
			renderer.setTexture("MaskAtlas", texture);
		}
		else {
			c.mask = {};
			c.maskBuffer.reset();
			renderer.setShader(b.shader);
		}
		renderer.setDepth(b.depth);
		renderer.setCull(RENDER::CullFace::NONE);
		renderer.setBlending(b.blend);
		if (b.clipped) {
			renderer.setScissor(b.clip);
		}
		else {
			renderer.resetScissor();
		}
#ifdef XR_USE_GRAPHICS_API_VULKAN
		if (RENDER::DriverInterface::settings.xrMultiview) {
			// Screen-space batches share an orthographic projection. World panels need both poses.
			const auto projections
				= MATH::Matrix4f::AreEquals(mStereoProjection[0], b.projection) ? mStereoProjection : std::array { b.projection, b.projection };
			renderer.setUniformBuffer("engine_Gui", renderer.createUniformBuffer(projections));
		}
		else
#endif
			renderer.setUniformBuffer("engine_Gui", c.projection);
		renderer.setTexture("Image", b.texture);
		if (b.lighting.flatLights) {
			renderer.setUniformBuffer("engine_Lighting2D", b.lighting.flatLights);
			renderer.setTexture("NormalMap", b.lighting.normal ? b.lighting.normal : b.texture);
			renderer.setTexture("EmissionMap", b.lighting.emission ? b.lighting.emission : b.texture);
		}
		if (b.mask.stack || b.lighting.projectionPages[0]) {
			constexpr const char* names[] = { "ImageB", "ImageC", "ImageD" };
			for (size_t page = 0; page < 3; ++page) {
				auto& texture = b.lighting.projectionPages[page];
				renderer.setTexture(names[page], texture ? texture : b.texture);
			}
		}
		if (b.lighting.lights) {
			// Keep a valid sampler on backends requiring every descriptor to be bound.
			renderer.setUniformBuffer("engine_SpriteRegions", c.regions);
			renderer.setTexture("NormalMap", b.lighting.normal ? b.lighting.normal : b.texture);
			renderer.setTexture("OrmMap", b.lighting.orm ? b.lighting.orm : b.texture);
			renderer.setTexture("NextImage", b.lighting.nextColor ? b.lighting.nextColor : b.texture);
			renderer.setTexture("NextNormal", b.lighting.nextNormal ? b.lighting.nextNormal : b.texture);
			renderer.setTexture("NextOrm", b.lighting.nextOrm ? b.lighting.nextOrm : b.texture);
			renderer.setTexture("SelfShadow", b.lighting.selfShadow ? b.lighting.selfShadow : b.texture);
			renderer.setTexture("NextSelfShadow", b.lighting.nextSelfShadow ? b.lighting.nextSelfShadow : b.texture);
			renderer.setStorageBuffer("engine_Lights", b.lighting.lights);
		}
		if (b.sdf && !b.mask.stack) {
			renderer.setUniformBuffer("engine_Sdf", c.effects);
		}
		renderer.draw(c.mesh, RENDER::PrimitiveMode::TRIANGLES, 1);
	}
	renderer.resetScissor();
	mBatchOffset = end;
	renderer.resetBlending();
	renderer.resetDepth();
	std::erase_if(mComponents, [&](auto& entry) { return entry.second.seen + 2 < mFrame; });
	std::erase_if(mMaskAtlases, [&](const auto& entry) { return entry.second.seen + 2 < mFrame; });
	std::erase_if(mFonts, [&](auto& entry) { return entry.second.seen + 2 < mFrame; });
	mStatistics.batches = mBatches.size();
	if (std::getenv("IKIGAI_VECTOR_STATS")) {
		std::cout << "VECTOR_STATS pass=" << (mWorld ? "world" : "screen") << " frame=" << mFrame << " geometry=" << mStatistics.geometryBuilds
				  << " layout=" << mStatistics.textLayouts << " atlas=" << mStatistics.atlasUploads << " mesh=" << mStatistics.meshUploads
				  << " batches=" << mStatistics.batches << '\n';
	}
}
}
