#pragma once

// Deterministic RNG (gate G4).
//
// Design rules:
//   * No std::random / no std::mt19937: implementation-defined across toolchains.
//   * One independent stream per subsystem so that adding a draw in one system
//     never shifts another system's sequence (plan §2.2 / P1.1 step 2).
//   * Every stream derives from the master seed with a stable mixing function.
//
// This is splitmix64: counter-based, fast, and trivially reproducible.

#include <cstdint>
#include <limits>

namespace core {

enum class RngStream : uint8_t {
	World = 0,   // 全局事件（聚灵/灾异/节气）
	Terrain = 1, // 地图与保底雕刻
	Agent = 2,   // Utility AI 个体决策
	Tribe = 3,   // 聚落生产与总督 AI
	Heaven = 4,  // 天罚判定与落雷
	Tactics = 5, // 战棋结算
	Loot = 6,    // 掉落与锻造
	Count = 7,
};

[[nodiscard]] constexpr uint64_t splitmix64_mix(uint64_t value) noexcept {
	value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
	value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
	return value ^ (value >> 31);
}

// Golden-ratio gamma, the splitmix64 increment.
inline constexpr uint64_t SPLITMIX_GAMMA = 0x9E3779B97F4A7C15ull;

[[nodiscard]] constexpr uint64_t derive_stream_seed(uint64_t master_seed, RngStream stream) noexcept {
	const uint64_t salt = 0x51ED270B5F5C3A7Bull * (static_cast<uint64_t>(stream) + 1ull);
	return splitmix64_mix(master_seed ^ salt);
}

class Rng {
public:
	constexpr Rng() noexcept = default;
	explicit constexpr Rng(uint64_t seed) noexcept : m_state(seed) {}

	[[nodiscard]] static constexpr Rng from_stream(uint64_t master_seed, RngStream stream) noexcept {
		return Rng{derive_stream_seed(master_seed, stream)};
	}

	// Raw 64-bit draw. increments the call counter (used by golden/determinism
	// tests to prove the draw sequence did not change across refactors).
	[[nodiscard]] uint64_t next_u64() noexcept {
		m_state += SPLITMIX_GAMMA;
		++m_calls;
		return splitmix64_mix(m_state);
	}

	[[nodiscard]] uint32_t next_u32() noexcept {
		return static_cast<uint32_t>(next_u64() >> 32);
	}

	// Uniform in [0, bound) using rejection sampling (no modulo bias).
	[[nodiscard]] uint32_t below(uint32_t bound) noexcept {
		if (bound <= 1u) {
			(void)next_u64(); // keep the draw sequence counter monotonic
			return 0u;
		}
		constexpr uint32_t U32_MAX = std::numeric_limits<uint32_t>::max();
		const uint32_t limit = (U32_MAX / bound) * bound;
		for (;;) {
			const uint32_t value = next_u32();
			if (value < limit) {
				return value % bound;
			}
		}
	}

	// Uniform integer in [lo, hi] (inclusive). lo > hi is treated as a swap.
	[[nodiscard]] int32_t range(int32_t lo, int32_t hi) noexcept {
		if (lo > hi) {
			const int32_t swapped = lo;
			lo = hi;
			hi = swapped;
		}
		const uint32_t width = static_cast<uint32_t>(hi - lo) + 1u;
		return lo + static_cast<int32_t>(below(width));
	}

	// Per-mille probability roll (deterministic counterpart of floats).
	[[nodiscard]] bool chance_per_mille(int32_t per_mille) noexcept {
		if (per_mille <= 0) {
			return false;
		}
		if (per_mille >= 1000) {
			return true;
		}
		return below(1000u) < static_cast<uint32_t>(per_mille);
	}

	// Uniform in [0, 1) with 24-bit resolution, for presentation-only math.
	[[nodiscard]] float unit_float() noexcept {
		constexpr float SCALE = 1.0f / 16777216.0f; // 2^24
		const uint32_t bits = static_cast<uint32_t>(next_u64() >> 40);
		return static_cast<float>(bits) * SCALE;
	}

	[[nodiscard]] uint64_t raw_state() const noexcept { return m_state; }
	[[nodiscard]] uint64_t calls() const noexcept { return m_calls; }

private:
	uint64_t m_state = 0;
	uint64_t m_calls = 0;
};

} // namespace core
