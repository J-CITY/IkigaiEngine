#include "scriptApiDomains.h"

#include "coreModule/ecs/components/transform.h"
#include "coreModule/ecs/object.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace IKIGAI::SCRIPTING {
namespace {
	using Target = std::shared_ptr<ECS::Object>;
	using ECS::TransformComponent;
	using MATH::Matrix4f;
	using MATH::QuaternionF;
	using MATH::Vector3f;

	TransformComponent& requireTransform(const Target& target) {
		auto* transform = RequireScriptTarget(target).tryGetTransform();
		if (!transform) {
			throw std::invalid_argument("Target object has no transform");
		}
		return *transform;
	}

	float checkedNumber(double value) {
		if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
			throw std::invalid_argument("Transform coordinates must be finite and fit in a float");
		}
		return static_cast<float>(value);
	}

	Vector3f checkedVector(double x, double y, double z) {
		return { checkedNumber(x), checkedNumber(y), checkedNumber(z) };
	}

	QuaternionF rotationFromDegrees(double x, double y, double z) {
		if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
			throw std::invalid_argument("Transform angles must be finite");
		}
		return QuaternionF(checkedVector(std::remainder(x, 360.0), std::remainder(y, 360.0), std::remainder(z, 360.0)));
	}

	Vector3f degreesFromRotation(const QuaternionF& rotation) {
		const auto q = QuaternionF::Normalize(rotation);
		const auto [x, y, z, w] = std::array<double, 4> { q.x, q.y, q.z, q.w };
		const auto sinPitch = std::clamp(2.0 * (w * y - x * z), -1.0, 1.0);
		constexpr double toDegrees = 180.0 / std::numbers::pi;
		if (1.0 - std::abs(sinPitch) < 1e-7) {
			// At gimbal lock there are many equivalent triples. Choose roll zero.
			return checkedVector(0.0, std::copysign(90.0, sinPitch), std::remainder(2.0 * std::atan2(z, w) * toDegrees, 360.0));
		}
		return checkedVector(std::atan2(2.0 * (w * x + y * z), 1.0 - 2.0 * (x * x + y * y)) * toDegrees, std::asin(sinPitch) * toDegrees,
			std::atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z)) * toDegrees);
	}

	Vector3f localRotation(const TransformComponent& transform) {
		return degreesFromRotation(transform.getLocalRotation());
	}

	Vector3f worldRotation(const TransformComponent& transform) {
		return degreesFromRotation(transform.getWorldRotation());
	}

	template <auto Read, float Vector3f::* Axis> double readAxis(Target target) {
		return std::invoke(Read, requireTransform(target)).*Axis;
	}

	template <auto Read> void registerAxes(UTILS::ReflectionManager& reflection, std::string_view base) {
		RegisterScriptFunction(reflection, std::string(base) + "X", &readAxis<Read, &Vector3f::x>, { "target" }, true);
		RegisterScriptFunction(reflection, std::string(base) + "Y", &readAxis<Read, &Vector3f::y>, { "target" }, true);
		RegisterScriptFunction(reflection, std::string(base) + "Z", &readAxis<Read, &Vector3f::z>, { "target" }, true);
	}

	void setLocalPosition(Target target, double x, double y, double z) {
		requireTransform(target).setLocalPosition(checkedVector(x, y, z));
	}

	void setLocalRotation(Target target, double x, double y, double z) {
		requireTransform(target).setLocalRotation(rotationFromDegrees(x, y, z));
	}

	void translateLocal(Target target, double x, double y, double z) {
		auto& transform = requireTransform(target);
		const auto position = transform.getLocalPosition();
		transform.setLocalPosition(checkedVector(position.x + x, position.y + y, position.z + z));
	}

	void rotateLocal(Target target, double x, double y, double z) {
		auto& transform = requireTransform(target);
		transform.setLocalRotation(QuaternionF::Normalize(transform.getLocalRotation() * rotationFromDegrees(x, y, z)));
	}

	void applyWorldPosition(const Target& target, TransformComponent& transform, Vector3f position) {
		if (const auto parent = target->getParent()) {
			const auto& parentMatrix = requireTransform(parent).getWorldMatrix();
			const auto determinant = Matrix4f::Determinant(parentMatrix);
			if (determinant == 0.f || !std::isfinite(determinant)) {
				throw std::invalid_argument("Parent world transform cannot be inverted");
			}
			position = Matrix4f::Inverse(parentMatrix) * position;
		}
		// Account for anchor and pivot offsets in a 2D transform's local matrix.
		const auto offsetPosition = transform.getLocalMatrix() * Vector3f {};
		const auto& local = transform.getLocalPosition();
		transform.setLocalPosition(checkedVector(static_cast<double>(position.x) - offsetPosition.x + local.x,
			static_cast<double>(position.y) - offsetPosition.y + local.y, static_cast<double>(position.z) - offsetPosition.z + local.z));
	}

	void setWorldPosition(Target target, double x, double y, double z) {
		applyWorldPosition(target, requireTransform(target), checkedVector(x, y, z));
	}

	void translateWorld(Target target, double x, double y, double z) {
		auto& transform = requireTransform(target);
		const auto position = transform.getWorldPosition();
		applyWorldPosition(target, transform, checkedVector(position.x + x, position.y + y, position.z + z));
	}

	void applyWorldRotation(const Target& target, TransformComponent& transform, QuaternionF rotation) {
		if (const auto parent = target->getParent()) {
			rotation = QuaternionF::Conjugate(requireTransform(parent).getWorldRotation()) * rotation;
		}
		transform.setLocalRotation(QuaternionF::Normalize(rotation));
	}

	void setWorldRotation(Target target, double x, double y, double z) {
		applyWorldRotation(target, requireTransform(target), rotationFromDegrees(x, y, z));
	}

	void rotateWorld(Target target, double x, double y, double z) {
		auto& transform = requireTransform(target);
		applyWorldRotation(target, transform, rotationFromDegrees(x, y, z) * transform.getWorldRotation());
	}

	double transformedAxisLength(const Matrix4f& matrix, Vector3f direction) {
		const auto& entries = matrix.getData();
		const auto axis = [&](int row) {
			return static_cast<double>(entries[row * 4]) * direction.x + static_cast<double>(entries[row * 4 + 1]) * direction.y
				+ static_cast<double>(entries[row * 4 + 2]) * direction.z;
		};
		return std::hypot(axis(0), axis(1), axis(2));
	}

	struct ScaleBasis {
		double x = 1.0;
		double y = 1.0;
		double z = 1.0;
	};

	ScaleBasis scaleBasis(const Target& target, const TransformComponent& transform) {
		if (const auto parent = target->getParent()) {
			const auto& matrix = requireTransform(parent).getWorldMatrix();
			const auto rotation = QuaternionF::Normalize(transform.getLocalRotation());
			return { transformedAxisLength(matrix, rotation * Vector3f(1.f, 0.f, 0.f)),
				transformedAxisLength(matrix, rotation * Vector3f(0.f, 1.f, 0.f)),
				transformedAxisLength(matrix, rotation * Vector3f(0.f, 0.f, 1.f)) };
		}
		return {};
	}

	void applyLocalScale(TransformComponent& transform, Vector3f value, const ScaleBasis& basis) {
		// Transform computes world axis lengths by squaring float matrix elements.
		const auto fits = [](double length) { return length * length <= std::numeric_limits<float>::max(); };
		if (!fits(value.x * basis.x) || !fits(value.y * basis.y) || !fits(value.z * basis.z)) {
			throw std::invalid_argument("World scale exceeds the representable axis length");
		}
		transform.setLocalScale(value);
	}

	void setLocalScale(Target target, double x, double y, double z) {
		auto& transform = requireTransform(target);
		applyLocalScale(transform, checkedVector(x, y, z), scaleBasis(target, transform));
	}

	void setWorldScale(Target target, double x, double y, double z) {
		if (x < 0.0 || y < 0.0 || z < 0.0) {
			throw std::invalid_argument("World scale is measured as nonnegative axis lengths");
		}
		auto& transform = requireTransform(target);
		const auto desired = checkedVector(x, y, z);
		const auto local = transform.getLocalScale();
		const auto basis = scaleBasis(target, transform);
		const auto axisScale = [](float wanted, float current, double basisLength) {
			if (wanted == 0.f) {
				return std::copysign(0.f, current);
			}
			if (basisLength == 0.0 || !std::isfinite(basisLength)) {
				throw std::invalid_argument("Parent transform cannot produce the requested world scale");
			}
			return checkedNumber(std::copysign(wanted / basisLength, current));
		};
		applyLocalScale(transform,
			{ axisScale(desired.x, local.x, basis.x), axisScale(desired.y, local.y, basis.y), axisScale(desired.z, local.z, basis.z) }, basis);
	}
}

void RegisterTransformScriptApi(UTILS::ReflectionManager& reflection) {
	registerAxes<&TransformComponent::getLocalPosition>(reflection, "TransformGetLocalPosition");
	registerAxes<&TransformComponent::getWorldPosition>(reflection, "TransformGetWorldPosition");
	registerAxes<&localRotation>(reflection, "TransformGetLocalRotation");
	registerAxes<&worldRotation>(reflection, "TransformGetWorldRotation");
	registerAxes<&TransformComponent::getLocalScale>(reflection, "TransformGetLocalScale");
	registerAxes<&TransformComponent::getWorldScale>(reflection, "TransformGetWorldScale");
	registerAxes<&TransformComponent::getLocalForward>(reflection, "TransformGetLocalForward");
	registerAxes<&TransformComponent::getWorldForward>(reflection, "TransformGetWorldForward");
	registerAxes<&TransformComponent::getLocalUp>(reflection, "TransformGetLocalUp");
	registerAxes<&TransformComponent::getWorldUp>(reflection, "TransformGetWorldUp");
	registerAxes<&TransformComponent::getLocalRight>(reflection, "TransformGetLocalRight");
	registerAxes<&TransformComponent::getWorldRight>(reflection, "TransformGetWorldRight");

	RegisterScriptFunction(reflection, "TransformSetLocalPosition", &setLocalPosition, { "target", "x", "y", "z" });
	RegisterScriptFunction(reflection, "TransformSetWorldPosition", &setWorldPosition, { "target", "x", "y", "z" });
	RegisterScriptFunction(reflection, "TransformSetLocalRotation", &setLocalRotation, { "target", "xDegrees", "yDegrees", "zDegrees" });
	RegisterScriptFunction(reflection, "TransformSetWorldRotation", &setWorldRotation, { "target", "xDegrees", "yDegrees", "zDegrees" });
	RegisterScriptFunction(reflection, "TransformSetLocalScale", &setLocalScale, { "target", "x", "y", "z" });
	RegisterScriptFunction(reflection, "TransformSetWorldScale", &setWorldScale, { "target", "x", "y", "z" });
	RegisterScriptFunction(reflection, "TransformTranslateLocal", &translateLocal, { "target", "x", "y", "z" });
	RegisterScriptFunction(reflection, "TransformTranslateWorld", &translateWorld, { "target", "x", "y", "z" });
	RegisterScriptFunction(reflection, "TransformRotateLocal", &rotateLocal, { "target", "xDegrees", "yDegrees", "zDegrees" });
	RegisterScriptFunction(reflection, "TransformRotateWorld", &rotateWorld, { "target", "xDegrees", "yDegrees", "zDegrees" });
}
}
