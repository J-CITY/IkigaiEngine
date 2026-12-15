#include "hairRenderer.h"
#include "backends/interface/materialInterface.h"
#include "backends/interface/meshInterface.h"
#include "backends/meshFactory.h"
#include "coreModule/ecs/components/hairComponent.h"
#include "drawable.h"
#include "frustum.h"
#include "primitiveRender.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::RENDER {
using Vec = HAIR::Vec;
struct HairRenderData {
	std::shared_ptr<MaterialInterface> material = {};
	std::shared_ptr<MeshInterface> mesh = {};
	std::vector<Vertex> vertices = {};
	std::vector<uint32_t> indices = {};
	std::unique_ptr<PrimitiveRender> debug = {};
	bool reduced = false;
};
namespace {
	VertexLayout layout() {
		VertexLayout result;
		result.streams = { { 0, sizeof(Vertex), VertexInputRate::PerVertex } };
		result.attributes = { { 0, 0, VertexFormat::Float3, offsetof(Vertex, position) }, { 1, 0, VertexFormat::Float2, offsetof(Vertex, texCoord) },
			{ 2, 0, VertexFormat::Float3, offsetof(Vertex, normal) }, { 3, 0, VertexFormat::Float3, offsetof(Vertex, tangent) },
			{ 4, 0, VertexFormat::Float3, offsetof(Vertex, bitangent) },
#if defined(USING_GLES) && defined(IKIGAI_GLES_VERSION) && IKIGAI_GLES_VERSION < 300
			{ 5, 0, VertexFormat::Float4, offsetof(Vertex, m_BoneIDs) },
#else
			{ 5, 0, VertexFormat::Int4, offsetof(Vertex, m_BoneIDs) },
#endif
			{ 6, 0, VertexFormat::Float4, offsetof(Vertex, m_Weights) } };
		return result;
	}
	void appendCard(HairRenderData& data, const HAIR::Guide& guide, const ECS::HairComponent::Guide& style, bool topology) {
		const auto& points = guide.particles;
		const size_t last = points.size() - 1;
		Vec across = guide.widthAxis;
		const float width = style.Width * across.magnitude();
		Vec direction = { 0, -1, 0 };
		for (size_t i = 0;; i = std::min(last, i + (data.reduced ? 2u : 1u))) {
			const auto delta = points[std::min(last, i + 1)].position - points[i ? i - 1 : 0].position;
			if (delta.squareMagnitude() > 1e-12f) {
				direction = delta * (1.f / delta.magnitude());
			}
			// Parallel transport of the width axis keeps the card attached to the scalp as the view changes.
			across -= direction * direction.dot(across);
			if (across.squareMagnitude() < 1e-12f) {
				across = direction.cross(std::abs(direction.x) < .9f ? Vec { 1, 0, 0 } : Vec { 0, 1, 0 });
			}
			across *= 1.f / across.magnitude();
			const Vec normal = across.cross(direction);
			const float v = float(i) / last;
			const Vec halfWidth = across * (.5f * width * std::lerp(1.f, style.TipWidth, v * v));
			const auto index = static_cast<uint32_t>(data.vertices.size());
			data.vertices.emplace_back(points[i].position - halfWidth, MATH::Vector2f { 0, v }, normal, across, direction);
			data.vertices.emplace_back(points[i].position + halfWidth, MATH::Vector2f { 1, v }, normal, across, direction);
			if (topology && i) {
				data.indices.insert(data.indices.end(), { index - 2, index - 1, index, index, index - 1, index + 1 });
			}
			if (i == last) {
				break;
			}
		}
	}
}
PrimitiveRender* HairRenderer::prepare(SCENE_SYSTEM::Scene& scene) {
	PrimitiveRender* debug = nullptr;
	scene.getWorld().getComponentManager()->forEach<ECS::HairComponent>([&](ECS::Entity, ECS::HairComponent& hair) {
		if (!hair.mReady || !hair.obj->getIsActive() || !hair.obj->getIsVisible() || !scene.getObjectIndex(hair.obj.get())) {
			return;
		}
		if (!hair.mRenderData) {
			hair.mRenderData = std::make_shared<HairRenderData>();
		}
		auto& data = *hair.mRenderData;
		if (hair.mDescriptor.Debug) {
			if (!debug) {
				if (!data.debug) {
					data.debug = std::make_unique<PrimitiveRender>();
				}
				debug = data.debug.get();
				debug->clear();
			}
			const PrimitiveStyle contact { { 1, .45f, .12f, 1 }, 1.f, false };
			for (const auto& c : hair.mColliders) {
				if ((c.start - c.end).squareMagnitude() < 1e-12f) {
					debug->sphere(c.start, c.radius, 16, contact);
				}
				else {
					debug->capsule(c.start, c.end, c.radius, 16, contact);
				}
			}
			for (const auto& guide : hair.mGuides) {
				for (size_t i = 1; i < guide.particles.size(); ++i) {
					debug->line(guide.particles[i - 1].position, guide.particles[i].position, { { .1f, 1, .7f, 1 }, 2.f, false });
				}
			}
		}
		const bool topology = !data.mesh || data.reduced != hair.mReduced;
		data.reduced = hair.mReduced;
		data.vertices.clear();
		if (topology) {
			data.indices.clear();
		}
		for (size_t i = 0; i < hair.mGuides.size(); ++i) {
			const auto& style = hair.mDescriptor.Guides[i];
			if (style.Width > 0) {
				appendCard(data, hair.mGuides[i], style, topology);
			}
		}
		if (data.vertices.empty()) {
			return;
		}
		if (!data.material) {
			data.material = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(hair.mDescriptor.Material);
			if (!data.material || !data.material->isBlendable() || !data.material->hasShader()) {
				throw std::invalid_argument("Hair cards require a transparent material");
			}
		}
		BoundingSphere bounds { data.vertices.front().position, 0 };
		for (const auto& v : data.vertices) {
			bounds.radius = std::max(bounds.radius, (v.position - bounds.position).squareMagnitude());
		}
		bounds.radius = std::sqrt(bounds.radius);
		if (topology) {
			MeshData mesh;
			mesh.vertexCount = data.vertices.size();
			mesh.layout = layout();
			mesh.indices = data.indices;
			mesh.streams = { VertexStreamData::From(0, data.vertices) };
			mesh.bounds = bounds;
			data.mesh = CreateMesh(mesh);
		}
		else {
			data.mesh->updateVertexStream(0, std::as_bytes(std::span(data.vertices)), data.vertices.size());
			data.mesh->setBoundingSphere(bounds);
		}
	});
	return debug;
}
void HairRenderer::append(ECS::HairComponent& hair, RenderChunk& output, Vec camera, const Frustum* frustum) {
	if (!hair.mReady || !hair.mRenderData || !hair.mRenderData->mesh) {
		return;
	}
	const auto& data = *hair.mRenderData;
	const auto& bounds = data.mesh->getBoundingSphere();
	const auto center = bounds.position;
	if (frustum && !frustum->sphereInFrustum(center.x, center.y, center.z, bounds.radius)) {
		return;
	}
	Drawable card {};
	card.prevWorld = MATH::Matrix4f::Identity;
	card.world = MATH::Matrix4f::Identity;
	card.mesh = data.mesh;
	card.material = data.material;
	card.OwnerId = static_cast<int>(hair.obj->getID().getUniqueId());
	card.hairCards = true;
	output.transparentDrawablesForward.emplace((camera - center).magnitude(), std::move(card));
}
}
