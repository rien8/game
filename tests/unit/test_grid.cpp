// base/grid.h — square-grid properties for the overworld map.

#include "base/grid.h"
#include "test_framework.h"

#include <cstdint>

TEST_CASE(grid, metrics_are_symmetric_and_non_negative) {
	const core::TilePos a{.x = 2, .y = -5};
	const core::TilePos b{.x = -7, .y = 3};
	ASSERT_EQ(core::tile_manhattan(a, b), core::tile_manhattan(b, a));
	ASSERT_EQ(core::tile_chebyshev(a, b), core::tile_chebyshev(b, a));
	ASSERT_EQ(core::tile_manhattan(a, b), 9 + 8);
	ASSERT_EQ(core::tile_chebyshev(a, b), 9);
	ASSERT_EQ(core::tile_manhattan(a, a), 0);
}

TEST_CASE(grid, bounds_are_half_open) {
	ASSERT_TRUE(core::tile_in_bounds(core::TilePos{.x = 0, .y = 0}, 128, 96));
	ASSERT_TRUE(core::tile_in_bounds(core::TilePos{.x = 127, .y = 95}, 128, 96));
	ASSERT_FALSE(core::tile_in_bounds(core::TilePos{.x = 128, .y = 0}, 128, 96));
	ASSERT_FALSE(core::tile_in_bounds(core::TilePos{.x = 0, .y = -1}, 128, 96));
}

TEST_CASE(grid, ring_visit_has_expected_size_and_radius) {
	const core::TilePos center{.x = 10, .y = 10};
	for (int32_t radius = 1; radius <= 4; ++radius) {
		int32_t visited = 0;
		bool all_on_ring = true;
		core::tile_ring_visit(center, radius, [&](core::TilePos pos) {
			++visited;
			if (core::tile_chebyshev(center, pos) != radius) {
				all_on_ring = false;
			}
		});
		ASSERT_EQ(visited, 8 * radius);
		ASSERT_TRUE(all_on_ring);
	}
}

TEST_CASE(grid, square_visit_covers_full_window) {
	const core::TilePos center{.x = -3, .y = 6};
	for (int32_t radius = 0; radius <= 3; ++radius) {
		int32_t visited = 0;
		bool all_inside = true;
		core::tile_square_visit(center, radius, [&](core::TilePos pos) {
			++visited;
			if (core::tile_chebyshev(center, pos) > radius) {
				all_inside = false;
			}
		});
		ASSERT_EQ(visited, (2 * radius + 1) * (2 * radius + 1));
		ASSERT_TRUE(all_inside);
	}
}

TEST_CASE(grid, line_visit_is_contiguous_and_hits_endpoints) {
	const core::TilePos from{.x = 0, .y = 0};
	const core::TilePos to{.x = 7, .y = 4};

	core::TilePos previous{};
	int32_t visited = 0;
	bool first_ok = false;
	bool steps_adjacent = true;
	core::tile_line_visit(from, to, [&](core::TilePos pos) {
		if (visited == 0) {
			first_ok = pos == from;
		} else if (core::tile_chebyshev(previous, pos) != 1) {
			steps_adjacent = false;
		}
		previous = pos;
		++visited;
	});

	ASSERT_TRUE(first_ok);
	ASSERT_TRUE(steps_adjacent);
	ASSERT_TRUE(previous == to);
	ASSERT_EQ(visited, 8); // max(dx, dy) + 1
}

TEST_CASE(grid, line_visit_handles_degenerate_and_reversed_cases) {
	int32_t single = 0;
	core::tile_line_visit(core::TilePos{.x = 3, .y = 3}, core::TilePos{.x = 3, .y = 3}, [&](core::TilePos) {
		++single;
	});
	ASSERT_EQ(single, 1);

	core::TilePos last{};
	int32_t visited = 0;
	core::tile_line_visit(core::TilePos{.x = 5, .y = 5}, core::TilePos{.x = 0, .y = 2}, [&](core::TilePos pos) {
		last = pos;
		++visited;
	});
	ASSERT_TRUE(last == (core::TilePos{.x = 0, .y = 2}));
	ASSERT_EQ(visited, 6);
}

TEST_CASE(grid, pack_roundtrip) {
	const core::TilePos samples[] = {
		{.x = 0, .y = 0},
		{.x = -1, .y = 1},
		{.x = 191, .y = 191},
	};
	for (const core::TilePos& pos : samples) {
		ASSERT_TRUE(core::tile_unpack(core::tile_pack(pos)) == pos);
	}
}
