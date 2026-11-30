#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

namespace core::world::detail {

struct Rng {
	uint64_t* state = nullptr;

	static constexpr uint64_t splitmix64(uint64_t& x) noexcept {
		uint64_t z = (x += 0x9E3779B97F4A7C15ull);
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
		return z ^ (z >> 31);
	}

	static void seed_state(uint64_t seed, uint64_t (&out)[4]) noexcept {
		uint64_t s = seed == 0 ? 0x243F6A8885A308D3ull : seed;
		out[0] = splitmix64(s);
		out[1] = splitmix64(s);
		out[2] = splitmix64(s);
		out[3] = splitmix64(s);
	}

	[[nodiscard]] uint64_t next_u64() const noexcept {
		const uint64_t result = std::rotl(state[1] * 5ull, 7) * 9ull;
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

	[[nodiscard]] float next_f01() const noexcept {
		return static_cast<float>(next_u32() >> 8) / 16777216.0f;
	}

	[[nodiscard]] float range_f32(float lo, float hi) const noexcept {
		return lo + (hi - lo) * next_f01();
	}

	[[nodiscard]] uint32_t range_u32(uint32_t lo, uint32_t hi) const noexcept {
		if (hi <= lo) {
			return lo;
		}
		return lo + (next_u32() % (hi - lo + 1u));
	}
};

[[nodiscard]] inline uint64_t hash_2d(int32_t ix, int32_t iy, uint64_t seed) noexcept {
	uint64_t h = static_cast<uint64_t>(ix) * 374761393ull
		+ static_cast<uint64_t>(iy) * 668265263ull
		+ seed * 1442695041ull;
	h = (h ^ (h >> 13)) * 1274126177ull;
	return h ^ (h >> 16);
}

[[nodiscard]] inline float hash_f01(int32_t ix, int32_t iy, uint64_t seed) noexcept {
	return static_cast<float>(hash_2d(ix, iy, seed) & 0xFFFFull) / 65535.0f;
}

[[nodiscard]] inline float value_noise_2d(float x, float y, uint64_t seed) noexcept {
	const int32_t ix = static_cast<int32_t>(std::floor(x));
	const int32_t iy = static_cast<int32_t>(std::floor(y));
	const float fx = x - static_cast<float>(ix);
	const float fy = y - static_cast<float>(iy);
	const float ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
	const float uy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);

	const float v00 = hash_f01(ix, iy, seed);
	const float v10 = hash_f01(ix + 1, iy, seed);
	const float v01 = hash_f01(ix, iy + 1, seed);
	const float v11 = hash_f01(ix + 1, iy + 1, seed);

	const float a = v00 + (v10 - v00) * ux;
	const float b = v01 + (v11 - v01) * ux;
	return a + (b - a) * uy;
}

[[nodiscard]] inline float fbm(float x, float y, float base_freq, int octaves, uint64_t seed) noexcept {
	float sum = 0.0f;
	float amp = 1.0f;
	float norm = 0.0f;
	float freq = base_freq;
	for (int i = 0; i < octaves; ++i) {
		sum += amp * value_noise_2d(x * freq, y * freq, seed + static_cast<uint64_t>(i) * 1013ull);
		norm += amp;
		amp *= 0.5f;
		freq *= 2.02f;
	}
	return norm > 0.0f ? (sum / norm) : 0.0f;
}

[[nodiscard]] inline float ridged_fbm(float x, float y, float base_freq, int octaves, uint64_t seed) noexcept {
	float sum = 0.0f;
	float amp = 1.0f;
	float norm = 0.0f;
	float freq = base_freq;
	for (int i = 0; i < octaves; ++i) {
		const float n = value_noise_2d(x * freq, y * freq, seed + static_cast<uint64_t>(i) * 1997ull);
		const float ridge = 1.0f - std::abs(2.0f * n - 1.0f);
		sum += amp * (ridge * ridge);
		norm += amp;
		amp *= 0.52f;
		freq *= 2.05f;
	}
	return norm > 0.0f ? (sum / norm) : 0.0f;
}

[[nodiscard]] inline float domain_warped_ridged(
	float x,
	float y,
	float base_freq,
	float warp_amp,
	uint64_t seed
) noexcept {
	const float wx = (fbm(x, y, base_freq * 0.85f, 3, seed + 4111ull) - 0.5f) * warp_amp;
	const float wy = (fbm(x, y, base_freq * 0.85f, 3, seed + 8231ull) - 0.5f) * warp_amp;
	return ridged_fbm(x + wx, y + wy, base_freq, 4, seed);
}

} // namespace core::world::detail
