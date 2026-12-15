#include "gridLayout.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <tuple>
namespace IKIGAI::GUI {
namespace {
	struct Cell {
		size_t column = 0;
		size_t row = 0;
		size_t columns = 1;
		size_t rows = 1;
		float height = 0;
	};
	float extent(const std::vector<float>& tracks, size_t start, size_t count, float gap) {
		return std::accumulate(tracks.begin() + start, tracks.begin() + start + count, gap * float(count - 1));
	}
	std::vector<float> offsets(const std::vector<float>& sizes, float start, float gap) {
		std::vector<float> result;
		result.reserve(sizes.size());
		for (float size : sizes) {
			result.push_back(start);
			start += size + gap;
		}
		return result;
	}
	float limit(float value, float minimum, float maximum) {
		return std::max(minimum, maximum < 0 ? value : std::min(maximum, value));
	}
}
void GridStyle::validate() const {
	if (!std::isfinite(MinColumnWidth) || MinColumnWidth <= 0 || !std::isfinite(MinRowHeight) || MinRowHeight < 0 || Columns.size() > MaxGridTracks) {
		throw std::invalid_argument("Invalid grid dimensions");
	}
	for (const auto& track : Columns) {
		if (track.Unit < GridUnit::Fixed || track.Unit > GridUnit::Fraction || !std::isfinite(track.Value) || track.Value < 0
			|| (track.Unit == GridUnit::Fraction && track.Value == 0)) {
			throw std::invalid_argument("Invalid grid column unit or weight");
		}
	}
}
FlexResult solveGrid(MATH::Vector2f available, const FlexStyle& style, std::span<const FlexItem> items, const MeasureHeight& measureHeight) {
	const auto& grid = style.Grid.value();
	const auto padding = style.Padding;
	const float inner = std::max(0.f, available.x - padding.x - padding.z);
	const float gap = style.Gap;
	const float rowGap = style.LineGap;
	const size_t count = grid.Columns.empty()
		? static_cast<size_t>(std::clamp((double(inner) + gap) / (double(grid.MinColumnWidth) + gap), 1., double(MaxGridTracks)))
		: grid.Columns.size();
	auto track = [&](size_t col) { return grid.Columns.empty() ? GridTrack {} : grid.Columns[col]; };
	std::vector<float> widths(count);
	double weight = 0;
	for (size_t i = 0; i < count; ++i) {
		const auto column = track(i);
		if (column.Unit == GridUnit::Fixed) {
			widths[i] = column.Value;
		}
		if (column.Unit == GridUnit::Fraction) {
			weight += column.Value;
		}
	}
	// Monotonic placement needs just the first free row in each column.
	std::vector<size_t> freeRow(count);
	std::vector<Cell> cells;
	cells.reserve(items.size());
	size_t row = 0;
	size_t column = 0;
	size_t rowCount = 0;
	for (const auto& item : items) {
		const auto& s = item.sizing;
		const size_t span = std::min(count, size_t(std::max(1, s.ColumnSpan)));
		const auto rows = size_t(std::clamp(s.RowSpan, 1, MaxGridTracks));
		for (;;) {
			if (column + span > count) {
				++row;
				column = 0;
			}
			size_t end = column;
			while (end < column + span && freeRow[end] <= row) {
				++end;
			}
			if (end == column + span) {
				break;
			}
			column = end + 1;
		}
		cells.push_back({ column, row, span, rows });
		std::fill_n(freeRow.begin() + column, span, row + rows);
		rowCount = std::max(rowCount, row + rows);
		column += span;
	}
	// Satisfy single-track measurements before distributing spanning deficits.
	for (bool multiple : { false, true }) {
		for (size_t i = 0; i < cells.size(); ++i) {
			const auto& c = cells[i];
			if ((c.columns > 1) != multiple) {
				continue;
			}
			const auto& s = items[i].sizing;
			const float preferred = limit(s.Size.x < 0 ? items[i].intrinsic.x : s.Size.x, s.Min.x, s.Max.x);
			size_t autos = 0;
			bool hasFraction = false;
			for (size_t j = c.column; j < c.column + c.columns; ++j) {
				if (track(j).Unit == GridUnit::Auto) {
					++autos;
				}
				if (track(j).Unit == GridUnit::Fraction) {
					hasFraction = true;
				}
			}
			if (!autos || hasFraction) {
				continue;
			}
			const float extra = std::max(0.f, preferred - extent(widths, c.column, c.columns, gap)) / float(autos);
			for (size_t j = c.column; j < c.column + c.columns; ++j) {
				if (track(j).Unit == GridUnit::Auto) {
					widths[j] += extra;
				}
			}
		}
	}
	const float remaining = std::max(0.f, inner - extent(widths, 0, count, gap));
	for (size_t j = 0; j < count; ++j) {
		if (track(j).Unit == GridUnit::Fraction) {
			widths[j] = float(remaining * (track(j).Value / weight));
		}
	}
	FlexResult result;
	result.boxes.resize(items.size());
	const auto x = offsets(widths, padding.x, gap);
	std::vector<float> heights(rowCount, grid.MinRowHeight);
	for (size_t i = 0; i < items.size(); ++i) {
		auto& c = cells[i];
		const auto& s = items[i].sizing;
		auto& box = result.boxes[i];
		box.position.x = x[c.column];
		// A cell's allocated tracks are a hard boundary, even for an oversized minimum.
		const float cellWidth = extent(widths, c.column, c.columns, gap);
		box.size.x = std::min(cellWidth, limit(cellWidth, s.Min.x, s.Max.x));
		const float measured = s.Size.y >= 0 ? s.Size.y : measureHeight ? measureHeight(i, box.size.x) : items[i].intrinsic.y;
		c.height = limit(measured, s.Min.y, s.Max.y);
		if (c.rows == 1) {
			heights[c.row] = std::max(heights[c.row], c.height);
		}
	}
	for (const auto& c : cells) {
		if (c.rows == 1) {
			continue;
		}
		const float extra = std::max(0.f, c.height - extent(heights, c.row, c.rows, rowGap)) / float(c.rows);
		for (size_t j = c.row; j < c.row + c.rows; ++j) {
			heights[j] += extra;
		}
	}
	const auto y = offsets(heights, padding.y, rowGap);
	result.content = { padding.x + extent(widths, 0, count, gap), padding.y };
	for (size_t i = 0; i < items.size(); ++i) {
		const auto& c = cells[i];
		const auto& s = items[i].sizing;
		auto& box = result.boxes[i];
		const float band = extent(heights, c.row, c.rows, rowGap);
		box.position.y = y[c.row];
		box.size.y = limit(band, s.Min.y, s.Max.y);
		result.content.x = std::max(result.content.x, box.position.x + box.size.x);
		result.content.y = std::max(result.content.y, y[c.row] + band);
	}
	result.content += MATH::Vector2f { padding.z, padding.w };
	result.size = { available.x, available.y < 0 ? result.content.y : available.y };
	return result;
}
std::optional<size_t> gridNeighbour(const FlexBox& origin, std::span<const FlexBox> candidates, int dx, int dy) {
	if ((dx == 0) == (dy == 0)) {
		return {};
	}
	const int main = dx ? 0 : 1;
	const int cross = 1 - main;
	const bool forward = dx > 0 || dy > 0;
	std::optional<size_t> selected;
	std::tuple<bool, float, float> best {};
	for (size_t i = 0; i < candidates.size(); ++i) {
		const auto& box = candidates[i];
		const float distance
			= forward ? box.position[main] - origin.position[main] - origin.size[main] : origin.position[main] - box.position[main] - box.size[main];
		if (distance < -.001f || box.size.x <= 0 || box.size.y <= 0) {
			continue;
		}
		const float overlap = std::min(box.position[cross] + box.size[cross], origin.position[cross] + origin.size[cross])
			- std::max(box.position[cross], origin.position[cross]);
		const float offset = std::abs(box.position[cross] - origin.position[cross] + (box.size[cross] - origin.size[cross]) * .5f);
		const auto score = std::tuple { overlap <= 0, distance + std::max(0.f, -overlap), offset };
		if (!selected || score < best) {
			selected = i;
			best = score;
		}
	}
	return selected;
}
}
