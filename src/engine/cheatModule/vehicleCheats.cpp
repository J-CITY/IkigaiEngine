#include "cheatRegistry.h"
#if USE_CHEATS
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/object.h"
#include "resourceModule/materialManager.h"
#include "sceneModule/scene.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/vehicleComponent.h"
#endif
#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>

namespace IKIGAI::CHEATS {
namespace {
	struct Layer {
		const char* id;
		const char* title;
	};
	constexpr std::array layers { Layer { "car.rust", "Rust" }, Layer { "car.dust", "Dust" }, Layer { "car.wetness", "Wetness" } };

	struct Paint {
		UTILS::WeakPtr<ECS::MaterialRenderer> renderer;
		std::shared_ptr<RENDER::MaterialInterface> material;
		unsigned slot = 0;
	};

	std::optional<Paint> findPaint(Scene& scene) {
		for (const auto& object : scene.getObjects()) {
			if (!object->isAlive() || !object->getIsActive()) {
				continue;
			}
			const auto renderer = object->getComponent<ECS::MaterialRenderer>();
			if (!renderer) {
				continue;
			}
			const auto& names = renderer->getMaterialNames();
			const auto slot = std::find(names.begin(), names.end(), "Paint");
			if (slot == names.end() && object->getName() != "Strada") {
				continue;
			}
			const unsigned index = slot == names.end() ? 0u : static_cast<unsigned>(slot - names.begin());
			auto material = renderer->GetMaterialAtIndex(index);
			if (!material || material->pbrLayers().Layers.size() != layers.size()) {
				continue;
			}
			const auto& masks = material->pbrLayers().Layers;
			if (masks[0].MaskChannel == RENDER::PbrMaskChannel::R && masks[1].MaskChannel == RENDER::PbrMaskChannel::G
				&& masks[2].MaskChannel == RENDER::PbrMaskChannel::B) {
				return Paint { renderer, material, index };
			}
		}
		return std::nullopt;
	}

	struct PaintPreview {
		std::weak_ptr<RENDER::MaterialInterface> instance {};
		UTILS::WeakPtr<ECS::MaterialRenderer> owner {};
		unsigned slot = 0;

		void update(Scene& scene, size_t index, const Value& value) {
			auto paint = findPaint(scene);
			if (!paint) {
				throw std::runtime_error("Car paint unavailable");
			}
			const auto& layer = paint->material->pbrLayers().Layers[index];
			const bool enabled = std::holds_alternative<bool>(value) ? std::get<bool>(value) : layer.Enabled;
			const float strength = std::holds_alternative<float>(value) ? std::get<float>(value) : layer.Weight;
			if (owner && owner.get() == paint->renderer.get() && slot == paint->slot && paint->material == instance.lock()) {
				paint->material->setPbrLayerStrength(index, enabled, strength);
				return;
			}
			// Apply the first change before publishing the copy to this renderer.
			auto copy = RESOURCES::MaterialLoader::CreateInstance(*paint->material);
			copy->setPbrLayerStrength(index, enabled, strength);
			paint->renderer->setMaterial(paint->slot, copy);
			instance = copy;
			owner = paint->renderer;
			slot = paint->slot;
		}
	};

#if USE_PHYSICS_3D
	using Drivers = std::vector<std::shared_ptr<ECS::Object>>;

	Drivers drivers(Scene& scene) {
		Drivers result;
		for (const auto& object : scene.getObjects()) {
			if (!object->isAlive() || !object->getIsActive() || !object->tryGetTransform()) {
				continue;
			}
			const auto vehicle = object->getComponent<ECS::VehicleComponent>();
			if (!vehicle || !object->getComponent<ECS::Physics3DComponent>()) {
				continue;
			}
			const auto current = vehicle->activeCircuit();
			if (current && scene.getObjectIndex(*current) && current->isAlive() && current->getIsActive()) {
				result.push_back(object);
			}
		}
		return result;
	}

	struct TrackSelection {
		std::weak_ptr<ECS::Object> driver {};

		size_t selected(const Drivers& available) const {
			const auto found = std::find(available.begin(), available.end(), driver.lock());
			return found == available.end() ? 0 : static_cast<size_t>(found - available.begin());
		}

		std::optional<State> tracks(Scene& scene) const {
			const auto available = drivers(scene);
			if (available.empty()) {
				return std::nullopt;
			}
			const auto vehicle = available[selected(available)]->getComponent<ECS::VehicleComponent>();
			const auto current = vehicle->activeCircuit();
			State result { -1 };
			for (const auto& circuit : vehicle->getDescriptor().Circuits) {
				const auto root = scene.findObjectByName(circuit.Name);
				const auto start = root && root->isAlive() ? root->findUniqueChild("Start") : nullptr;
				if (!start || !start->isAlive() || !start->tryGetTransform() || !root->findUniqueChild("Circuit road")) {
					return std::nullopt;
				}
				if (current == root) {
					result.value = static_cast<int>(result.choices.size());
				}
				result.choices.push_back(circuit.Name);
			}
			if (std::get<int>(result.value) < 0) {
				return std::nullopt;
			}
			return result;
		}
	};

	void registerTracks(Registry& registry) {
		const auto selection = std::make_shared<TrackSelection>();
		registry.add({ "vehicle.driver", "Track", "Vehicle", Kind::Choice,
			[selection](Scene& scene) -> std::optional<State> {
				const auto available = drivers(scene);
				if (available.size() < 2) {
					return std::nullopt;
				}
				State state { static_cast<int>(selection->selected(available)) };
				for (const auto& driver : available) {
					state.choices.push_back(driver->getName() + " (" + std::to_string(driver->getID().getUniqueId().value()) + ")");
				}
				return state;
			},
			[selection](Scene& scene, const Value& value) { selection->driver = drivers(scene).at(std::get<int>(value)); } });
		registry.add({ "vehicle.track", "Track", "Track", Kind::Choice, [selection](Scene& scene) { return selection->tracks(scene); },
			[selection](Scene& scene, const Value& value) {
				const auto available = drivers(scene);
				available.at(selection->selected(available))->getComponent<ECS::VehicleComponent>()->selectCircuit(std::get<int>(value));
			} });
	}
#endif
}

void RegisterVehicleCheats(Registry& registry) {
	const auto preview = std::make_shared<PaintPreview>();
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto& layer = layers[index];
		const auto write = [preview, index](Scene& scene, const Value& value) { preview->update(scene, index, value); };
		registry.add({ layer.id, "Car layers", layer.title, Kind::Toggle,
			[index](Scene& scene) -> std::optional<State> {
				const auto paint = findPaint(scene);
				if (!paint) {
					return std::nullopt;
				}
				return State { paint->material->pbrLayers().Layers[index].Enabled };
			},
			write });
		registry.add({ std::string(layer.id) + ".strength", "Car layers", std::string(layer.title) + " strength", Kind::Strength,
			[index](Scene& scene) -> std::optional<State> {
				const auto paint = findPaint(scene);
				if (!paint) {
					return std::nullopt;
				}
				const auto& current = paint->material->pbrLayers().Layers[index];
				return State { current.Weight, current.Enabled };
			},
			write });
	}
#if USE_PHYSICS_3D
	registerTracks(registry);
#endif
}
}
#endif
