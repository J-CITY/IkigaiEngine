#include "structuralDamageSystem.h"
#if USE_PHYSICS_3D
#include "collisionModule/compoundCollider.h"
#include "collisionModule/convexCollision.h"
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/destructibleMeshComponent.h"
#include "coreModule/ecs/object.h"
#include "coreModule/ecs/sceneSimulationHost.h"
#include "destructionModule/destructionRuntime.h"
#include "destructionModule/supportGraph.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "utilsModule/serialization/jsonAdapters.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace IKIGAI::ECS {
namespace {
	// The JSON adapter otherwise narrows fractional and oversized values when reading unsigned fields.
	void validateCounts(const nlohmann::json& json, std::initializer_list<const char*> keys) {
		for (const auto* key : keys) {
			const auto found = json.find(key);
			if (found != json.end() && (!found->is_number_unsigned() || found->get<std::uint64_t>() > std::numeric_limits<unsigned>::max())) {
				throw std::invalid_argument(std::string(key) + " must be an unsigned integer");
			}
		}
	}
}
template <class C> void StructuralStrengthDefaults::serde(C& c, StructuralStrengthDefaults& v) {
	serde::serde_struct(c, v)
		.field(&StructuralStrengthDefaults::bullet, "Bullet")
		.field(&StructuralStrengthDefaults::impact, "Impact")
		.field(&StructuralStrengthDefaults::rocket, "Rocket");
}
template <class C> void StructuralDamageProfile::serde(C& c, StructuralDamageProfile& v) {
	if constexpr (!C::is_serialize) {
		validateCounts(c.adaptor,
			{ "MaximumPerFrame", "MaxInFlight", "MaximumDepth", "MaximumDebris", "ManualReserve", "AutomaticLevels", "PhysicsSubsteps",
			"PrefractureDepth", "PrefractureMemoryMiB", "ParticlePoolSize", "GlintPoolSize", "RubblePoolSize", "DustPoolSize" });
	}
	serde::serde_struct(c, v)
		.field(&StructuralDamageProfile::maximumPerFrame, "MaximumPerFrame")
		.field(&StructuralDamageProfile::maxInFlight, "MaxInFlight")
		.field(&StructuralDamageProfile::maximumDepth, "MaximumDepth")
		.field(&StructuralDamageProfile::maximumDebris, "MaximumDebris")
		.field(&StructuralDamageProfile::manualReserve, "ManualReserve", serde::attribute::default_ { 0u })
		.field(&StructuralDamageProfile::automaticLevels, "AutomaticLevels")
		.field(&StructuralDamageProfile::physicsSubsteps, "PhysicsSubsteps")
		.field(&StructuralDamageProfile::prefractureDepth, "PrefractureDepth")
		.field(&StructuralDamageProfile::prefractureMemoryMiB, "PrefractureMemoryMiB")
		.field(&StructuralDamageProfile::particlePoolSize, "ParticlePoolSize")
		.field(&StructuralDamageProfile::glintPoolSize, "GlintPoolSize", serde::attribute::default_ { 0u })
		.field(&StructuralDamageProfile::rubblePoolSize, "RubblePoolSize", serde::attribute::default_ { 0u })
		.field(&StructuralDamageProfile::dustPoolSize, "DustPoolSize", serde::attribute::default_ { unsigned(v.particlePoolSize) })
		.field(&StructuralDamageProfile::landingSpeed, "LandingSpeed", serde::attribute::default_ { 3.f })
		.field(&StructuralDamageProfile::stabilizeDebris, "StabilizeDebris", serde::attribute::default_ { false })
		.field(&StructuralDamageProfile::debrisSelfCollision, "DebrisSelfCollision")
		.field(&StructuralDamageProfile::minimumVolume, "MinimumVolume")
		.field(&StructuralDamageProfile::automaticVolume, "AutomaticVolume")
		.field(&StructuralDamageProfile::automaticDistance, "AutomaticDistance")
		.field(&StructuralDamageProfile::strengthDefaults, "StrengthDefaults");
}
namespace {
	using Scene = SCENE_SYSTEM::Scene;
	using Vec3 = MATH::Vector3f;
	using Material = StructuralMaterial;

	using World3D = PHYSICS::PhysicWorld;
	using NodeId = DESTRUCTION::SupportId;
	constexpr std::size_t MaxQueuedHits = 32;
	constexpr std::size_t MaxZones = 32;

	struct LegacyFragmentation : StructuralDamageProfile {
		template <class C> static void serde(C& c, LegacyFragmentation& v) {
			if constexpr (!C::is_serialize) {
				validateCounts(c.adaptor, { "MaximumPerFrame", "MaximumDepth", "MaximumDebris" });
			}
			serde::serde_struct(c, v)
				.field(&LegacyFragmentation::maximumPerFrame, "MaximumPerFrame")
				.field(&LegacyFragmentation::debrisSelfCollision, "DebrisSelfCollision", serde::attribute::default_ { true })
				.field(&LegacyFragmentation::maximumDepth, "MaximumDepth")
				.field(&LegacyFragmentation::maximumDebris, "MaximumDebris")
				.field(&LegacyFragmentation::minimumVolume, "MinimumVolume")
				.field(&LegacyFragmentation::automaticVolume, "AutomaticVolume");
		}
	};
	struct Profiles {
		StructuralDamageProfile desktop {};
		StructuralDamageProfile mobile {};
		StructuralDamageProfile quest {};
		template <class C> static void serde(C& c, Profiles& v) {
			serde::serde_struct(c, v).field(&Profiles::desktop, "Desktop").field(&Profiles::mobile, "Mobile").field(&Profiles::quest, "Quest");
		}
	};
	struct Settings {
		unsigned physicsSubsteps = 0;
		unsigned maximumContacts = 0;
		std::string supports {};
		std::string brickTag {};
		std::string concreteTag {};
		std::string glassTag {};
		NodeId anchor = 0;
		float brickResistance = 0;
		float concreteResistance = 0;
		float glassThreshold = 0;
		float minimumBearingFraction = 0;
		std::string profileName {};
		std::optional<Profiles> profiles {};
		std::optional<LegacyFragmentation> fragmentation {};
		template <class C> static void serde(C& c, Settings& v) {
			if constexpr (!C::is_serialize) {
				validateCounts(c.adaptor, { "PhysicsSubsteps", "MaximumContacts" });
			}
			serde::serde_struct(c, v)
				.field(&Settings::supports, "Supports")
				.field(&Settings::brickTag, "BrickTag")
				.field(&Settings::concreteTag, "ConcreteTag")
				.field(&Settings::glassTag, "GlassTag")
				.field(&Settings::anchor, "Anchor")
				.field(&Settings::physicsSubsteps, "PhysicsSubsteps", serde::attribute::default_ { 0u })
				.field(&Settings::maximumContacts, "MaximumContacts", serde::attribute::default_ { 0u })
				.field(&Settings::brickResistance, "BrickResistance")
				.field(&Settings::concreteResistance, "ConcreteResistance")
				.field(&Settings::glassThreshold, "GlassThreshold")
				.field(&Settings::minimumBearingFraction, "MinimumBearingFraction")
				.field(&Settings::profileName, "Profile", serde::attribute::default_ { std::string { "Auto" } })
				.field(&Settings::profiles, "Profiles")
				.field(&Settings::fragmentation, "Fragmentation");
		}
	};
	constexpr const char* platformProfile() {
#if defined(OCULUS) || defined(XR_OS_ANDROID)
		return "Quest";
#elif defined(__ANDROID__) || defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__) || defined(__EMSCRIPTEN__)
		return "Mobile";
#else
		return "Desktop";
#endif
	}
	void validateProfile(const StructuralDamageProfile& f) {
		const auto validStrength = [](float strength) { return strength >= 0 && strength <= 1; };
		if (f.maximumPerFrame > 8 || f.maxInFlight > 16 || (f.maximumPerFrame && !f.maxInFlight) || f.maximumDepth > 12 || f.maximumDebris > 2048
			|| f.manualReserve > 2048 || f.automaticLevels > 12 || f.physicsSubsteps > 128 || f.prefractureDepth > 4 || f.prefractureMemoryMiB > 256
			|| (f.prefractureDepth && !f.prefractureMemoryMiB) || f.particlePoolSize > 6 || f.glintPoolSize > 4 || f.rubblePoolSize > 16
			|| f.dustPoolSize > 12 || !(f.landingSpeed > 0 && f.landingSpeed <= 100)
			|| !(f.minimumVolume > 0 && f.automaticVolume >= f.minimumVolume && std::isfinite(f.automaticVolume))
			|| !(f.automaticDistance >= 0 && f.automaticDistance <= 10000) || !validStrength(f.strengthDefaults.bullet)
			|| !validStrength(f.strengthDefaults.impact) || !validStrength(f.strengthDefaults.rocket)) {
			throw std::invalid_argument("Invalid structural fragmentation profile");
		}
	}
	StructuralDamageProfile resolveProfile(const Settings& s) {
		if (s.profiles.has_value() == s.fragmentation.has_value()) {
			throw std::invalid_argument("Expected either Profiles or legacy Fragmentation");
		}
		StructuralDamageProfile result {};
		if (s.fragmentation) {
			result = *s.fragmentation;
			result.name = "Legacy";
			result.physicsSubsteps = s.physicsSubsteps;
			result.maxInFlight = 2 * result.maximumPerFrame;
			validateProfile(result);
		}
		else {
			const auto& profiles = *s.profiles;
			validateProfile(profiles.desktop);
			validateProfile(profiles.mobile);
			validateProfile(profiles.quest);
			const std::string name = s.profileName == "Auto" ? platformProfile() : s.profileName;
			if (name == "Desktop") {
				result = profiles.desktop;
			}
			else if (name == "Mobile") {
				result = profiles.mobile;
			}
			else if (name == "Quest") {
				result = profiles.quest;
			}
			else {
				throw std::invalid_argument("Unknown structural profile " + name);
			}
			result.name = name;
		}
		result.prefractureDepth = std::min(result.maximumDepth, result.prefractureDepth);
		result.automaticLevels = std::min(result.maximumDepth, result.automaticLevels);
		return result;
	}
	struct PanelDescriptor {
		std::string wall {};
		std::string glass {};
		std::string below {};
		float halfWidth = 0;
		float halfHeight = 0;
		template <class C> static void serde(C& c, PanelDescriptor& v) {
			serde::serde_struct(c, v)
				.field(&PanelDescriptor::wall, "Wall")
				.field(&PanelDescriptor::glass, "Glass")
				.field(&PanelDescriptor::below, "Below")
				.field(&PanelDescriptor::halfWidth, "HalfWidth")
				.field(&PanelDescriptor::halfHeight, "HalfHeight");
		}
	};
	struct MemberDescriptor {
		std::string name {};
		std::vector<std::string> supports {};
		unsigned minimumSupports = 0;
		float halfWidth = 0;
		float halfHeight = 0;
		template <class C> static void serde(C& c, MemberDescriptor& v) {
			if constexpr (!C::is_serialize) {
				validateCounts(c.adaptor, { "MinimumSupports" });
			}
			serde::serde_struct(c, v)
				.field(&MemberDescriptor::name, "Name")
				.field(&MemberDescriptor::supports, "Supports")
				.field(&MemberDescriptor::minimumSupports, "MinimumSupports")
				.field(&MemberDescriptor::halfWidth, "HalfWidth")
				.field(&MemberDescriptor::halfHeight, "HalfHeight");
		}
	};
	struct BuildingDescriptor {
		std::vector<MemberDescriptor> members {};
		template <class C> static void serde(C& c, BuildingDescriptor& v) {
			serde::serde_struct(c, v).field(&BuildingDescriptor::members, "Members");
		}
	};
	struct Layout {
		std::optional<std::vector<PanelDescriptor>> panels {};
		std::optional<std::vector<BuildingDescriptor>> buildings {};
		template <class C> static void serde(C& c, Layout& v) {
			serde::serde_struct(c, v).field(&Layout::panels, "Panels").field(&Layout::buildings, "Buildings");
		}
	};
	template <class T> T readDescriptor(const std::string& path) {
		auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
		if (!file) {
			throw std::runtime_error("Cannot open structural damage descriptor " + path);
		}
		auto document = nlohmann::json::parse(file->readStr());
		return serde::deserialize<T>(document);
	}
	struct Strike {
		Vec3 point {};
		Vec3 normal {};
		ImpactKind kind = ImpactKind::Bullet;
		float strength = 0;
		float accumulated = 0;
	};
	struct Zone {
		Vec3 point {};
		float accumulated = 0;
	};
	struct FragmentRequest {
		NodeId target = 0;
		std::uint64_t piece = 0;
		Vec3 localPoint {};
		float strength = 0;
		unsigned automaticLevel = 0; // Zero is a direct hit, independent of the automatic detail budget.
	};
	struct PendingFragment {
		std::uint64_t request = 0;
		std::uint64_t previousMaxId = 0;
		Vec3 localNormal {};
		float strength = 0;
		unsigned automaticLevel = 0;
	};
	struct Damage {
		std::deque<Strike> queued {};
		std::vector<Zone> zones {};
		Strike active {};
		std::uint64_t fracture = 0;
		std::uint64_t detachment = 0;
		double originalVolume = 0;
		unsigned bottomContacts = 3;
		unsigned topContacts = 3;
		bool releasing = false;
		bool loose = false;
		bool retried = false;
		bool checkFragments = false;
		std::vector<std::uint64_t> dynamicPieces {};
		std::vector<PHYSICS::Id> landed {};
		PendingFragment fragment {};
	};
	struct Node {
		std::weak_ptr<Object> object {};
		Material material = Material::None;
		NodeId below = 0;
		NodeId group = 0;
		float halfWidth = 0;
		float halfHeight = 0;
		Damage damage {};
		std::vector<NodeId> supports {};
		unsigned minimumSupports = 0;
		bool buildingMember = false;

		UTILS::WeakPtr<DestructibleMeshComponent> component() const {
			if (auto owner = object.lock(); owner && owner->getIsActive()) {
				return owner->getComponent<DestructibleMeshComponent>();
			}
			return nullptr;
		}
	};
	struct Contact {
		const DESTRUCTION::DestructiblePiece* piece = nullptr;
		Vec3 point {};
		float distance = 0;
	};
	// Piece IDs and body handles change after a cut. Always resolve the current static material at the requested location.
	Contact closest(World3D& world, const DestructibleMeshComponent& component, Vec3 point, float limit) {
		Contact nearest { nullptr, {}, limit };
		for (const auto& piece : component.pieces()) {
			const auto* body = world.body(piece.body);
			if (!body || body->type != PHYSICS::BodyType::Static) {
				continue;
			}
			const auto shape = PHYSICS::geometry(*body);
			for (std::size_t i = 0; i < COLLISION::compoundLeafCount(shape); ++i) {
				const auto leaf = COLLISION::compoundLeafView(shape, i);
				const auto local = leaf.local(point);
				const auto separation = COLLISION::convexSegmentSeparation(*leaf.shape.polyhedron, local, local, 0);
				if (separation.gap < nearest.distance) {
					nearest = { &piece, leaf.world(separation.point), std::max(0.f, separation.gap) };
					if (!nearest.distance) {
						return nearest;
					}
				}
			}
		}
		return nearest;
	}
	double fixedVolume(World3D& world, const DestructibleMeshComponent& component) {
		double sum = 0;
		for (const auto& piece : component.pieces()) {
			if (const auto* body = world.body(piece.body); body && body->type == PHYSICS::BodyType::Static) {
				sum += piece.volume;
			}
		}
		return sum;
	}
	void enqueue(Node& node, Strike strike) {
		auto& queued = node.damage.queued;
		// Combine runs of nearby events without binding them to the in-flight fragment.
		if (!queued.empty() && queued.back().kind == strike.kind && (queued.back().point - strike.point).squareMagnitude() < .01f) {
			auto& last = queued.back();
			last.strength = std::max(last.strength, strike.strength);
			last.accumulated = std::min(4.f, last.accumulated + strike.strength);
			return;
		}
		if (queued.size() < MaxQueuedHits) {
			strike.accumulated = strike.strength;
			queued.push_back(strike);
		}
	}
	// Local coordinates outlive topology changes and cannot bleed across adjacent modules.
	float previousDamage(const Damage& damage, Vec3 localPoint) {
		float value = 0;
		for (const auto& zone : damage.zones) {
			const auto distance = (zone.point - localPoint).magnitude();
			value = std::max(value, zone.accumulated * (1.f - distance / .55f));
		}
		return value;
	}
	void recordDamage(Node& node) {
		const auto object = node.object.lock();
		const auto transform = object->tryGetTransform();
		auto& damage = node.damage;
		const auto local = MATH::QuaternionF::Conjugate(transform->getWorldRotation()) * (damage.active.point - transform->getWorldPosition());
		auto& zones = damage.zones;
		if (zones.size() == MaxZones) {
			zones.erase(zones.begin());
		}
		zones.push_back({ local, damage.active.accumulated });
	}
	void startFracture(
		Node& node, DestructibleMeshComponent& component, World3D& world, const Settings& settings, unsigned maximumDepth, bool retry = false) {
		auto& damage = node.damage;
		auto strike = retry ? damage.active : damage.queued.front();
		if (!retry) {
			damage.queued.pop_front();
		}
		damage.retried = retry;
		const auto surface = closest(world, component, strike.point, .45f);
		if (!surface.piece || surface.piece->depth >= maximumDepth) {
			return;
		}
		strike.point = surface.point;
		const auto object = node.object.lock();
		const auto transform = object->tryGetTransform();
		const auto orientation = transform->getWorldRotation();
		const float factor = strike.kind == ImpactKind::Bullet ? 1.f : strike.kind == ImpactKind::Impact ? 2.f : 4.f;
		if (!retry) {
			const auto local = MATH::QuaternionF::Conjugate(orientation) * (strike.point - transform->getWorldPosition());
			strike.accumulated = std::min(4.f, previousDamage(damage, local) + factor * strike.accumulated);
		}
		damage.active = strike;
		const auto& piece = *surface.piece;
		if (node.material == Material::Glass) {
			// A plane crossing the pane almost perpendicularly gives a visible diagonal seam without a coplanar cut.
			Vec3 cutNormal = strike.normal.cross({ .35f, 1.f, .42f });
			if (cutNormal.squareMagnitude() < .001f) {
				cutNormal = strike.normal.cross({ 1, 0, 0 });
			}
			const auto center = world.body(piece.body)->getPosition();
			damage.fracture = component.slicePiece(piece.id, strike.point * .88f + center * .12f, cutNormal);
			return;
		}
		const float resistance = node.material == Material::Brick ? settings.brickResistance : settings.concreteResistance;
		const float power = strike.strength / resistance;
		const auto repeated = std::min(1.f, (strike.accumulated - factor * strike.strength) * .45f);
		const bool large = strike.kind == ImpactKind::Rocket;
		const bool blunt = strike.kind == ImpactKind::Impact;
		const float radius = (large ? .34f + 1.45f * power : blunt ? .13f + .37f * power : .055f + .105f * power) + .23f * repeated;
		const float penetration = (large ? .25f + .48f * power : blunt ? .05f + .14f * power : .025f + .055f * power) + .26f * repeated;
		const auto cutterRotation = retry || large || repeated > .3f ? orientation : orientation * MATH::QuaternionF(Vec3 { 21, 17, 12 });
		const auto center = strike.point + strike.normal * (large ? -.08f : radius - penetration);
		const auto eject = strike.normal * (piece.mass * (1.5f + power * (large ? 6.f : 3.f)));
		const float extent = retry ? .92f * radius : radius;
		damage.fracture = component.cutoutBox(piece.id, center, { extent, extent * .84f, extent }, cutterRotation, eject);
	}
}

struct StructuralDamageSystem::State {
	std::weak_ptr<void> lifetime {};
	Settings settings {};
	StructuralDamageProfile profile {};
	// Index zero is reserved for "no node" and is never passed into the support graph.
	std::vector<Node> nodes { 1 };
	std::map<NodeId, std::vector<NodeId>> buildingOrder {};
	std::vector<std::pair<PHYSICS::Id, NodeId>> owners {};
	std::vector<StructuralEffect> effects {};
	std::string error {};
	NodeId last = 0;
	std::size_t loose = 0;
	std::size_t debris = 0;
	std::deque<FragmentRequest> fragments {};
	std::size_t inFlight = 0;
	std::uint64_t revision = 0;
	bool dirty = true;
	std::weak_ptr<World3D> configuredWorld {};
	int previousSubsteps = 0;
	unsigned previousContacts = 0;
	bool previousIsolation = false;

	~State() {
		if (const auto world = configuredWorld.lock()) {
			if (profile.physicsSubsteps && world->settings.substeps == static_cast<int>(profile.physicsSubsteps)) {
				world->settings.substeps = previousSubsteps;
			}
			if (settings.maximumContacts && world->settings.maximumContacts == settings.maximumContacts) {
				world->settings.maximumContacts = previousContacts;
			}
			if (profile.stabilizeDebris) {
				world->settings.isolateStaticContacts = previousIsolation;
			}
		}
	}

	void loadBuildings(const std::vector<BuildingDescriptor>& buildings, const std::map<std::string, NodeId>& names) {
		// A floor can span several supports. Resolve names once and visit each building
		// from its foundations upwards so a slab cannot hold up its own supports.
		std::vector<std::vector<NodeId>> dependents(nodes.size());
		std::vector<std::size_t> remaining(nodes.size(), 0);
		for (const auto& building : buildings) {
			if (building.members.empty()) {
				throw std::invalid_argument("Empty structural building");
			}
			const auto resolve = [&](const std::string& name) {
				const auto found = names.find(name);
				if (found == names.end()) {
					throw std::invalid_argument("Unknown building member: " + name);
				}
				return found->second;
			};
			const auto group = resolve(building.members.front().name);
			auto& order = buildingOrder[group];
			for (const auto& member : building.members) {
				const auto id = resolve(member.name);
				auto& node = nodes[id];
				if (node.buildingMember || member.minimumSupports > member.supports.size() || (member.minimumSupports == 0) != member.supports.empty()
					|| !((member.halfWidth == 0 && member.halfHeight == 0)
						|| (member.halfWidth > 0 && member.halfWidth < 100 && member.halfHeight > 0 && member.halfHeight < 100))) {
					throw std::invalid_argument("Invalid or duplicate building member: " + member.name);
				}
				node.group = group;
				node.buildingMember = true;
				node.halfHeight = member.halfHeight;
				node.halfWidth = member.halfWidth;
				node.minimumSupports = member.minimumSupports;
			}
			for (const auto& member : building.members) {
				const auto id = resolve(member.name);
				auto& supports = nodes[id].supports;
				for (const auto& parent : member.supports) {
					const auto support = resolve(parent);
					if (!nodes[support].buildingMember || nodes[support].group != group || nodes[support].material == Material::Glass
						|| std::ranges::find(supports, support) != supports.end()) {
						throw std::invalid_argument("Invalid building support: " + parent);
					}
					supports.push_back(support);
					dependents[support].push_back(id);
				}
				remaining[id] = supports.size();
				if (supports.empty()) {
					order.push_back(id);
				}
			}
			for (std::size_t index = 0; index < order.size(); ++index) {
				for (const auto child : dependents[order[index]]) {
					if (--remaining[child] == 0) {
						order.push_back(child);
					}
				}
			}
			if (order.size() != building.members.size()) {
				throw std::invalid_argument("Cyclic building supports");
			}
		}
		for (NodeId id = 1; id < nodes.size(); ++id) {
			if (!nodes[id].buildingMember && nodes[id].material != Material::Glass) {
				throw std::invalid_argument("Unassigned building section");
			}
		}
	}
	void load(Scene& scene, const std::string& settingsPath) {
		settings = readDescriptor<Settings>(settingsPath);
		const auto& s = settings;
		profile = resolveProfile(s);
		const std::map<std::string, Material> tags { { s.brickTag, Material::Brick }, { s.concreteTag, Material::Concrete },
			{ s.glassTag, Material::Glass } };
		if (s.physicsSubsteps > 128 || s.maximumContacts > 65536 || !s.anchor || tags.size() != 3 || tags.contains("")
			|| !(s.minimumBearingFraction > 0 && s.minimumBearingFraction < 1) || !(s.brickResistance >= .1f && s.brickResistance <= 10.f)
			|| !(s.concreteResistance >= .1f && s.concreteResistance <= 10.f) || !(s.glassThreshold > 0 && s.glassThreshold <= 4)) {
			throw std::invalid_argument("Invalid structural damage profile");
		}
		std::map<std::string, NodeId> names {};
		for (const auto& object : scene.getObjects()) {
			const auto tag = tags.find(object->getTag());
			if (tag == tags.end()) {
				continue;
			}
			if (!object->getComponent<DestructibleMeshComponent>() || !names.emplace(object->getName(), nodes.size()).second) {
				throw std::invalid_argument("Expected a uniquely named destructible: " + object->getName());
			}
			nodes.push_back({ object, tag->second, 0, nodes.size() });
		}
		if (names.size() > DESTRUCTION::SupportGraphLimits::MaximumPieces) {
			throw std::length_error("Too many structural modules");
		}
		const auto layout = readDescriptor<Layout>(s.supports);
		if (layout.panels.has_value() == layout.buildings.has_value()) {
			throw std::invalid_argument("Expected one structural layout");
		}
		if (layout.buildings) {
			loadBuildings(*layout.buildings, names);
		}
		else {
			const auto resolve = [&](const std::string& name, bool glass) {
				const auto it = names.find(name);
				if (it == names.end() || (nodes[it->second].material == Material::Glass) != glass) {
					throw std::invalid_argument("Unknown structural module or material mismatch: " + name);
				}
				return it->second;
			};
			for (const auto& panel : *layout.panels) {
				const auto id = resolve(panel.wall, false);
				auto& wall = nodes[id];
				auto& pane = nodes[resolve(panel.glass, true)];
				if (wall.halfWidth || pane.below || !(panel.halfWidth > 0 && panel.halfWidth < 100)
					|| !(panel.halfHeight > 0 && panel.halfHeight < 100)) {
					throw std::invalid_argument("Invalid panel dimensions or duplicate module: " + panel.wall);
				}
				wall.halfWidth = panel.halfWidth;
				wall.halfHeight = panel.halfHeight;
				wall.below = panel.below.empty() ? 0 : resolve(panel.below, false);
				pane.below = id;
			}
			for (NodeId id = 1; id < nodes.size(); ++id) {
				auto& node = nodes[id];
				std::size_t depth = 0;
				for (auto parent = node.below; parent; parent = nodes[parent].below) {
					if (!nodes[parent].halfWidth || ++depth >= nodes.size()) {
						throw std::invalid_argument("Incomplete or cyclic support chain");
					}
					node.group = parent;
				}
			}
		}
		if (profile.physicsSubsteps || s.maximumContacts || profile.stabilizeDebris) {
			auto world = scene.physics3dShared();
			configuredWorld = world;
			previousSubsteps = world->settings.substeps;
			previousContacts = world->settings.maximumContacts;
			previousIsolation = world->settings.isolateStaticContacts;
			if (profile.physicsSubsteps) {
				world->settings.substeps = static_cast<int>(profile.physicsSubsteps);
			}
			if (s.maximumContacts) {
				world->settings.maximumContacts = std::max(s.maximumContacts, previousContacts);
			}
			if (profile.stabilizeDebris) {
				world->settings.isolateStaticContacts = true;
			}
		}
		lifetime = scene.lifetime;
	}
	NodeId find(PHYSICS::Id body) const {
		const auto found = std::lower_bound(owners.begin(), owners.end(), body, [](const auto& owner, auto handle) { return owner.first < handle; });
		return found == owners.end() || found->first != body ? 0 : found->second;
	}
	void queueFragment(NodeId id, const DESTRUCTION::DestructiblePiece& piece, Vec3 localPoint, float strength, unsigned automaticLevel) {
		const auto& f = profile;
		const bool automatic = automaticLevel > 0;
		if (!f.maximumPerFrame || automaticLevel > f.automaticLevels || piece.depth >= f.maximumDepth
			|| piece.volume < (automatic ? f.automaticVolume : f.minimumVolume)) {
			return;
		}
		auto queued = std::ranges::find(fragments, piece.id, &FragmentRequest::piece);
		if (queued != fragments.end()) {
			if (automatic) {
				return;
			}
			fragments.erase(queued);
		}
		const FragmentRequest request { id, piece.id, localPoint, strength, automaticLevel };
		if (automatic) {
			if (fragments.size() < f.maximumDebris) {
				fragments.push_back(request);
			}
		}
		else if (f.maximumDebris) {
			if (fragments.size() >= f.maximumDebris) {
				fragments.pop_back();
			}
			fragments.push_front(request);
		}
	}
	void submitFragments(Scene& scene, World3D& world) {
		const auto& f = profile;
		if (fragments.empty() || inFlight >= f.maxInFlight) {
			return;
		}
		const auto camera = scene.findMainCamera();
		// Secondary work yields to the original holes and support changes. Scene-wide limits are rechecked by DestructionSystem at commit.
		unsigned submitted = 0;
		auto remaining = fragments.size();
		while (remaining-- && submitted < f.maximumPerFrame && inFlight < f.maxInFlight) {
			if (debris + inFlight >= f.maximumDebris) {
				fragments.clear();
				break;
			}
			const auto next = fragments.front();
			fragments.pop_front();
			// Leave headroom for direct hits and pending cuts that produce more than two children.
			if (next.automaticLevel && debris + inFlight + f.manualReserve >= f.maximumDebris) {
				continue;
			}
			auto& node = nodes[next.target];
			auto& damage = node.damage;
			auto component = node.component();
			if (!component) {
				continue;
			}
			if (damage.releasing || damage.fragment.request || component->pendingRequests() || !damage.queued.empty()) {
				fragments.push_back(next);
				continue;
			}
			const auto& pieces = component->pieces();
			const auto found = std::ranges::find(pieces, next.piece, &DESTRUCTION::DestructiblePiece::id);
			if (found == pieces.end() || found->depth >= f.maximumDepth) {
				continue;
			}
			const auto* body = world.body(found->body);
			if (!body || body->type != PHYSICS::BodyType::Dynamic) {
				continue;
			}
			const auto position = body->getPosition();
			if (next.automaticLevel && settings.profiles
				&& (!camera || !node.object.lock()->getIsVisible()
					|| (position - camera->obj->tryGetTransform()->getWorldPosition()).squareMagnitude()
						> f.automaticDistance * f.automaticDistance)) {
				continue;
			}
			// Bisect the long dimension in the moving fragment's material frame. Avoid perfectly coplanar cuts along trim seams.
			Vec3 axis {};
			for (const auto& v : found->mesh.vertices) {
				if (v.position.squareMagnitude() > axis.squareMagnitude()) {
					axis = v.position;
				}
			}
			if (axis.squareMagnitude() < 1e-6f) {
				continue;
			}
			if (next.automaticLevel && settings.profiles
				&& !camera->getCamera().getFrustum().sphereInFrustum(position.x, position.y, position.z, axis.magnitude())) {
				continue;
			}
			axis.normalise();
			axis += Vec3 { .07f, -.13f, .09f };
			axis.normalise();
			auto& pending = damage.fragment;
			pending.previousMaxId = std::ranges::max_element(pieces, {}, &DESTRUCTION::DestructiblePiece::id)->id;
			pending.localNormal = axis;
			pending.strength = next.strength;
			pending.automaticLevel = next.automaticLevel;
			const auto normal = body->getDirectionInWorldSpace(axis);
			pending.request = next.automaticLevel ? component->splitDebris(next.piece, normal)
												  : component->slicePiece(next.piece, body->getPointInWorldSpace(next.localPoint * .28f), normal);
			++submitted;
			++inFlight;
		}
	}
	bool finishFragment(NodeId id, DestructibleMeshComponent& component, World3D& world) {
		auto& node = nodes[id];
		auto& pending = node.damage.fragment;
		if (!pending.request) {
			return true;
		}
		const auto result = component.requestResult(pending.request);
		if (result && result->stage != DESTRUCTION::RequestStage::Completed) {
			return false;
		}
		--inFlight;
		pending.request = 0;
		if (!result || result->status != DESTRUCTION::SliceStatus::Split) {
			return true;
		}
		// The component serializes mutations. Only children of this cut received fresh monotonically increasing IDs.
		Vec3 center {};
		float mass = 0;
		Vec3 normal {};
		Vec3 firstCenter {};
		unsigned children = 0;
		for (const auto& piece : component.pieces()) {
			if (piece.id > pending.previousMaxId) {
				if (const auto* body = world.body(piece.body)) {
					// A cached plane can differ from the fallback. Recover its separation direction from the new bodies.
					if (!children) {
						firstCenter = body->getPosition();
						normal = body->getDirectionInWorldSpace(pending.localNormal);
					}
					else if (children == 1) {
						const auto delta = body->getPosition() - firstCenter;
						if (delta.squareMagnitude() > 1e-8f) {
							normal = delta;
							normal.normalise();
						}
					}
					++children;
					center += body->getPosition() * piece.mass;
					mass += piece.mass;
				}
			}
		}
		if (mass <= 0) {
			return true;
		}
		center = center * (1.f / mass);
		for (const auto& piece : component.pieces()) {
			if (piece.id <= pending.previousMaxId) {
				continue;
			}
			if (const auto* body = world.body(piece.body)) {
				const float distance = normal.dot(body->getPosition() - center);
				world.applyImpulse(piece.body, normal * (distance * piece.mass * (1.f + pending.strength)), body->getPosition());
				if (pending.automaticLevel && pending.automaticLevel < profile.automaticLevels) {
					queueFragment(id, piece, {}, pending.strength * .75f, pending.automaticLevel + 1);
				}
			}
		}
		effects.push_back({ center, normal, node.material, pending.strength, false, true });
		return true;
	}
	void inspectSupports(Node& node, DestructibleMeshComponent& component, World3D& world) {
		auto& damage = node.damage;
		if (node.material == Material::Glass) {
			damage.releasing = damage.releasing || damage.active.accumulated >= settings.glassThreshold;
			return;
		}
		if (fixedVolume(world, component) < damage.originalVolume * settings.minimumBearingFraction) {
			damage.releasing = true;
		}
		if (!node.halfWidth || damage.releasing) {
			return;
		}
		// Two bearing strips per seam, in the authored Y-up, +X-facing panel frame.
		const auto object = node.object.lock();
		const auto transform = object->tryGetTransform();
		const auto contacts = [&](float height) {
			unsigned mask = 0;
			for (unsigned i = 0; i < 2; ++i) {
				const Vec3 local { 0, height, node.halfWidth * (i ? .86f : -.86f) };
				const auto point = transform->getWorldPosition() + transform->getWorldRotation() * local;
				if (closest(world, component, point, .06f).piece) {
					mask |= 1u << i;
				}
			}
			return mask;
		};
		damage.bottomContacts = contacts(-node.halfHeight * .96f);
		damage.topContacts = contacts(node.halfHeight * .96f);
	}
	void propagate(NodeId group) {
		dirty = true;
		if (const auto building = buildingOrder.find(group); building != buildingOrder.end()) {
			for (const auto id : building->second) {
				auto& node = nodes[id];
				auto& d = node.damage;
				if (d.loose || d.releasing) {
					continue;
				}
				unsigned intact = 0;
				for (const auto support : node.supports) {
					const auto& lower = nodes[support];
					if (lower.damage.loose || lower.damage.releasing) {
						continue;
					}
					// Only stacked wall panels must share a surviving bearing strip.
					if (node.halfWidth && lower.halfWidth && !(d.bottomContacts & lower.damage.topContacts)) {
						continue;
					}
					++intact;
				}
				d.releasing = !d.bottomContacts || intact < node.minimumSupports;
			}
			return;
		}
		std::vector<NodeId> pieces {};
		std::vector<DESTRUCTION::SupportBond> bonds {};
		std::vector<DESTRUCTION::SupportAttachment> attachments {};
		const DESTRUCTION::SupportAnchor foundation { group, true };
		for (NodeId id = 1; id < nodes.size(); ++id) {
			const auto& node = nodes[id];
			if (node.group != group || node.damage.loose || node.damage.releasing) {
				continue;
			}
			pieces.push_back(id);
			if (node.below) {
				const auto& lower = nodes[node.below].damage;
				if (!lower.loose && !lower.releasing && (node.material == Material::Glass || (node.damage.bottomContacts & lower.topContacts))) {
					bonds.push_back({ id, node.below });
				}
			}
			else if (node.damage.bottomContacts) {
				attachments.push_back({ id, group });
			}
		}
		const auto analysis = DESTRUCTION::analyzeSupportGraph({ pieces, bonds, std::span { &foundation, 1 }, attachments });
		for (const auto& island : analysis.islands) {
			if (!island.supported) {
				for (const auto id : island.pieces) {
					nodes[id].damage.releasing = true;
				}
			}
		}
	}
	void updateNode(Node& node, DestructibleMeshComponent& component, World3D& world) {
		auto& d = node.damage;
		if (d.loose) {
			return;
		}
		if (!d.originalVolume && !component.pieces().empty()) {
			d.originalVolume = fixedVolume(world, component);
		}
		if (d.fracture) {
			const auto result = component.requestResult(d.fracture);
			if (result && result->stage != DESTRUCTION::RequestStage::Completed) {
				return;
			}
			d.fracture = 0;
			if (result && result->status == DESTRUCTION::SliceStatus::Split) {
				recordDamage(node);
				inspectSupports(node, component, world);
				propagate(node.group);
				d.checkFragments = !d.releasing;
				effects.push_back({ d.active.point, d.active.normal, node.material, d.active.strength, false });
			}
			else if (result && result->status == DESTRUCTION::SliceStatus::UnsupportedMesh && !d.retried && node.material != Material::Glass) {
				// Near-coplanar cuts can leave slivers rejected by the closed-surface cooker. Retry once with a smaller aligned box.
				startFracture(node, component, world, settings, profile.maximumDepth, true);
				return;
			}
			else if (result && result->status == DESTRUCTION::SliceStatus::UnsupportedMesh && node.buildingMember
				&& d.active.accumulated >= (node.material == Material::Glass ? settings.glassThreshold : 1.f)) {
				// A second cut through existing seams may create intersecting caps.
				// Release the intact remainder on a strong hit, preserving the last valid mesh.
				d.releasing = true;
				propagate(node.group);
			}
			else if (result && !result->error.empty()) {
				error = result->error;
			}
		}
		if (d.detachment) {
			const auto result = component.supportAnchorResult(d.detachment);
			if (result && result->status == DESTRUCTION::SupportAnchorStatus::Queued) {
				return;
			}
			d.detachment = 0;
			d.releasing = false;
			if (!result
				|| (result->status != DESTRUCTION::SupportAnchorStatus::Applied && result->status != DESTRUCTION::SupportAnchorStatus::Unchanged)) {
				error = result ? result->error : "Missing support change result";
				return;
			}
			d.loose = true;
			d.checkFragments = true;
			d.queued.clear();
			++loose;
			const auto object = node.object.lock();
			const auto transform = object->tryGetTransform();
			const auto normal = d.active.strength ? d.active.normal : transform->getWorldRotation() * Vec3 { 1, 0, 0 };
			const auto point = d.active.strength ? d.active.point : transform->getWorldPosition();
			for (const auto& piece : component.pieces()) {
				if (const auto* body = world.body(piece.body); body && body->type == PHYSICS::BodyType::Dynamic) {
					const auto direction = node.material == Material::Glass ? -normal : normal;
					auto pointOfForce = body->getPosition();
					if (node.buildingMember && node.material != Material::Glass && piece.volume > .4f) {
						// An off-centre release tips wall panels as they fall. Bound
						// the lever by the surviving geometry of this particular piece.
						const auto& vertices = piece.mesh.vertices;
						if (!vertices.empty()) {
							pointOfForce = body->getPointInWorldSpace(vertices[piece.id % vertices.size()].position * .32f);
						}
					}
					world.applyImpulse(piece.body, direction * (piece.mass * (1.4f + d.active.strength * 2.f)), pointOfForce);
				}
			}
			effects.push_back({ point, normal, node.material, std::max(.45f, d.active.strength), true });
			return;
		}
		if (component.pendingRequests() || component.pieces().empty()) {
			return;
		}
		if (d.releasing) {
			d.detachment = component.setSupportAnchorEnabled(settings.anchor, false);
		}
		else if (!d.queued.empty()) {
			startFracture(node, component, world, settings, profile.maximumDepth);
		}
	}
	void resetGroup(NodeId id) {
		const auto group = nodes[id].group;
		dirty = true;
		std::erase_if(fragments, [&](const FragmentRequest& r) { return !group || nodes[r.target].group == group; });
		for (NodeId i = 1; i < nodes.size(); ++i) {
			auto& node = nodes[i];
			if (group && node.group != group) {
				continue;
			}
			if (auto component = node.component()) {
				component->reset();
			}
			loose -= node.damage.loose;
			inFlight -= node.damage.fragment.request != 0;
			node.damage = {};
		}
		std::erase_if(owners, [&](const auto& entry) { return !group || nodes[entry.second].group == group; });
		effects.clear();
		last = 0;
		error.clear();
	}
};

StructuralDamageSystem::StructuralDamageSystem()
	: mState(std::make_unique<State>()) { }
StructuralDamageSystem::~StructuralDamageSystem() = default;
StructuralDamageSystem::StructuralDamageSystem(StructuralDamageSystem&&) noexcept = default;
StructuralDamageSystem& StructuralDamageSystem::operator=(StructuralDamageSystem&&) noexcept = default;

void StructuralDamageSystem::bind(Scene& scene, const std::string& settingsPath) {
	mState = std::make_unique<State>();
	try {
		mState->load(scene, settingsPath);
		update(scene);
	} catch (const std::exception& e) {
		mState = std::make_unique<State>();
		mState->error = e.what();
	}
}
const StructuralDamageProfile& StructuralDamageSystem::profile() const {
	return mState->profile;
}
void StructuralDamageSystem::update(Scene& scene) {
	auto& state = *mState;
	if (state.lifetime.lock() != scene.lifetime) {
		return;
	}
	if (auto& runtime = SceneDestructionRuntime(scene)) {
		runtime->stabilizeDebris = state.profile.stabilizeDebris;
		runtime->landingSpeed = state.profile.landingSpeed;
		runtime->configurePrefracture(state.profile.prefractureDepth, state.profile.prefractureMemoryMiB);
		for (const auto& contact : runtime->landings) {
			const auto body = contact.normal.y > 0 ? contact.bodyB : contact.bodyA;
			const auto id = state.find(body);
			if (!id || state.nodes[id].material == StructuralMaterial::Glass) {
				continue;
			}
			auto& landed = state.nodes[id].damage.landed;
			if (std::ranges::find(landed, body) != landed.end()) {
				continue;
			}
			landed.push_back(body);
			const float strength = std::min(1.f, contact.closingSpeed / 12.f);
			state.effects.push_back({ contact.point, { 0, 1, 0 }, state.nodes[id].material, strength, false, false, true });
		}
		runtime->landings.clear();
	}
	// Expiring fragments bump the scene's topology revision even during an otherwise idle frame.
	if (!state.dirty && state.revision == scene.renderTopologyRevision) {
		return;
	}
	state.revision = scene.renderTopologyRevision;
	state.dirty = false;
	auto& world = scene.physics3d();
	state.debris = 0;
	state.owners.clear();
	for (NodeId id = 1; id < state.nodes.size(); ++id) {
		auto& node = state.nodes[id];
		if (auto component = node.component()) {
			auto& d = node.damage;
			if (state.finishFragment(id, *component, world)) {
				state.updateNode(node, *component, world);
			}
			state.dirty |= d.fracture || d.detachment || d.releasing || !d.queued.empty();
			for (const auto& piece : component->pieces()) {
				state.owners.emplace_back(piece.body, id);
				state.debris += piece.lifetimeLimited;
				// Loose fragments still collide with the road, intact structures and
				// vehicles. Skip expensive shard-on-shard contacts on constrained profiles.
				if (piece.lifetimeLimited && !state.profile.debrisSelfCollision) {
					constexpr std::uint32_t debrisLayer = 1u << 29;
					if (auto* body = world.body(piece.body); body && body->type == PHYSICS::BodyType::Dynamic) {
						body->layer = debrisLayer;
						body->mask &= ~debrisLayer;
					}
				}
				if (d.checkFragments && piece.lifetimeLimited && std::ranges::find(d.dynamicPieces, piece.id) == d.dynamicPieces.end()) {
					state.queueFragment(id, piece, {}, std::max(.45f, d.active.strength), 1);
				}
			}
			// Releasing another part of the same wall must not restart the automatic depth counter on older shards.
			if (!d.releasing) {
				d.dynamicPieces.clear();
				for (const auto& piece : component->pieces()) {
					if (piece.lifetimeLimited) {
						d.dynamicPieces.push_back(piece.id);
					}
				}
			}
			d.checkFragments = false;
		}
		else if (node.damage.fragment.request) {
			// Component disable / disposal cancels its requests without another completed result to poll.
			--state.inFlight;
			node.damage.fragment = {};
		}
	}
	std::sort(state.owners.begin(), state.owners.end());
	state.submitFragments(scene, world);
	state.dirty |= state.inFlight || !state.fragments.empty();
}
StructuralMaterial StructuralDamageSystem::material(Scene& scene, PHYSICS::Id body) const {
	return mState->lifetime.lock() == scene.lifetime ? mState->nodes[mState->find(body)].material : Material::None;
}
StructuralMaterial StructuralDamageSystem::apply(Scene& scene, const PHYSICS::QUERY::Hit& hit, Vec3 direction, ImpactKind kind, float strength) {
	auto& state = *mState;
	if (state.lifetime.lock() != scene.lifetime || !std::isfinite(strength) || strength <= 0 || !PHYSICS_COMMON::finite(hit.point)
		|| !PHYSICS_COMMON::finite(hit.normal) || hit.normal.squareMagnitude() < .001f || !PHYSICS_COMMON::finite(direction)) {
		return Material::None;
	}
	strength = std::min(1.f, strength);
	state.dirty = true;
	state.error.clear();
	auto& world = scene.physics3d();
	const auto target = state.find(hit.body);
	auto& primary = state.nodes[target];
	state.last = target;
	if (target) {
		const auto* body = world.body(hit.body);
		if (body && body->type == PHYSICS::BodyType::Dynamic) {
			world.applyImpulse(hit.body, direction * (strength * 3.f / body->getInverseMass()), hit.point);
			if (auto component = primary.component()) {
				const auto& pieces = component->pieces();
				const auto found = std::ranges::find(pieces, hit.body, &DESTRUCTION::DestructiblePiece::body);
				if (found != pieces.end()) {
					state.queueFragment(target, *found, body->getPointInLocalSpace(hit.point), strength, 0);
				}
			}
		}
		else if (body && !primary.damage.releasing && !primary.damage.loose) {
			enqueue(primary, { hit.point, hit.normal, kind, strength });
		}
	}
	if (kind != ImpactKind::Rocket) {
		return primary.material;
	}
	const float radius = impactRadius(strength);
	MATH::GEOMETRY::Aabb<3> bounds {};
	for (unsigned i = 0; i < 3; ++i) {
		bounds.min[i] = hit.point[i] - radius;
		bounds.max[i] = hit.point[i] + radius;
	}
	const auto origin = hit.point + hit.normal * .18f;
	std::vector<bool> visited(state.nodes.size(), false);
	visited[target] = true;
	for (const auto body : world.queryBodies(bounds)) {
		const auto id = state.find(body);
		auto& node = state.nodes[id];
		if (!id || visited[id] || node.damage.releasing || node.damage.loose) {
			continue;
		}
		visited[id] = true;
		const auto component = node.component();
		if (!component) {
			continue;
		}
		const auto contact = closest(world, *component, origin, radius);
		if (!contact.piece) {
			continue;
		}
		const auto delta = contact.point - origin;
		if (delta.squareMagnitude() > .001f) {
			const auto trace = PHYSICS::QUERY::raycast(world, origin, delta, { .layer = ~0u, .ignore = hit.body });
			if (trace && state.find(trace.body) != id && trace.fraction < .99f) {
				continue;
			}
		}
		const float amount = strength * (1.f - contact.distance / radius);
		if (amount > .08f) {
			enqueue(node, { contact.point, hit.normal, kind, amount });
		}
	}
	return primary.material;
}
void StructuralDamageSystem::reset(Scene& scene, PHYSICS::Id body) {
	if (mState->lifetime.lock() == scene.lifetime) {
		const auto id = mState->find(body);
		if (!body || id) {
			mState->resetGroup(id);
		}
	}
}
void StructuralDamageSystem::resetLast(Scene& scene) {
	if (mState->lifetime.lock() == scene.lifetime && mState->last) {
		mState->resetGroup(mState->last);
	}
}
void StructuralDamageSystem::resetPane(Scene& scene, Entity entity) {
	if (mState->lifetime.lock() != scene.lifetime) {
		return;
	}
	for (NodeId id = 1; id < mState->nodes.size(); ++id) {
		const auto& node = mState->nodes[id];
		if (node.material == Material::Glass && !node.below && !node.buildingMember) {
			if (auto owner = node.object.lock(); owner && owner->getID() == entity) {
				mState->resetGroup(id);
				return;
			}
		}
	}
}
std::optional<Entity> StructuralDamageSystem::lastTarget() const {
	if (mState->last && !mState->lifetime.expired()) {
		if (auto owner = mState->nodes[mState->last].object.lock()) {
			return owner->getID();
		}
	}
	return std::nullopt;
}
std::vector<StructuralEffect> StructuralDamageSystem::takeEffects() {
	return std::exchange(mState->effects, {});
}
std::size_t StructuralDamageSystem::looseCount() const {
	return mState->loose;
}
std::size_t StructuralDamageSystem::debrisCount() const {
	return mState->debris;
}
const std::string& StructuralDamageSystem::lastError() const {
	return mState->error;
}
}
#endif
