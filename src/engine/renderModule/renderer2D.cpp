#include "renderer2D.h"
#include "coreModule/ecs/components/camera2DComponent.h"
#include "coreModule/ecs/components/light2DComponent.h"
#include "coreModule/ecs/components/nineSliceComponent.h"
#include "coreModule/ecs/components/parallaxLayerComponent.h"
#include "coreModule/ecs/components/shadowOccluder2DComponent.h"
#include "coreModule/ecs/components/sprite2DComponent.h"
#include "coreModule/ecs/components/tileMapComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "renderModule/render.h"
#include "renderModule/vectorGraphics/vectorRenderer.h"
#include "resourceModule/materialManager.h"
#include "sceneModule/scene.h"
#include "utilsModule/serviceManager.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

namespace IKIGAI::RENDER {
namespace {
	using namespace DRAW2D;
	using namespace ECS;
	using Matrix = MATH::Matrix4f;
	struct Entry {
		Object* object = nullptr;
		int layer = 0;
		int order = 0;
		float y = 0;
		bool tile = false;
	};
	struct LightBlock {
		Rect ambient {};
		Rect counts {};
		std::array<Rect, 8> positions {};
		std::array<Rect, 8> colors {};
		std::array<Rect, 8> cones {};
		std::array<Rect, 64> edges {};
	};
	static_assert(sizeof(LightBlock) == 90 * 16);
	struct Layer {
		LightBlock block {};
		std::shared_ptr<UniformBufferInterface> buffer {};
	};
	struct Plane {
		Vec origin {};
		Vec x {};
		Vec y {};
		Vec point(float u, float v) const {
			return origin + x * u + y * v;
		}
		bool visible(Vec start, Vec extent, const View& view) const {
			Vec center = point(start.x + extent.x * .5f, start.y + extent.y * .5f);
			Vec half { (std::abs(x.x * extent.x) + std::abs(y.x * extent.y)) * .5f, (std::abs(x.y * extent.x) + std::abs(y.y * extent.y)) * .5f };
			return view.visible(center - half, center + half);
		}
	};
	Plane plane(const Object& o, const View& view, bool parallax = true) {
		auto m = o.tryGetTransform()->getRenderMatrix();
		Vec position { m(0, 3), m(1, 3) };
		Vec factor { 1, 1 };
		if (parallax) {
			if (auto p = o.getComponent<ParallaxLayerComponent>()) {
				position = position + p->offset();
				factor = p->settings().Factor;
			}
		}
		return { view.project(position, factor), { m(0, 0) * view.scale, m(1, 0) * view.scale }, { m(0, 1) * view.scale, m(1, 1) * view.scale } };
	}
	struct Mesh2D {
		std::vector<Vertex> vertices {};
		std::vector<unsigned> indices {};
		void quad(const Plane& p, Rect box, Rect uv, Rect tint, bool snap) {
			auto base = static_cast<unsigned>(vertices.size());
			auto add = [&](float x, float y) {
				auto v = p.point(box.x + x * box.z, box.y + y * box.w);
				if (snap) {
					v = { std::round(v.x), std::round(v.y) };
				}
				vertices.emplace_back(MATH::Vector3f { v.x, v.y, 0 }, Vec { uv.x + x * uv.z, uv.y + y * uv.w });
				vertices.back().m_Weights = tint;
			};
			add(0, 0);
			add(1, 0);
			add(1, 1);
			add(0, 1);
			for (unsigned i : { 0, 1, 2, 2, 3, 0 }) {
				indices.push_back(base + i);
			}
		}
	};
	Blending blending(Blend mode) {
		using B = BlendMode;
		if (mode == Blend::Multiply) {
			return { B::DST_COLOR, B::ONE_MINUS_SRC_ALPHA, B::ONE, B::ONE_MINUS_SRC_ALPHA };
		}
		return { B::SRC_ALPHA, mode == Blend::Additive ? B::ONE : B::ONE_MINUS_SRC_ALPHA, B::ONE, B::ONE_MINUS_SRC_ALPHA };
	}
	void drawSprite(Mesh2D& mesh, const Object& o, const Sprite2DComponent& sprite, Plane p, const View& view) {
		auto& s = sprite.settings();
		auto pixels = sprite.sheet().pixels();
		auto uv = sprite.sheet().uv(sprite.frame());
		if (s.FlipX) {
			uv.x += uv.z;
			uv.z = -uv.z;
		}
		if (s.FlipY) {
			uv.y += uv.w;
			uv.w = -uv.w;
		}
		Vec size { s.Size.x > 0 ? s.Size.x : pixels.x, s.Size.y > 0 ? s.Size.y : pixels.y };
		auto nine = o.getComponent<NineSliceComponent>();
		if (nine) {
			auto overrideSize = nine->settings().Size;
			if (overrideSize.x > 0) {
				size.x = overrideSize.x;
			}
			if (overrideSize.y > 0) {
				size.y = overrideSize.y;
			}
		}
		p.origin = p.point(-s.Pivot.x * size.x, -s.Pivot.y * size.y);
		auto scroll = o.getComponent<ParallaxLayerComponent>();
		const float width = std::abs(p.x.x * size.x);
		const float height = std::abs(p.y.y * size.y);
		const bool aligned = std::abs(p.y.x) < .0001f && std::abs(p.x.y) < .0001f && width > 0 && height > 0;
		const auto xs = repeats(p.origin.x + std::min(0.f, p.x.x * size.x), width, view.size.x, aligned && scroll && scroll->settings().RepeatX);
		const auto ys = repeats(p.origin.y + std::min(0.f, p.y.y * size.y), height, view.size.y, aligned && scroll && scroll->settings().RepeatY);
		if (int64_t(xs.last - xs.first + 1) * (ys.last - ys.first + 1) > 65536) {
			throw std::length_error("Too many parallax copies");
		}
		std::vector<Patch> patches;
		if (nine) {
			patches = slice(size, uv, pixels, nine->settings().Margins, nine->settings().Fill);
		}
		for (int y = ys.first; y <= ys.last; ++y) {
			for (int x = xs.first; x <= xs.last; ++x) {
				auto copy = p;
				copy.origin = copy.origin + Vec { x * width, y * height };
				if (!copy.visible({}, size, view)) {
					continue;
				}
				if (nine) {
					for (auto& patch : patches) {
						mesh.quad(copy, patch.box, patch.uv, s.Tint, view.snap);
					}
				}
				else {
					mesh.quad(copy, { 0, 0, size.x, size.y }, uv, s.Tint, view.snap);
				}
			}
		}
	}
	void drawTiles(Mesh2D& mesh, const TileMapComponent& map, const Plane& p, const View& view) {
		auto& s = map.settings();
		auto cell = s.CellSize;
		for (const auto& chunk : map.grid().chunks()) {
			Vec start { chunk.origin.x * cell.x, chunk.origin.y * cell.y };
			Vec size { (chunk.end.x - chunk.origin.x) * cell.x, (chunk.end.y - chunk.origin.y) * cell.y };
			if (chunk.quads.empty() || !p.visible(start, size, view)) {
				continue;
			}
			for (const auto& q : chunk.quads) {
				Vec xy { q.cell.x * cell.x, q.cell.y * cell.y };
				if (p.visible(xy, cell, view)) {
					mesh.quad(p, { xy.x, xy.y, cell.x, cell.y }, map.sheet().uv(map.frame(q)), s.Tint, view.snap);
				}
			}
		}
	}
	void gatherLights(const Object& o, std::array<Layer, 32>& layers, const View& view) {
		if (auto light = o.getComponent<Light2DComponent>()) {
			auto& s = light->settings();
			auto& block = layers[s.LightLayer].block;
			auto p = plane(o, view);
			const float r = s.Radius * view.scale;
			if (block.counts.x < block.positions.size() && view.visible(p.origin - Vec { r, r }, p.origin + Vec { r, r })) {
				const int i = int(block.counts.x++);
				block.positions[i] = { p.origin.x, p.origin.y, r, s.Height * view.scale };
				block.colors[i] = { s.Color.x, s.Color.y, s.Color.z, s.Intensity };
				const float angle = s.DirectionDegrees * .01745329252f + std::atan2(p.x.y, p.x.x);
				block.cones[i] = { std::cos(angle), std::sin(angle), std::cos(s.ConeDegrees * .00872664626f), s.Shadows ? 1.f : 0.f };
			}
		}
		if (auto shadow = o.getComponent<ShadowOccluder2DComponent>()) {
			auto& s = shadow->settings();
			auto& block = layers[s.LightLayer].block;
			auto p = plane(o, view);
			for (size_t i = 0; i < s.Points.size() && block.counts.y < block.edges.size(); ++i) {
				if (i + 1 == s.Points.size() && !s.Closed) {
					break;
				}
				auto a = s.Points[i];
				auto b = s.Points[(i + 1) % s.Points.size()];
				auto start = p.point(a.x, a.y);
				auto end = p.point(b.x, b.y);
				block.edges[int(block.counts.y++)] = { start.x, start.y, end.x, end.y };
			}
		}
	}
}
void drawWorld2D(SCENE_SYSTEM::Scene& scene, Renderer& renderer, VECTOR::VectorRenderer& batch, Vec viewport, const Matrix& projection,
	MaterialInterface& plain, std::shared_ptr<MaterialInterface>& lit) {
	std::vector<Entry> entries;
	const Camera2DComponent* camera = nullptr;
	for (const auto& o : scene.getObjects()) {
		if (!o->getIsActive() || !o->tryGetTransform()) {
			continue;
		}
		if (auto c = o->getComponent<Camera2DComponent>(); c && (!camera || c->settings().Priority > camera->settings().Priority)) {
			camera = c.get();
		}
		if (!o->getIsVisible()) {
			continue;
		}
		if (auto tile = o->getComponent<TileMapComponent>(); tile && tile->sheet().image) {
			entries.push_back({ o.get(), tile->settings().Layer, tile->settings().Order, 0, true });
		}
		if (auto sprite = o->getComponent<Sprite2DComponent>(); sprite && sprite->sheet().image) {
			auto& s = sprite->settings();
			entries.push_back({ o.get(), s.Layer, s.Order, s.YSort ? o->tryGetTransform()->getWorldPosition().y : 0.f, false });
		}
	}
	if (entries.empty()) {
		return;
	}
	View view { viewport, viewport * .5f };
	MATH::Vector3f ambient { .3f, .3f, .3f };
	if (camera) {
		auto& s = camera->settings();
		const auto pos = camera->obj.get().tryGetTransform()->getWorldPosition();
		view.center = { pos.x, pos.y };
		view.scale = s.Zoom * (s.ReferenceHeight > 0 ? viewport.y / s.ReferenceHeight : 1.f);
		view.snap = s.PixelPerfect;
		if (view.snap && view.scale >= 1.f) {
			view.scale = std::round(view.scale);
		}
		auto limit = [](float& c, float low, float extent, float span) {
			if (extent > 0) {
				c = span >= extent ? low + extent * .5f : std::clamp(c, low + span * .5f, low + extent - span * .5f);
			}
		};
		limit(view.center.x, s.Bounds.x, s.Bounds.z, viewport.x / view.scale);
		limit(view.center.y, s.Bounds.y, s.Bounds.w, viewport.y / view.scale);
		ambient = s.Ambient;
	}
	std::stable_sort(entries.begin(), entries.end(),
		[](const Entry& a, const Entry& b) { return std::tie(a.layer, a.order, a.y) < std::tie(b.layer, b.order, b.y); });
	std::array<Layer, 32> layers {};
	for (const auto& o : scene.getObjects()) {
		if (o->getIsActive() && o->getIsVisible() && o->tryGetTransform()) {
			gatherLights(*o, layers, view);
		}
	}
	for (auto& entry : entries) {
		auto& o = *entry.object;
		auto p = plane(o, view);
		Mesh2D mesh;
		auto submit = [&](const auto& component) {
			if (mesh.vertices.empty()) {
				return;
			}
			const auto& s = component.settings();
			const auto& sheet = component.sheet();
			VECTOR::SpriteLighting sampling {};
			auto* material = &plain;
			if (s.Lit || s.Blend == Blend::Multiply) {
				if (!lit) {
					lit = UTILS::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource("/materials/render/flatLit.mat");
				}
				material = lit.get();
				auto& layer = layers[s.LightLayer];
				if (!layer.buffer) {
					layer.block.ambient = { ambient.x, ambient.y, ambient.z, 1 };
					layer.buffer = renderer.createUniformBuffer<LightBlock>(layer.block);
				}
				sampling.flatLights = layer.buffer;
				sampling.normal = sheet.normal;
				sampling.emission = sheet.emission;
				for (auto& v : mesh.vertices) {
					v.normal = { s.Lit ? 1.f : 0.f, sheet.normal ? 1.f : 0.f, sheet.emission ? 1.f : 0.f };
					v.tangent = { std::atan2(p.x.y, p.x.x), s.Blend == Blend::Multiply ? 1.f : 0.f, p.x.x * p.y.y - p.x.y * p.y.x < 0 ? -1.f : 1.f };
					if constexpr (requires { s.FlipX; }) {
						if (s.FlipX) {
							v.tangent.x += 3.14159265f;
							v.tangent.z = -v.tangent.z;
						}
						if (s.FlipY) {
							v.tangent.z = -v.tangent.z;
						}
					}
				}
			}
			batch.enqueue(std::move(mesh.vertices), mesh.indices, sheet.image, material->getShader(), projection, blending(s.Blend),
				{ DepthFunction::ALWAYS, false }, {}, false, false, {}, sampling);
		};
		if (entry.tile) {
			auto map = o.getComponent<TileMapComponent>();
			drawTiles(mesh, *map, p, view);
			submit(*map);
		}
		else {
			auto sprite = o.getComponent<Sprite2DComponent>();
			drawSprite(mesh, o, *sprite, p, view);
			submit(*sprite);
		}
	}
}
}
