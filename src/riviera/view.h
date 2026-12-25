#pragma once
#include "race.h"

namespace Riviera {
struct View {
	bool paused = false;
	bool gamepad = false;
	bool music = true;
	bool fullscreen = false;
	float clock = 0;
	float cameraYaw = 0;
};
void buildCoast();
void drawCoast(V center, V direction, bool depth);
void hatchback(const Frame& f, float brake, float roll);
void render(const Race& race, const View& view, int width, int height);
void prepareRenderer();
void hud(const Race& race, const View& view, int width, int height);
void makeFont();
void sound(const Race& race, const View& view, float throttle);
void closeSound();
}
