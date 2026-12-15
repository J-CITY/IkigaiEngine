#include "physics3dSystem.h"
#include "waterSystem.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/physicsComponent.h"
#include "coreModule/ecs/components/ropeComponent.h"
#include "coreModule/ecs/components/vehicleComponent.h"
#include "sceneModule/scene.h"
#include "utilsModule/log/logger.h"
#include <iostream>
#include <random>
#include <set>

using namespace IKIGAI;
using namespace IKIGAI::ECS;
namespace P = IKIGAI::PHYSICS;
namespace {
template <class C> void release(Object& o) {
	if (auto c = o.getComponent<C>()) {
		c->runtime.reset();
	}
}
template <class C, class Create> bool synchronize(C& c, const std::shared_ptr<P::World>& world, Physics3DLease::Kind kind, Create create) {
	std::string signature;
	bool valid = c.runtime && c.runtime->world.lock() == world;
	if constexpr (std::is_same_v<C, Physics3DComponent>) {
		valid = valid && c.synchronizedSettings && c.synchronizedSettings->values() == c.settings.values();
	}
	else {
		signature = serde::serialize<nlohmann::json>(c.getDescriptor()).dump();
		valid = valid && c.runtime->signature == signature;
	}
	if (valid) {
		switch (kind) {
		case Physics3DLease::Kind::Body:
			valid = world->body(c.runtime->id) != nullptr;
			break;
		case Physics3DLease::Kind::Soft:
			valid = world->softBody(c.runtime->id) != nullptr;
			break;
		case Physics3DLease::Kind::Fluid:
			valid = world->fluid(c.runtime->id) != nullptr;
			break;
		case Physics3DLease::Kind::Field:
			valid = world->forces.field(c.runtime->id) != nullptr;
			break;
		}
	}
	if (valid) {
		return false;
	}
	c.runtime.reset();
	auto lease = std::make_shared<Physics3DLease>();
	lease->world = world;
	lease->kind = kind;
	lease->signature = std::move(signature);
	lease->id = create();
	if constexpr (std::is_same_v<C, Physics3DComponent>) {
		c.synchronizedSettings = c.settings;
	}
	c.runtime = std::move(lease);
	return true;
}
template <class C, class Create> void synchronizeSoftBody(C& component, const Object& object, const std::shared_ptr<P::World>& world, Create create) {
	const bool created = synchronize(component, world, Physics3DLease::Kind::Soft, create);
	auto& lease = *component.runtime;
	const auto position = object.tryGetTransform()->getLocalPosition();
	const auto rotation = object.tryGetTransform()->getLocalRotation();
	if (!created) {
		if (position == lease.particleFramePosition && rotation == lease.particleFrameRotation) {
			return;
		}
		const auto previousRotation = MATH::QuaternionF::ToMatrix3(lease.particleFrameRotation);
		const auto currentRotation = MATH::QuaternionF::ToMatrix3(rotation);
		auto rotate = [&](P::Vec3 vector) { return currentRotation.transform(previousRotation.transformTranspose(vector)); };
		auto& body = *world->softBody(lease.id);
		if (rotation == lease.particleFrameRotation) {
			const auto offset = position - lease.particleFramePosition;
			for (auto& particle : body.particles) {
				particle.position += offset;
			}
			for (auto& previous : body.previous) {
				previous += offset;
			}
		}
		else {
			for (auto& particle : body.particles) {
				particle.position = position + rotate(particle.position - lease.particleFramePosition);
				particle.velocity = rotate(particle.velocity);
			}
			for (auto& previous : body.previous) {
				previous = position + rotate(previous - lease.particleFramePosition);
			}
		}
	}
	lease.particleFramePosition = position;
	lease.particleFrameRotation = rotation;
}
void publishSoftBodyPosition(Object& object, SoftBody3DComponent& component, const P::SoftBody& body) {
	// Generated grids are centered. Custom meshes keep their authored local origin.
	P::Vec3 center {};
	for (const auto& particle : body.particles) {
		center += particle.position;
	}
	const float inverseCount = 1.0f / static_cast<float>(body.particles.size());
	center *= inverseCount;
	const auto& vertices = component.settings.Vertices;
	if (!vertices.empty()) {
		P::Vec3 restCenter {};
		for (const auto& vertex : vertices) {
			restCenter += vertex;
		}
		center -= MATH::QuaternionF::ToMatrix3(component.runtime->particleFrameRotation).transform(restCenter * inverseCount);
	}
	// Publish the same origin to rendering and to the next tick's edit detection.
	component.runtime->particleFramePosition = center;
	object.tryGetTransform()->setLocalPosition(center);
}
void gridDimensions(int w, int h, int d, float spacing) {
	if (w < 1 || h < 1 || d < 1 || w > 64 || h > 64 || d > 64 || !std::isfinite(spacing) || spacing <= 0) {
		throw std::invalid_argument("3D particle grid requires 1..64 rows/columns/layers and positive spacing");
	}
}
P::SoftBodyDef softDefinition(const SoftBody3DComponent::Descriptor& s, const Object& o) {
	gridDimensions(s.Width, s.Height, s.Depth, s.Spacing);
	if (!std::isfinite(s.ParticleMass) || s.ParticleMass <= 0) {
		throw std::invalid_argument("Invalid soft particle mass");
	}
	P::SoftBodyDef d;
	d.radius = s.Radius;
	d.compliance = s.Compliance;
	d.volumeCompliance = s.VolumeCompliance;
	d.damping = s.Damping;
	d.selfCollision = s.SelfCollision;
	auto transform = MATH::QuaternionF::ToMatrix3(o.tryGetTransform()->getLocalRotation());
	auto origin = o.tryGetTransform()->getLocalPosition();
	auto point = [&](P::Vec3 p) { return origin + transform.transform(p); };
	if (!s.Vertices.empty()) {
		if (s.Tetrahedra.empty() || s.Tetrahedra.size() % 4) {
			throw std::invalid_argument("Soft mesh requires tetrahedron index groups of four");
		}
		for (auto p : s.Vertices) {
			d.particles.push_back({ point(p), {}, 1 / s.ParticleMass });
		}
		for (std::size_t i = 0; i < s.Tetrahedra.size(); i += 4) {
			P::Tetrahedron t;
			for (int j = 0; j < 4; ++j) {
				int n = s.Tetrahedra[i + j];
				if (n < 0 || std::size_t(n) >= d.particles.size()) {
					throw std::invalid_argument("Soft mesh index out of range");
				}
				t[j] = std::size_t(n);
			}
			d.tetrahedra.push_back(t);
		}
	}
	else {
		if (s.Width < 2 || s.Height < 2 || s.Depth < 2) {
			throw std::invalid_argument("Soft volume needs at least 2x2x2 particles");
		}
		const P::Vec3 gridCenter = P::Vec3(s.Width - 1, s.Height - 1, s.Depth - 1) * (0.5f * s.Spacing);
		for (int z = 0; z < s.Depth; ++z) {
			for (int y = 0; y < s.Height; ++y) {
				for (int x = 0; x < s.Width; ++x) {
					d.particles.push_back(
						{ point(P::Vec3(x, y, z) * s.Spacing - gridCenter), {}, s.PinTop && y == s.Height - 1 ? 0 : 1 / s.ParticleMass });
				}
			}
		}
		auto index = [&](int x, int y, int z) { return std::size_t((z * s.Height + y) * s.Width + x); };
		std::array<int, 3> axes { 0, 1, 2 };
		for (int z = 0; z + 1 < s.Depth; ++z) {
			for (int y = 0; y + 1 < s.Height; ++y) {
				for (int x = 0; x + 1 < s.Width; ++x) {
					do {
						std::array<int, 3> v { x, y, z };
						P::Tetrahedron t;
						t[0] = index(x, y, z);
						++v[axes[0]];
						t[1] = index(v[0], v[1], v[2]);
						++v[axes[1]];
						t[2] = index(v[0], v[1], v[2]);
						t[3] = index(x + 1, y + 1, z + 1);
						d.tetrahedra.push_back(t);
					} while (std::next_permutation(axes.begin(), axes.end()));
				}
			}
		}
	}
	std::set<std::pair<std::size_t, std::size_t>> links;
	std::map<P::Triangle, std::pair<int, P::Triangle>> faces;
	for (auto& t : d.tetrahedra) {
		auto a = d.particles[t[0]].position, b = d.particles[t[1]].position, c = d.particles[t[2]].position, e = d.particles[t[3]].position;
		if ((b - a).dot((c - a).cross(e - a)) < 0) {
			std::swap(t[1], t[2]);
		}
		for (int i = 0; i < 4; ++i) {
			for (int j = i + 1; j < 4; ++j) {
				links.emplace(std::min(t[i], t[j]), std::max(t[i], t[j]));
			}
		}
		for (auto face : std::array<P::Triangle, 4> { { { t[0], t[2], t[1] }, { t[0], t[1], t[3] }, { t[0], t[3], t[2] }, { t[1], t[2], t[3] } } }) {
			auto key = face;
			std::sort(key.begin(), key.end());
			auto& f = faces[key];
			++f.first;
			f.second = face;
		}
	}
	for (auto [a, b] : links) {
		d.links.push_back({ a, b, (d.particles[b].position - d.particles[a].position).magnitude(), 0 });
	}
	for (auto& [key, f] : faces) {
		if (f.first == 1) {
			d.triangles.push_back(f.second);
		}
	}
	return d;
}
}
Physics3DSystem::Physics3DSystem(SCENE_SYSTEM::Scene& scene, std::shared_ptr<P::World> simulation)
	: mScene(scene)
	, mSimulation(std::move(simulation)) {
	if (!mSimulation) {
		throw std::invalid_argument("Physics3D factory returned null");
	}
	mName = "Physics3DSystem";
}
void Physics3DSystem::processMotors() {
	if (mLastStepSucceeded) {
		mTriggers.processMotors(mScene, *mSimulation);
	}
}
void Physics3DSystem::present(float alpha) {
	alpha = paused ? 1.f : std::clamp(alpha, 0.f, 1.f);
	for (const auto& object : mScene.getObjects()) {
		if (!object->isAlive() || !object->getIsActive()) {
			continue;
		}
		auto component = object->getComponent<Physics3DComponent>();
		if (!component || !component->runtime) {
			continue;
		}
		if (!component->settings.Interpolate) {
			object->tryGetTransform()->getTransform().clearRenderPose(component->runtime);
			continue;
		}
		const auto* body = component->body();
		if (!body || body->type != P::BodyType::Dynamic) {
			continue;
		}
		const auto rotation = MATH::QuaternionF::Normalize(MATH::QuaternionF::Slerp(body->previousOrientation, body->getOrientation(), alpha));
		const auto position = body->previousPosition * (1 - alpha) + body->getPosition() * alpha - rotation * body->centerOfMass;
		object->tryGetTransform()->getTransform().presentPose(component->runtime, position, rotation);
	}
}
void Physics3DSystem::onFixedUpdate(ECS::World&, ECS::CommandBuffer&, std::chrono::duration<double> dt) {
	mLastStepSucceeded = false;
	auto objects = mScene.getObjects();
	for (auto& object : objects) {
		auto& o = *object;
		if (!o.isAlive() || !o.getIsActive()) {
			release<Physics3DComponent>(o);
			release<SoftBody3DComponent>(o);
			release<Cloth3DComponent>(o);
			release<RopeComponent>(o);
			release<Fluid3DComponent>(o);
			release<ForceField3DComponent>(o);
			release<PhysicsComponent>(o);
			continue;
		}
		auto rigid = o.getComponent<Physics3DComponent>();
		auto soft = o.getComponent<SoftBody3DComponent>();
		auto cloth = o.getComponent<Cloth3DComponent>();
		auto rope = o.getComponent<RopeComponent>();
		auto fluid = o.getComponent<Fluid3DComponent>();
		auto legacy = o.getComponent<PhysicsComponent>();
		if (legacy && legacy->body && legacy->collider) {
			if (rigid || soft || cloth || rope || fluid) {
				throw std::invalid_argument("Legacy and new 3D physics components cannot share an object");
			}
			auto& c = *legacy;
			if (c.GetDirty()) {
				c.runtime.reset();
			}
			synchronize(c, mSimulation, Physics3DLease::Kind::Body, [&] {
				P::BodyDef d;
				d.type = c.body->hasFiniteMass() ? P::BodyType::Dynamic : P::BodyType::Static;
				if (c.collisionType == CollisionType::SPHERE) {
					d.shape = P::Shape::sphere(static_cast<P::CollisionSphere*>(c.collider.get())->radius);
				}
				else if (c.collisionType == CollisionType::AABB || c.collisionType == CollisionType::OBB) {
					d.shape = P::Shape::box(static_cast<P::CollisionBox*>(c.collider.get())->halfSize);
				}
				else {
					throw std::invalid_argument("Unsupported legacy collider");
				}
				d.position = c.body->getPosition();
				d.orientation = c.body->getOrientation();
				d.velocity = c.body->getVelocity();
				d.angularVelocity = c.body->getRotation();
				d.mass = d.type == P::BodyType::Dynamic ? c.body->getMass() : 1;
				d.gravityScale = 0;
				d.acceleration = c.body->getAcceleration();
				return mSimulation->createBody(d);
			});
			auto* b = mSimulation->body(c.runtime->id);
			static_cast<P::RigidBody&>(*b) = *c.body;
			b->clearAccumulators();
			b->extraAcceleration = c.body->getAcceleration();
			b->calculateDerivedData();
			auto force = c.body->getAccumulatedForce(), torque = c.body->getAccumulatedTorque();
			if (force.squareMagnitude() > 0) {
				mSimulation->applyForce(b->id, force, b->getPosition());
			}
			b->torque += torque;
			c.body->clearAccumulators();
			c.ResetDirty();
			if (b->type == P::BodyType::Static) {
				auto p = o.tryGetTransform()->getLocalPosition();
				auto q = o.tryGetTransform()->getLocalRotation();
				if (p != b->getPosition() || q != b->getOrientation()) {
					mSimulation->teleport(b->id, p, q);
				}
			}
		}
		else if (legacy) {
			legacy->runtime.reset();
		}
		if (int(bool(rigid)) + int(bool(soft)) + int(bool(cloth)) + int(bool(rope)) + int(bool(fluid)) > 1) {
			throw std::invalid_argument("Only one 3D rigid/soft/cloth/rope/fluid component is allowed per object");
		}
		if (rigid || soft || cloth || rope || fluid) {
			// Static colliders only read the hierarchy. Simulated objects write their pose back in root space.
			if (o.hasParent() && (!rigid || rigid->settings.BodyMode != 0)) {
				throw std::invalid_argument("Only static 3D rigid bodies may have a parent");
			}
			for (auto node = object; node; node = node->getParent()) {
				const auto scale = node->tryGetTransform()->getLocalScale();
				if (std::abs(scale.x - 1) > 1e-4f || std::abs(scale.y - 1) > 1e-4f || std::abs(scale.z - 1) > 1e-4f) {
					throw std::invalid_argument("3D physics requires unit scale throughout the hierarchy; size belongs to the descriptor");
				}
			}
		}
		if (auto field = o.getComponent<ForceField3DComponent>()) {
			auto& c = *field;
			synchronize(c, mSimulation, Physics3DLease::Kind::Field, [&] {
				auto& s = c.settings;
				P::ForceField f;
				f.kind = static_cast<P::ForceField::Kind>(s.Kind);
				f.vector = s.Vector;
				f.center = o.tryGetTransform()->getWorldPosition();
				f.radius = s.Radius;
				f.linear = s.Linear;
				f.quadratic = s.Quadratic;
				f.area = s.Area;
				f.density = s.Density;
				f.waterHeight = s.WaterHeight;
				f.maxDepth = s.MaxDepth;
				f.volume = s.Volume;
				f.gustAmplitude = s.GustAmplitude;
				f.gustFrequency = s.GustFrequency;
				f.seed = static_cast<std::uint32_t>(s.Seed);
				f.targets = static_cast<unsigned>(s.Targets);
				return mSimulation->forces.add(f);
			});
			auto* runtimeField = mSimulation->forces.field(c.simulationId());
			runtimeField->center = o.tryGetTransform()->getWorldPosition();
			runtimeField->vector = c.settings.Vector;
		}
		if (rigid) {
			auto& c = *rigid;
			auto& s = c.settings;
			const auto* transform = o.tryGetTransform();
			const auto& position = o.hasParent() ? transform->getWorldPosition() : transform->getLocalPosition();
			const auto& orientation = o.hasParent() ? transform->getWorldRotation() : transform->getLocalRotation();
			synchronize(c, mSimulation, Physics3DLease::Kind::Body, [&] {
				if (s.BodyMode < 0 || s.BodyMode > 1) {
					throw std::invalid_argument("Invalid 3D body/shape kind");
				}
				P::BodyDef d;
				d.type = s.BodyMode ? P::BodyType::Dynamic : P::BodyType::Static;
				d.shape = c.colliderShape();
				d.position = position;
				d.orientation = orientation;
				d.mass = s.Mass;
				const auto material = c.materialBinding.resolve(s.PhysicsMaterialPath, s.Friction, s.Restitution);
				d.isTrigger = s.IsTrigger;
				d.continuous = s.Continuous;
				d.ccdMotionThreshold = s.CcdMotionThreshold;
				d.layer = static_cast<std::uint32_t>(s.Layer);
				d.mask = static_cast<std::uint32_t>(s.Mask);
				d.friction = material.Friction;
				d.roadSurface = s.Surface;
				d.restitution = material.Restitution;
				d.gravityScale = s.GravityScale;
				d.velocity = s.Velocity;
				d.angularVelocity = s.AngularVelocity;
				d.linearDamping = s.LinearDamping;
				d.angularDamping = s.AngularDamping;
				d.allowSleep = s.AllowSleep;
				return mSimulation->createBody(d);
			});
			auto* b = mSimulation->body(c.simulationId());
			if (auto driver = o.getComponent<VehicleComponent>()) {
				auto* car = mSimulation->vehicle(b->id);
				if (!car) {
					const auto& pads = driver->trackPads(mScene);
					car = &mSimulation->attachVehicle(b->id, driver->config());
					car->pads.assign(pads.begin(), pads.end());
					if (!pads.empty()) {
						car->state.trickRandom.seed(std::random_device {}());
					}
				}
				mSimulation->configureVehicle(b->id, driver->config());
				car->brake = driver->brake;
				car->throttle = driver->throttle;
				car->steering = driver->steering;
				car->driftTuning = driver->getDescriptor();
				car->assistance = driver->getDescriptor().Assistance;
				car->frontGrip = driver->getDescriptor().FrontGrip;
				car->rearGrip = driver->getDescriptor().RearGrip;
				car->steeringSpeedRange = driver->getDescriptor();
				car->highSpeedSteering = driver->getDescriptor().HighSpeedSteering;
				car->steeringMode = driver->getDescriptor().Steering;
				car->transmission = driver->getDescriptor().Transmission;
				car->gear = driver->gear();
				car->handbrake = driver->handbrake;
				car->nitroRequested = driver->nitroRequested;
				car->requestedTrick = driver->requestedTrick;
			}
			else if (mSimulation->vehicle(b->id)) {
				mSimulation->detachVehicle(b->id);
			}
			if (c.pendingForce.squareMagnitude() > 0) {
				mSimulation->applyForce(b->id, c.pendingForce, b->getPosition());
			}
			if (c.pendingImpulse.squareMagnitude() > 0) {
				mSimulation->applyImpulse(b->id, c.pendingImpulse, b->getPosition());
			}
			c.pendingForce = {};
			c.pendingImpulse = {};
			if (b->type == P::BodyType::Static && (position != b->getPosition() || orientation != b->getOrientation())) {
				mSimulation->teleport(b->id, position, orientation);
			}
		}
		if (soft) {
			auto& c = *soft;
			synchronizeSoftBody(c, o, mSimulation, [&] { return mSimulation->createSoftBody(softDefinition(c.settings, o)); });
		}
		if (rope) {
			synchronizeSoftBody(*rope, o, mSimulation, [&] {
				const auto& s = rope->settings;
				P::RopeDef d;
				d.start = o.tryGetTransform()->getLocalPosition();
				d.end = d.start + o.tryGetTransform()->getLocalRotation() * s.EndOffset;
				d.segments = s.Segments;
				d.length = s.Length;
				d.radius = s.Radius;
				d.particleMass = s.ParticleMass;
				d.compliance = s.Compliance;
				d.damping = s.Damping;
				d.pinStart = s.PinStart;
				d.pinEnd = s.PinEnd;
				d.selfCollision = s.SelfCollision;
				return mSimulation->createRope(d);
			});
		}
		if (cloth) {
			auto& c = *cloth;
			synchronizeSoftBody(c, o, mSimulation, [&] {
				auto& s = c.settings;
				P::ClothDef d;
				d.width = s.Width;
				d.height = s.Height;
				d.spacing = s.Spacing;
				d.radius = s.Radius;
				d.particleMass = s.ParticleMass;
				d.stretchCompliance = s.StretchCompliance;
				d.shearCompliance = s.ShearCompliance;
				d.bendCompliance = s.BendCompliance;
				d.damping = s.Damping;
				d.pinTop = s.PinTop;
				d.selfCollision = s.SelfCollision;
				d.impermeable = s.Impermeable;
				d.position = o.tryGetTransform()->getLocalPosition();
				auto r = MATH::QuaternionF::ToMatrix3(o.tryGetTransform()->getLocalRotation());
				d.axisU = r.transform({ 1, 0, 0 });
				d.axisV = r.transform({ 0, -1, 0 });
				return mSimulation->createCloth(d);
			});
		}
		if (fluid) {
			auto& c = *fluid;
			synchronize(c, mSimulation, Physics3DLease::Kind::Fluid, [&] {
				auto& s = c.settings;
				gridDimensions(s.Width, s.Height, s.Depth, s.Spacing);
				P::FluidDef d;
				d.radius = s.Radius;
				d.smoothingRadius = s.SmoothingRadius;
				d.particleMass = s.ParticleMass;
				d.restDensity = s.RestDensity;
				d.viscosity = s.Viscosity;
				auto origin = o.tryGetTransform()->getLocalPosition();
				auto r = MATH::QuaternionF::ToMatrix3(o.tryGetTransform()->getLocalRotation());
				for (int z = 0; z < s.Depth; ++z) {
					for (int y = 0; y < s.Height; ++y) {
						for (int x = 0; x < s.Width; ++x) {
							d.particles.push_back({ origin + r.transform({ x * s.Spacing, y * s.Spacing, z * s.Spacing }), {}, 1 });
						}
					}
				}
				return mSimulation->createFluid(d);
			});
		}
	}
	if (!paused || singleStep) {
		try {
			WaterSystem::stepPhysics(mScene, *mSimulation, static_cast<float>(dt.count()));
			mLastStepSucceeded = true;
		} catch (const P::ContactBudgetExceeded& error) {
			// The kernel restored the last committed tick, including pending forces.
			// Stop retries until the caller adjusts the scene/budget and resumes.
			paused = true;
			singleStep = false;
			LOG_ERROR << "3D physics paused after rejected tick: " << error.what() << " (required at least " << error.requiredContacts << ", limit "
					  << error.maximumContacts << "). Adjust maximumContacts or scene density before resuming.";
			return;
		}
	}
	singleStep = false;
	for (auto& object : objects) {
		if (auto soft = object->getComponent<SoftBody3DComponent>(); mLastStepSucceeded && soft && soft->runtime) {
			publishSoftBodyPosition(*object, *soft, *mSimulation->softBody(soft->runtime->id));
		}
		if (auto c = object->getComponent<Physics3DComponent>(); c && c->runtime) {
			if (auto* b = mSimulation->body(c->simulationId()); b && b->type == P::BodyType::Dynamic) {
				object->tryGetTransform()->setLocalPosition(b->getPointInWorldSpace(-b->centerOfMass));
				object->tryGetTransform()->setLocalRotation(b->getOrientation());
				if (auto driver = object->getComponent<VehicleComponent>()) {
					if (auto* car = mSimulation->vehicle(b->id)) {
#ifdef USE_EDITOR
						if (mLastStepSucceeded) {
							driver->recordCornerSample(car->state, dt.count());
						}
#endif
						driver->present(*car);
						if (mLastStepSucceeded) {
							driver->updateChaseCamera(b->getVelocity(), static_cast<float>(dt.count()));
						}
					}
				}
			}
		}
	}
	for (auto& object : objects) {
		if (auto c = object->getComponent<PhysicsComponent>(); c && c->runtime && c->body && c->collider) {
			if (auto* b = mSimulation->body(c->runtime->id)) {
				*c->body = *b;
				c->collider->body = c->body.get();
				c->collider->calculateInternals();
				if (b->type == P::BodyType::Dynamic) {
					object->tryGetTransform()->setLocalPosition(b->getPosition());
					object->tryGetTransform()->setLocalRotation(b->getOrientation());
				}
			}
		}
	}
	if (mLastStepSucceeded) {
		mTriggers.dispatch(mScene, *mSimulation);
	}
}

#endif // USE_PHYSICS_3D
