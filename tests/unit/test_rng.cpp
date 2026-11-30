// base/rng.h — determinism and distribution-bound properties (gate G4 seed).

#include "base/rng.h"
#include "test_framework.h"

#include <array>
#include <cstdint>

TEST_CASE(rng, same_seed_same_sequence) {
	core::Rng first{1234567ull};
	core::Rng second{1234567ull};
	for (int i = 0; i < 128; ++i) {
		ASSERT_EQ(first.next_u64(), second.next_u64());
	}
	ASSERT_EQ(first.calls(), second.calls());
	ASSERT_EQ(first.calls(), 128u);
}

TEST_CASE(rng, different_seeds_diverge) {
	core::Rng first{1ull};
	core::Rng second{2ull};
	uint32_t differences = 0;
	for (int i = 0; i < 64; ++i) {
		if (first.next_u64() != second.next_u64()) {
			++differences;
		}
	}
	ASSERT_EQ(differences, 64u);
}

TEST_CASE(rng, streams_are_independent) {
	constexpr uint64_t MASTER = 0xC0FFEEull;
	core::Rng terrain_a = core::Rng::from_stream(MASTER, core::RngStream::Terrain);
	core::Rng terrain_b = core::Rng::from_stream(MASTER, core::RngStream::Terrain);

	// Drain stream Agent between the two terrain draws of the first Rng.
	core::Rng agent = core::Rng::from_stream(MASTER, core::RngStream::Agent);
	for (int i = 0; i < 37; ++i) {
		(void)agent.next_u64();
	}

	for (int i = 0; i < 32; ++i) {
		ASSERT_EQ(terrain_a.next_u64(), terrain_b.next_u64());
	}
}

TEST_CASE(rng, streams_have_distinct_seeds) {
	std::array<uint64_t, static_cast<std::size_t>(core::RngStream::Count)> seeds{};
	for (std::size_t i = 0; i < seeds.size(); ++i) {
		seeds[i] = core::derive_stream_seed(42ull, static_cast<core::RngStream>(i));
	}
	for (std::size_t i = 0; i < seeds.size(); ++i) {
		for (std::size_t j = i + 1; j < seeds.size(); ++j) {
			ASSERT_NE(seeds[i], seeds[j]);
		}
	}
}

TEST_CASE(rng, below_stays_in_range) {
	core::Rng rng{999ull};
	const std::array<uint32_t, 6> bounds{1u, 2u, 3u, 7u, 100u, 1000u};
	for (uint32_t bound : bounds) {
		for (int i = 0; i < 500; ++i) {
			ASSERT_TRUE(rng.below(bound) < bound);
		}
	}
}

TEST_CASE(rng, range_is_inclusive) {
	core::Rng rng{7ull};
	for (int i = 0; i < 1000; ++i) {
		const int32_t value = rng.range(-3, 4);
		ASSERT_TRUE(value >= -3 && value <= 4);
	}
	for (int i = 0; i < 100; ++i) {
		ASSERT_EQ(rng.range(5, 5), 5);
	}
}

TEST_CASE(rng, chance_per_mille_extremes) {
	core::Rng rng{31337ull};
	for (int i = 0; i < 100; ++i) {
		ASSERT_FALSE(rng.chance_per_mille(0));
		ASSERT_TRUE(rng.chance_per_mille(1000));
		ASSERT_TRUE(rng.chance_per_mille(1200));
	}
}

TEST_CASE(rng, unit_float_in_unit_interval) {
	core::Rng rng{5150ull};
	for (int i = 0; i < 2000; ++i) {
		const float value = rng.unit_float();
		ASSERT_TRUE(value >= 0.0f && value < 1.0f);
	}
}

TEST_CASE(rng, chance_is_roughly_fair) {
	core::Rng rng{2024ull};
	uint32_t hits = 0;
	constexpr uint32_t TRIALS = 20000;
	for (uint32_t i = 0; i < TRIALS; ++i) {
		if (rng.chance_per_mille(250)) {
			++hits;
		}
	}
	// 25% of 20000 == 5000; allow a generous +-10% band.
	ASSERT_TRUE(hits > 4500u && hits < 5500u);
}
