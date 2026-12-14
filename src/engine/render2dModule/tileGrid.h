#pragma once
#include "mathModule/math.h"
#include <array>
#include <cstdint>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>
#include <vector>
namespace IKIGAI::DRAW2D {
struct TileRule {
	int mask = 0;
	int frame = 0;
	template <class C> static void serde(C& c, TileRule& v) {
		serde::serde_struct(c, v).field(&TileRule::mask, "Mask").field(&TileRule::frame, "Frame");
	}
};
enum class Neighbors { Cardinal, Blob };
struct Tile {
	int frame = 0;
	int frames = 1;
	float fps = 0;
	bool solid = false;
	float cost = 1.f;
	Neighbors neighbors = Neighbors::Cardinal;
	std::vector<TileRule> rules {};
	template <class C> static void serde(C& c, Tile& v) {
		using namespace serde::attribute;
		serde::serde_struct(c, v)
			.field(&Tile::frame, "Frame")
			.field(&Tile::frames, "Frames", default_ { 1 })
			.field(&Tile::fps, "FPS", default_ { 0.f })
			.field(&Tile::solid, "Solid", default_ { false })
			.field(&Tile::cost, "Cost", default_ { 1.f })
			.field(&Tile::neighbors, "Neighbors", default_ { Neighbors::Cardinal })
			.field(&Tile::rules, "Rules", default_ { std::vector<TileRule> {} });
	}
};
struct Cell {
	int x = 0;
	int y = 0;
	bool operator==(const Cell&) const = default;
};
struct TileQuad {
	Cell cell {};
	int frame = 0;
	int tile = 0;
};
struct TileChunk {
	Cell origin {};
	Cell end {};
	std::vector<TileQuad> quads {};
};
class TileGrid {
public:
	static constexpr int chunkSize = 32;
	TileGrid(int width, int height, std::vector<int> cells, std::vector<Tile> tiles, int frameCount);
	int get(Cell cell) const;
	bool set(Cell cell, int id);
	void paint(const std::vector<Cell>& cells, int id);
	bool blocked(Cell cell) const;
	std::vector<Cell> path(Cell from, Cell to, bool diagonal = false) const;
	const std::vector<int>& cells() const {
		return mCells;
	}
	const std::vector<TileChunk>& chunks() const {
		return mChunks;
	}
	uint64_t revision() const {
		return mRevision;
	}
	int frame(const TileQuad& q, double time) const;
	int mask(Cell cell) const;

private:
	bool contains(Cell c) const;
	int index(Cell c) const;
	void rebuild(int chunk);
	int mWidth = 0;
	int mHeight = 0;
	int mStride = 0;
	uint64_t mRevision = 1;
	std::vector<int> mCells {};
	std::vector<Tile> mTiles {};
	std::vector<std::array<int, 256>> mRules {};
	std::vector<TileChunk> mChunks {};
};
}
