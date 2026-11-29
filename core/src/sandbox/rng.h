#pragma once

#include <bit>
#include <cstdint>

namespace core::detail {

struct Rng {
	uint64_t* state = nullptr;

	static constexpr uint64_t splitmix64(uint64_t& x) noexcept {
		uint64_t z = (x += 0x9E3779B97F4A7C15ull);
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
		return z ^ (z >> 31);
	}

	static void seed_state(uint64_t seed, uint64_t out[4]) noexcept {
		uint64_t s = seed == 0 ? 0x243F6A8885A308D3ull : seed;
		out[0] = splitmix64(s);
		out[1] = splitmix64(s);
		out[2] = splitmix64(s);
		out[3] = splitmix64(s);
	}

	[[nodiscard]] uint64_t next_u64() const noexcept {
		const uint64_t result = std::rotl(state[1] * 5, 7) * 9;
		const uint64_t t = state[1] << 17;
		state[2] ^= state[0];
		state[3] ^= state[1];
		state[1] ^= state[2];
		state[0] ^= state[3];
		state[2] ^= t;
		state[3] = std::rotl(state[3], 45);
		return result;
	}

	[[nodiscard]] uint32_t next_u32() const noexcept {
		return static_cast<uint32_t>(next_u64() >> 32);
	}

	// [0.0f, 1.0f)
	[[nodiscard]] float next_f01() const noexcept {
		return static_cast<float>(next_u64() >> 40) * (1.0f / 16777216.0f);
	}

	// [lo, hi] inclusive
	[[nodiscard]] uint32_t range_u32(uint32_t lo, uint32_t hi) const noexcept {
		if (lo >= hi) {
			return lo;
		}
		const uint32_t span = hi - lo + 1u;
		return lo + (next_u32() % span);
	}

	[[nodiscard]] float range_f32(float lo, float hi) const noexcept {
		return lo + (hi - lo) * next_f01();
	}

	[[nodiscard]] bool chance(float p) const noexcept {
		return next_f01() < p;
	}
};

} // namespace core::detail
