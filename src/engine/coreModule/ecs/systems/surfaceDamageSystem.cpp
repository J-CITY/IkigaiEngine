#include "surfaceDamageSystem.h"
#if USE_PHYSICS_3D
#include "collisionModule/compoundCollider.h"
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/object.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/modelManager.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "utilsModule/serialization/jsonAdapters.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace IKIGAI::ECS {
namespace {
	using Vec3 = MATH::Vector3f;
	using Model = RENDER::ModelInterface;
	using Box = Physics3DComponent::ColliderBox;
	using Scene = SCENE_SYSTEM::Scene;

	struct VehicleSettings {
		std::string wheelTag {};
		std::string panelTag {};
		float wheelThreshold = 0;
		float panelThreshold = 0;
		float bulletScale = 0;
		float areaScale = 0;
		float releaseSpeed = 0;
		template <class C> static void serde(C& c, VehicleSettings& v) {
			serde::serde_struct(c, v)
				.field(&VehicleSettings::wheelTag, "WheelTag")
				.field(&VehicleSettings::panelTag, "PanelTag")
				.field(&VehicleSettings::wheelThreshold, "WheelThreshold")
				.field(&VehicleSettings::panelThreshold, "PanelThreshold")
				.field(&VehicleSettings::bulletScale, "BulletScale")
				.field(&VehicleSettings::areaScale, "AreaScale")
				.field(&VehicleSettings::releaseSpeed, "ReleaseSpeed");
		}
	};

	VehicleSettings readVehicleSettings(const std::string& path) {
		auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Cannot open " + path);
		}
		auto json = nlohmann::json::parse(file->readStr());
		auto settings = serde::deserialize<VehicleSettings>(json);
		if (settings.wheelTag.empty() || settings.panelTag.empty() || settings.wheelTag == settings.panelTag
			|| !(settings.wheelThreshold > 0 && settings.wheelThreshold <= 100) || !(settings.panelThreshold > 0 && settings.panelThreshold <= 100)
			|| !(settings.bulletScale >= 0 && settings.bulletScale <= 10) || !(settings.areaScale >= 0 && settings.areaScale <= 10)
			|| !(settings.releaseSpeed > 0 && settings.releaseSpeed <= 20)) {
			throw std::invalid_argument("Invalid vehicle settings in " + path);
		}
		return settings;
	}

	struct Mount {
		Physics3DComponent::Descriptor original {};
		Vec3 position {};
		MATH::QuaternionF orientation {};
		Vec3 outward {};
		float threshold = 0;
		float bulletScale = 0;
		float areaScale = 0;
		float releaseSpeed = 0;
		float damage = 0;
		bool detached = false;

		bool strike(Object& owner, bool wheel, Vec3 point, Vec3 normal, float strength, ImpactKind kind) {
			auto rigid = owner.getComponent<Physics3DComponent>();
			if (!rigid) {
				return false;
			}
			const float amount = strength * (kind == ImpactKind::Bullet ? bulletScale : kind == ImpactKind::Rocket ? areaScale : 1.f);
			const auto speed = releaseSpeed * std::min(amount, 1.35f);
			if (detached) {
				auto away = owner.tryGetTransform()->getWorldPosition() - point;
				auto direction = kind == ImpactKind::Rocket && away.squareMagnitude() > 1e-6f ? Vec3::Normalize(away) : -normal;
				rigid->applyImpulse((direction + Vec3 { 0, .35f, 0 }) * (speed * rigid->settings.Mass));
				return true;
			}
			damage += amount;
			if (damage < threshold) {
				return amount > 0;
			}
			// Changing the descriptor lets Physics3DSystem replace the static lease on the next tick.
			detached = true;
			rigid->detachedDebris = true;
			auto& body = rigid->settings;
			body.BodyMode = 1;
			body.Mass = wheel ? 17.f : 11.f;
			body.Friction = wheel ? .8f : .6f;
			body.Restitution = wheel ? .32f : .12f;
			body.LinearDamping = wheel ? .55f : .22f;
			body.AngularDamping = wheel ? .75f : .42f;
			const float launch = 1.6f + speed;
			if (wheel) {
				// Roll on a sphere. Clear the axle before switching from the narrow tire box.
				body.ShapeKind = 0;
				body.Radius = std::min(body.HalfSize.y, body.HalfSize.z);
				owner.tryGetTransform()->setLocalPosition(position + outward * std::max(0.f, body.Radius - body.HalfSize.x));
				const auto axle = orientation * Vec3 { 1, 0, 0 };
				const auto forward = orientation * Vec3 { 0, 0, 1 };
				const auto roll = (point - position).dot(forward) > 0 ? -1.f : 1.f;
				body.Velocity = (outward * .65f + forward * (roll * .75f) + Vec3 { 0, .4f, 0 }) * launch;
				body.AngularVelocity = axle * (roll * .75f * launch / body.Radius);
			}
			else {
				const auto lever = point - position;
				const auto spin = lever.cross(outward) + orientation * Vec3 { .22f, .13f, -.18f };
				body.Velocity = (outward + Vec3 { 0, .48f, 0 }) * launch;
				body.AngularVelocity = spin * (launch / std::max(.4f, spin.magnitude()));
			}
			return true;
		}
		void reset(Object& owner) {
			damage = 0;
			if (!detached) {
				return;
			}
			detached = false;
			if (auto rigid = owner.getComponent<Physics3DComponent>()) {
				rigid->settings = original;
				rigid->pendingImpulse = {};
				rigid->detachedDebris = false;
			}
			owner.tryGetTransform()->setLocalPosition(position);
			owner.tryGetTransform()->setLocalRotation(orientation);
		}
	};

	struct Brush {
		Vec3 center {};
		Vec3 normal {};
		float radius = 0;
		float depth = 0;
	};

	Brush brush(Vec3 center, Vec3 normal, bool road, float strength, ImpactKind kind) {
		// The radius includes at least one ring of vertices on the authored surface grids.
		switch (kind) {
		case ImpactKind::Bullet:
			return { center, normal, road ? .16f + .11f * strength : .09f + .11f * strength, strength * (road ? .058f : .051f) };
		case ImpactKind::Impact:
			return { center, normal, .22f + strength * (road ? .62f : .4f), strength * (road ? .18f : .21f) };
		case ImpactKind::Rocket:
			return { center, normal, road ? .6f + strength * 1.95f : .4f + strength * .88f, strength * (road ? .56f : .36f) };
		}
		return {};
	}

	bool overlaps(const RENDER::BoundingSphere& bounds, Vec3 center, float radius) {
		const float reach = bounds.radius + radius;
		return (bounds.position - center).squareMagnitude() <= reach * reach;
	}

	bool intersect(Vec3 origin, Vec3 direction, Vec3 a, Vec3 b, Vec3 c, float& nearest, Vec3& normal) {
		const auto first = b - a;
		const auto second = c - a;
		const auto cross = direction.cross(second);
		const float determinant = first.dot(cross);
		if (std::abs(determinant) < 1e-8f) {
			return false;
		}
		const auto offset = origin - a;
		const float u = offset.dot(cross) / determinant;
		if (u < 0 || u > 1) {
			return false;
		}
		const auto side = offset.cross(first);
		const float v = direction.dot(side) / determinant;
		const float distance = second.dot(side) / determinant;
		if (v < 0 || u + v > 1 || distance < 0 || distance >= nearest) {
			return false;
		}
		nearest = distance;
		normal = Vec3::Normalize(first.cross(second)) * (determinant > 0 ? 1.f : -1.f);
		return true;
	}

	void updateFrame(Vertex& vertex, Vec3 normal) {
		const auto sign = vertex.normal.cross(vertex.tangent).dot(vertex.bitangent) < 0 ? -1.f : 1.f;
		auto tangent = vertex.tangent - normal * vertex.tangent.dot(normal);
		if (tangent.squareMagnitude() < 1e-10f) {
			const auto axis = std::abs(normal.y) < .9f ? Vec3 { 0, 1, 0 } : Vec3 { 0, 0, 1 };
			tangent = axis.cross(normal);
		}
		vertex.normal = normal;
		vertex.tangent = Vec3::Normalize(tangent);
		vertex.bitangent = normal.cross(vertex.tangent) * sign;
	}

	float crater(Vec3 offset, const Brush& shape) {
		// Evaluate the same profile across tile boundaries, including the irregular lip.
		const float warp = std::sin(offset.z * 3.2f + offset.x * 1.6f);
		const float noise = .52f * std::sin(4.7f * offset.x + 1.4f * warp) + .3f * std::cos(7.9f * offset.z - 2.2f * offset.x + warp)
			+ .18f * std::sin(17.4f * offset.x - 13.1f * offset.z);
		const float distance = (offset.x * offset.x + offset.z * offset.z) / (shape.radius * shape.radius);
		const float t = std::clamp(1.18f - distance * (1.18f + .2f * noise), 0.f, 1.f);
		return -shape.depth * t * t * (3.f - 2.f * t) * (1.f + .065f * noise);
	}

	bool excavate(std::vector<Vertex>& vertices, const Brush& shape) {
		bool changed = false;
		for (auto& vertex : vertices) {
			const auto offset = vertex.position - shape.center;
			if (offset.x * offset.x + offset.z * offset.z > 1.2f * shape.radius * shape.radius) {
				continue;
			}
			const float delta = crater(offset, shape);
			if (delta == 0) {
				continue;
			}
			constexpr float sample = .035f;
			const Vec3 x { sample, 0, 0 };
			const Vec3 z { 0, 0, sample };
			const float slopeX = (crater(offset - x, shape) - crater(offset + x, shape)) / (2 * sample);
			const float slopeZ = (crater(offset - z, shape) - crater(offset + z, shape)) / (2 * sample);
			const auto slope = vertex.normal * (1.f / std::max(.1f, vertex.normal.y));
			vertex.position.y = std::max(-.8f, vertex.position.y + delta);
			const auto normal = vertex.position.y <= -.8f ? Vec3 { 0, 1, 0 } : Vec3::Normalize(Vec3 { slope.x + slopeX, 1, slope.z + slopeZ });
			updateFrame(vertex, normal);
			changed = true;
		}
		return changed;
	}

	bool dent(std::vector<Vertex>& vertices, const std::vector<Vertex>& original, const std::vector<unsigned>& indices, const Brush& shape) {
		std::vector<bool> moved(vertices.size());
		bool changed = false;
		for (size_t i = 0; i < vertices.size(); ++i) {
			const auto offset = vertices[i].position - shape.center;
			const float t = 1.f - offset.squareMagnitude() / (shape.radius * shape.radius);
			if (t <= 0) {
				continue;
			}
			// Displace coincident seam vertices identically regardless of their authored normals.
			const auto displacement = vertices[i].position - shape.normal * (shape.depth * t * t) - original[i].position;
			constexpr float maxDent = .38f;
			vertices[i].position = original[i].position + displacement * (maxDent / std::max(maxDent, displacement.magnitude()));
			moved[i] = true;
			changed = true;
		}
		if (!changed) {
			return false;
		}
		std::vector<Vec3> normals(vertices.size(), Vec3 { 0, 0, 0 });
		for (size_t i = 0; i + 2 < indices.size(); i += 3) {
			const auto a = indices[i];
			const auto b = indices[i + 1];
			const auto c = indices[i + 2];
			if (!moved[a] && !moved[b] && !moved[c]) {
				continue;
			}
			const auto face = (vertices[b].position - vertices[a].position).cross(vertices[c].position - vertices[a].position);
			for (const auto index : { a, b, c }) {
				normals[index] += face;
			}
		}
		for (size_t i = 0; i < vertices.size(); ++i) {
			if (moved[i] && normals[i].squareMagnitude() > 1e-16f) {
				const float sign = normals[i].dot(original[i].normal) < 0 ? -1.f : 1.f;
				updateFrame(vertices[i], Vec3::Normalize(normals[i]) * sign);
			}
		}
		return true;
	}

	// Approximate the displaced height field with stepped static boxes. Ray picking always
	// uses the fine triangles. The physics system rebuilds the lease on settings changes.
	void updateCollider(Physics3DComponent& rigid, const Box& base, const std::vector<Vertex>& vertices) {
		constexpr int columns = 5;
		constexpr int rows = 5;
		static_assert(columns * rows + 4 <= COLLISION::CompoundCollider3D::MaxChildren);
		const auto low = base.Position - base.HalfSize;
		const auto high = base.Position + base.HalfSize;
		auto minimum = Vec3 { high.x, low.y, high.z };
		auto maximum = Vec3 { low.x, high.y, low.z };
		// Concentrate the finite number of collider leaves on the damaged region.
		// Four flat strips cover the rest of the original pavement without overlap.
		for (const auto& vertex : vertices) {
			const auto& p = vertex.position;
			if (p.y < 0) {
				minimum.x = std::max(low.x, std::min(minimum.x, p.x - .25f));
				minimum.z = std::max(low.z, std::min(minimum.z, p.z - .25f));
				maximum.x = std::min(high.x, std::max(maximum.x, p.x + .25f));
				maximum.z = std::min(high.z, std::max(maximum.z, p.z + .25f));
			}
		}
		if (minimum.x >= maximum.x || minimum.z >= maximum.z) {
			return;
		}
		auto& boxes = rigid.settings.Boxes;
		boxes.clear();
		auto strip = [&](float left, float right, float back, float front) {
			if (right > left && front > back) {
				const Vec3 center { (left + right) * .5f, base.Position.y, (back + front) * .5f };
				boxes.push_back({ center, {}, { (right - left) * .5f, base.HalfSize.y, (front - back) * .5f } });
			}
		};
		strip(low.x, minimum.x, low.z, high.z);
		strip(maximum.x, high.x, low.z, high.z);
		strip(minimum.x, maximum.x, low.z, minimum.z);
		strip(minimum.x, maximum.x, maximum.z, high.z);
		const float width = (maximum.x - minimum.x) / columns;
		const float length = (maximum.z - minimum.z) / rows;
		struct Cell {
			float height = 0;
			unsigned samples = 0;
		};
		std::array<Cell, columns * rows> cells {};
		for (const auto& vertex : vertices) {
			const auto& p = vertex.position;
			if (p.x < minimum.x || p.z < minimum.z || p.x > maximum.x || p.z > maximum.z) {
				continue;
			}
			const auto relative = vertex.position - minimum;
			const int x = std::clamp(int(relative.x / width), 0, columns - 1);
			const int z = std::clamp(int(relative.z / length), 0, rows - 1);
			auto& cell = cells[x + z * columns];
			cell.height += vertex.position.y;
			++cell.samples;
		}
		for (int i = 0; i < int(cells.size()); ++i) {
			const auto& cell = cells[i];
			const float top = cell.height / std::max(1u, cell.samples);
			const float height = std::max(.01f, top - minimum.y);
			const auto center = minimum + Vec3 { (i % columns + .5f) * width, height * .5f, (i / columns + .5f) * length };
			const Vec3 half { width * .5f, height * .5f, length * .5f };
			if (i % columns != 0 && boxes.back().HalfSize.y == half.y) {
				boxes.back().Position.x += half.x;
				boxes.back().HalfSize.x += half.x;
			}
			else {
				boxes.push_back({ center, {}, half });
			}
		}
	}
}

struct SurfaceDamageSystem::Target {
	std::weak_ptr<Object> object {};
	std::weak_ptr<Model> source {};
	bool road = false;
	Entity group {};
	VehiclePart part = VehiclePart::None;
	std::unique_ptr<Mount> mount {};
	std::vector<Box> originalBoxes {};
	// Vulkan without acceleration structures does not retain canonical vertex streams.
	std::shared_ptr<const RESOURCES::ImportedModel> fallback {};
	std::vector<std::vector<Vertex>> edited {};

	const std::vector<Vertex>& vertices(Model& model, size_t mesh) const {
		if (!fallback) {
			return model.getMeshes()[mesh]->rayTracingVertices();
		}
		return edited[mesh].empty() ? fallback->Meshes[mesh].Vertices : edited[mesh];
	}
	const std::vector<unsigned>& indices(Model& model, size_t mesh) const {
		return fallback ? fallback->Meshes[mesh].Indices : model.getMeshes()[mesh]->rayTracingIndices();
	}

	bool deform(Vec3 point, Vec3 normal, float strength, ImpactKind kind, float blastRadius = 0);
};

SurfaceDamageSystem::SurfaceDamageSystem()
	: mTargets {} { }
SurfaceDamageSystem::~SurfaceDamageSystem() = default;
SurfaceDamageSystem::SurfaceDamageSystem(SurfaceDamageSystem&&) noexcept = default;
SurfaceDamageSystem& SurfaceDamageSystem::operator=(SurfaceDamageSystem&&) noexcept = default;

size_t SurfaceDamageSystem::detachedCount() const {
	return std::ranges::count_if(mTargets, [](const Target& target) { return target.mount && target.mount->detached; });
}
const std::string& SurfaceDamageSystem::lastError() const {
	return mError;
}
void SurfaceDamageSystem::prepare(Scene& scene, std::string_view roadTag, std::string_view carTag, const std::string& vehiclePath) {
	if (mScene.lock() != scene.lifetime) {
		mTargets.clear();
		mScene = scene.lifetime;
		mError.clear();
		VehicleSettings settings {};
		if (!vehiclePath.empty()) {
			try {
				settings = readVehicleSettings(vehiclePath);
			} catch (const std::exception& e) {
				mError = e.what();
			}
		}
		const auto cars = scene.findObjectsByTag(std::string(carTag));
		bool geometryChanged = false;
		std::unordered_map<std::string, std::shared_ptr<RESOURCES::ImportedModel>> imports {};
		for (const auto& object : scene.getObjects()) {
			const auto& tag = object->getTag();
			const bool road = tag == roadTag;
			const bool wheel = !settings.wheelTag.empty() && tag == settings.wheelTag;
			const bool panel = !settings.panelTag.empty() && tag == settings.panelTag;
			if (!road && tag != carTag && !wheel && !panel) {
				continue;
			}
			auto renderer = object->getComponent<ModelRenderer>();
			auto model = renderer ? renderer->getModel() : nullptr;
			if (!model || model->getMeshes().empty() || model->getUseBatching() || !object->tryGetTransform()
				|| (object->tryGetTransform()->getWorldScale() - Vec3(1)).squareMagnitude() > 1e-8f) {
				continue;
			}
			Target target { object, model, road, object->getID() };
			if (road) {
				// Keep both paint and asphalt on their own G-buffer shader. The deferred
				// pass would otherwise override them with its two-texture default.
				if (auto renderer = object->getComponent<MaterialRenderer>()) {
					for (const auto& material : renderer->getMaterials()) {
						if (material && !material->usesSurfaceGeometryShader()) {
							material->useSurfaceGeometryShader(true);
							geometryChanged = true;
						}
					}
				}
			}
			if (wheel || panel) {
				const auto car
					= std::ranges::find_if(cars, [&](const auto& parent) { return object->getName().starts_with(parent->getName() + "."); });
				auto rigid = object->getComponent<Physics3DComponent>();
				if (car == cars.end() || !(*car)->tryGetTransform() || !rigid || object->hasParent() || rigid->settings.BodyMode != 0
					|| rigid->settings.ShapeKind != 1
					|| std::min({ rigid->settings.HalfSize.x, rigid->settings.HalfSize.y, rigid->settings.HalfSize.z }) <= 0) {
					mError = "Invalid vehicle mount " + object->getName();
					continue;
				}
				const auto* transform = object->tryGetTransform();
				const auto rotation = transform->getLocalRotation();
				const auto position = transform->getLocalPosition();
				auto offset = MATH::QuaternionF::ToMatrix3(rotation).transformTranspose(position - (*car)->tryGetTransform()->getWorldPosition());
				// Prefer the short axis of the local panel box (roof, side, or bumper).
				const auto half = rigid->settings.HalfSize;
				Vec3 outward {};
				if (wheel || (half.x <= half.y && half.x <= half.z)) {
					outward.x = std::copysign(1.f, offset.x);
				}
				else if (half.z < half.y) {
					outward.z = std::copysign(1.f, offset.z);
				}
				else {
					outward.y = 1.f;
				}
				target.part = wheel ? VehiclePart::Wheel : VehiclePart::Panel;
				target.group = (*car)->getID();
				target.mount = std::make_unique<Mount>(Mount { rigid->settings, position, rotation, rotation * outward,
					wheel ? settings.wheelThreshold : settings.panelThreshold, settings.bulletScale, settings.areaScale, settings.releaseSpeed });
			}
			if (std::ranges::any_of(model->getMeshes(), [](const auto& mesh) { return !mesh || mesh->rayTracingVertices().empty(); })) {
				const auto& path = model->getPath();
				auto& data = imports[path];
				if (!data) {
					data = std::make_shared<RESOURCES::ImportedModel>();
					auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
					if (file && file->isValid()) {
						RESOURCES::AssimpParser::ImportModel(path, file->read(), RESOURCES::ModelLoader::getDefaultFlag(), *data);
					}
				}
				if (data->Meshes.size() != model->getMeshes().size()) {
					continue;
				}
				target.fallback = data;
				target.edited.resize(data->Meshes.size());
			}
			if (auto rigid = object->getComponent<Physics3DComponent>();
				road && rigid && rigid->settings.ShapeKind == 2 && rigid->settings.Boxes.size() == 1) {
				target.originalBoxes = rigid->settings.Boxes;
			}
			mTargets.push_back(std::move(target));
		}
		if (geometryChanged) {
			++scene.renderTopologyRevision;
		}
	}

	// Physics leases can be replaced when the road collider is rebuilt.
	for (const auto& target : mTargets) {
		if (auto object = target.object.lock(); object && object->isAlive()) {
			if (auto rigid = object->getComponent<Physics3DComponent>(); rigid && rigid->body()) {
				rigid->body()->layer = proxyLayer;
			}
		}
	}
}

std::optional<SurfaceHit> SurfaceDamageSystem::raycast(Scene& scene, Vec3 origin, Vec3 direction, float maxDistance) const {
	if (mScene.lock() != scene.lifetime || maxDistance <= 0) {
		return {};
	}
	direction = Vec3::Normalize(direction);
	std::optional<SurfaceHit> hit {};
	for (const auto& target : mTargets) {
		auto object = target.object.lock();
		if (!object || !object->isAlive() || !object->getIsActive() || !object->getIsVisible()) {
			continue;
		}
		const auto* transform = object->tryGetTransform();
		auto renderer = object->getComponent<ModelRenderer>();
		auto model = renderer ? renderer->getModel() : nullptr;
		if (!model || !transform || target.source.expired()) {
			continue;
		}
		const auto rotation = MATH::QuaternionF::ToMatrix3(transform->getWorldRotation());
		const auto localOrigin = rotation.transformTranspose(origin - transform->getWorldPosition());
		const auto localDirection = rotation.transformTranspose(direction);
		for (size_t i = 0; i < model->getMeshes().size(); ++i) {
			const auto& bounds = model->getMeshes()[i]->getBoundingSphere();
			const float closest = std::clamp((bounds.position - localOrigin).dot(localDirection), 0.f, maxDistance);
			if (!overlaps(bounds, localOrigin + localDirection * closest, 0)) {
				continue;
			}
			const auto& vertices = target.vertices(*model, i);
			const auto& indices = target.indices(*model, i);
			Vec3 normal {};
			for (size_t j = 0; j + 2 < indices.size(); j += 3) {
				if (intersect(localOrigin, localDirection, vertices[indices[j]].position, vertices[indices[j + 1]].position,
						vertices[indices[j + 2]].position, maxDistance, normal)) {
					hit = SurfaceHit { object->getID(), origin + direction * maxDistance, rotation * normal, maxDistance, target.road, target.part,
						target.group };
				}
			}
		}
	}
	return hit;
}

bool SurfaceDamageSystem::Target::deform(Vec3 point, Vec3 normal, float strength, ImpactKind kind, float blastRadius) {
	auto owner = object.lock();
	auto pristine = source.lock();
	if (!owner || !pristine || !owner->isAlive() || !owner->getIsActive() || !owner->getIsVisible()) {
		return false;
	}
	auto renderer = owner->getComponent<ModelRenderer>();
	auto model = renderer ? renderer->getModel() : nullptr;
	const auto* transform = owner->tryGetTransform();
	if (!model || !transform || model->getMeshes().size() != pristine->getMeshes().size()) {
		return false;
	}
	const auto rotation = MATH::QuaternionF::ToMatrix3(transform->getWorldRotation());
	auto center = rotation.transformTranspose(point - transform->getWorldPosition());
	auto axis = rotation.transformTranspose(normal);
	if (road) {
		if (blastRadius > 0) {
			strength *= 1.f - std::max(0.f, center.y) / blastRadius;
		}
		center.y = 0;
	}
	else if (blastRadius > 0) {
		// Select only the nearest patch of this instance, regardless of its material count.
		if (!overlaps(model->getBoundingSphere(), center, blastRadius)) {
			return false;
		}
		float best = blastRadius * blastRadius;
		const Vertex* nearest = nullptr;
		for (size_t i = 0; i < model->getMeshes().size(); ++i) {
			for (const auto& vertex : vertices(*model, i)) {
				const float distance = (vertex.position - center).squareMagnitude();
				if (distance < best) {
					best = distance;
					nearest = &vertex;
				}
			}
		}
		if (!nearest) {
			return false;
		}
		strength *= 1.f - std::sqrt(best) / blastRadius;
		axis = best < .02f ? nearest->normal : Vec3::Normalize(center - nearest->position);
		center = nearest->position;
	}
	if (strength <= 0) {
		return false;
	}
	const auto shape = brush(center, axis, road, strength, kind);
	if (!overlaps(model->getBoundingSphere(), center, shape.radius * 1.1f)) {
		return false;
	}
	const bool struck = mount && mount->strike(*owner, part == VehiclePart::Wheel, point, rotation * axis, strength, kind);
	if (part == VehiclePart::Wheel) {
		return struck;
	}
	auto meshes = model->getMeshes();
	bool changed = false;
	for (size_t i = 0; i < meshes.size(); ++i) {
		auto& mesh = meshes[i];
		if (!overlaps(mesh->getBoundingSphere(), center, shape.radius * 1.1f)) {
			continue;
		}
		auto modified = vertices(*model, i);
		const auto& initial = fallback ? fallback->Meshes[i].Vertices : pristine->getMeshes()[i]->rayTracingVertices();
		const auto& triangles = indices(*model, i);
		if (initial.size() != modified.size() || !(road ? excavate(modified, shape) : dent(modified, initial, triangles, shape))) {
			continue;
		}
		auto replacement = RENDER::CreateMesh(modified, triangles, static_cast<unsigned>(mesh->getMaterialIndex()));
		if (!replacement) {
			continue;
		}
		replacement->unbind();
		mesh = std::move(replacement);
		if (road && i == 0 && !originalBoxes.empty()) {
			if (auto rigid = owner->getComponent<Physics3DComponent>()) {
				updateCollider(*rigid, originalBoxes.front(), modified);
			}
		}
		if (fallback) {
			edited[i] = std::move(modified);
		}
		changed = true;
	}
	if (!changed) {
		return struck;
	}
	auto instance = RENDER::CreateEmptyModel(pristine->getPath());
	instance->setMeshes(meshes);
	instance->setMaterialNames(pristine->getMaterialsNames());
	instance->computeBoundingSphere();
	// The scene owns both GPU resources. No static editor state keeps buffers alive after shutdown.
	auto pair = std::make_shared<std::pair<std::shared_ptr<Model>, std::shared_ptr<Model>>>(pristine, instance);
	renderer->setModel(std::shared_ptr<Model>(pair, instance.get()));
	return true;
}

bool SurfaceDamageSystem::apply(Scene& scene, const SurfaceHit& hit, float strength, ImpactKind mode) {
	if (mode == ImpactKind::Rocket) {
		return blast(scene, hit.point, impactRadius(strength), strength) != 0;
	}
	if (mScene.lock() != scene.lifetime || !(strength > 0)) {
		return false;
	}
	bool changed = false;
	for (auto& target : mTargets) {
		const auto object = target.object.lock();
		if (object && (hit.road ? target.road : object->getID() == hit.entity)) {
			changed |= target.deform(hit.point, hit.normal, std::min(strength, 1.f), mode);
		}
	}
	return changed;
}

unsigned SurfaceDamageSystem::blast(Scene& scene, Vec3 point, float radius, float strength) {
	if (mScene.lock() != scene.lifetime || !(strength > 0) || !(radius > 0)) {
		return 0;
	}
	unsigned changed = 0;
	for (auto& target : mTargets) {
		if (target.deform(point, {}, std::min(strength, 1.f), ImpactKind::Rocket, radius)) {
			++changed;
		}
	}
	return changed;
}

void SurfaceDamageSystem::reset(Scene& scene, std::optional<Entity> entity) {
	if (mScene.lock() != scene.lifetime) {
		return;
	}
	// Adjacent tiles share edge vertices. Restore the road as a single continuous surface.
	bool road = false;
	if (entity) {
		for (const auto& target : mTargets) {
			if (auto object = target.object.lock(); object && object->getID() == *entity) {
				entity = target.group;
				road = target.road;
				break;
			}
		}
	}
	for (auto& target : mTargets) {
		auto object = target.object.lock();
		auto model = target.source.lock();
		if (!object || !object->isAlive() || !model || (entity && target.group != *entity && !(road && target.road))) {
			continue;
		}
		if (target.mount) {
			target.mount->reset(*object);
		}
		if (auto renderer = object->getComponent<ModelRenderer>(); renderer && renderer->getModel() != model) {
			renderer->setModel(model);
			for (auto& vertices : target.edited) {
				vertices.clear();
			}
			if (auto rigid = object->getComponent<Physics3DComponent>(); rigid && !target.originalBoxes.empty()) {
				rigid->settings.Boxes = target.originalBoxes;
			}
		}
	}
}
}
#endif
