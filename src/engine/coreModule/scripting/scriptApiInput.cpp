#include "scriptApiDomains.h"

#if defined(USE_SDL) || defined(OCULUS)
#include "utilsModule/serviceManager.h"
#include "windowModule/inputManager/inputActions.h"
#include <string_view>
#include <utility>
#ifdef USE_SDL
#include <SDL3/SDL_mouse.h>
#endif
#ifdef OCULUS
#include "windowModule/window/window.h"
#endif
#endif

namespace IKIGAI::SCRIPTING {
#if defined(USE_SDL) || defined(OCULUS)
namespace {
	using INPUT_SYSTEM::ActionId;
	using INPUT_SYSTEM::InputActions;
	using INPUT_SYSTEM::InputManager;
	using UTILS::ServiceManager;

	bool mouseCaptured() {
#ifdef USE_SDL
		return ServiceManager::Check<InputManager>() && SDL_GetWindowRelativeMouseMode(ServiceManager::Get<InputManager>().window().getSDLWindow());
#else
		return false;
#endif
	}

	bool setMouseCaptured(bool captured) {
		if (!ServiceManager::Check<InputManager>()) {
			return false;
		}
		auto& input = ServiceManager::Get<InputManager>();
		if (captured && (!input.hasWindowFocus() || input.getUiCapture().mouse)) {
			return false;
		}
		input.window().setCursorVisible(!captured, captured);
		return mouseCaptured() == captured;
	}

	const InputActions* activeInput() {
		if (!ServiceManager::Check<InputManager>() || !ServiceManager::Check<InputActions>()) {
			return nullptr;
		}
		const auto& input = ServiceManager::Get<InputManager>();
#ifdef OCULUS
		if (input.window().blocksActions()) {
			return nullptr;
		}
#endif
		const auto capture = input.getUiCapture();
		// An action can combine several devices. Captured inputs must not leak through a composite binding.
		return input.hasWindowFocus() && !capture.keyboard && !capture.mouse ? &ServiceManager::Get<InputActions>() : nullptr;
	}

	ActionId findAction(const InputActions& actions, const std::string& name) {
		const auto separator = name.find('/');
		if (separator == std::string::npos) {
			return actions.findActionId(name);
		}
		const std::string_view action = std::string_view(name).substr(separator + 1);
		for (const auto id : actions.getActionIds(name.substr(0, separator))) {
			if (actions.getActionName(id) == action) {
				return id;
			}
		}
		return INPUT_SYSTEM::InvalidActionId;
	}

	template <auto Read> auto readAction(const std::string& action) {
		using Value = decltype((std::declval<const InputActions&>().*Read)(ActionId {}));
		if (const auto* actions = activeInput()) {
			return (actions->*Read)(findAction(*actions, action));
		}
		return Value {};
	}

	using Button = bool (InputActions::*)(ActionId) const;
	using Axis = float (InputActions::*)(ActionId) const;
	using Axis2 = MATH::Vector2f (InputActions::*)(ActionId) const;

	float inputGetAxisX(const std::string& action) {
		return readAction<static_cast<Axis2>(&InputActions::readValue2)>(action).x;
	}

	float inputGetAxisY(const std::string& action) {
		return readAction<static_cast<Axis2>(&InputActions::readValue2)>(action).y;
	}
}
#endif

void RegisterInputScriptApi([[maybe_unused]] UTILS::ReflectionManager& reflection) {
#if defined(USE_SDL) || defined(OCULUS)
	RegisterScriptFunction(reflection, "InputSetMouseCaptured", &setMouseCaptured, { "captured" });
	RegisterScriptFunction(reflection, "InputIsMouseCaptured", &mouseCaptured, {}, true);
	RegisterScriptFunction(reflection, "InputIsHeld", &readAction<static_cast<Button>(&InputActions::isPressed)>, { "action" }, true);
	RegisterScriptFunction(reflection, "InputWasPressed", &readAction<static_cast<Button>(&InputActions::wasPressedThisFrame)>, { "action" }, true);
	RegisterScriptFunction(reflection, "InputWasReleased", &readAction<static_cast<Button>(&InputActions::wasReleasedThisFrame)>, { "action" }, true);
	RegisterScriptFunction(reflection, "InputGetAxis", &readAction<static_cast<Axis>(&InputActions::readValue)>, { "action" }, true);
	RegisterScriptFunction(reflection, "InputGetAxisX", &inputGetAxisX, { "action" }, true);
	RegisterScriptFunction(reflection, "InputGetAxisY", &inputGetAxisY, { "action" }, true);
#endif
}
}
