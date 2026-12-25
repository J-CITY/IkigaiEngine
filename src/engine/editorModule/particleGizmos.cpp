#include "componentGizmos.h"

#ifdef USE_EDITOR
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "resourceModule/particleManager.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::EDITOR {
namespace {
	using Vec = MATH::Vector3f;
	using Matrix = MATH::Matrix4f;
	using ShapeType = PARTICLES::ShapeType;
	using Override = ECS::ParticleShapeOverride;
	constexpr auto spawnColor = IM_COL32(75, 234, 189, 225);
	constexpr auto offsetColor = IM_COL32(247, 190, 103, 255);
	constexpr auto innerColor = IM_COL32(166, 218, 244, 255);
	constexpr const char* axisNames[] = { "X", "Y", "Z" };

	Vec vector(const PARTICLES::Value& value) {
		return { value[0], value[1], value[2] };
	}
	Vec axis(const Matrix& matrix, int i) {
		return matrix.getAxisVector(i);
	}
	Matrix emitterTransform(Matrix world, bool inheritScale) {
		if (!inheritScale) {
			for (int i = 0; i < 3; ++i) {
				const auto length = Vec::Length(axis(world, i));
				if (length > 1e-8f) {
					for (int row = 0; row < 3; ++row) {
						world(row, i) /= length;
					}
				}
			}
		}
		return world;
	}
	Matrix shapeTransform(Matrix world, const PARTICLES::Shape& shape) {
		world *= Matrix::Translation(vector(shape.offset));
		// Runtime spawn positions rotate around X, then Y, then Z.
		for (int i = 2; i >= 0; --i) {
			auto rotation = Matrix::Identity;
			const float angle = shape.rotation[i] * MATH::PI / 180.f;
			const int a = (i + 1) % 3;
			const int b = (i + 2) % 3;
			rotation(a, a) = rotation(b, b) = std::cos(angle);
			rotation(a, b) = -std::sin(angle);
			rotation(b, a) = std::sin(angle);
			world *= rotation;
		}
		return world;
	}
	void drawShape(const GizmoCanvas& canvas, const PARTICLES::Shape& shape, int dimension) {
		const auto center = canvas.world * Vec {};
		auto half = vector(shape.size) * .5f;
		if (dimension == 2) {
			half.z = 0;
		}
		const auto x = axis(canvas.world, 0) * shape.radius;
		const auto y = axis(canvas.world, 1) * shape.radius;
		const auto z = axis(canvas.world, 2) * shape.radius;
		switch (shape.type) {
		case ShapeType::Point:
			for (int i = 0; i < dimension; ++i) {
				const auto offset = axis(canvas.world, i) * .075f;
				canvas.line(center - offset, center + offset, spawnColor);
			}
			break;
		case ShapeType::Segment:
			canvas.line(canvas.world * (half * -1.f), canvas.world * half, spawnColor);
			break;
		case ShapeType::Rectangle:
			half.z = 0;
			[[fallthrough]];
		case ShapeType::Box:
			canvas.box(half * -1.f, half, spawnColor);
			break;
		case ShapeType::Ring:
			canvas.circle(center, axis(canvas.world, 0) * shape.innerRadius, axis(canvas.world, 1) * shape.innerRadius, spawnColor);
			[[fallthrough]];
		case ShapeType::Circle:
			canvas.circle(center, x, y, spawnColor);
			break;
		case ShapeType::Sphere:
			canvas.circle(center, x, y, spawnColor);
			canvas.circle(center, x, z, spawnColor);
			canvas.circle(center, y, z, spawnColor);
			break;
		case ShapeType::Cone:
		case ShapeType::Cylinder: {
			const bool cone = shape.type == ShapeType::Cone;
			const auto height = axis(canvas.world, 1) * shape.height;
			const auto base = cone ? center : center - height * .5f;
			const auto end = base + height;
			canvas.circle(base, x, z, spawnColor);
			if (!cone) {
				canvas.circle(end, x, z, spawnColor);
			}
			for (const auto offset : { x, z, x * -1.f, z * -1.f }) {
				canvas.line(base + offset, cone ? end : end + offset, spawnColor);
			}
			break;
		}
		}
	}

	template <int D> bool hasShape(const ECS::Object& object, const Override& key) {
		const auto component = object.getComponent<ECS::ParticleSystemComponent<D>>();
		if (!component || !component->asset() || !component->asset()->definition) {
			return false;
		}
		for (const auto& emitter : component->asset()->definition->emitters) {
			if (emitter.id != key.EmitterId) {
				continue;
			}
			return std::ranges::any_of(emitter.spawn, [&](const auto& module) {
				return module.id == key.ModuleId && module.type == PARTICLES::ModuleType::Shape && module.shape.type == key.Type;
			});
		}
		return false;
	}

	template <int D, class Update>
	void propertyHandle(const GizmoCanvas& canvas, const Override& initial, const std::string& prefix, const std::string& suffix,
		const std::string& label, Vec position, Vec axis, float value, float distancePerUnit, ImU32 color, Update update) {
		const float length = Vec::Length(axis);
		if (!std::isfinite(length) || length < 1e-8f) {
			return;
		}
		GizmoHandle handle;
		handle.id = prefix + suffix;
		handle.label = initial.EmitterId + ": " + label;
		handle.position = position;
		handle.direction = axis;
		handle.value = value;
		handle.unitsPerWorld = 1.f / (length * distancePerUnit);
		handle.color = color;
		handle.valid = [initial](const ECS::Object& object) { return hasShape<D>(object, initial); };
		handle.apply = [initial, update](const ECS::Object& object, float value) {
			if (!std::isfinite(value)) {
				return false;
			}
			auto component = object.getComponent<ECS::ParticleSystemComponent<D>>();
			if (!component) {
				return false;
			}
			auto edited = initial;
			update(edited, value);
			return component->setShapeOverride(edited);
		};
		handle.restore = [initial](const ECS::Object& object) {
			if (auto component = object.getComponent<ECS::ParticleSystemComponent<D>>()) {
				component->setShapeOverride(initial);
			}
		};
		canvas.handle(std::move(handle));
	}

	template <int D>
	void shapeHandles(
		const GizmoCanvas& canvas, const Matrix& emitter, const PARTICLES::Shape& shape, const Override& initial, const std::string& prefix) {
		const auto center = canvas.world * Vec {};
		const auto offset = vector(shape.offset);
		for (int i = 0; i < D; ++i) {
			const auto direction = axis(emitter, i);
			// Negative ends leave the positive boundary free for size handles.
			const float guide = std::max(.25f, std::max(shape.size[i] * .5f, shape.radius) * .35f);
			const auto position = center - direction * guide;
			canvas.line(center, position, offsetColor);
			propertyHandle<D>(canvas, initial, prefix, std::string("offset-") + axisNames[i], std::string("Offset ") + axisNames[i], position,
				direction, offset[i], 1.f, offsetColor, [offset, i](Override& edited, float value) {
					edited.Offset = offset;
					(*edited.Offset)[i] = value;
				});
		}
		if (shape.type == ShapeType::Segment || shape.type == ShapeType::Rectangle || shape.type == ShapeType::Box) {
			const auto size = vector(shape.size);
			for (int i = 0; i < D; ++i) {
				const auto direction = axis(canvas.world, i);
				const auto position = center + direction * std::max(.1f, size[i] * .5f);
				if (shape.type == ShapeType::Segment) {
					canvas.line(center, position, spawnColor);
				}
				propertyHandle<D>(canvas, initial, prefix, std::string("size-") + axisNames[i], std::string("Size ") + axisNames[i], position,
					direction, size[i], .5f, spawnColor, [size, i](Override& edited, float value) {
						edited.Size = size;
						(*edited.Size)[i] = std::max(0.f, value);
					});
			}
			return;
		}
		if (shape.type == ShapeType::Point) {
			return;
		}
		const bool axial = shape.type == ShapeType::Cone || shape.type == ShapeType::Cylinder;
		const auto radiusCenter = shape.type == ShapeType::Cylinder ? center - axis(canvas.world, 1) * (shape.height * .5f) : center;
		for (int i = 0; i < D; ++i) {
			if (axial && i == 1) {
				continue;
			}
			const auto direction = axis(canvas.world, i);
			propertyHandle<D>(canvas, initial, prefix, std::string("radius-") + axisNames[i], "Radius",
				radiusCenter + direction * std::max(.1f, shape.radius), direction, shape.radius, 1.f, spawnColor,
				[minimum = shape.innerRadius](Override& edited, float value) { edited.Radius = std::max(minimum, value); });
		}
		if (shape.type == ShapeType::Ring) {
			const auto direction = (axis(canvas.world, 0) + axis(canvas.world, 1)) * (-1.f / std::sqrt(2.f));
			propertyHandle<D>(canvas, initial, prefix, "inner-radius", "Inner radius", center + direction * std::max(.1f, shape.innerRadius),
				direction, shape.innerRadius, 1.f, innerColor,
				[maximum = shape.radius](Override& edited, float value) { edited.InnerRadius = std::clamp(value, 0.f, maximum); });
		}
		if (axial) {
			const float factor = shape.type == ShapeType::Cone ? 1.f : .5f;
			const auto direction = axis(canvas.world, 1);
			propertyHandle<D>(canvas, initial, prefix, "height", "Height", center + direction * std::max(.1f, shape.height * factor), direction,
				shape.height, factor, spawnColor, [](Override& edited, float value) { edited.Height = std::max(0.f, value); });
		}
	}

	template <int D> void emitters(const ECS::ParticleSystemComponent<D>& component, const GizmoCanvas& source) {
		if (!component.asset() || !component.asset()->definition) {
			return;
		}
		for (const auto& emitter : component.asset()->definition->emitters) {
			const auto world = emitterTransform(source.world, emitter.inheritScale);
			for (const auto& module : emitter.spawn) {
				if (module.type != PARTICLES::ModuleType::Shape) {
					continue;
				}
				auto canvas = source;
				canvas.world = shapeTransform(world, module.shape);
				drawShape(canvas, module.shape, D);
				if (canvas.selected && canvas.collectHandle) {
					Override initial;
					initial.EmitterId = emitter.id;
					initial.ModuleId = module.id;
					initial.Type = module.shape.type;
					initial = component.shapeOverride(emitter.id, module.id).value_or(initial);
					const auto prefix = "particle-" + std::to_string(D) + "-" + std::to_string(emitter.id.size()) + "-" + emitter.id + "-"
						+ std::to_string(module.id) + "-";
					shapeHandles<D>(canvas, world, module.shape, initial, prefix);
				}
			}
		}
	}
}

void registerParticleGizmos(ComponentGizmos& gizmos) {
	gizmos.add<ECS::ParticleSystem2DComponent>("2D emitter", emitters<2>, ComponentGizmos::Visibility::All);
	gizmos.add<ECS::ParticleSystem3DComponent>("3D emitter", emitters<3>, ComponentGizmos::Visibility::All);
}
}
#endif
