#include "scene.h"
#include "sceneObjectDescriptor.h"
#include "sceneStreaming.h"
#include "sceneSystem.h"
#include "traceModule/trace.h"
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <span>

#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/object.h"
#include "coreModule/gui/components/guiBindingComponent.h"
#include "coreModule/gui/components/guiLocalizedTextComponent.h"
#include "coreModule/gui/components/guiSelectionComponent.h"
#include "coreModule/gui/components/guiStyleComponent.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serviceManager.h"
#include <stdexcept>
#include <unordered_set>
#include <utility>

using namespace IKIGAI;
using namespace IKIGAI::SCENE_SYSTEM;

namespace {
class SceneSystem final : public ECS::System {
public:
	SceneSystem(ECS::SystemPhase phase, const char* name, SceneSystemCallback callback)
		: mCallback(callback) {
		setName(name);
		setPhases({ phase });
		setLegacyImmediateExecution();
	}

	void onPhase(
		ECS::SystemPhase, ECS::World&, ECS::CommandBuffer& commands, std::chrono::duration<double>, const ECS::SystemPhaseContext* context) override {
		const auto* sceneContext = dynamic_cast<const ScenePhaseContext*>(context);
		if (!sceneContext) {
			throw std::logic_error("A scene system requires a scene phase context");
		}
		IKIGAI_PROFILE_SCOPE("Scene System");
		IKIGAI_PROFILE_ZONE_TEXT(getName().data(), getName().size());
		mCallback(*sceneContext, commands);
	}

private:
	SceneSystemCallback mCallback;
};

template <auto Callback> void runObjectCallbacks(const ScenePhaseContext& context, ECS::CommandBuffer&) {
	for (auto& object : context.scene.getObjects()) {
		((*object).*Callback)(context.dt);
	}
}
}

ECS::System& SCENE_SYSTEM::RegisterSceneSystem(ECS::SystemManager& systems, ECS::SystemPhase phase, const char* name, SceneSystemCallback callback) {
	return *systems.registerSystem<SceneSystem>(phase, name, callback);
}

// Keep subscriptions and pending work tied to one scene, including across PIE swaps.
struct Scene::RuntimeState {
	ComponentChanges changes {};
	std::mutex commandsMutex {};
	std::vector<std::function<void(Scene&)>> commands {};
};

Scene::Scene(ECS::World* world, std::unique_ptr<SceneSimulation> simulation)
	: mSimulation(std::move(simulation))
	, mRuntime(std::make_shared<RuntimeState>())
	, mWorld(world) { }

SceneSimulation& Scene::requireSimulation() {
	if (!mSimulation) {
		throw std::logic_error("Scene has no engine simulation");
	}
	return *mSimulation;
}

void Scene::setPhysicsFactories(PhysicsFactories physics) {
	requireSimulation().setPhysicsFactories(std::move(physics));
}

#if USE_PHYSICS_3D
PHYSICS::PhysicWorld& Scene::physics3d() {
	return requireSimulation().physics3d(*this);
}
std::shared_ptr<PHYSICS::PhysicWorld> Scene::physics3dShared() {
	return requireSimulation().physics3dShared(*this);
}
void Scene::stepPhysics3D(std::chrono::duration<double> dt, bool beginDestructionFrame) {
	physics3d();
	if (beginDestructionFrame) {
		beginSimulationFrame();
	}
	runScheduledPhase(ECS::SystemPhase::Physics3D, dt);
	if (beginDestructionFrame) {
		presentDestructibles(1.f);
	}
}
bool Scene::physics3dPaused() const {
	return mSimulation && mSimulation->physics3dPaused();
}
void Scene::setPhysics3dPaused(bool paused) {
	requireSimulation().setPhysics3dPaused(*this, paused);
}
void Scene::presentDestructibles(float alpha) {
	if (mSimulation) {
		runScheduledPhase(ECS::SystemPhase::Present, {}, alpha);
	}
}
#endif

#if USE_PHYSICS_2D
PHYSICS2D::World& Scene::physics2d() {
	return requireSimulation().physics2d(*this);
}
void Scene::stepPhysics2D(std::chrono::duration<double> dt) {
	physics2d();
	runScheduledPhase(ECS::SystemPhase::Physics2D, dt);
}
#endif

ECS::World& Scene::getWorld() const {
	return mWorld ? *mWorld : RESOURCES::ServiceManager::Get<ECS::World>();
}

void Scene::init() { }

COROUTINE::CoroutineScope& Scene::coroutines() {
	if (!mCoroutineScope) {
		mCoroutineScope = std::make_unique<COROUTINE::CoroutineScope>(RESOURCES::ServiceManager::Get<COROUTINE::Scheduler>());
	}
	return *mCoroutineScope;
}
void Scene::cancelTasks() {
	if (mStreaming) {
		mStreaming->cancelPending();
	}
	mCoroutineScope.reset();
	std::scoped_lock lock(mRuntime->commandsMutex);
	mRuntime->commands.clear();
}

Scene::Scene(const Descriptor& _descriptor)
	: Scene() {
	for (const auto& object : _descriptor.Objects) {
		createObject(ParseSceneObject(object));
	}
}

Scene::~Scene() {
	cancelTasks();
	for (const auto& object : objects) {
		disposeObject(*object);
	}
	objects.clear();
}

void Scene::disposeObject(ECS::Object& object) {
	object.dispose();
	object.mScene = nullptr;
}

void Scene::go() {
	if (mStarting) {
		throw std::logic_error("Cannot recursively start the same scene");
	}
	if (mSimulation) {
		getWorld().getSystemManager()->requirePhaseEntry(ECS::SystemPhase::SceneStart);
	}
	mStarting = true;
	struct FinishStart {
		bool& starting;
		~FinishStart() {
			starting = false;
		}
	} finishStart { mStarting };
	isExecute = true;

	for (auto& o : objects) {
		if (o->getIsActive()) {
			o->onEnable();
		}
	}
	for (auto& o : objects) {
		if (o->getIsActive()) {
			o->onStart();
		}
	}
	if (mSimulation) {
		runScheduledPhase(ECS::SystemPhase::SceneStart);
	}
}

bool Scene::getIsExecute() const {
	return isExecute;
}

void Scene::runScheduledPhase(ECS::SystemPhase phase, std::chrono::duration<double> dt, float interpolationAlpha) {
	using ECS::SystemPhase;
	auto& systems = *getWorld().getSystemManager();
	if (!mSystemsRegistered) {
		// Gameplay scenes can share a world. The nodes use the scene supplied for each phase.
		constexpr auto objectUpdate = "Scene.Object.Update";
		if (!systems.getSystem<ECS::System>(objectUpdate)) {
			RegisterSceneSystem(systems, SystemPhase::ObjectFixedUpdate, "Scene.Object.FixedUpdate", runObjectCallbacks<&ECS::Object::onFixedUpdate>);
			RegisterSceneSystem(systems, SystemPhase::ObjectLateUpdate, "Scene.Object.LateUpdate", runObjectCallbacks<&ECS::Object::onLateUpdate>);
			RegisterSceneSystem(systems, SystemPhase::ObjectUpdate, objectUpdate, runObjectCallbacks<&ECS::Object::onUpdate>);
		}
		if (mSimulation) {
			mSimulation->registerSystems(systems);
		}
		mSystemsRegistered = true;
	}
	const ScenePhaseContext context { *this, dt, interpolationAlpha };
	systems.runPhase(phase, dt, &context);
}

void Scene::enqueueScriptCommand(std::function<void(Scene&)> command) {
	if (isAuthoring()) {
		throw std::logic_error("Script commands require a runtime scene");
	}
	std::scoped_lock lock(mRuntime->commandsMutex);
	mRuntime->commands.push_back(std::move(command));
}

void Scene::beginSimulationFrame() {
	std::vector<std::function<void(Scene&)>> commands;
	{
		std::scoped_lock lock(mRuntime->commandsMutex);
		commands.swap(mRuntime->commands);
	}
	for (const auto& command : commands) {
		try {
			command(*this);
		} catch (const std::exception& error) {
			LOG_ERROR << ("Deferred script command: " + std::string(error.what()));
		} catch (...) {
			LOG_ERROR << "Deferred script command failed";
		}
	}
	if (mSimulation) {
		runScheduledPhase(ECS::SystemPhase::BeginFrame);
	}
}

void Scene::simulateFixedStep(std::chrono::duration<double> dt) {
	IKIGAI_PROFILE_SCOPE("Fixed Simulation Step");
	fixedUpdate(dt);
	runScheduledPhase(ECS::SystemPhase::FixedUpdate, dt);
	if (mSimulation) {
#if USE_PHYSICS_3D
		stepPhysics3D(dt, false);
#endif
#if USE_PHYSICS_2D
		stepPhysics2D(dt);
#endif
	}
	finishFixedUpdate(dt);
}

void Scene::simulateFrame(std::chrono::duration<double> dt, [[maybe_unused]] float interpolationAlpha) {
	IKIGAI_PROFILE_SCOPE("Frame Simulation");
	runScheduledPhase(ECS::SystemPhase::Update, dt);
	update(dt);
#if USE_PHYSICS_3D
	presentDestructibles(interpolationAlpha);
#elif USE_PHYSICS_2D
	if (mSimulation) {
		runScheduledPhase(ECS::SystemPhase::Present, {}, interpolationAlpha);
	}
#endif
	// Object lifecycle dispatch owns component callbacks, including LogicComponent.
	lateUpdate(dt);
	runScheduledPhase(ECS::SystemPhase::LateUpdate, dt);
}

void Scene::update(std::chrono::duration<double> dt) {
	if (mSimulation) {
		runScheduledPhase(ECS::SystemPhase::BeforeObjectUpdate, dt);
	}
	runScheduledPhase(ECS::SystemPhase::ObjectUpdate, dt);
	if (mSimulation) {
		runScheduledPhase(ECS::SystemPhase::AfterObjectUpdate, dt);
	}
}

void Scene::fixedUpdate(std::chrono::duration<double> dt) {
	runScheduledPhase(ECS::SystemPhase::ObjectFixedUpdate, dt);
}
void Scene::finishFixedUpdate(std::chrono::duration<double> dt) {
	if (mSimulation) {
		runScheduledPhase(ECS::SystemPhase::FinishFixedUpdate, dt);
	}
}

void Scene::lateUpdate(std::chrono::duration<double> dt) {
	runScheduledPhase(ECS::SystemPhase::ObjectLateUpdate, dt);
}

std::shared_ptr<IKIGAI::ECS::Object> Scene::createObject() {
	return createObject("New Actor");
}

std::shared_ptr<IKIGAI::ECS::Object> Scene::createObject(ECS::Entity actorID, const std::string& name, const std::string& tag) {
	auto instance = MEMORY::MakeShared<ECS::Object, MEMORY::Category::Node>(actorID, name, tag, &getWorld());
	insertObject(instance, objects.size());
	if (isExecute) {
		instance->setActive(true);
		if (instance->getIsActive()) {
			instance->onEnable();
			instance->onStart();
		}
	}

	return instance;
}

std::shared_ptr<IKIGAI::ECS::Object> Scene::createObject(const SceneObjectDescriptor& data) {
	auto instance = MEMORY::MakeShared<ECS::Object, MEMORY::Category::Node>(data, &getWorld(), mAuthoring);
	for (const auto& component : data.Components) {
		AddSceneComponent(*instance, component);
	}
	insertObject(instance, objects.size());
	if (isExecute) {
		instance->setActive(data.IsActive);
		if (instance->getIsActive()) {
			instance->onEnable();
			instance->onStart();
		}
	}
	if (data.ParentId > 0) {
		auto p = findObjectByID(ECS::Entity(ECS::Entity::ID(data.ParentId)));
		if (!p) {
			LOG_ERROR << "Object::setParentId: can not find actor with id: " + std::to_string(data.ParentId);
		}
		else {
			instance->setParent(p);
		}
	}
	return instance;
}

std::shared_ptr<IKIGAI::ECS::Object> Scene::createObject(const std::string& name, const std::string& tag) {
	return createObject(getWorld().createEntity(), name, tag);
}

std::weak_ptr<Scene::ComponentChanges> Scene::componentChanges() const {
	return std::shared_ptr<ComponentChanges>(mRuntime, &mRuntime->changes);
}

void Scene::notifyComponentChange(ComponentChange change, UTILS::WeakPtr<ECS::ComponentBase> component) {
	mRuntime->changes.run(change, component);
}

void Scene::observeComponents(ECS::Object& object) {
	auto relay = [changes = componentChanges()](ComponentChange change) {
		return [changes, change](UTILS::WeakPtr<ECS::ComponentBase> component) {
			if (auto source = changes.lock()) {
				source->run(change, component);
			}
		};
	};
	object.componentAddedEvent.add(relay(ComponentChange::Added));
	object.componentRemovedEvent.add(relay(ComponentChange::Removed));
	object.componentChangedEvent.add(relay(ComponentChange::Updated));
}

void Scene::postLoad() {
	for (const auto& object : objects) {
		postLoadObject(*object);
	}
	isSceneReady = true;
}

void Scene::postLoadObject(ECS::Object& object) {
	// Parent links and referenced objects are available before activation.
	if (auto style = object.getComponent<ECS::GuiStyleComponent>()) {
		style->resolve();
	}
	if (auto binding = object.getComponent<ECS::GuiBindingComponent>()) {
		binding->resolve(*this);
	}
	if (auto localized = object.getComponent<ECS::GuiLocalizedTextComponent>()) {
		localized->resolve();
	}
	if (auto group = object.getComponent<ECS::GuiSelectionComponent>()) {
		group->resolve();
	}
	for (const auto& [type, component] : object.getComponents()) {
		notifyComponentChange(ComponentChange::Added, component);
	}
}

std::shared_ptr<ECS::Object> Scene::createDeferredObject(const ECS::Object::Descriptor& descriptor) {
	auto shell = descriptor;
	shell.IsActive = false;
	auto instance = MEMORY::MakeShared<ECS::Object, MEMORY::Category::Node>(shell, &getWorld(), true);
	return insertObject(std::move(instance), objects.size());
}

void Scene::removeLastObject() {
	if (objects.empty()) {
		return;
	}
	const auto mutation = getWorld().getComponentManager()->beginStructuralChange();
	objects.back()->detachFromParent();
	disposeObject(*objects.back());
	objects.pop_back();
	++mHierarchyRevision;
}

const DOCUMENT::Instance* Scene::prefabFor(int objectId) const {
	for (const auto& instance : prefabInstances) {
		if (DOCUMENT::OwnsId(instance.entry, objectId)) {
			return &instance;
		}
	}
	return nullptr;
}
bool Scene::isPrefabRoot(int objectId) const {
	const auto* instance = prefabFor(objectId);
	return instance && DOCUMENT::Id(instance->entry.at("Id")) == objectId;
}
nlohmann::json Scene::serializeObjects(bool includeStreamed) const {
	auto result = nlohmann::json::array();
	std::vector<std::shared_ptr<ECS::Object>> stack;
	for (auto it = objects.rbegin(); it != objects.rend(); ++it) {
		if (!(*it)->hasParent()) {
			stack.push_back(*it);
		}
	}
	std::unordered_set<int> visited;
	while (!stack.empty()) {
		auto object = stack.back();
		stack.pop_back();
		if (!visited.insert(object->getIDInt()).second) {
			throw std::runtime_error("Scene hierarchy contains a cycle or duplicate ID");
		}
		if (includeStreamed || !mStreaming || !mStreaming->owns(*object)) {
			result.push_back(WriteSceneObject(*object));
		}
		auto children = object->getChildren();
		for (auto it = children.rbegin(); it != children.rend(); ++it) {
			stack.push_back(*it);
		}
	}
	if (visited.size() != objects.size()) {
		throw std::runtime_error("Scene contains orphaned or cyclic objects");
	}
	return result;
}
void Scene::capturePrefabBaselines() {
	for (auto& instance : prefabInstances) {
		if (!instance.baseline.empty()) {
			continue;
		}
		const auto descriptors = serializeObjects();
		const auto owned = DOCUMENT::OwnedIds(instance.entry);
		for (const auto& object : descriptors) {
			if (owned.contains(DOCUMENT::Id(object.at("Id")))) {
				instance.baseline.push_back(object);
			}
		}
	}
}
void Scene::unpackPrefab(int rootId) {
	std::erase_if(prefabInstances, [rootId](const auto& instance) { return DOCUMENT::Id(instance.entry.at("Id")) == rootId; });
}
std::shared_ptr<ECS::Object> Scene::appendDocument(const DOCUMENT::Expanded& document) {
	return appendDocument(document, ReadSceneObjectDescriptors(document.objects));
}

std::shared_ptr<ECS::Object> Scene::appendDocument(const DOCUMENT::Expanded& document, std::span<const SceneObjectDescriptor> descriptors) {
	auto combined = serializeObjects();
	for (const auto& value : document.objects) {
		combined.push_back(value);
	}
	DOCUMENT::Validate(combined);
	const auto first = objects.size();
	const auto firstInstance = prefabInstances.size();
	try {
		for (const auto& descriptor : descriptors) {
			createDeferredObject(descriptor);
		}
		for (std::size_t i = 0; i < descriptors.size(); ++i) {
			auto& object = objects[first + i];
			object->setVisible(descriptors[i].IsVisible);
			for (const auto& component : descriptors[i].Components) {
				AddSceneComponent(*object, component);
			}
		}
		for (std::size_t i = 0; i < descriptors.size(); ++i) {
			if (descriptors[i].ParentId > 0) {
				objects[first + i]->setParent(findObjectByID(ECS::Entity(ECS::Entity::ID(descriptors[i].ParentId))));
			}
			objects[first + i]->setPendingActive(descriptors[i].IsActive);
		}
		for (std::size_t i = first; i < first + descriptors.size(); ++i) {
			postLoadObject(*objects[i]);
		}
		for (const auto& source : document.instances) {
			auto instance = source;
			if (instance.baseline.empty()) {
				const auto ids = DOCUMENT::OwnedIds(instance.entry);
				for (auto value : serializeObjects()) {
					const int id = DOCUMENT::Id(value.at("Id"));
					if (ids.contains(id)) {
						instance.baseline.push_back(std::move(value));
					}
				}
			}
			prefabInstances.push_back(std::move(instance));
		}
		for (std::size_t i = first; i < first + descriptors.size(); ++i) {
			auto object = objects[i];
			object->activateLoaded();
		}
		if (!document.instances.empty()) {
			return findObjectByID(ECS::Entity(ECS::Entity::ID(DOCUMENT::Id(document.instances.front().entry.at("Id")))));
		}
		return first < objects.size() ? objects[first] : nullptr;
	} catch (...) {
		while (objects.size() > first) {
			removeLastObject();
		}
		prefabInstances.resize(firstInstance);
		throw;
	}
}
void Scene::destroySubtree(int rootId) {
	auto root = findObjectByID(ECS::Entity(ECS::Entity::ID(rootId)));
	if (!root) {
		return;
	}
	std::unordered_set<int> ids;
	std::vector<std::shared_ptr<ECS::Object>> stack { root };
	while (!stack.empty()) {
		auto object = stack.back();
		stack.pop_back();
		if (!ids.insert(object->getIDInt()).second) {
			continue;
		}
		for (auto child : object->getChildren()) {
			stack.push_back(child);
		}
	}
	removeObjects(ids);
}

void Scene::removeObjects(const std::unordered_set<int>& ids) {
	const auto mutation = getWorld().getComponentManager()->beginStructuralChange();
	for (auto& object : objects) {
		if (ids.contains(object->getIDInt())) {
			object->detachFromParent();
		}
	}
	auto firstRemoved = objects.size();
	for (auto& object : objects) {
		if (ids.contains(object->getIDInt())) {
			firstRemoved = std::min(firstRemoved, object->mSceneObjectIndex);
			disposeObject(*object);
		}
	}
	std::erase_if(objects, [&](const auto& object) { return ids.contains(object->getIDInt()); });
	refreshObjectIndices(firstRemoved);
	std::erase_if(prefabInstances, [&](const auto& instance) { return ids.contains(DOCUMENT::Id(instance.entry.at("Id"))); });
}
void Scene::restoreObjectPosition(int rootId, std::size_t objectIndex, int siblingIndex) {
	auto root = findObjectByID(ECS::Entity(ECS::Entity::ID(rootId)));
	if (!root) {
		return;
	}
	const auto mutation = getWorld().getComponentManager()->beginStructuralChange();
	const auto previousIndex = root->mSceneObjectIndex;
	const auto newIndex = std::min(objectIndex, objects.size() - 1);
	objects.erase(objects.begin() + previousIndex);
	objects.insert(objects.begin() + newIndex, root);
	refreshObjectIndices(std::min(previousIndex, newIndex));
	if (auto parent = root->getParent()) {
		const int last = static_cast<int>(parent->getChildren().size()) - 1;
		root->setParentInPos(parent, std::min(siblingIndex, last));
	}
}

std::shared_ptr<ECS::Object> Scene::createObjectAfter(ECS::Object::Id parentId, const std::string& name, const std::string& tag) {
	auto instance = MEMORY::MakeShared<ECS::Object, MEMORY::Category::Node>(getWorld().createEntity(), name, tag, &getWorld());
	const auto iter = std::ranges::find_if(objects, [parentId](auto& e) { return e->getID() == parentId; });
	const auto position = iter != objects.end() ? iter + 1 : iter;
	return insertObject(std::move(instance), position - objects.begin());
}

std::shared_ptr<ECS::Object> Scene::createObjectBefore(ECS::Object::Id parentId, const std::string& name, const std::string& tag) {
	auto instance = MEMORY::MakeShared<ECS::Object, MEMORY::Category::Node>(getWorld().createEntity(), name, tag, &getWorld());
	const auto iter = std::ranges::find_if(objects, [parentId](auto& e) { return e->getID() == parentId; });
	return insertObject(std::move(instance), iter - objects.begin());
}

std::shared_ptr<ECS::Object> Scene::insertObject(std::shared_ptr<ECS::Object> object, std::size_t index) {
	const auto mutation = getWorld().getComponentManager()->beginStructuralChange();
	objects.insert(objects.begin() + index, object);
	object->mScene = this;
	if (mAuthoring) {
		object->mDeferred = true;
	}
	refreshObjectIndices(index);
	observeComponents(*object);
	return object;
}

void Scene::refreshObjectIndices(std::size_t first) noexcept {
	++mHierarchyRevision;
	for (auto index = first; index < objects.size(); ++index) {
		objects[index]->mSceneObjectIndex = index;
	}
}

bool Scene::destroyObject(std::shared_ptr<ECS::Object> p_target) {
	const auto index = p_target ? getObjectIndex(*p_target) : std::nullopt;
	if (!index) {
		return false;
	}
	const auto mutation = getWorld().getComponentManager()->beginStructuralChange();
	objects.erase(objects.begin() + *index);
	refreshObjectIndices(*index);
	// External references must not keep removed scene components or physics/render resources active.
	disposeObject(*p_target);
	return true;
}

std::shared_ptr<IKIGAI::ECS::Object> Scene::findObjectByName(const std::string& p_name) {
	auto result = std::ranges::find_if(
		objects.begin(), objects.end(), [p_name](std::shared_ptr<ECS::Object>& element) { return element->getName() == p_name; });

	if (result != objects.end()) {
		return *result;
	}
	else {
		return nullptr;
	}
}

std::shared_ptr<IKIGAI::ECS::Object> Scene::findObjectByTag(const std::string& p_tag) {
	auto result = std::ranges::find_if(
		objects.begin(), objects.end(), [p_tag](std::shared_ptr<ECS::Object>& element) { return (*element).getTag() == p_tag; });

	if (result != objects.end()) {
		return *result;
	}
	else {
		return nullptr;
	}
}

std::shared_ptr<IKIGAI::ECS::Object> Scene::findObjectByID(ECS::Entity p_id) {
	auto result
		= std::ranges::find_if(objects.begin(), objects.end(), [p_id](std::shared_ptr<ECS::Object>& element) { return element->getID() == p_id; });

	if (result != objects.end()) {
		return *result;
	}
	else {
		return nullptr;
	}
}

std::vector<std::shared_ptr<IKIGAI::ECS::Object>> Scene::findObjectsByName(const std::string& p_name) {
	std::vector<std::shared_ptr<IKIGAI::ECS::Object>> actors;
	for (const auto& actor : objects) {
		if (actor->getName() == p_name) {
			actors.push_back(actor);
		}
	}
	return actors;
}

std::vector<std::shared_ptr<IKIGAI::ECS::Object>> Scene::findObjectsByTag(const std::string& p_tag) {
	std::vector<std::shared_ptr<IKIGAI::ECS::Object>> actors;
	for (const auto& actor : objects) {
		if (actor->getTag() == p_tag) {
			actors.push_back(actor);
		}
	}
	return actors;
}

std::span<const std::shared_ptr<IKIGAI::ECS::Object>> Scene::getObjects() const {
	return objects;
}

std::optional<std::size_t> Scene::getObjectIndex(const ECS::Object& object) const noexcept {
	const auto index = object.mSceneObjectIndex;
	if (index < objects.size() && objects[index].get() == &object) {
		return index;
	}
	return std::nullopt;
}

bool Scene::setMainCamera(ECS::Entity camera) {
	const auto target = findObjectByID(camera);
	auto component = target ? target->getComponent<ECS::CameraComponent>() : nullptr;
	if (!component) {
		return false;
	}
	mMainCamera = std::move(component);
	return true;
}

void Scene::clearMainCamera() {
	mMainCamera = nullptr;
}

bool Scene::setCameraOverride(ECS::Entity owner, ECS::Entity camera) {
	const auto source = findObjectByID(owner);
	const auto target = findObjectByID(camera);
	return source && target && setCameraOverride(*source, target->getComponent<ECS::CameraComponent>());
}

bool Scene::setCameraOverride(ECS::Object& owner, const UTILS::WeakPtr<ECS::CameraComponent>& camera) {
	if (!camera || owner.getScene() != this || !owner.getIsActive() || camera->obj->getScene() != this) {
		return false;
	}
	const auto current = mCameraOverrideOwner.lock();
	if (current && current.get() != &owner && current->getScene() == this && current->getIsActive() && mCameraOverride) {
		return false;
	}
	mCameraOverrideOwner = owner.weak_from_this();
	mCameraOverride = camera;
	return true;
}

void Scene::clearCameraOverride(ECS::Entity owner) {
	if (const auto current = mCameraOverrideOwner.lock(); !current || current->getID() == owner) {
		mCameraOverrideOwner.reset();
		mCameraOverride = nullptr;
	}
}

void Scene::commitRenderTransforms() {
	for (auto& component : getWorld().getComponentManager()->getComponentsArray<ECS::TransformComponent>()) {
		auto& transform = component.getTransform();
		transform.setPrevWorldMatrix(transform.getWorldMatrix());
	}
}

IKIGAI::UTILS::WeakPtr<IKIGAI::ECS::CameraComponent> Scene::findMainCamera() {
	const auto available = [this](ECS::Object& object) { return object.getScene() == this && object.getIsActive(); };
	if (const auto owner = mCameraOverrideOwner.lock(); owner && available(*owner) && mCameraOverride && available(mCameraOverride->obj.get())) {
		return mCameraOverride;
	}
	if (mMainCamera && available(mMainCamera->obj.get())) {
		return mMainCamera;
	}
	auto cm = getWorld().getComponentManager();
	for (auto& camera : cm->getComponentsArray<ECS::CameraComponent>()) {
		if (available(camera.obj.get())) {
			if (camera.obj->getName().rfind("__", 0) == 0) { // TODO: refactor VR component and remove it
				continue;
			}
			return camera.getWeak<ECS::CameraComponent>();
		}
	}
	for (auto& camera : cm->getComponentsArray<ECS::VrCameraComponent>()) {
		if (available(camera.obj.get())) {
			return camera.getWeak<ECS::CameraComponent>();
		}
	}
	return nullptr;
}

IKIGAI::UTILS::WeakPtr<IKIGAI::ECS::CameraComponent> Scene::findRenderCamera() {
#ifdef USE_EDITOR
	if (auto object = editorCamera.lock()) {
		if (auto camera = object->getComponent<ECS::CameraComponent>()) {
			return camera;
		}
	}
#endif
	return findMainCamera();
}
