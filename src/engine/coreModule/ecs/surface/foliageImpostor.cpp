#include "foliageImpostor.h"
#include "coreModule/ecs/components/directionalSpriteComponent.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/modelInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "renderModule/render.h"
#include "resourceModule/serviceManager.h"
#include <cmath>

namespace IKIGAI::ECS {
namespace {
	std::shared_ptr<RENDER::MaterialInterface> makeMaterial(const std::string& path, const std::string& shader) {
		RENDER::MaterialResource descriptor;
		descriptor.path = path;
		descriptor.NeedFileWatch = false;
		descriptor.ShaderPath = shader;
		descriptor.IsDeferred = true;
		descriptor.PbrLayers.AlphaMode = RENDER::PbrAlphaMode::Masked;
		descriptor.PbrLayers.AlphaCutoff = .4f;
		descriptor.Uniforms["data_UBOu_Metallic"] = 0.f;
		descriptor.Uniforms["data_UBOu_Roughness"] = .85f;
		descriptor.Uniforms["data_UBOu_EnableNormalMapping"] = true;
		return RESOURCES::ServiceManager::Get<RENDER::Renderer>().createMaterial(descriptor);
	}
}
void FoliageImpostor::addView(float yaw, float elevation, float unitsPerPixel, const DirectionalSpriteFrame& frame) {
	auto& material = pageMaterials[frame.texture];
	if (!material) {
		material = makeMaterial(frame.texture->getPath(), "/shaders/render/portable/vegetation.shader");
		material->set("u_AlbedoMap", frame.texture);
		material->set("u_NormalMap", frame.normal);
	}
	const MATH::Vector3f right { std::cos(yaw), 0, -std::sin(yaw) };
	const MATH::Vector3f up { -std::sin(yaw) * std::sin(elevation), std::cos(elevation), -std::cos(yaw) * std::sin(elevation) };
	auto corner = [&](float u, float v) {
		const auto position = (right * (frame.left + u * frame.width) + up * (frame.top - v * frame.height)) * unitsPerPixel;
		// The baker encodes object-space normals in Blender axes. Store their
		// engine-space basis in TBN, independently of the capture plane.
		return Vertex(position, { frame.u + u * frame.du, frame.v + v * frame.dv }, { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, -1 });
	};
	auto model = RENDER::CreateEmptyModel();
	model->getMeshes().push_back(RENDER::CreateMesh({ corner(0, 1), corner(1, 1), corner(1, 0), corner(0, 0) }, { 0, 1, 2, 0, 2, 3 }, 0));
	model->computeBoundingSphere();
	rings[elevation].emplace(yaw, View { std::move(model), material });
}
void FoliageImpostor::buildGpuView(std::shared_ptr<RENDER::TextureInterface> table, const MATH::Vector3f& center) {
	const auto& source = rings.begin()->second.begin()->second;
	auto material = makeMaterial(table->getPath(), "/shaders/render/portable/foliageImpostor.shader");
	material->useSurfaceGeometryShader(true);
	material->set("u_ViewTable", table);
	material->set("u_AlbedoMap", source.material->get("u_AlbedoMap"));
	material->set("u_NormalMap", source.material->get("u_NormalMap"));
	auto vertex = [&](float u, float v) { return Vertex(center, { u, v }); };
	auto mesh = RENDER::CreateMesh({ vertex(0, 1), vertex(1, 1), vertex(1, 0), vertex(0, 0) }, { 0, 1, 2, 0, 2, 3 }, 0);
	// Vertex displacement covers every baked plane, so CPU culling needs their union.
	float radius = 0;
	for (const auto& [angle, ring] : rings) {
		for (const auto& [yaw, view] : ring) {
			const auto& bounds = view.model->getBoundingSphere();
			radius = std::max(radius, MATH::Vector3f::Distance(center, bounds.position) + bounds.radius);
		}
	}
	mesh->setBoundingSphere({ center, radius });
	auto model = RENDER::CreateEmptyModel();
	model->getMeshes().push_back(std::move(mesh));
	model->computeBoundingSphere();
	gpu = { std::move(model), std::move(material) };
}
const FoliageImpostor::View& FoliageImpostor::select(const MATH::Vector3f& direction) const {
	const float elevation = std::atan2(direction.y, std::hypot(direction.x, direction.z));
	auto ring = rings.lower_bound(elevation);
	if (ring != rings.begin() && (ring == rings.end() || elevation - std::prev(ring)->first <= ring->first - elevation)) {
		--ring;
	}
	const float turn = 2.f * MATH::PI;
	const float yaw = std::atan2(direction.x, direction.z);
	const float angle = yaw < 0 ? yaw + turn : yaw;
	const auto& views = ring->second;
	auto next = views.lower_bound(angle);
	if (next == views.end()) {
		next = views.begin();
	}
	const auto previous = std::prev(next == views.begin() ? views.end() : next);
	const float left = std::fmod(angle - previous->first + turn, turn);
	const float right = std::fmod(next->first - angle + turn, turn);
	return left <= right ? previous->second : next->second;
}
}
