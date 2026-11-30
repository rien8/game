#pragma once

// Square-grid helpers for the overworld map (plan §0 Q3: world map is square).
// The tactics board uses core::HexPos from base/hex.h instead.

#include <cstddef>
#include <cstdint>
#include <compare>
#include <array>

namespace core {

struct TilePos {
	int32_t x = 0;
	int32_t y = 0;

	constexpr auto operator<=>(const TilePos& other) const noexcept = default;
};

enum class Cardinal : uint8_t {
	North = 0,
	East = 1,
	South = 2,
	West = 3,
	Count = 4,
};

inline constexpr std::array<TilePos, 4> TILE_CARDINALS = {{
	{.x = 0, .y = -1},
	{.x = 1, .y = 0},
	{.x = 0, .y = 1},
	{.x = -1, .y = 0},
}};

inline constexpr std::array<TilePos, 8> TILE_NEIGHBORS8 = {{
	{.x = 0, .y = -1},
	{.x = 1, .y = -1},
	{.x = 1, .y = 0},
	{.x = 1, .y = 1},
	{.x = 0, .y = 1},
	{.x = -1, .y = 1},
	{.x = -1, .y = 0},
	{.x = -1, .y = -1},
}};

[[nodiscard]] constexpr TilePos tile_add(TilePos a, TilePos b) noexcept {
	return TilePos{.x = a.x + b.x, .y = a.y + b.y};
}

[[nodiscard]] constexpr TilePos tile_sub(TilePos a, TilePos b) noexcept {
	return TilePos{.x = a.x - b.x, .y = a.y - b.y};
}

[[nodiscard]] constexpr TilePos tile_scale(TilePos pos, int32_t factor) noexcept {
	return TilePos{.x = pos.x * factor, .y = pos.y * factor};
}

[[nodiscard]] constexpr TilePos tile_cardinal(TilePos pos, Cardinal direction) noexcept {
	return tile_add(pos, TILE_CARDINALS[static_cast<std::size_t>(direction)]);
}

[[nodiscard]] constexpr int32_t tile_manhattan(TilePos a, TilePos b) noexcept {
	const int32_t dx = a.x - b.x;
	const int32_t dy = a.y - b.y;
	return (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
}

[[nodiscard]] constexpr int32_t tile_chebyshev(TilePos a, TilePos b) noexcept {
	const int32_t dx = a.x - b.x;
	const int32_t dy = a.y - b.y;
	const int32_t adx = dx < 0 ? -dx : dx;
	const int32_t ady = dy < 0 ? -dy : dy;
	return adx > ady ? adx : ady;
}

[[nodiscard]] constexpr bool tile_in_bounds(TilePos pos, int32_t width, int32_t height) noexcept {
	return pos.x >= 0 && pos.y >= 0 && pos.x < width && pos.y < height;
}

[[nodiscard]] constexpr uint64_t tile_pack(TilePos pos) noexcept {
	return (static_cast<uint64_t>(static_cast<uint32_t>(pos.x)) << 32) |
		   static_cast<uint64_t>(static_cast<uint32_t>(pos.y));
}

[[nodiscard]] constexpr TilePos tile_unpack(uint64_t key) noexcept {
	return TilePos{
		.x = static_cast<int32_t>(static_cast<uint32_t>(key >> 32)),
		.y = static_cast<int32_t>(static_cast<uint32_t>(key & 0xFFFFFFFFu)),
	};
}

// Visits every tile exactly `radius` (Chebyshev) away from `center`.
template <typename Visitor>
constexpr void tile_ring_visit(TilePos center, int32_t radius, Visitor&& visit) noexcept {
	if (radius <= 0) {
		visit(center);
		return;
	}
	for (int32_t dx = -radius; dx <= radius; ++dx) {
		visit(tile_add(center, TilePos{.x = dx, .y = -radius}));
		visit(tile_add(center, TilePos{.x = dx, .y = radius}));
	}
	for (int32_t dy = -radius + 1; dy <= radius - 1; ++dy) {
		visit(tile_add(center, TilePos{.x = -radius, .y = dy}));
		visit(tile_add(center, TilePos{.x = radius, .y = dy}));
	}
}

// Visits every tile within Chebyshev `radius` inclusive, ring by ring.
template <typename Visitor>
constexpr void tile_square_visit(TilePos center, int32_t radius, Visitor&& visit) noexcept {
	for (int32_t ring = 0; ring <= radius; ++ring) {
		tile_ring_visit(center, ring, visit);
	}
}

// Bresenham line from a to b inclusive. Integer-only, fully deterministic.
template <typename Visitor>
constexpr void tile_line_visit(TilePos a, TilePos b, Visitor&& visit) noexcept {
	int32_t x0 = a.x;
	int32_t y0 = a.y;
	const int32_t x1 = b.x;
	const int32_t y1 = b.y;

	const int32_t dx = x1 > x0 ? (x1 - x0) : (x0 - x1);
	const int32_t dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
	const int32_t step_x = x0 < x1 ? 1 : -1;
	const int32_t step_y = y0 < y1 ? 1 : -1;
	int32_t error = dx + dy;

	for (;;) {
		visit(TilePos{.x = x0, .y = y0});
		if (x0 == x1 && y0 == y1) {
			return;
		}
		const int32_t twice_error = 2 * error;
		if (twice_error >= dy) {
			error += dy;
			x0 += step_x;
		}
		if (twice_error <= dx) {
			error += dx;
			y0 += step_y;
		}
	}
}

} // namespace core
