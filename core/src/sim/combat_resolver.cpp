// Phase 1 abstract combat resolver (plan §2.6 / P2.8 will replace it).
//
// Deterministic integer math only: the result feeds state_hash, so no floats are
// allowed in any branch.

#include "sim/combat_resolver.h"

#include "base/rng.h"

#include <algorithm>
#include <cstdint>

namespace core::sim {

namespace {

// Attack/defence ratio in per-mille; 1000 == even fight.
[[nodiscard]] int32_t power_ratio_per_mille(int32_t party_total, int32_t enemy_total) noexcept {
	if (enemy_total <= 0) {
		return 3000;
	}
	const int64_t ratio = (static_cast<int64_t>(party_total) * 1000) / enemy_total;
	return static_cast<int32_t>(std::clamp<int64_t>(ratio, 1, 5000));
}

// Casualties scale with how badly the party lost; scale and difficulty add pressure.
[[nodiscard]] uint8_t casualty_count(int32_t ratio, uint8_t party_count, CombatScale scale, PerMille difficulty) noexcept {
	if (party_count == 0) {
		return 0;
	}
	// deficit_per_mille: 0 when crushing, 1000 when evenly matched, up to 3000 when losing badly.
	const int32_t deficit = std::clamp(1000 - ratio, -1000, 2000);
	int32_t base = (deficit * static_cast<int32_t>(party_count)) / 2000;
	base = static_cast<int32_t>((static_cast<int64_t>(base) * difficulty) / 1000);
	switch (scale) {
		case CombatScale::Skirmish: break;
		case CombatScale::Hunt: base += 1; break;
		case CombatScale::Siege: base += 2; break;
		default: break;
	}
	base = std::clamp(base, 0, static_cast<int32_t>(party_count));
	return static_cast<uint8_t>(base);
}

} // namespace

AbstractCombatResult resolve_abstract_combat(const AbstractCombatInput& input) noexcept {
	AbstractCombatResult result{};
	const uint8_t party_count = std::min<uint8_t>(input.party_count, static_cast<uint8_t>(input.party_power.size()));

	int32_t party_total = 0;
	for (uint8_t index = 0; index < party_count; ++index) {
		party_total += std::max<int32_t>(input.party_power[index], 0);
	}
	result.party_power_total = party_total;
	result.enemy_power = input.enemy_power;

	// Difficulty scales the enemy, never the party.
	const int64_t enemy_scaled_64 =
		(static_cast<int64_t>(std::max<int32_t>(input.enemy_power, 1)) * input.difficulty_mul) / 1000;
	const int32_t enemy_scaled = static_cast<int32_t>(std::clamp<int64_t>(enemy_scaled_64, 1, 2'000'000'000));
	const int32_t ratio = power_ratio_per_mille(party_total, enemy_scaled);

	core::Rng rng = core::Rng::from_stream(input.seed ^ 0xC0BA7ull, core::RngStream::Tactics);
	// +-8% deterministic battle variance (per-mille swing), then re-evaluate.
	const int32_t swing = rng.range(-80, 80);
	const int32_t decisive_ratio = ratio + (ratio * swing) / 1000;

	result.player_won = decisive_ratio >= 1000;

	const uint8_t casualties = casualty_count(decisive_ratio, party_count, input.scale, input.difficulty_mul);
	result.party_casualties = casualties;

	// Casualty slots: spread deterministically from the tail so low-index members
	// (usually the chief / veterans) are hit last.
	uint8_t assigned = 0;
	for (uint8_t index = 0; index < party_count && assigned < casualties; ++index) {
		const uint8_t member = static_cast<uint8_t>(party_count - 1 - index);
		AbstractCasualty& casualty = result.casualties[assigned];
		casualty.member_index = member;
		// Dying only happens on 洪荒 (permadeath) or in a rout; the rule itself is
		// applied by WorldSim (plan §0 Q13), the resolver only marks severity.
		casualty.died = false;
		casualty.injury_days = static_cast<uint16_t>(3 + rng.below(10));
		++assigned;
	}

	if (result.player_won) {
		const int32_t enemy_scale = input.scale == CombatScale::Siege ? 1 : (input.scale == CombatScale::Hunt ? 2 : 3);
		result.enemy_casualties = static_cast<uint8_t>(std::clamp<int32_t>(enemy_scaled / (party_total + 1), 1, enemy_scale));
		const uint32_t loot_per_kill = input.scale == CombatScale::Siege ? 3u : 1u;
		result.loot_units = loot_per_kill * result.enemy_casualties;
		// Losing a chunk of HP even when winning: ratio-dependent.
		const int32_t health_loss = std::clamp(400 - ratio / 8, 60, 400);
		result.party_health_per_mille = static_cast<PerMille>(1000 - health_loss);
	} else {
		result.enemy_casualties = static_cast<uint8_t>(rng.below(2));
		result.loot_units = 0;
		result.party_health_per_mille = static_cast<PerMille>(std::clamp(1000 - decisive_ratio / 2, 80, 500));
	}
	return result;
}

} // namespace core::sim
