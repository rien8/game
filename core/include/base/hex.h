#pragma once

// Axial hexagon coordinates for the tactics board (plan §2.4).
//
// Storage: axial (q, r) with the implicit third axis s = -q - r.
// Board arrays use "odd-r offset" coordinates (row-major, pointy-top), which
// keeps rectilinear loops cheap while hex math stays axial.

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>

namespace core {

struct HexPos {
	int32_t q = 0;
	int32_t r = 0;

	[[nodiscard]] constexpr int32_t s() const noexcept { return -q - r; }
	constexpr auto operator<=>(const HexPos& other) const noexcept = default;
};

inline constexpr std::size_t HEX_DIRECTION_COUNT = 6;

// Order matters for board rendering and AI: E, NE, NW, W, SW, SE (pointy-top).
inline constexpr std::array<HexPos, HEX_DIRECTION_COUNT> HEX_DIRECTIONS = {{
	{.q = 1, .r = 0},
	{.q = 1, .r = -1},
	{.q = 0, .r = -1},
	{.q = -1, .r = 0},
	{.q = -1, .r = 1},
	{.q = 0, .r = 1},
}};

[[nodiscard]] constexpr HexPos hex_add(HexPos a, HexPos b) noexcept {
	return HexPos{.q = a.q + b.q, .r = a.r + b.r};
}

[[nodiscard]] constexpr HexPos hex_sub(HexPos a, HexPos b) noexcept {
	return HexPos{.q = a.q - b.q, .r = a.r - b.r};
}

[[nodiscard]] constexpr HexPos hex_scale(HexPos pos, int32_t factor) noexcept {
	return HexPos{.q = pos.q * factor, .r = pos.r * factor};
}

[[nodiscard]] constexpr HexPos hex_neighbor(HexPos pos, std::size_t direction) noexcept {
	return hex_add(pos, HEX_DIRECTIONS[direction % HEX_DIRECTION_COUNT]);
}

[[nodiscard]] constexpr std::array<HexPos, HEX_DIRECTION_COUNT> hex_neighbors(HexPos pos) noexcept {
	return {{
		hex_neighbor(pos, 0),
		hex_neighbor(pos, 1),
		hex_neighbor(pos, 2),
		hex_neighbor(pos, 3),
		hex_neighbor(pos, 4),
		hex_neighbor(pos, 5),
	}};
}

[[nodiscard]] constexpr int32_t hex_distance(HexPos a, HexPos b) noexcept {
	const int32_t dq = a.q - b.q;
	const int32_t dr = a.r - b.r;
	const int32_t ds = a.s() - b.s();
	const int32_t sum = (dq < 0 ? -dq : dq) + (dr < 0 ? -dr : dr) + (ds < 0 ? -ds : ds);
	return sum / 2;
}

// Index of the direction that steps from `from` towards adjacent `to`,
// or HEX_DIRECTION_COUNT when the two hexes are not adjacent.
[[nodiscard]] constexpr std::size_t hex_direction_towards(HexPos from, HexPos to) noexcept {
	for (std::size_t i = 0; i < HEX_DIRECTION_COUNT; ++i) {
		if (hex_add(from, HEX_DIRECTIONS[i]) == to) {
			return i;
		}
	}
	return HEX_DIRECTION_COUNT;
}

// --- odd-r offset <-> axial -------------------------------------------------

[[nodiscard]] constexpr HexPos hex_from_offset(int32_t col, int32_t row) noexcept {
	// (row - (row & 1)) / 2 uses truncating division; the & 1 makes it correct
	// for negative rows too (two's complement: -1 & 1 == 1).
	return HexPos{.q = col - (row - (row & 1)) / 2, .r = row};
}

[[nodiscard]] constexpr int32_t hex_offset_col(HexPos pos) noexcept {
	return pos.q + (pos.r - (pos.r & 1)) / 2;
}

[[nodiscard]] constexpr int32_t hex_offset_row(HexPos pos) noexcept { return pos.r; }

// Packed key for hashing / membership checks without hashing three fields.
[[nodiscard]] constexpr uint32_t hex_pack(HexPos pos) noexcept {
	return (static_cast<uint32_t>(pos.q + 32768) << 16) | static_cast<uint32_t>(pos.r + 32768);
}

[[nodiscard]] constexpr HexPos hex_unpack(uint32_t key) noexcept {
	return HexPos{
		.q = static_cast<int32_t>(key >> 16) - 32768,
		.r = static_cast<int32_t>(key & 0xFFFFu) - 32768,
	};
}

// --- iteration helpers ------------------------------------------------------

// Visits every hex exactly `radius` steps away from `center` (ring order).
template <typename Visitor>
constexpr void hex_ring_visit(HexPos center, int32_t radius, Visitor&& visit) noexcept {
	if (radius <= 0) {
		visit(center);
		return;
	}
	HexPos cursor = hex_add(center, hex_scale(HEX_DIRECTIONS[4], radius));
	for (std::size_t side = 0; side < HEX_DIRECTION_COUNT; ++side) {
		for (int32_t step = 0; step < radius; ++step) {
			visit(cursor);
			cursor = hex_neighbor(cursor, side);
		}
	}
}

// Visits every hex within `radius` (Chebyshev-ish hex metric), ring by ring.
template <typename Visitor>
constexpr void hex_spiral_visit(HexPos center, int32_t radius, Visitor&& visit) noexcept {
	for (int32_t ring = 0; ring <= radius; ++ring) {
		hex_ring_visit(center, ring, visit);
	}
}

// Note on determinism: the interpolation below uses `double`, matching the
// reference pointy-top algorithm. Lines are used for line-of-sight / preview
// only, never for state_hash. Terrain-level simulation uses integer paths.
[[nodiscard]] inline HexPos hex_round_fractional(double q, double r) noexcept {
	const double s = -q - r;
	double rq = static_cast<double>(static_cast<int64_t>(q >= 0.0 ? q + 0.5 : q - 0.5));
	double rr = static_cast<double>(static_cast<int64_t>(r >= 0.0 ? r + 0.5 : r - 0.5));
	double rs = static_cast<double>(static_cast<int64_t>(s >= 0.0 ? s + 0.5 : s - 0.5));

	const double dq = q > rq ? q - rq : rq - q;
	const double dr = r > rr ? r - rr : rr - r;
	const double ds = s > rs ? s - rs : rs - s;

	if (dq > dr && dq > ds) {
		rq = -rr - rs;
	} else if (dr > ds) {
		rr = -rq - rs;
	}
	return HexPos{.q = static_cast<int32_t>(rq), .r = static_cast<int32_t>(rr)};
}

// Visits the hexes on the straight line a -> b inclusive (b may equal a).
template <typename Visitor>
inline void hex_line_visit(HexPos a, HexPos b, Visitor&& visit) {
	const int32_t steps = hex_distance(a, b);
	if (steps == 0) {
		visit(a);
		return;
	}
	const double inv = 1.0 / static_cast<double>(steps);
	for (int32_t i = 0; i <= steps; ++i) {
		const double t = static_cast<double>(i) * inv;
		const double q = static_cast<double>(a.q) + (static_cast<double>(b.q - a.q) * t);
		const double r = static_cast<double>(a.r) + (static_cast<double>(b.r - a.r) * t);
		visit(hex_round_fractional(q, r));
	}
}

} // namespace core
