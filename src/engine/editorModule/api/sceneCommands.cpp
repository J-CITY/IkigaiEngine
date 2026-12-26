#include "sceneCommands.h"
#include "../sceneEditPrimitives.h"
#include "../sceneEdits.h"
#include "../sceneTransform.h"
#include "coreModule/ecs/components/transform.h"
#include "lightEdit.h"
#include "sceneModule/sceneManager.h"
#include "sceneModule/sceneStreaming.h"
#if USE_PHYSICS_2D
#include "coreModule/ecs/components/cloth2dComponent.h"
#include "coreModule/ecs/components/physics2dComponent.h"
#endif
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/destructibleMeshComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "physicsModule/characterMotor.h"
#endif
#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::EDITOR {
SceneLocalTransform ReadLocalTransform(const ECS::Object& object) {
	const auto transform = object.tryGetTransform();
	return { transform->getLocalPosition(), transform->getLocalRotation(), transform->getLocalScale() };
}

bool PlanarPhysics(const ECS::Object& object) {
#if USE_PHYSICS_2D
	return object.getComponent<ECS::Physics2DComponent>() || object.getComponent<ECS::SoftBody2DComponent>()
		|| object.getComponent<ECS::Cloth2DComponent>() || object.getComponent<ECS::Fluid2DComponent>();
#else
	(void)object;
	return false;
#endif
}

#if USE_PHYSICS_3D
bool hasRagdoll(ECS::Object& object) {
	return object.getComponent<ECS::RagdollComponent>()
		|| std::ranges::any_of(object.getChildren(), [](const auto& child) { return child && hasRagdoll(*child); });
}
#endif

bool CanScale(ECS::Object& object) {
#if USE_PHYSICS_3D
	if (object.getComponent<ECS::Physics3DComponent>() || object.getComponent<ECS::SoftBody3DComponent>()
		|| object.getComponent<ECS::Cloth3DComponent>() || object.getComponent<ECS::Fluid3DComponent>()
		|| object.getComponent<ECS::DestructibleMeshComponent>() || hasRagdoll(object)) {
		return false;
	}
#endif
	return !PlanarPhysics(object);
}

void ApplyTransform(ECS::Object& object, const SceneLocalTransform& value) {
	auto transform = object.tryGetTransform();
	const bool moved = value.position != transform->getLocalPosition() || value.rotation != transform->getLocalRotation();
	transform->setLocalPosition(value.position);
	transform->setLocalRotation(value.rotation);
	if (value.scale != transform->getLocalScale() && CanScale(object)) {
		transform->setLocalScale(value.scale);
	}
#if USE_PHYSICS_3D
	if (moved) {
		if (auto rigid = object.getComponent<ECS::Physics3DComponent>(); rigid && rigid->runtime) {
			if (auto world = rigid->runtime->world.lock()) {
				world->teleport(rigid->runtime->id, value.position, value.rotation);
			}
		}
		if (auto ragdoll = object.getComponent<ECS::RagdollComponent>()) {
			ragdoll->relocate(transform->getWorldPosition(), transform->getWorldRotation());
		}
	}
#else
	(void)moved;
#endif
}

RemoteCommand::RemoteCommand(EditorOwner owner, std::string entryId)
	: mOwner(std::move(owner))
	, mEntryId(std::move(entryId)) { }
bool RemoteCommand::ownedBy(const EditorOwner& owner) const {
	return owner && mOwner == owner;
}
const std::string& RemoteCommand::entryId() const {
	return mEntryId;
}
LocalTransform snapshotTransform(const ECS::Object& object) {
	const auto [p, r, s] = ReadLocalTransform(object);
	return { { p.x, p.y, p.z }, { r.x, r.y, r.z, r.w }, { s.x, s.y, s.z } };
}

namespace {
	using Scene = SCENE_SYSTEM::Scene;
	using Manager = SCENE_SYSTEM::SceneManager;
	using Clock = std::chrono::steady_clock;
	using Step = std::function<void(Scene&, bool)>;
	void require(bool ok) {
		if (!ok) {
			throw std::runtime_error("Scene changed since this command was recorded");
		}
	}
	ObjectPtr find(Scene& scene, int id) {
		return scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
	}
	SceneBinding binding(Scene& scene, const ObjectPtr& object) {
		return { object, scene.getWorld().getComponentManager()->getComponentHandle<ECS::PointLight>(object->getID()) };
	}
	ObjectPtr live(Scene& scene, const BoundObject& ref) {
		auto object = ref->object.lock();
		require(object && object->isAlive() && scene.getObjectIndex(*object) && !scene.prefabFor(object->getIDInt())
			&& !(scene.streaming() && scene.streaming()->owns(*object)));
		return object;
	}
	class SceneCommand final : public RemoteCommand {
		Manager& mManager;
		std::weak_ptr<void> mWorld;
		std::string mName;
		Step mApply;
		void perform(bool undo) {
			require(mManager.hasCurrentScene() && mManager.isAuthoring() && !mManager.isPlaying() && !mManager.isEditingLocked());
			auto& scene = mManager.getCurrentScene();
			require(scene.lifetime == mWorld.lock());
			mApply(scene, undo);
		}

	public:
		SceneCommand(Manager& manager, const EditorOwner& owner, const std::string& id, std::string label, Step step)
			: RemoteCommand(owner, id)
			, mManager(manager)
			, mWorld(manager.getCurrentScene().lifetime)
			, mName(std::move(label))
			, mApply(std::move(step)) { }
		void execute() override {
			perform(false);
		}
		void undo() override {
			perform(true);
		}
		std::string getName() const override {
			return mName;
		}
	};
	bool validTransform(const LocalTransform& value) {
		double length = 0;
		for (float c : value.rotation) {
			length += double(c) * c;
		}
		return std::abs(length - 1) < 0.00001
			&& std::ranges::all_of(
				value.position, [](float v) { return std::abs(v) <= 1e7f; })
			&& std::ranges::all_of(value.scale, [](float v) { return v >= 0.0001f && v <= 10000.f; });
	}
	bool supportedTree(ECS::Object& object) {
		// A parent move can also move a simulated descendant. Keep that entire operation local to the UI.
		return CanScale(object) && std::ranges::all_of(object.getChildren(), [](const auto& child) { return child && supportedTree(*child); });
	}
	bool movable(ECS::Object& object) {
		for (auto parent = object.getParent(); parent; parent = parent->getParent()) {
			if (!CanScale(*parent)) {
				return false;
			}
		}
		return supportedTree(object);
	}
	SceneLocalTransform unpack(const LocalTransform& value) {
		const auto& [p, r, s] = value;
		return { { p[0], p[1], p[2] }, { r[0], r[1], r[2], r[3] }, { s[0], s[1], s[2] } };
	}
	Step transformStep(BoundObject ref, LocalTransform before, LocalTransform after, CommandHistory& history) {
		return [ref, before, after, &history](Scene& scene, bool undo) {
			auto object = live(scene, ref);
			const auto& from = undo ? after : before;
			const auto& to = undo ? before : after;
			require(movable(*object) && snapshotTransform(*object) == from);
			try {
				ApplyTransform(*object, unpack(to));
				require(snapshotTransform(*object) == to);
			} catch (...) {
				try {
					ApplyTransform(*object, unpack(from));
					require(snapshotTransform(*object) == from);
				} catch (...) {
					history.blockWrites();
				}
				throw;
			}
		};
	}
	Step componentStep(BoundObject ref, const ECS::ComponentCatalog::Record& record, ECS::Object& object, bool adding, CommandHistory& history) {
		auto saved = adding ? nlohmann::json {} : record.write(*record.resolve(object));
		if (!adding) {
			record.read(saved);
		}
		return [ref, &record, adding, saved = std::move(saved), &history](Scene& scene, bool undo) mutable {
			auto target = live(scene, ref);
			CheckEditable(*target, &record);
			require(binding(scene, target).light == ref->light);
			const bool insert = adding != undo;
			auto component = record.resolve(*target);
			require(insert ? !component : (component && record.write(*component) == saved));
			auto restore = [&]() { record.apply(*target, *record.read(saved)); };
			try {
				if (insert) {
					if (saved.is_null()) {
						record.create(*target);
						auto created = record.resolve(*target);
						require(bool(created));
						saved = record.write(*created);
						record.read(saved);
					}
					else {
						restore();
					}
					auto created = record.resolve(*target);
					require(created && record.write(*created) == saved);
				}
				else {
					record.remove(*target);
					require(!record.resolve(*target));
				}
				*ref = binding(scene, target);
			} catch (...) {
				try {
					if (insert && record.resolve(*target)) {
						record.remove(*target);
					}
					if (!insert && !record.resolve(*target)) {
						restore();
					}
					auto current = record.resolve(*target);
					require(insert ? !current : (current && record.write(*current) == saved));
					*ref = binding(scene, target);
				} catch (...) {
					history.blockWrites();
				}
				throw;
			}
		};
	}
	struct Subtree {
		RangeSnapshot snapshot {};
		std::vector<ObjectPosition> positions {};
		std::vector<BoundObject> targets {};
		// The scene format stores Euler angles. Keep the exact local quaternion for history preconditions.
		std::vector<LocalTransform> transforms {};
		BoundObject parent {};
		SceneSelection previous = CaptureSceneSelection();
		bool matches(Scene& scene) const {
			auto root = live(scene, targets.front());
			if (root->getParent() != (parent ? live(scene, parent) : nullptr)) {
				return false;
			}
			for (size_t i = 0; i < targets.size(); ++i) {
				auto object = live(scene, targets[i]);
				if (snapshotTransform(*object) != transforms[i] || binding(scene, object).light != targets[i]->light) {
					return false;
				}
			}
			auto current = CaptureRoots(scene, { root }, true);
			return current.document.objects == snapshot.document.objects && CapturePositions(scene, current) == positions;
		}
		void remove(Scene& scene) const {
			require(matches(scene));
			scene.destroySubtree(snapshot.roots.front());
		}
		void restore(Scene& scene) const {
			if (parent) {
				live(scene, parent);
			}
			for (int id : snapshot.members) {
				require(!find(scene, id));
			}
			scene.appendDocument(snapshot.document);
			try {
				for (const auto& pos : positions) {
					scene.restoreObjectPosition(pos.id, pos.index, pos.sibling);
				}
				for (size_t i = 0; i < targets.size(); ++i) {
					auto object = find(scene, SCENE_SYSTEM::DOCUMENT::Id(snapshot.document.objects.at(i).at("Id")));
					require(bool(object));
					ApplyTransform(*object, unpack(transforms[i]));
					*targets[i] = binding(scene, object);
				}
				require(matches(scene));
			} catch (...) {
				scene.destroySubtree(snapshot.roots.front());
				throw;
			}
		}
	};
	Step treeStep(std::shared_ptr<Subtree> tree, bool creating, CommandHistory& history) {
		return [tree, creating, &history](Scene& scene, bool undo) {
			bool changed = false;
			try {
				if (creating != undo) {
					tree->restore(scene);
				}
				else {
					tree->remove(scene);
				}
				changed = true;
				if (undo) {
					tree->previous.restore();
				}
				else if (creating) {
					SetSelection(tree->snapshot.roots);
				}
				else {
					SetSelection(tree->previous.ids);
				}
			} catch (...) {
				if (changed) {
					history.blockWrites();
				}
				throw;
			}
		};
	}
}
struct SceneCommands::Preview {
	std::string id {};
	EditorOwner owner {};
	SceneEdit request {};
	Clock::time_point expires {};
	std::shared_ptr<Subtree> tree {};
};
BoundObject CommandHistory::bindObject(Scene& scene, const ObjectPtr& object) {
	auto& slot = mBindings[object->getIDInt()];
	auto existing = slot.lock();
	auto current = binding(scene, object);
	if (existing && existing->object.lock() == object && existing->light == current.light) {
		return existing;
	}
	auto ref = std::make_shared<SceneBinding>(current);
	slot = ref;
	return ref;
}

EditorResult SceneCommands::apply(Manager& manager, CommandHistory& history, const EditorOwner& owner, const SceneEdit& edit, const ObjectPtr& target,
	const RememberObject& remember, const std::string& previewId) {
	auto& scene = manager.getCurrentScene();
	if (!owner || !owner->enabled.contains(edit.action)) {
		return UTILS::Err(EditorError::Forbidden);
	}
	if (edit.expectedRevision != history.revision()) {
		return UTILS::Err(EditorError::EditConflict);
	}
	if (!target && (edit.action != Feature::Create || !edit.parentRef.empty())) {
		return UTILS::Err(EditorError::StaleRef);
	}
	if (target && lightWriteAccess(manager, *target) != WriteAccess::Allowed) {
		return UTILS::Err(scene.prefabFor(target->getIDInt()) ? EditorError::Prefab : EditorError::Streamed);
	}
	EditReceipt receipt { EditStatus::Applied, edit.operationId, "h" + std::to_string(history.revision() + 1) };
	receipt.objectRef = edit.objectRef;
	auto finish = [&](EditStatus status = EditStatus::Applied) -> EditorResult {
		receipt.status = status;
		receipt.dirty = history.dirty();
		if (status != EditStatus::Applied) {
			receipt.entryId.clear();
		}
		return UTILS::Ok(EditorReply { edit.sceneRef, history.revision(), false, std::move(receipt) });
	};
	auto command
		= [&](const char* label, Step step) { return std::make_unique<SceneCommand>(manager, owner, receipt.entryId, label, std::move(step)); };
	try {
		if (edit.action == Feature::Transform) {
			if (!validTransform(edit.value) || !validTransform(edit.expected)) {
				return UTILS::Err(EditorError::InvalidArgument);
			}
			if (!movable(*target)) {
				return UTILS::Err(EditorError::Forbidden);
			}
			if (snapshotTransform(*target) != edit.expected) {
				return UTILS::Err(EditorError::EditConflict);
			}
			if (edit.expected == edit.value) {
				return finish(EditStatus::Unchanged);
			}
			history.addCommand(command("Set local transform", transformStep(history.bindObject(scene, target), edit.expected, edit.value, history)));
		}
		else if (edit.action == Feature::Add || edit.action == Feature::Remove) {
			const bool adding = edit.action == Feature::Add;
			const auto* record = ECS::ComponentCatalog::instance().findByType(typeid(ECS::PointLight));
			if (!record || edit.component != record->name) {
				return UTILS::Err(EditorError::UnknownComponent);
			}
			CheckEditable(*target, record);
			if (bool(record->resolve(*target)) == adding) {
				return UTILS::Err(adding ? EditorError::DuplicateTarget : EditorError::MissingComponent);
			}
			history.addCommand(command(adding ? "Add PointLight" : "Remove PointLight",
				componentStep(history.bindObject(scene, target), *record, *target, adding, history)));
		}
		else if (edit.action == Feature::Create) {
			if (edit.name.empty() || edit.name.size() > 128 || edit.position < -1
				|| std::ranges::any_of(edit.name, [](unsigned char c) { return c < 32; })) {
				return UTILS::Err(EditorError::InvalidArgument);
			}
			std::vector<ObjectPtr> siblings;
			if (target) {
				auto children = target->getChildren();
				siblings.assign(children.begin(), children.end());
			}
			else {
				for (const auto& obj : scene.getObjects()) {
					if (!obj->getParent()) {
						siblings.push_back(obj);
					}
				}
			}
			const int pos = edit.position == -1 ? static_cast<int>(siblings.size()) : edit.position;
			if (pos > static_cast<int>(siblings.size())) {
				return UTILS::Err(EditorError::InvalidArgument);
			}
			auto tree = std::make_shared<Subtree>();
			if (target) {
				tree->parent = history.bindObject(scene, target);
			}
			auto entry = command("Create object", treeStep(tree, true, history));
			history.prepareRecord();
			auto object = InsertObjectAt(scene, target, pos, edit.name, pos < siblings.size() ? siblings[pos] : nullptr);
			const int id = object->getIDInt();
			try {
				tree->snapshot.document.objects.push_back(SCENE_SYSTEM::WriteSceneObject(*object));
				tree->snapshot.roots = { id };
				tree->snapshot.members.insert(id);
				tree->positions = CapturePositions(scene, tree->snapshot);
				tree->targets.push_back(history.bindObject(scene, object));
				tree->transforms.push_back(snapshotTransform(*object));
				receipt.objectRef = remember(object);
				SetSelection({ id });
				history.recordApplied(std::move(entry));
			} catch (...) {
				scene.destroySubtree(id);
				tree->previous.restore();
				throw;
			}
		}
		else if (edit.action == Feature::Delete) {
			if (edit.dryRun == !edit.previewId.empty()) {
				return UTILS::Err(EditorError::InvalidArgument);
			}
			if (!edit.dryRun) {
				if (!mPreview || mPreview->owner != owner || edit.previewId != mPreview->id || edit.objectRef != mPreview->request.objectRef
					|| edit.sceneRef != mPreview->request.sceneRef || edit.expectedRevision != mPreview->request.expectedRevision
					|| Clock::now() >= mPreview->expires) {
					return UTILS::Err(EditorError::EditConflict);
				}
				auto tree = mPreview->tree;
				if (!tree->matches(scene)) {
					return UTILS::Err(EditorError::EditConflict);
				}
				for (auto& ref : tree->targets) {
					receipt.affected.push_back(remember(live(scene, ref)));
				}
				tree->previous = CaptureSceneSelection();
				history.addCommand(command("Delete subtree", treeStep(tree, false, history)));
				mPreview.reset();
			}
			else {
				auto tree = std::make_shared<Subtree>();
				tree->snapshot = CaptureRoots(scene, { target }, true);
				if (tree->snapshot.members.empty() || tree->snapshot.members.size() > 64 || !tree->snapshot.document.instances.empty()) {
					return UTILS::Err(EditorError::Forbidden);
				}
				if (auto parent = target->getParent()) {
					tree->parent = history.bindObject(scene, parent);
				}
				tree->positions = CapturePositions(scene, tree->snapshot);
				for (auto& value : tree->snapshot.document.objects) {
					auto obj = find(scene, SCENE_SYSTEM::DOCUMENT::Id(value.at("Id")));
					if (!obj || lightWriteAccess(manager, *obj) != WriteAccess::Allowed) {
						return UTILS::Err(EditorError::Forbidden);
					}
					for (const auto& [type, component] : obj->getComponents()) {
						if (component && type != typeid(ECS::PointLight) && type != typeid(ECS::TransformComponent)) {
							return UTILS::Err(EditorError::Forbidden);
						}
					}
					tree->targets.push_back(history.bindObject(scene, obj));
					tree->transforms.push_back(snapshotTransform(*obj));
					receipt.affected.push_back(remember(obj));
				}
				SCENE_SYSTEM::ReadSceneObjectDescriptors(tree->snapshot.document.objects);
				mPreview = std::make_shared<Preview>(Preview { previewId, owner, edit, Clock::now() + std::chrono::seconds(30), tree });
				receipt.previewId = previewId;
				return finish(EditStatus::Preview);
			}
		}
		else {
			return UTILS::Err(EditorError::InvalidArgument);
		}
		return finish();
	} catch (const std::exception&) {
		if (history.writesBlocked()) {
			return UTILS::Err(EditorError::RollbackFailed);
		}
		return UTILS::Err(edit.action == Feature::Delete ? EditorError::EditConflict : EditorError::ApplyFailed);
	}
}
}
