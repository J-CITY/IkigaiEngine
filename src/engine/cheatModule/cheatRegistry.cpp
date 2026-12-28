#include "cheatRegistry.h"
#if USE_CHEATS
#include "coreModule/ecs/components/arenaCombatComponent.h"
#include "coreModule/ecs/object.h"
#include "sceneModule/sceneManager.h"
#if USE_JSON_VIEWS
#include "imguiViewsModule/viewStore.h"
#endif
#include <cmath>
#include <limits>
#include <stdexcept>

namespace IKIGAI::CHEATS {
namespace {
#if USE_AI && USE_PHYSICS_3D
	ECS::ArenaCombatComponent* player(Scene& scene) {
		for (const auto& object : scene.getObjects()) {
			if (object->isAlive() && object->getIsActive()) {
				auto arena = object->getComponent<ECS::ArenaCombatComponent>();
				if (arena && !arena->guard()) {
					return arena.get();
				}
			}
		}
		return nullptr;
	}
#endif

	bool valid(Kind kind, const Value& value, const State& state) {
		switch (kind) {
		case Kind::Toggle:
			return std::holds_alternative<bool>(value);
		case Kind::Strength: {
			const auto* strength = std::get_if<float>(&value);
			return strength && std::isfinite(*strength) && *strength >= 0.f && *strength <= 1.f;
		}
		case Kind::Choice: {
			const auto* index = std::get_if<int>(&value);
			return index && *index >= 0 && static_cast<size_t>(*index) < state.choices.size();
		}
		}
		return false;
	}
}

Registry::Registry(SCENE_SYSTEM::SceneManager& scenes)
	: mScenes(scenes) {
#if USE_AI && USE_PHYSICS_3D
	add({ "arena.pacifist", "Arena", "Disable guard attacks", Kind::Toggle,
		[](Scene& scene) -> std::optional<State> {
			if (auto* actor = player(scene)) {
				return State { actor->pacifist };
			}
			return std::nullopt;
		},
		[](Scene& scene, const Value& value) {
			if (auto* actor = player(scene)) {
				actor->pacifist = std::get<bool>(value);
			}
		},
		ImGuiKey_F7 });
#endif
	RegisterVehicleCheats(*this);
	add({ "spine.inspector", "Spine", "Spine inspector", Kind::Toggle,
		[this](Scene& scene) -> std::optional<State> {
			if (!UI::SpineInspector::available(scene)) {
				return std::nullopt;
			}
			return State { spine.open };
		},
		[this](Scene&, const Value& value) { spine.open = std::get<bool>(value); } });
}

void Registry::add(Command command) {
	if (command.id.empty() || command.title.empty() || command.category.empty() || !command.read || !command.write
		|| (command.shortcut != ImGuiKey_None && (command.kind != Kind::Toggle || command.shortcut == ImGuiKey_F2))) {
		throw std::invalid_argument("Invalid cheat command " + command.id);
	}
	for (const auto& existing : mCommands) {
		if (existing.id == command.id || (command.shortcut != ImGuiKey_None && existing.shortcut == command.shortcut)) {
			throw std::invalid_argument("Duplicate cheat command or shortcut " + command.id);
		}
	}
	mCommands.push_back(std::move(command));
}

const std::vector<Command>& Registry::commands() const {
	return mCommands;
}

Scene* Registry::scene() const {
	if (mScenes.isEditingLocked() || !mScenes.hasCurrentScene()) {
		return nullptr;
	}
	return &mScenes.getCurrentScene();
}

std::optional<State> Registry::read(const Command& command) const {
	auto* current = scene();
	return current ? command.read(*current) : std::nullopt;
}

void Registry::set(const Command& command, const Value& value) {
	// Recheck at the point of use, including script writes and scene transitions.
	auto* current = scene();
	const auto state = current ? command.read(*current) : std::nullopt;
	if (!state || !state->enabled) {
		throw std::runtime_error("Unavailable cheat " + command.id);
	}
	if (!valid(command.kind, value, *state)) {
		throw std::invalid_argument("Invalid value for " + command.id);
	}
	command.write(*current, value);
}

#if USE_JSON_VIEWS
void Registry::registerHost(UI::ViewStore& store) {
	store.scriptHosts["cheats"] = UI::ViewScope::Cheats;
	store.nativeScopes["cheats"] = UI::ViewScope::Cheats;
	store.factories["cheats"] = [this] {
		auto host = std::make_shared<UI::Controller>();
		for (size_t i = 0; i < mCommands.size(); ++i) {
			const auto& command = mCommands[i];
			const auto type = command.kind == Kind::Toggle ? UI::ValueType::Boolean
				: command.kind == Kind::Strength		   ? UI::ValueType::Number
														   : UI::ValueType::Integer;
			host->properties[command.id + ".available"] = { UI::ValueType::Boolean,
				[this, i] {
					const auto state = read(mCommands.at(i));
					return UI::Json(state && state->enabled);
				},
				{}, {} };
			host->properties[command.id] = { type,
				[this, i] {
					const auto& target = mCommands.at(i);
					auto state = read(target);
					if (!state) {
						throw std::runtime_error("Unavailable cheat " + target.id);
					}
					return std::visit([](auto value) { return UI::Json(value); }, state->value);
				},
				[this, i](const UI::Json& value) {
					const auto& target = mCommands.at(i);
					switch (target.kind) {
					case Kind::Toggle:
						set(target, value.get<bool>());
						break;
					case Kind::Strength:
						set(target, value.get<float>());
						break;
					case Kind::Choice: {
						const auto index = value.get<int64_t>();
						if (index < 0 || index > std::numeric_limits<int>::max()) {
							throw std::invalid_argument("Invalid choice for " + target.id);
						}
						set(target, static_cast<int>(index));
						break;
					}
					}
				},
				{} };
		}
		return host;
	};
}
#endif
}
#endif
