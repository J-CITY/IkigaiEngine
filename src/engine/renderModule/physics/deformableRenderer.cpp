#include "deformableRenderer.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/ropeComponent.h"
#include "physicsCommon/surface.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/modelInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <cstddef>

namespace IKIGAI::RENDER {
namespace {
	using SurfaceVertex = Vertex;
	constexpr unsigned sides = 8;
	constexpr unsigned stride = sides + 1; // Duplicate the seam for continuous texture coordinates.
	// Transport the radial axis along the chain to avoid flips at vertical segments.
	PHYSICS_COMMON::Surface<MATH::Vector3f> ropeSurface(const PHYSICS::SoftBody& rope) {
		using Vec = MATH::Vector3f;

		PHYSICS_COMMON::Surface<Vec> result;
		const auto count = rope.particles.size();
		result.positions.reserve(count * stride);
		result.normals.reserve(count * stride);
		result.indices.reserve((count - 1) * sides * 6);
		Vec radial { 1, 0, 0 };
		Vec tangent { 0, 1, 0 };
		for (unsigned i = 0; i < count; ++i) {
			const Vec center = rope.particles[i].position;
			result.center += center;
			const auto direction = rope.particles[std::min<size_t>(i + 1, count - 1)].position - rope.particles[i ? i - 1 : 0].position;
			if (direction.squareMagnitude() > 1e-12f) {
				tangent = direction * (1.f / direction.magnitude());
			}
			radial -= tangent * tangent.dot(radial);
			if (radial.squareMagnitude() < 1e-8f) {
				radial = tangent.cross(std::abs(tangent.y) < .9f ? Vec { 0, 1, 0 } : Vec { 1, 0, 0 });
			}
			radial = radial * (1.f / radial.magnitude());
			const auto binormal = tangent.cross(radial);
			for (unsigned j = 0; j <= sides; ++j) {
				const float angle = 6.283185307f * j / sides;
				auto normal = radial * std::cos(angle) + binormal * std::sin(angle);
				result.normals.push_back(normal);
				result.positions.push_back(center + normal * rope.radius);
				if (i && j < sides) {
					const auto a = (i - 1) * stride + j;
					const auto b = a + 1;
					result.indices.insert(result.indices.end(), { a, b, a + stride, b, b + stride, a + stride });
				}
			}
		}
		result.center *= 1.f / static_cast<float>(count);
		for (const auto& p : rope.particles) {
			result.radius = std::max(result.radius, (p.position - result.center).magnitude());
		}
		return result;
	}
	VertexLayout layout() {
		VertexLayout result;
		result.streams = { { 0, sizeof(SurfaceVertex), VertexInputRate::PerVertex, 1 } };
		result.attributes = { { 0, 0, VertexFormat::Float3, offsetof(SurfaceVertex, position) },
			{ 1, 0, VertexFormat::Float2, offsetof(SurfaceVertex, texCoord) }, { 2, 0, VertexFormat::Float3, offsetof(SurfaceVertex, normal) },
			{ 3, 0, VertexFormat::Float3, offsetof(SurfaceVertex, tangent) }, { 4, 0, VertexFormat::Float3, offsetof(SurfaceVertex, bitangent) },
#if defined(USING_GLES) && defined(IKIGAI_GLES_VERSION) && IKIGAI_GLES_VERSION < 300
			{ 5, 0, VertexFormat::Float4, offsetof(SurfaceVertex, m_BoneIDs) },
#else
			{ 5, 0, VertexFormat::Int4, offsetof(SurfaceVertex, m_BoneIDs) },
#endif
			{ 6, 0, VertexFormat::Float4, offsetof(SurfaceVertex, m_Weights) } };
		return result;
	}
}
void DeformableRenderer::update(SCENE_SYSTEM::Scene& scene) {
	++mFrame;
	for (auto& object : scene.getObjects()) {
		if (!object->isAlive() || !object->getIsActive()) {
			continue;
		}
		auto renderer = object->getComponent<ECS::ModelRenderer>();
		if (!renderer) {
			continue;
		}
		std::shared_ptr<ECS::Physics3DLease> lease;
		if (auto c = object->getComponent<ECS::SoftBody3DComponent>()) {
			lease = c->runtime;
		}
		if (auto c = object->getComponent<ECS::Cloth3DComponent>()) {
			lease = c->runtime;
		}
		auto rope = object->getComponent<ECS::RopeComponent>();
		if (rope) {
			lease = rope->runtime;
		}
		auto world = lease ? lease->world.lock() : nullptr;
		if (!world) {
			continue;
		}
		auto* s = world->softBody(lease->id);
		if (!s || (rope ? s->particles.size() < 2 : s->triangles.empty())) {
			continue;
		}
		auto snapshot = rope ? ropeSurface(*s) : PHYSICS_COMMON::surface<PHYSICS::Particle>(s->particles, s->triangles);
		auto& entry = mEntries[lease.get()];
		bool create = entry.lease.expired() || entry.lease.lock() != lease || entry.vertices != snapshot.positions.size()
			|| entry.indices != snapshot.indices.size();
		if (create) {
			entry.uv.resize(snapshot.positions.size());
		}
		auto rotation = MATH::QuaternionF::ToMatrix3(lease->particleFrameRotation);
		auto origin = lease->particleFramePosition;
		std::vector<SurfaceVertex> vertices(snapshot.positions.size());
		for (std::size_t i = 0; i < vertices.size(); ++i) {
			auto& v = vertices[i];
			v.position = rotation.transformTranspose(snapshot.positions[i] - origin);
			v.normal = rotation.transformTranspose(snapshot.normals[i]);
			auto axis = std::abs(v.normal.y) < 0.9f ? MATH::Vector3f(0, 1, 0) : MATH::Vector3f(1, 0, 0);
			v.tangent = MATH::Vector3f::Normalize(axis.cross(v.normal));
			v.bitangent = v.normal.cross(v.tangent);
			// Planar UVs remain tied to the undeformed surface on creation.
			if (create) {
				entry.uv[i] = rope ? std::array<float, 2> { float(i % stride) / sides, float(i / stride) / float(s->particles.size() - 1) }
								   : std::array<float, 2> { v.position.x, v.position.y };
			}
			v.texCoord = { entry.uv[i][0], entry.uv[i][1] };
		}
		BoundingSphere bounds { rotation.transformTranspose(snapshot.center - origin), snapshot.radius + s->radius };
		if (create) {
			MeshData data;
			data.layout = layout();
			data.vertexCount = vertices.size();
			data.indices = snapshot.indices;
			data.streams = { VertexStreamData::From(0, vertices) };
			data.bounds = bounds;
			entry.mesh = CreateMesh(data);
			entry.model = CreateEmptyModel();
			if (!entry.model) {
				throw std::runtime_error("Deformable surface requires a supported mesh backend");
			}
			entry.model->setMeshes({ entry.mesh });
			entry.model->setMaterialNames({ "Physics surface" });
			entry.vertices = vertices.size();
			entry.indices = snapshot.indices.size();
			entry.lease = lease;
		}
		else {
			entry.mesh->updateVertexStream(0, std::as_bytes(std::span(vertices)), vertices.size());
		}
		entry.mesh->setBoundingSphere(bounds);
		entry.model->computeBoundingSphere();
		entry.frame = mFrame;
		if (renderer->getModel() != entry.model) {
			renderer->setModel(entry.model);
		}
		else {
			object->componentChangedEvent.run(renderer);
		}
	}
	std::erase_if(mEntries, [&](auto& e) { return e.second.frame != mFrame || e.second.lease.expired(); });
}
}

#endif // USE_PHYSICS_3D
