#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace core::detail {

inline constexpr int32_t GRID_CELL_SHIFT = 2; // 4x4 tiles per spatial cell
inline constexpr int32_t GRID_CELL_SIZE = 1 << GRID_CELL_SHIFT;

struct SpatialGridView {
	uint32_t grid_w = 0;
	uint32_t grid_h = 0;
	std::span<const int32_t> head;
	std::span<const int32_t> next;

	template <typename Fn>
	void query_radius(float cx, float cy, float radius, Fn&& fn) const noexcept {
		if (grid_w == 0 || grid_h == 0) {
			return;
		}
		const int32_t min_x = std::max(0, static_cast<int32_t>(cx - radius) >> GRID_CELL_SHIFT);
		const int32_t max_x = std::min(static_cast<int32_t>(grid_w) - 1, static_cast<int32_t>(cx + radius) >> GRID_CELL_SHIFT);
		const int32_t min_y = std::max(0, static_cast<int32_t>(cy - radius) >> GRID_CELL_SHIFT);
		const int32_t max_y = std::min(static_cast<int32_t>(grid_h) - 1, static_cast<int32_t>(cy + radius) >> GRID_CELL_SHIFT);

		for (int32_t y = min_y; y <= max_y; ++y) {
			const size_t row_base = static_cast<size_t>(y) * grid_w;
			for (int32_t x = min_x; x <= max_x; ++x) {
				int32_t idx = head[row_base + static_cast<size_t>(x)];
				while (idx >= 0) {
					if (!fn(static_cast<uint32_t>(idx))) {
						return;
					}
					idx = next[static_cast<size_t>(idx)];
				}
			}
		}
	}
};

inline void build_grid(
	uint32_t width,
	uint32_t height,
	std::vector<int32_t>& head,
	std::vector<int32_t>& next,
	auto const& entities
) noexcept {
	const uint32_t gw = (width + GRID_CELL_SIZE - 1u) >> GRID_CELL_SHIFT;
	const uint32_t gh = (height + GRID_CELL_SIZE - 1u) >> GRID_CELL_SHIFT;
	const size_t cell_count = static_cast<size_t>(gw) * gh;
	head.assign(cell_count, -1);
	next.assign(entities.size(), -1);

	for (size_t i = 0; i < entities.size(); ++i) {
		const auto& e = entities[i];
		if (!e.alive) {
			continue;
		}
		const int32_t gx = std::clamp(static_cast<int32_t>(e.x) >> GRID_CELL_SHIFT, 0, static_cast<int32_t>(gw) - 1);
		const int32_t gy = std::clamp(static_cast<int32_t>(e.y) >> GRID_CELL_SHIFT, 0, static_cast<int32_t>(gh) - 1);
		const size_t cell = static_cast<size_t>(gy) * gw + static_cast<size_t>(gx);
		next[i] = head[cell];
		head[cell] = static_cast<int32_t>(i);
	}
}

} // namespace core::detail
