#include "view.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <stdexcept>

using namespace Riviera;
namespace {
struct Pad {
	SDL_Gamepad* device = nullptr;
	void connect() {
		if (device && SDL_GamepadConnected(device)) {
			return;
		}
		if (device) {
			SDL_CloseGamepad(device);
		}
		int count = 0;
		auto ids = SDL_GetGamepads(&count);
		device = count ? SDL_OpenGamepad(ids[0]) : nullptr;
		SDL_free(ids);
	}
	float axis(SDL_GamepadAxis which) const {
		return device ? std::clamp(SDL_GetGamepadAxis(device, which) / 32767.f, -1.f, 1.f) : 0.f;
	}
	Input read() const {
		const auto* keys = SDL_GetKeyboardState(nullptr);
		float x = axis(SDL_GAMEPAD_AXIS_LEFTX);
		float magnitude = std::max(0.f, (std::abs(x) - .115f) / .885f);
		float steer = std::copysign(magnitude * (.54f + .46f * magnitude), x);
		if (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A]) {
			steer = -1;
		}
		if (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D]) {
			steer = 1;
		}
		return { steer, keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W] ? 1.f : axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER),
			keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S] ? 1.f : axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER),
			keys[SDL_SCANCODE_SPACE] || (device && SDL_GetGamepadButton(device, SDL_GAMEPAD_BUTTON_SOUTH)) };
	}
};
void play(SDL_Window* window) {
	prepareRenderer();
	Race race;
	race.reset();
	auto storage = SDL_getenv("LOCALAPPDATA");
	std::filesystem::path folder = storage ? std::filesystem::u8path(storage) : std::filesystem::temp_directory_path();
	auto file = folder / "Ikigai" / "RivieraRush" / "coast01.ghost";
	race.best.load(file);
	View view;
	view.cameraYaw = road(0).yaw;
	Pad pad;
	pad.connect();
	bool running = true;
	bool focused = true;
	double accumulator = 0;
	auto last = SDL_GetTicksNS();
	while (running) {
		SDL_Event e;
		while (SDL_PollEvent(&e)) {
			if (e.type == SDL_EVENT_QUIT) {
				running = false;
			}
			if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) {
				if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad.device && SDL_GetGamepadID(pad.device) == e.gdevice.which && race.current.time() > 0
					&& !race.done()) {
					view.paused = true;
				}
				pad.connect();
			}
			if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
				focused = false;
				if (!race.current.frames.empty() && !race.done()) {
					view.paused = true;
				}
			}
			if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
				focused = true;
			}
			if (!focused) {
				continue;
			}
			auto key = e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat ? e.key.scancode : SDL_SCANCODE_UNKNOWN;
			int button
				= e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && pad.device && e.gbutton.which == SDL_GetGamepadID(pad.device) ? e.gbutton.button : -1;
			if (key == SDL_SCANCODE_R || button == SDL_GAMEPAD_BUTTON_NORTH) {
				race.reset();
				view.paused = false;
				view.cameraYaw = road(0).yaw;
				accumulator = 0;
			}
			if (key == SDL_SCANCODE_ESCAPE || button == SDL_GAMEPAD_BUTTON_START) {
				view.paused = !view.paused;
			}
			if (key == SDL_SCANCODE_M || button == SDL_GAMEPAD_BUTTON_WEST) {
				view.music = !view.music;
			}
			if (view.paused && (key == SDL_SCANCODE_Q || button == SDL_GAMEPAD_BUTTON_BACK)) {
				running = false;
			}
			if (key == SDL_SCANCODE_F11 || button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
				view.fullscreen = !view.fullscreen;
				SDL_SetWindowFullscreen(window, view.fullscreen);
			}
		}
		auto now = SDL_GetTicksNS();
		double dt = std::min(.15, (now - last) * 1e-9);
		last = now;
		if (!focused) {
			SDL_Delay(35);
			continue;
		}
		view.gamepad = pad.device != nullptr;
		Input in = pad.read();
		if (!view.paused) {
			view.clock += float(dt);
			accumulator += dt;
			while (accumulator >= step) {
				accumulator -= step;
				bool finished = race.done();
				float oldImpact = race.impact;
				race.tick(in);
				if (!finished && race.done() && race.record) {
					race.saved = race.best.save(file);
				}
				if (pad.device && race.impact > oldImpact) {
					SDL_RumbleGamepad(pad.device, 27000, 16500, 115);
				}
				auto f = race.player;
				float desired = road(f.distance, f.market).yaw + .56f * f.heading + .14f * f.slip;
				view.cameraYaw = std::lerp(view.cameraYaw, desired, step * 10);
			}
		}
		sound(race, view, in.gas);
		int w = 0, h = 0;
		SDL_GetWindowSizeInPixels(window, &w, &h);
		if (w > 0 && h > 0) {
			render(race, view, w, h);
			SDL_GL_SwapWindow(window);
		}
		if (SDL_GetTicksNS() - now < 4000000) {
			SDL_Delay(3);
		}
	}
	if (pad.device) {
		SDL_CloseGamepad(pad.device);
	}
	closeSound();
}
}
int main(int, char**) {
	try {
		if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
			throw std::runtime_error(SDL_GetError());
		}
		SDL_InitSubSystem(SDL_INIT_AUDIO);
		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);
		auto create = []() { return SDL_CreateWindow("Riviera Rush", 1280, 720, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE); };
		auto* window = create();
		if (!window) {
			SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
			SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
			window = create();
		}
		if (!window) {
			throw std::runtime_error(SDL_GetError());
		}
		SDL_SetWindowMinimumSize(window, 800, 450);
		auto context = SDL_GL_CreateContext(window);
		if (!context) {
			throw std::runtime_error(SDL_GetError());
		}
		SDL_GL_SetSwapInterval(1);
		play(window);
		SDL_GL_DestroyContext(context);
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 0;
	} catch (const std::exception& e) {
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Riviera Rush", e.what(), nullptr);
		SDL_Quit();
		return 1;
	}
}
