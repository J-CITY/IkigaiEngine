#include "view.h"
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <numbers>
#include <random>

namespace Riviera {
namespace {
	constexpr float pi = std::numbers::pi_v<float>;
	constexpr int ink = 0x182135, cream = 0xffefd1, red = 0xf34332, lemon = 0xffb606, glass = 0x263850, teal = 0x107779;
	constexpr V up { 0, 1, 0 };
	std::mt19937 rng(318);
	float rnd(float a, float b) {
		return std::uniform_real_distribution<float>(a, b)(rng);
	}
	struct Basis {
		V p {};
		V x { 1, 0, 0 };
		V y { 0, 1, 0 };
		V z { 0, 0, 1 };
		V operator()(V a) const {
			return p + a.x * x + a.y * y + a.z * z;
		}
	};
	Basis local;
	void place(V p, float yaw, float grade = 0, float roll = 0) {
		V across = right(yaw);
		V ahead = glm::normalize(forward(yaw) - grade * up);
		V top = glm::cross(across, ahead);
		local = { p, across * cos(roll) + top * sin(roll), top * cos(roll) - across * sin(roll), ahead };
	}
	void color(int c, float material = 1) {
		glColor4f(((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, material);
	}
	void vert(V p) {
		glVertex3fv(&p.x);
	}
	void triangle(V a, V b, V c) {
		V n = glm::cross(b - a, c - a);
		glNormal3fv(&n.x);
		vert(a);
		vert(b);
		vert(c);
	}
	void quad(V a, V b, V c, V d) {
		triangle(a, b, c);
		triangle(a, c, d);
	}
	void face(V a, V b, V c, V d) {
		quad(local(a), local(b), local(c), local(d));
	}
	void volume(V bottom, V top, V base, V cap, int c, float mat = 1) {
		color(c, mat);
		V a[] = { bottom + V(-base.x, 0, -base.z), bottom + V(base.x, 0, -base.z), bottom + V(base.x, 0, base.z), bottom + V(-base.x, 0, base.z) };
		V b[] = { top + V(-cap.x, 0, -cap.z), top + V(cap.x, 0, -cap.z), top + V(cap.x, 0, cap.z), top + V(-cap.x, 0, cap.z) };
		for (int i = 0; i < 4; ++i) {
			face(a[i], a[(i + 1) % 4], b[(i + 1) % 4], b[i]);
		}
		face(b[0], b[1], b[2], b[3]);
		face(a[0], a[1], a[2], a[3]);
	}
	void box(float x, float y, float z, float w, float h, float d, int c, float mat = 1) {
		V half(w * .5f, 0, d * .5f);
		volume({ x, y - h * .5f, z }, { x, y + h * .5f, z }, half, half, c, mat);
	}
	void bush(V origin, V size, int c, int count = 7) {
		color(c);
		auto point = [&](int i, int j) {
			float a = i * 2 * pi / count + j * .37f;
			float r = j == 0 || j == 4 ? 0.f : .78f + .21f * (j == 2);
			return local(origin + V(cos(a) * r, (j - 2) * .5f, sin(a) * r) * size);
		};
		for (int i = 0; i < count; i++) {
			for (int j = 0; j < 4; j++) {
				V a = point(i, j), b = point(i + 1, j), d = point(i, j + 1), e = point(i + 1, j + 1);
				if (j > 0) {
					triangle(a, b, d);
				}
				if (j < 3) {
					triangle(b, d, e);
				}
			}
		}
	}
	void tree(V p, bool palm) {
		float h = rnd(3, 6);
		box(p.x, p.y + h * .45f, p.z, .24f, h, .26f, 0x79503b);
		if (palm) {
			for (int i = 0; i < 11; i++) {
				float angle = i * 2.4f;
				V dir = forward(angle);
				V o = p + up * h;
				V m = o + dir * 1.55f + up * rnd(.25f, 1.35f);
				V e = o + dir * 3.1f - up * rnd(.2f, 1.5f);
				color(i % 2 ? 0x6ca637 : 0x358552);
				for (float side : { -1.f, 1.f }) {
					V k = m + right(angle) * side * .46f - up * .36f;
					face(o, m, e, k);
				}
			}
		}
		else {
			bush(p + up * h, { 1.36f, 3.1f, 1.37f }, 0x287555);
			bush(p + up * (h - .9f) + V(.44f, 0, .31f), { 1.1f, 1.9f, 1.3f }, 0x579738);
		}
	}
	void awning(float x, float y, float z, float length, int fabric) {
		for (int j = 0; j < 11; j++) {
			float a = z + length * (j / 11.f - .5f), b = a + length / 11;
			color(j % 2 ? cream : fabric);
			face({ x, y, a }, { x, y, b }, { x - 1.6f, y - .62f, b }, { x - 1.6f, y - .62f, a });
			face({ x - 1.6f, y - .62f, a }, { x - 1.6f, y - .62f, b }, { x - 1.6f, y - .92f, b }, { x - 1.6f, y - .92f, a });
		}
	}
	void house(V p, float yaw, float width, int floors, bool detail) {
		place(p, yaw);
		constexpr int plaster[] = { 0xffdfa6, 0xf39873, 0xfcce75, 0xffefc4, 0xe97958, 0x9cd6ce, 0xffb4a2 };
		int wall = plaster[rng() % 7];
		float h = floors * 3.35f + .65f;
		if (!detail) {
			for (int level = 0; level < floors; level++) {
				for (float side : { -1.f, 1.f }) {
					box(4, 1.7f + 3.35f * level, side * (width * .5f + .06f), 1.4f, 1.98f, .18f, 0x384663);
					box(4, .69f + 3.35f * level, side * (width * .5f + .06f), 1.67f, .18f, .29f, cream);
				}
			}
		}
		box(4, h * .5f - 2, 0, 8, h + 4, width, wall);
		box(4, h, 0, 8.55f, .36f, width + .5f, cream);
		volume({ 4, h + .14f, 0 }, { 4, h + 1.8f, 0 }, { 4.45f, 0, width * .5f + .48f }, { .28f, 0, width * .42f }, 0xbc5032);
		box(5, h + 1, 2, 1, 3, 1, wall);
		box(5, h + 2.5f, 2, 1.2f, .25f, 1.2f, 0xb3462d);
		for (int i = 0; i < floors; i++) {
			float y = 1.6f + 3.35f * i;
			for (int j = -1; j <= 1; j++) {
				float z = j * width * .31f;
				box(-.07f, y, z, .24f, 2.25f, 1.49f, cream);
				box(-.21f, y, z, .13f, 2, 1.22f, 0x243748);
				if (!detail) {
					continue;
				}
				for (float d : { -1.f, 1.f }) {
					box(-.23f, y, z + d * .95f, .16f, 2.06f, .53f, teal);
				}
				box(-.29f, y, z, .04f, 2, .065f, cream);
				box(-.3f, y + .32f, z, .04f, .06f, 1.27f, cream);
				box(-.31f, y - 1.1f, z, .64f, .16f, 1.8f, cream);
				if (i > 0 && (i + j) % 2 == 0) {
					box(-.6f, y - 1, z, 1.36f, .16f, 2.52f, cream);
					box(-1.25f, y - .17f, z, .09f, .09f, 2.52f, ink);
					for (int k = -4; k <= 4; k++) {
						box(-1.25f, y - .59f, z + k * .30f, .043f, .84f, .04f, ink);
					}
					box(-1.33f, y - .6f, z, .39f, .34f, 1.84f, 0xbd5031);
					for (int k = -2; k <= 2; k++) {
						bush({ -1.35f, y - .35f, z + k * .4f }, { .33f, .31f, .37f }, k % 2 ? 0x6aa431 : 0xfd2854, 5);
					}
				}
			}
		}
		if (detail) {
			awning(-.3f, 3.44f, 0, width * .72f, rng() % 2 ? 0xe94232 : 0x159f92);
			box(-.36f, 1.24f, 0, .32f, 2.66f, 1.52f, teal);
			box(-.56f, 1.65f, 0, .1f, 1.3f, 1.1f, ink);
			for (int i = 0; i < 8; i++) {
				bush({ -.9f, rnd(.6f, 3.45f), width * .46f + rnd(-.5f, .5f) }, { .8f, .94f, .85f }, i % 3 ? 0xf42167 : 0x389339, 5);
			}
		}
	}
	void chevron(V p, float yaw, float sign) {
		place(p, yaw);
		box(0, .82f, 0, .14f, 1.64f, .16f, ink);
		box(0, 1.98f, 0, 2.52f, 1.57f, .14f, ink);
		box(0, 1.98f, -.08f, 2.38f, 1.44f, .07f, 0xffb400);
		color(0x131525);
		for (float x : { -.49f, .49f }) {
			for (float y : { -.67f, .67f }) {
				face({ x - sign * .11f, 1.98f, -.13f }, { x + sign * .49f, 1.98f, -.13f }, { x + sign * .03f, 1.98f + y, -.13f },
					{ x - sign * .57f, 1.98f + y, -.13f });
			}
		}
	}
	void ribbon(int s, bool market) {
		Road a = road(float(s), market), b = road(s + 1.f, market);
		auto band = [&](float l, float r, float height, int tint, float mat = 1) {
			color(tint, mat);
			quad(a.at(l, height), a.at(r, height), b.at(r, height), b.at(l, height));
		};
		if (market) {
			if (s == fork) {
				place(a.at(1.07f), a.yaw);
				box(0, .68f, .5f, .32f, 1.36f, 1, ink);
				for (int i = 0; i < 3; i++) {
					box(0, .25f + .44f * i, .49f, .35f, .22f, 1.08f, lemon);
				}
			}
			color(0xc78b60, .25f);
			float left = std::min(.36f, stall(s) - 3.2f);
			float nextLeft = std::min(.36f, stall(s + 1.f) - 3.2f);
			quad(a.at(left, .018f), a.at(10, .018f), b.at(10, .018f), b.at(nextLeft, .018f));
			for (float side : { 1.f, -1.f }) {
				float x = stall(float(s)) + side * 2.65f;
				float next = stall(s + 1.f) + side * 2.65f;
				color(cream);
				quad(a.at(x, .04f), a.at(x + .13f, .04f), b.at(next + .13f, .04f), b.at(next, .04f));
				if (s % 5 == 0 && s > fork + 2 && s < merge - 3 && (side > 0 || (s >= fork + 25 && s <= merge - 25))) {
					float yaw = a.yaw + atan((stall(s + 2.f) - stall(s - 2.f)) * .25f) + (side < 0 ? pi : 0);
					place(a.at(x), yaw);
					box(1, .44f, 0, 1.98f, .94f, 4.6f, 0x804732);
					for (float z : { -2.1f, 2.1f }) {
						box(.22f, 1.65f, z, .12f, 3.3f, .12f, ink);
					}
					awning(1.9f, 3.95f, 0, 4.8f, s % 2 ? red : teal);
					for (int i = 0; i < 12; ++i) {
						bush({ rnd(.26f, .99f), 1.08f, rnd(-1.98f, 1.98f) }, V(.31f), i % 2 ? lemon : 0x8bba29, 4);
					}
				}
			}
			if ((s - fork) % 17 == 0) {
				place(a.at(3.55f), a.yaw);
				box(0, 4.8f, 0, 8, .05f, .06f, ink);
				for (int j = -5; j <= 5; j++) {
					color(j % 2 ? red : lemon);
					triangle(local({ j * .72f, 4.8f, 0 }), local({ j * .72f + .65f, 4.8f, 0 }), local({ j * .72f + .34f, 4, 0 }));
				}
			}
			return;
		}
		bool split = s >= fork && s < merge;
		band(-7, 7, 0, 0x57545c, .25f);
		if (s >= fork - 44 && s < fork && s % 7 == 0) {
			place(a.at(3.55f, .042f), a.yaw, grade(s));
			color(0x33ffbb);
			for (float side : { -1.f, 1.f }) {
				face({ 0, 0, 1.5f }, { 1.12f * side, 0, .5f }, { 1.12f * side, 0, -.15f }, { 0, 0, .85f });
			}
		}
		if (s % 10 < 4) {
			band(-.074f, .074f, .018f, 0xffefd3);
		}
		for (float side : { -1.f, 1.f }) {
			bool outer = a.curvature * side < -.004f;
			bool sea = sin(a.yaw) * side < 0;
			bool gap = side > 0 && split && (s < fork + 27 || s > merge - 27);
			band(side * 6.04f, side * 6.17f, .023f, cream);
			if (gap) {
				color(0xc48358);
				quad(a.at(0, -.06f), a.at(16, -.06f), b.at(16, -.06f), b.at(0, -.06f));
				continue;
			}
			band(side * 6.3f, side * 7, .022f, (s / 2) % 2 ? red : cream);
			bool wall = outer || sea || split;
			float h = wall ? .72f : .17f;
			color(wall ? ((s / 3) % 2 ? 0xea4637 : 0xfff5d9) : 0xdfbea0);
			quad(a.at(side * 7), a.at(side * 7, h), b.at(side * 7, h), b.at(side * 7));
			quad(a.at(side * 7, h), a.at(side * 7.54f, h), b.at(side * 7.54f, h), b.at(side * 7, h));
			band(side * 7.51f, side * 12.3f, .11f, 0xf2ce9a);
			color(0xad7755);
			quad(a.at(side * 12.3f, .11f), a.at(side * 12.3f, -70), b.at(side * 12.3f, -70), b.at(side * 12.3f, .11f));
			if (outer && s % 10 == 0) {
				chevron(a.at(side * 7.65f), a.yaw + side * .32f, -side);
			}
			if (split && side > 0) {
				continue;
			}
			if (s % 14 == 0 && (s > 154 || side < 0 || s < 40) && (!sea || s % 98 == 0 && s > 200) && !outer) {
				house(a.at(side * 11), a.yaw + (side < 0 ? pi : 0), rnd(10.4f, 13.4f), int(rng() % 3) + 2, true);
			}
			if (s % 14 == 7 && !outer && (!sea || s % 28 == 7)) {
				place(a.at(side * 9.15f), a.yaw);
				if (s % 3 == 0 || !sea) {
					tree({}, sea);
				}
				else {
					box(0, .34f, 0, 1.25f, .7f, 4, 0xdf8555);
					for (int k = -3; k <= 3; k++) {
						bush({ 0, .98f, k * .52f }, { .68f, .66f, .79f }, k % 2 ? 0x469135 : 0xff3378, 5);
					}
				}
			}
			if (s % 38 == 0 && !outer) {
				place(a.at(side * 8.13f), a.yaw);
				box(0, 2.36f, 0, .13f, 4.75f, .13f, ink);
				box(0, 4.6f, 0, .53f, .68f, .53f, 0xffecb6);
				box(0, 4.22f, 0, .69f, .13f, .69f, ink);
				volume({ 0, 4.92f, 0 }, { 0, 5.38f, 0 }, { .48f, 0, .48f }, { .07f, 0, .07f }, ink);
			}
		}
	}
	void arch(int s, bool last) {
		place(road(float(s)).p, road(float(s)).yaw);
		for (float side : { -1.f, 1.f }) {
			box(side * 6.6f, 3, 0, .54f, 6, .53f, ink);
			box(side * 6.6f, 2.7f, -.28f, .24f, 5.4f, .06f, last ? lemon : 0x33ffde);
		}
		box(0, 6, 0, 13.7f, 1.34f, .59f, ink);
		for (int j = 0; j < 3; j++) {
			for (int k = -15; k <= 15; k++) {
				if ((j + k) % 2) {
					box(k * .43f, 5.56f + j * .43f, -.31f, .432f, .432f, .06f, last ? cream : 0x35f2cf);
				}
			}
		}
	}
	void background() {
		local = {};
		color(0x2185ce, .5f);
		quad({ -5000, 0, -5000 }, { 5000, 0, -5000 }, { 5000, 0, 5000 }, { -5000, 0, 5000 });
		for (int s = 0; s < finish + 20; s += 12) {
			auto r = road(float(s));
			for (int side : { -1, 1 }) {
				place(r.at(side * 13.f, -22), r.yaw);
				bush({ 0, -68, 0 }, { rnd(18, 30), 89, rnd(17, 26) }, s % 5 == 0 ? 0x91af53 : 0xc69e75, 8);
			}
		}
		for (int i = 0; i < 260; i++) {
			auto r = road(rnd(0, finish - 90));
			float side = rng() % 2 ? 1.f : -1.f;
			float x = side * rnd(36, 53);
			V p = r.at(x, -16);
			house(p, r.yaw + (side < 0 ? pi : 0), rnd(7, 13), 1 + rng() % 3, false);
			box(4, -54, 0, 11, 104, 11, 0xc39569);
		}
		auto end = road(finish);
		for (int i = 0; i < 108; i++) {
			place({ rnd(-1040, 1040), 0, end.p.z - rnd(60, 860) }, rnd(-1.6f, 1.6f));
			float h = rnd(9, 23);
			box(0, .71f, 0, 2.9f, 1.64f, 8.66f, cream);
			box(0, 1.02f, 0, 3.01f, .41f, 8.73f, 0x214973);
			box(0, h * .5f, 0, .12f, h, .12f, ink);
			color(0xfff9e4);
			triangle(local({ 0, h, 0 }), local({ 0, 2, 0 }), local({ 0, 2, -h * .47f }));
			color(i % 4 ? 0xd3f9ff : red);
			triangle(local({ 0, h * .87f, .37f }), local({ 0, 2, .37f }), local({ 0, 2, h * .34f }));
		}
		for (int i = 0; i < 92; i++) {
			float a = rnd(-1.65f, 1.65f) + pi;
			place({ sin(a) * 1310, 0, -280 + cos(a) * 1310 }, a);
			bush({ 0, -42, 0 }, { rnd(140, 280), rnd(68, 216), rnd(120, 280) }, i % 2 ? 0x549e8d : 0x5e99a9, 10);
		}
		for (float side : { -1.f, 1.f }) {
			for (int i = 0; i < 24; i++) {
				place({ side * rnd(730, 1150), 0, rnd(-680, 310) }, rnd(0, pi));
				bush({ 0, -42, 0 }, { rnd(120, 220), rnd(81, 173), rnd(140, 210) }, 0x409785, 10);
			}
		}
		// The old fishing village across the bay.
		for (int i = 0; i < 36; ++i) {
			float x = rnd(425, 690);
			V p(x, 0, rnd(-986, -821));
			place(p, 0);
			float h = rnd(18, 70);
			bush({ 0, -6, 0 }, { 87, h, 67 }, i % 2 ? 0x7bb451 : 0xcd976b, 8);
			house(p + up * (h - 12), pi, 17, 2 + i % 4, false);
		}
		place(end.at(60, -4, 135), 0);
		bush({ 0, -4, 0 }, { 39, 10, 34 }, 0xb78f66);
		for (int i = 0; i < 6; i++) {
			box(0, i * 5 + 8.f, 0, 8 - i * .52f, 5, 8 - i * .52f, i % 2 ? cream : red);
		}
		box(0, 36, 0, 8, .9f, 8, ink);
		box(0, 38, 0, 4, 4, 4, 0xffeb97);
		volume({ 0, 40, 0 }, { 0, 43, 0 }, { 4, 0, 4 }, { .2f, 0, .2f }, red);
	}
	constexpr int block = 30;
	constexpr int count = (finish + 60) / block;
	GLuint lists = 0;
}
void buildCoast() {
	lists = glGenLists(count + 1);
	for (int i = 0; i < count; i++) {
		glNewList(lists + i, GL_COMPILE);
		glBegin(GL_TRIANGLES);
		for (int j = 0; j < block; j++) {
			int s = i * block + j - 20;
			ribbon(s, false);
			if (s >= fork && s < merge) {
				ribbon(s, true);
			}
			if (std::find(gates.begin(), gates.end(), s) != gates.end()) {
				arch(s, s == finish);
			}
		}
		glEnd();
		glEndList();
	}
	glNewList(lists + count, GL_COMPILE);
	glBegin(GL_TRIANGLES);
	background();
	glEnd();
	glEndList();
}
void drawCoast(V p, V dir, bool depth) {
	if (!depth) {
		glCallList(lists + count);
	}
	for (int i = 0; i < count; i++) {
		V d = road(float(i * block - 5)).p - p;
		if (glm::length(d) < (depth ? 115 : 410) && (depth || glm::dot(d, dir) > -38)) {
			glCallList(lists + i);
		}
	}
}
}
namespace Riviera {
void hatchback(const Frame& f, float brake, float roll) {
	auto r = road(f.distance, f.market);
	place(r.at(f.offset, .035f), r.yaw + f.heading + f.slip, grade(f.distance) / r.scale, roll);
	glBegin(GL_TRIANGLES);
	constexpr int paint = 0xffbf08;
	box(0, .39f, 0, 1.71f, .30f, 3.42f, ink);
	volume({ 0, .35f, 0 }, { 0, .96f, -.035f }, { .91f, 0, 1.805f }, { .88f, 0, 1.78f }, paint, .76f);
	volume({ 0, .95f, -.36f }, { 0, 1.57f, -.52f }, { .86f, 0, 1.414f }, { .67f, 0, 1.006f }, paint, .76f);
	box(0, 1.57f, -.52f, 1.38f, .07f, 2.04f, paint, .76f);
	color(glass, .66f);
	face({ -.785f, 1.01f, -1.766f }, { .785f, 1.01f, -1.766f }, { .638f, 1.51f, -1.568f }, { -.638f, 1.51f, -1.568f });
	face({ -.78f, 1, 1.02f }, { .78f, 1, 1.02f }, { .635f, 1.51f, .554f }, { -.635f, 1.51f, .554f });
	for (int i = 0; i < 7; i++) {
		float y = 1.05f + i * .058f;
		float z = -1.799f + (y - .95f) * .40f;
		box(0, y, z, 1.42f - i * .04f, .008f, .009f, 0x384656);
	}
	box(0, 1.54f, -1.59f, 1.52f, .072f, .24f, ink);
	box(0, 1.553f, -1.718f, .54f, .038f, .02f, brake > 0 ? 0xff4723 : 0xbf241c);
	box(0, .535f, -1.82f, 1.88f, .20f, .20f, paint);
	box(0, .35f, -1.81f, 1.77f, .126f, .17f, 0x272839);
	box(0, .32f, -1.81f, 1.52f, .057f, .19f, 0x32364a);

	box(0, .72f, -1.803f, .54f, .155f, .039f, ink);
	for (int i = 0; i < 5; i++) {
		box(-.174f + i * .081f, .72f, -1.831f, .044f, .082f, .012f, cream);
	}
	box(0, .941f, -1.788f, 1.64f, .023f, .048f, 0xcb700d);
	box(0, 1.063f, -1.77f, .59f, .032f, .04f, ink);
	color(ink);
	face({ -.28f, 1.065f, -1.79f }, { -.22f, 1.065f, -1.79f }, { .14f, 1.006f, -1.795f }, { .1f, 1.006f, -1.795f });

	for (float x : { .253f, .4f }) {
		box(x, 1.613f, -.52f, .119f, .009f, 2.04f, cream);
		box(x, .781f, -1.824f, .119f, .357f, .016f, cream);
		box(x, .535f, -1.928f, .119f, .19f, .014f, cream);
		box(x, .973f, 1.36f, .116f, .016f, .81f, cream);
	}
	for (float d : { -1.f, 1.f }) {
		box(d * .683f, .764f, -1.802f, .424f, .273f, .061f, ink);
		box(d * .683f, .82f, -1.843f, .384f, .102f, .035f, brake > 0 ? 0xffed82 : 0xff6422);
		box(d * .737f, .706f, -1.843f, .276f, .104f, .035f, brake > 0 ? 0xff4436 : 0xd51b2a);
		box(d * .535f, .706f, -1.843f, .102f, .104f, .035f, cream);
		box(d * .905f, .59f, 0, .056f, .09f, 3.42f, ink);
		box(d * .917f, .81f, .29f, .04f, .039f, .215f, ink);
		box(d * .956f, 1.034f, .76f, .277f, .148f, .176f, ink);
		box(d * .67f, .78f, 1.798f, .39f, .206f, .055f, cream);
		color(glass, .66f);
		face({ d * .854f, 1.007f, -1.485f }, { d * .854f, 1.007f, -.46f }, { d * .692f, 1.505f, -.46f }, { d * .692f, 1.505f, -1.343f });
		face({ d * .854f, 1.007f, -.38f }, { d * .854f, 1.007f, .925f }, { d * .692f, 1.505f, .395f }, { d * .692f, 1.505f, -.38f });
		for (float z : { -1.328f, 1.138f }) {
			auto wheel = [&](float x, float radius, int i) {
				float a = i * pi / 12;
				return local({ x * d, .355f + radius * sin(a), z + radius * cos(a) });
			};
			for (int i = 0; i < 24; i++) {
				color(0x191927);
				quad(wheel(.714f, .36f, i), wheel(.973f, .36f, i), wheel(.973f, .36f, i + 1), wheel(.714f, .36f, i + 1));
				quad(wheel(.973f, .36f, i), wheel(.973f, .244f, i), wheel(.973f, .244f, i + 1), wheel(.973f, .36f, i + 1));
				color(i % 3 ? 0xc6ced5 : 0x393848);
				triangle(wheel(.974f, .244f, i), wheel(.974f, .244f, i + 1), wheel(.974f, 0, i));
				color(paint);
				if (i < 12) {
					quad(wheel(.957f, .37f, i), wheel(.957f, .416f, i), wheel(.957f, .416f, i + 1), wheel(.957f, .37f, i + 1));
				}
			}
		}
	}
	for (float x : { -.66f, -.51f }) {
		box(x, .255f, -1.86f, .137f, .135f, .26f, 0x8b8391);
		box(x, .255f, -1.999f, .09f, .09f, .02f, ink);
	}
	glEnd();
}
}
