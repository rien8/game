#pragma once

// 渲染/桥接快照 (plan §4 Phase 3: 渲染缓冲用 PackedArray / SoA).
//
// The snapshot is a flat, allocation-stable description of the world. The GDExtension
// bridge copies these vectors straight into PackedArrays; the CLI uses it for reports
// and state_hash cross-checks. Field order is part of the contract.

#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/hash.h"
#include "base/ids.h"
#include "data/defs_common.h"

#include <array>
#include <cstdint>
#include <vector>

namespace core::sim {

enum class HumanSnapshotState : uint8_t {
	Healthy = 0,
	Injured = 1,
	Wounded = 2,
	Incapacitated = 3,
	Dead = 4,
	Count = 5,
};

struct Snapshot {
	Tick tick = 0;
	uint32_t width = 0;
	uint32_t height = 0;

	// --- terrain (per tile, row-major) ---
	std::vector<uint8_t> biome{};
	std::vector<uint8_t> surface_flags{};
	std::vector<uint8_t> domain{};
	std::vector<float> qi{};
	std::vector<float> blight{};

	// --- humans (SoA) ---
	std::vector<uint32_t> human_id{};
	std::vector<uint32_t> human_tribe{};
	std::vector<uint32_t> human_settlement{};
	std::vector<int32_t> human_x{};
	std::vector<int32_t> human_y{};
	std::vector<int32_t> human_hp{};
	std::vector<int32_t> human_hp_max{};
	std::vector<uint8_t> human_state{};
	std::vector<uint8_t> human_age{};

	// --- beasts (SoA) ---
	std::vector<uint32_t> beast_id{};
	std::vector<int32_t> beast_x{};
	std::vector<int32_t> beast_y{};
	std::vector<int32_t> beast_hp{};
	std::vector<int32_t> beast_hp_max{};
	std::vector<uint8_t> beast_species{};

	// --- settlements (SoA) ---
	std::vector<uint32_t> settlement_id{};
	std::vector<uint32_t> settlement_tribe{};
	std::vector<int32_t> settlement_x{};
	std::vector<int32_t> settlement_y{};
	std::vector<uint16_t> settlement_population{};
	std::vector<uint8_t> settlement_radius{};

	// --- tribes (SoA) ---
	std::vector<uint32_t> tribe_id{};
	std::vector<uint64_t> tribe_tech_mask{};
	std::vector<float> tribe_prestige{};
	std::vector<uint8_t> tribe_relation{};

	[[nodiscard]] std::size_t tile_count() const noexcept {
		return static_cast<std::size_t>(width) * height;
	}
	[[nodiscard]] bool consistent() const noexcept {
		return biome.size() == tile_count() && domain.size() == tile_count() &&
			   human_id.size() == human_hp.size() && beast_id.size() == beast_hp.size() &&
			   settlement_id.size() == settlement_population.size() &&
			   tribe_id.size() == tribe_tech_mask.size();
	}
};

// Stable hash of a snapshot: used by the bridge/CLI to prove that stepping the
// same seed + commands produces identical observable state (A6).
[[nodiscard]] inline uint64_t snapshot_hash(const Snapshot& snapshot) noexcept {
	StableHash hasher;
	hasher.u64(static_cast<uint64_t>(snapshot.tick));
	hasher.u32(snapshot.width);
	hasher.u32(snapshot.height);

	hasher.u64(snapshot.biome.size());
	for (const uint8_t value : snapshot.biome) {
		hasher.u8(value);
	}
	for (const uint8_t value : snapshot.surface_flags) {
		hasher.u8(value);
	}
	for (const uint8_t value : snapshot.domain) {
		hasher.u8(value);
	}
	for (const float value : snapshot.qi) {
		hasher.float_bits(value);
	}
	for (const float value : snapshot.blight) {
		hasher.float_bits(value);
	}

	hasher.u64(snapshot.human_id.size());
	for (std::size_t index = 0; index < snapshot.human_id.size(); ++index) {
		hasher.u32(snapshot.human_id[index]);
		hasher.u32(snapshot.human_tribe[index]);
		hasher.i32(snapshot.human_x[index]);
		hasher.i32(snapshot.human_y[index]);
		hasher.i32(snapshot.human_hp[index]);
		hasher.u8(snapshot.human_state[index]);
	}

	hasher.u64(snapshot.beast_id.size());
	for (std::size_t index = 0; index < snapshot.beast_id.size(); ++index) {
		hasher.u32(snapshot.beast_id[index]);
		hasher.i32(snapshot.beast_x[index]);
		hasher.i32(snapshot.beast_y[index]);
		hasher.i32(snapshot.beast_hp[index]);
		hasher.u8(snapshot.beast_species[index]);
	}

	hasher.u64(snapshot.settlement_id.size());
	for (std::size_t index = 0; index < snapshot.settlement_id.size(); ++index) {
		hasher.u32(snapshot.settlement_id[index]);
		hasher.i32(snapshot.settlement_x[index]);
		hasher.i32(snapshot.settlement_y[index]);
		hasher.u16(snapshot.settlement_population[index]);
		hasher.u8(snapshot.settlement_radius[index]);
	}

	hasher.u64(snapshot.tribe_id.size());
	for (std::size_t index = 0; index < snapshot.tribe_id.size(); ++index) {
		hasher.u32(snapshot.tribe_id[index]);
		hasher.u64(snapshot.tribe_tech_mask[index]);
		hasher.u8(snapshot.tribe_relation[index]);
	}
	return hasher.digest();
}

} // namespace core::sim
