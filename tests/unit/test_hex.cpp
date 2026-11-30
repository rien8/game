// base/hex.h — axial coordinate properties.

#include "base/hex.h"
#include "test_framework.h"

#include <cstdint>

TEST_CASE(hex, distance_basics) {
	const core::HexPos origin{};
	ASSERT_EQ(core::hex_distance(origin, origin), 0);
	for (std::size_t dir = 0; dir < core::HEX_DIRECTION_COUNT; ++dir) {
		ASSERT_EQ(core::hex_distance(origin, core::hex_neighbor(origin, dir)), 1);
	}
	const core::HexPos far{.q = 3, .r = -2};
	ASSERT_EQ(core::hex_distance(origin, far), 3);
	ASSERT_EQ(core::hex_distance(far, origin), 3);
}

TEST_CASE(hex, neighbors_are_six_distinct_adjacent_hexes) {
	const core::HexPos center{.q = 4, .r = -2};
	const auto neighbors = core::hex_neighbors(center);
	for (std::size_t i = 0; i < neighbors.size(); ++i) {
		ASSERT_EQ(core::hex_distance(center, neighbors[i]), 1);
		for (std::size_t j = i + 1; j < neighbors.size(); ++j) {
			ASSERT_NE(neighbors[i], neighbors[j]);
		}
	}
}

TEST_CASE(hex, offset_roundtrip_including_negative_rows) {
	for (int32_t row = -25; row <= 25; ++row) {
		for (int32_t col = -25; col <= 25; ++col) {
			const core::HexPos axial = core::hex_from_offset(col, row);
			ASSERT_EQ(core::hex_offset_col(axial), col);
			ASSERT_EQ(core::hex_offset_row(axial), row);
			ASSERT_EQ(axial.q + axial.r + axial.s(), 0);
		}
	}
}

TEST_CASE(hex, ring_visit_walks_exactly_radius_steps) {
	const core::HexPos center{.q = -2, .r = 3};
	for (int32_t radius = 1; radius <= 4; ++radius) {
		int32_t visited = 0;
		bool all_on_ring = true;
		core::hex_ring_visit(center, radius, [&](core::HexPos pos) {
			++visited;
			if (core::hex_distance(center, pos) != radius) {
				all_on_ring = false;
			}
		});
		ASSERT_EQ(visited, radius * 6);
		ASSERT_TRUE(all_on_ring);
	}
}

TEST_CASE(hex, spiral_visit_count_is_centered_hex_number) {
	const core::HexPos center{.q = 1, .r = 1};
	for (int32_t radius = 0; radius <= 3; ++radius) {
		int32_t visited = 0;
		core::hex_spiral_visit(center, radius, [&](core::HexPos) { ++visited; });
		ASSERT_EQ(visited, 1 + 3 * radius * (radius + 1));
	}
}

TEST_CASE(hex, line_visit_hits_both_endpoints_and_steps_adjacently) {
	const core::HexPos from{.q = -3, .r = 1};
	const core::HexPos to{.q = 4, .r = -2};
	const int32_t expected_steps = core::hex_distance(from, to);

	core::HexPos previous{};
	int32_t visited = 0;
	bool first_ok = false;
	bool adjacent_ok = true;
	core::hex_line_visit(from, to, [&](core::HexPos pos) {
		if (visited == 0) {
			first_ok = pos == from;
		} else if (core::hex_distance(previous, pos) != 1) {
			adjacent_ok = false;
		}
		previous = pos;
		++visited;
	});

	ASSERT_TRUE(first_ok);
	ASSERT_TRUE(adjacent_ok);
	ASSERT_EQ(visited, expected_steps + 1);
	ASSERT_TRUE(previous == to);
}

TEST_CASE(hex, direction_towards_finds_adjacent_step) {
	const core::HexPos center{.q = 5, .r = -3};
	for (std::size_t dir = 0; dir < core::HEX_DIRECTION_COUNT; ++dir) {
		const core::HexPos neighbor = core::hex_neighbor(center, dir);
		ASSERT_EQ(core::hex_direction_towards(center, neighbor), dir);
	}
	ASSERT_EQ(core::hex_direction_towards(center, core::HexPos{.q = 9, .r = 9}), core::HEX_DIRECTION_COUNT);
}

TEST_CASE(hex, pack_roundtrip) {
	const core::HexPos samples[] = {
		{.q = 0, .r = 0},
		{.q = -64, .r = 127},
		{.q = 200, .r = -300},
	};
	for (const core::HexPos& pos : samples) {
		ASSERT_TRUE(core::hex_unpack(core::hex_pack(pos)) == pos);
	}
}
