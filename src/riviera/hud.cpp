#include "view.h"
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <format>
#include <numbers>
#include <windows.h>
namespace Riviera {
namespace {
	constexpr int white = 0xffffff, night = 0x08162d, yellow = 0xffda22, mint = 0x41ffd0, coral = 0xff6455;
	GLuint atlas = 0;
	int widths[128] {};
	void tint(int c, float a = 1) {
		glColor4f((c >> 16) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, a);
	}
	void panel(float x, float y, float w, float h, int c, float alpha = 1) {
		tint(c, alpha);
		glBegin(GL_QUADS);
		float skew = .21f * h;
		glVertex2f(x + skew, y);
		glVertex2f(x + w + skew, y);
		glVertex2f(x + w, y + h);
		glVertex2f(x, y + h);
		glEnd();
	}
	void label(float x, float y, float size, const std::string& s, int c = white, float align = 0, bool shadow = false) {
		float scale = size / 68.f;
		for (unsigned char k : s) {
			x -= widths[k] * scale * align;
		}
		if (shadow) {
			label(x + 2, y + 3, size, s, night);
		}
		glEnable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, atlas);
		tint(c);
		glBegin(GL_QUADS);
		for (unsigned char k : s) {
			int glyph = k - 32;
			float u = glyph % 12 / 12.f, v = (glyph / 12) / 8.f;
			float w = 112 * scale, h = 96 * scale;
			float l = x - 5 * scale;
			glTexCoord2f(u, v);
			glVertex2f(l + size * .2f, y);
			glTexCoord2f(u + 1 / 12.f, v);
			glVertex2f(l + w + size * .2f, y);
			glTexCoord2f(u + 1 / 12.f, v + .125f);
			glVertex2f(l + w, y + h);
			glTexCoord2f(u, v + .125f);
			glVertex2f(l, y + h);
			x += widths[k] * scale;
		}
		glEnd();
		glDisable(GL_TEXTURE_2D);
	}
	void disc(float x, float y, float r, int c, float alpha = 1) {
		tint(c, alpha);
		glBegin(GL_TRIANGLE_FAN);
		glVertex2f(x, y);
		for (int i = 0; i <= 64; i++) {
			float a = i * .09817477f;
			glVertex2f(x + r * cos(a), y + r * sin(a));
		}
		glEnd();
	}
	void line(glm::vec2 a, glm::vec2 b, float radius, int c) {
		auto d = glm::normalize(b - a) * radius;
		glm::vec2 q(-d.y, d.x);
		tint(c);
		glBegin(GL_QUADS);
		for (auto v : { a - q, b - q, b + q, a + q }) {
			glVertex2fv(&v.x);
		}
		glEnd();
	}
	std::string timer(float time) {
		int ms = int(time * 1000 + .5f);
		return std::format("{:02}:{:02}.{:03}", ms / 60000, ms / 1000 % 60, ms % 1000);
	}
	void map(const Race& game, float bottom) {
		auto point = [&](float s, bool market = false) {
			auto p = road(s, market).p;
			return glm::vec2(125 + p.x * .32f, bottom - 43 + p.z * .26f);
		};
		for (int pass = 0; pass < 2; pass++) {
			for (int s = 0; s < finish; s += 6) {
				int c = pass == 0 ? night : s <= game.player.distance ? yellow : white;
				float w = pass == 0 ? 5.6f : 2.8f;
				line(point(s), point(s + 6), w, c);
				if (s >= fork && s < merge) {
					line(point(s, true), point(s + 6, true), w, pass ? mint : night);
				}
			}
		}
		for (int gate : gates) {
			auto p = point(float(gate));
			disc(p.x, p.y, 6, night);
			disc(p.x, p.y, 3.4f, gate <= game.player.distance ? yellow : white);
		}
		if (!game.best.frames.empty()) {
			auto ghost = game.best.sample(game.current.time());
			auto p = point(ghost.distance, ghost.market);
			disc(p.x, p.y, 6, night);
			disc(p.x, p.y, 4, mint);
		}
		auto f = game.player;
		auto p = point(f.distance, f.market);
		auto d = glm::normalize(point(f.distance + 1, f.market) - p);
		glm::vec2 side(d.y, -d.x);
		for (float size : { 14.f, 9.f }) {
			tint(size > 10 ? night : yellow);
			glBegin(GL_TRIANGLES);
			for (auto v : { p + d * size, p - d * size * .72f + side * size * .71f, p - d * size * .72f - side * size * .71f }) {
				glVertex2fv(&v.x);
			}
			glEnd();
		}
	}
	void tach(float x, float y, float speed) {
		disc(x, y, 101, night, .73f);
		for (int i = 0; i < 60; i++) {
			float a = 2.38f + i * .079f;
			auto p = glm::vec2(x, y), d = glm::vec2(cos(a), sin(a));
			int color = i <= speed * 60 / 36 ? (i > 51 ? coral : yellow) : 0x687789;
			line(p + d * (i % 5 ? 88.f : 82.f), p + d * 99.f, 2.26f, color);
		}
		panel(x - 20, y - 58, 38, 26, yellow);
		label(x, y - 59, 23, std::to_string(1 + int(speed / 8.5f)), night, .5f);
		label(x - 4, y - 34, 62, std::to_string(int(speed * 3.6f + .5f)), white, .5f);
		label(x, y + 38, 16, "KM/H", white, .5f);
	}
}
void makeFont() {
	constexpr int w = 112 * 12, h = 96 * 8;
	HDC dc = CreateCompatibleDC(nullptr);
	BITMAPINFO info {};
	info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	info.bmiHeader.biWidth = w;
	info.bmiHeader.biHeight = -h;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	void* bits = nullptr;
	auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
	auto font = CreateFontW(-68, 0, 0, 0, 900, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
		DEFAULT_PITCH, L"Arial Black");
	auto oldBitmap = SelectObject(dc, bitmap);
	auto oldFont = SelectObject(dc, font);
	SetTextColor(dc, RGB(255, 255, 255));
	SetBkColor(dc, 0);
	for (char k = 32; k < 127; k++) {
		SIZE size {};
		GetTextExtentPoint32A(dc, &k, 1, &size);
		widths[int(k)] = size.cx - 1;
		TextOutA(dc, (k - 32) % 12 * 112 + 5, (k - 32) / 12 * 96, &k, 1);
	}
	GdiFlush();
	std::vector<unsigned char> mask(w * h);
	for (int i = 0; i < w * h; i++) {
		mask[i] = static_cast<unsigned char*>(bits)[i * 4];
	}
	SelectObject(dc, oldBitmap);
	SelectObject(dc, oldFont);
	DeleteObject(font);
	DeleteObject(bitmap);
	DeleteDC(dc);
	glGenTextures(1, &atlas);
	glBindTexture(GL_TEXTURE_2D, atlas);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, w, h, 0, GL_ALPHA, GL_UNSIGNED_BYTE, mask.data());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}
void hud(const Race& game, const View& view, int width, int height) {
	float scale = std::min(width / 1280.f, height / 720.f);
	float w = width / scale, h = height / scale, cx = w * .5f;
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(0, w, h, 0, -1, 1);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	bool ready = game.current.frames.empty();
	bool pad = view.gamepad;
	float t = game.current.time(), s = game.player.distance;
	panel(38, 29, 169, 29, yellow);
	for (int x = 0; x < 5; x++) {
		for (int y = 0; y < 3; y++) {
			if ((x + y) % 2 == 0) {
				panel(51 + 5 * x - y, 36 + y * 5, 5, 5, night);
			}
		}
	}
	label(85, 32, 19, "TIME TRIAL", night);
	label(27, 54, 48, timer(t), white, 0, true);
	panel(33, 114, 209, 29, night, .86f);
	panel(33, 114, 5, 29, yellow);
	label(47, 117, 18, "BEST", yellow);
	label(112, 117, 18, game.best.frames.empty() ? "--:--.---" : timer(game.best.time()));
	label(w - 42, 23, 20, "CHECKPOINT", white, 1, true);
	label(w - 119, 42, 58, std::format("{:02}", game.passed), white, 1, true);
	label(w - 41, 65, 35, "/ 06", yellow, 1, true);
	for (int i = 0; i < 6; i++) {
		panel(w - 206 + i * 28, 114, 24, 8, i < game.passed ? yellow : night, .9f);
	}
	map(game, h);
	tach(w - 145, h - 142, game.done() ? 0 : game.speed);
	if (view.paused || game.done()) {
		panel(-h * .22f, 0, w + h * .25f, h, night, .49f);
		panel(cx - 283, h * .5f - 125, 520, 243, night, .93f);
		auto title = view.paused ? "PAUSED" : game.record ? "NEW BEST" : "FINISH";
		label(cx, h * .5f - 110, 43, title, yellow, .5f);
		label(cx, h * .5f - 55, 40, timer(t), white, .5f);
		std::string gap = game.delta == 0 ? "PERSONAL GHOST" : std::format("{:+.3f} S", game.delta);
		if (!game.saved) {
			gap = "GHOST IN MEMORY ONLY";
		}
		label(cx, h * .5f + 5, 19, view.paused ? (pad ? "MENU  RESUME     VIEW  QUIT" : "ESC  RESUME      Q  QUIT") : gap,
			game.delta > 0 ? coral : mint, .5f);
		panel(cx - 146, h * .5f + 57, 280, 39, yellow);
		label(cx, h * .5f + 63, 21, pad ? "Y   /   RESTART" : "R   /   RESTART", night, .5f);
		return;
	}
	if (ready) {
		panel(cx - 179, 30, 348, 42, night, .88f);
		label(cx, 34, 28, "RIVIERA RUSH", yellow, .5f);
		panel(cx - 345, h - 111, 675, 79, night, .91f);
		label(cx, h - 103, 25, pad ? "RT   /   START RUN" : "W   /   START RUN", yellow, .5f);
		label(cx, h - 66, 16,
			pad ? "LS  STEER     LT  BRAKE     A  DRIFT     Y  RETRY     X  MUSIC"
				: "A D  STEER     S  BRAKE     SPACE  DRIFT     R  RETRY     M  MUSIC",
			white, .5f);
	}
	else {
		std::string message;
		int color = yellow;
		if (s > fork - 123 && s < fork) {
			message = "MARKET   >>   KEEP RIGHT";
			color = mint;
		}
		else if (game.player.market) {
			message = "MARKET  /  SHORTCUT";
			color = mint;
		}
		else {
			for (auto bend : bends) {
				if (s > bend.start - 76 && s < bend.start + 6) {
					message = bend.endYaw < road(float(bend.start)).yaw ? "<<   LEFT" : "RIGHT   >>";
					if (bend.start != 1685) {
						message += bend.length < 110 ? "   /   80 KM/H" : "   /   90 KM/H";
					}
					break;
				}
			}
		}
		if (game.passed && t - game.checkpointTime < 2.6f) {
			int accent = game.delta > 0 ? coral : mint;
			panel(33, 151, 209, 29, night, .86f);
			panel(33, 151, 5, 29, accent);
			label(47, 154, 18, game.best.frames.empty() ? "CHECKPOINT" : std::format("SPLIT  {:+.3f}", game.delta), accent);
		}
		if (!message.empty()) {
			panel(cx - 185, 38, 360, 39, night, .88f);
			panel(cx - 185, 38, 6, 39, color);
			label(cx, 43, 22, message, color, .5f);
		}
		if (game.driftTime > .05f) {
			panel(cx - 114, h - 91, 222, 36, night, .8f);
			label(cx, h - 87, 22, std::format("DRIFT   {:02} DEG", int(std::abs(game.player.slip) * 57.3f)), yellow, .5f);
		}
	}
}
}
