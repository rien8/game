#pragma once

// Scalar conventions shared by every module.
//
// Determinism rule (gate G4): anything that feeds state_hash or influences
// branching must be integer or per-mille fixed point. Floats are allowed for
// presentation-only data and for the pre-existing terrain fields.

#include <cstdint>

#include <cstddef>

namespace core {

// World simulation tick: 1 tick == 1 day (plan §0 Q4).
using Tick = int64_t;
using Ticks = uint32_t;

inline constexpr Ticks TICKS_PER_YEAR = 360;
inline constexpr Ticks TICKS_PER_SEASON = TICKS_PER_YEAR / 4;

// Fixed-point multiplier: 1000 == 1.0x. Used for difficulty scaling so that
// debug/release builds stay bit-identical.
using PerMille = int32_t;
inline constexpr PerMille PER_MILLE_ONE = 1000;

[[nodiscard]] constexpr int64_t apply_per_mille(int64_t value, PerMille multiplier) noexcept {
	const int64_t scaled = value * static_cast<int64_t>(multiplier);
	// Round half away from zero, deterministically for negatives too.
	return scaled >= 0 ? (scaled + PER_MILLE_ONE / 2) / PER_MILLE_ONE
					   : -((-scaled + PER_MILLE_ONE / 2) / PER_MILLE_ONE);
}

[[nodiscard]] constexpr int32_t apply_per_mille_32(int32_t value, PerMille multiplier) noexcept {
	return static_cast<int32_t>(apply_per_mille(static_cast<int64_t>(value), multiplier));
}

// Named integer interval (never std::pair, per AGENT.md R3).
struct IntRange {
	int32_t lo = 0;
	int32_t hi = 0;

	[[nodiscard]] constexpr bool contains(int32_t value) const noexcept {
		return value >= lo && value <= hi;
	}
	[[nodiscard]] constexpr int32_t clamp(int32_t value) const noexcept {
		return value < lo ? lo : (value > hi ? hi : value);
	}
	[[nodiscard]] constexpr bool valid() const noexcept { return lo <= hi; }
	[[nodiscard]] constexpr int32_t span() const noexcept { return hi - lo; }
};

// Compile-time-checkable interval of enum indices.
struct IndexRange {
	std::size_t first = 0;
	std::size_t last = 0; // exclusive

	[[nodiscard]] constexpr bool contains(std::size_t index) const noexcept {
		return index >= first && index < last;
	}
	[[nodiscard]] constexpr std::size_t count() const noexcept { return last - first; }
};

} // namespace core
