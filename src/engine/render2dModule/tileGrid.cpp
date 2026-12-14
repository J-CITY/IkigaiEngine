#include "tileGrid.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <stdexcept>
namespace IKIGAI::DRAW2D {
namespace {
	constexpr Cell directions[] = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 }, { 1, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 } };
	constexpr int cornerSides[] = { 3, 6, 12, 9 };
	int blob(int bits) {
		for (int i = 0; i < 4; ++i) {
			if ((bits & cornerSides[i]) != cornerSides[i]) {
				bits &= ~(16 << i);
			}
		}
		return bits;
	}
}
TileGrid::TileGrid(int width, int height, std::vector<int> cells, std::vector<Tile> tiles, int frameCount)
	: mWidth(width)
	, mHeight(height)
	, mCells(std::move(cells))
	, mTiles(std::move(tiles)) {
	if (width <= 0 || height <= 0 || int64_t(width) * height > 16777216 || size_t(width) * height != mCells.size() || frameCount < 1
		|| mTiles.size() > 65535) {
		throw std::invalid_argument("Invalid tilemap dimensions or tile set");
	}
	for (int id : mCells) {
		if (id < 0 || size_t(id) > mTiles.size()) {
			throw std::invalid_argument("Unknown tile ID");
		}
	}
	for (const auto& t : mTiles) {
		if (t.frames < 1 || t.frame < 0 || t.frame > frameCount - t.frames || !std::isfinite(t.fps) || t.fps < 0 || (t.frames > 1 && t.fps == 0)
			|| !std::isfinite(t.cost) || t.cost < 1) {
			throw std::invalid_argument("Invalid tile animation, cost or atlas frame");
		}
		auto& rules = mRules.emplace_back();
		rules.fill(-1);
		for (const auto& r : t.rules) {
			if (r.mask < 0 || r.mask > 255 || (t.neighbors == Neighbors::Cardinal ? r.mask > 15 : blob(r.mask) != r.mask) || r.frame < 0
				|| r.frame > frameCount - t.frames || rules[r.mask] != -1) {
				throw std::invalid_argument("Invalid or duplicate autotile rule");
			}
			rules[r.mask] = r.frame;
		}
		for (auto& f : rules) {
			if (f < 0) {
				f = t.frame;
			}
		}
	}
	mStride = (width + chunkSize - 1) / chunkSize;
	mChunks.resize(mStride * ((height + chunkSize - 1) / chunkSize));
	for (int i = 0; i < int(mChunks.size()); ++i) {
		rebuild(i);
	}
}
bool TileGrid::contains(Cell c) const {
	return c.x >= 0 && c.x < mWidth && c.y >= 0 && c.y < mHeight;
}
int TileGrid::index(Cell c) const {
	return c.y * mWidth + c.x;
}
int TileGrid::get(Cell c) const {
	return contains(c) ? mCells[index(c)] : 0;
}
bool TileGrid::blocked(Cell c) const {
	const int id = get(c);
	return !contains(c) || (id && mTiles[id - 1].solid);
}
int TileGrid::mask(Cell c) const {
	const int id = get(c);
	if (!id) {
		return 0;
	}
	int result = 0;
	const int count = mTiles[id - 1].neighbors == Neighbors::Blob ? 8 : 4;
	for (int i = 0; i < count; ++i) {
		if (get({ c.x + directions[i].x, c.y + directions[i].y }) == id) {
			result |= 1 << i;
		}
	}
	return blob(result);
}
void TileGrid::rebuild(int chunk) {
	auto& data = mChunks[chunk];
	data.origin = { chunk % mStride * chunkSize, chunk / mStride * chunkSize };
	data.end = { std::min(data.origin.x + chunkSize, mWidth), std::min(data.origin.y + chunkSize, mHeight) };
	data.quads.clear();
	for (int y = data.origin.y; y < data.end.y; ++y) {
		for (int x = data.origin.x; x < data.end.x; ++x) {
			Cell c { x, y };
			if (int id = get(c)) {
				data.quads.push_back({ c, mRules[id - 1][mask(c)], id });
			}
		}
	}
}
bool TileGrid::set(Cell c, int id) {
	if (!contains(c) || id < 0 || size_t(id) > mTiles.size()) {
		return false;
	}
	if (get(c) == id) {
		return true;
	}
	mCells[index(c)] = id;
	++mRevision;
	// A corner edit can change neighbors in three other chunks.
	for (int y = std::max(0, c.y - 1) / chunkSize; y <= std::min(mHeight - 1, c.y + 1) / chunkSize; ++y) {
		for (int x = std::max(0, c.x - 1) / chunkSize; x <= std::min(mWidth - 1, c.x + 1) / chunkSize; ++x) {
			rebuild(y * mStride + x);
		}
	}
	return true;
}
void TileGrid::paint(const std::vector<Cell>& cells, int id) {
	if (id < 0 || size_t(id) > mTiles.size()) {
		throw std::invalid_argument("Unknown tile ID");
	}
	if (cells.size() == 1) {
		set(cells.front(), id);
		return;
	}
	std::vector<bool> dirty(mChunks.size(), false);
	for (auto c : cells) {
		if (!contains(c) || get(c) == id) {
			continue;
		}
		mCells[index(c)] = id;
		++mRevision;
		for (int y = std::max(0, c.y - 1) / chunkSize; y <= std::min(mHeight - 1, c.y + 1) / chunkSize; ++y) {
			for (int x = std::max(0, c.x - 1) / chunkSize; x <= std::min(mWidth - 1, c.x + 1) / chunkSize; ++x) {
				dirty[y * mStride + x] = true;
			}
		}
	}
	for (int i = 0; i < int(mChunks.size()); ++i) {
		if (dirty[i]) {
			rebuild(i);
		}
	}
}
int TileGrid::frame(const TileQuad& q, double time) const {
	const auto& t = mTiles[q.tile - 1];
	return q.frame + (t.frames > 1 ? int(std::fmod(std::max(0., time) * t.fps, t.frames)) : 0);
}
std::vector<Cell> TileGrid::path(Cell from, Cell to, bool diagonal) const {
	if (blocked(from) || blocked(to)) {
		return {};
	}
	struct Node {
		float estimate = 0;
		float cost = 0;
		Cell cell {};
		bool operator<(const Node& b) const {
			return estimate > b.estimate;
		}
	};
	std::priority_queue<Node> queue;
	std::vector<float> costs(mCells.size(), std::numeric_limits<float>::infinity());
	std::vector<int> parents(mCells.size(), -1);
	costs[index(from)] = 0;
	queue.push({ 0, 0, from });
	while (!queue.empty()) {
		auto n = queue.top();
		queue.pop();
		if (n.cost > costs[index(n.cell)]) {
			continue;
		}
		if (n.cell == to) {
			std::vector<Cell> result;
			for (int i = index(to); i >= 0; i = parents[i]) {
				result.push_back({ i % mWidth, i / mWidth });
			}
			std::reverse(result.begin(), result.end());
			return result;
		}
		for (int i = 0; i < (diagonal ? 8 : 4); ++i) {
			Cell next { n.cell.x + directions[i].x, n.cell.y + directions[i].y };
			if (blocked(next) || (i >= 4 && (blocked({ next.x, n.cell.y }) || blocked({ n.cell.x, next.y })))) {
				continue;
			}
			int id = get(next);
			float cost = n.cost + (id ? mTiles[id - 1].cost : 1.f) * (i >= 4 ? 1.41421356f : 1.f);
			if (cost >= costs[index(next)]) {
				continue;
			}
			costs[index(next)] = cost;
			parents[index(next)] = index(n.cell);
			float dx = float(std::abs(next.x - to.x)), dy = float(std::abs(next.y - to.y));
			float distance = diagonal ? std::max(dx, dy) + .41421356f * std::min(dx, dy) : dx + dy;
			queue.push({ cost + distance, cost, next });
		}
	}
	return {};
}
}
