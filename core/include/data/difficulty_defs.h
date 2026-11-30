#pragma once

// 难度三档 (plan §0 Q13): 安居 / 标准 / 洪荒.
//
// Scaling rule: difficulty modifies beast strength, production yield and raid
// frequency. Death rules differ only for tactics knockdown and tribulation
// failure; natural deaths (ageing, famine) exist on every difficulty, otherwise
// generational play would not happen at all.

#include "base/fixed_types.h"
#include "data/defs_common.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core::data {

struct DifficultyDef {
	Difficulty id{};
	bool permadeath_tactics{};     // 战棋倒地是否永久死亡
	bool permadeath_tribulation{}; // 渡劫失败是否陨落（否则道基受损）
	PerMille beast_power_mul{};    // 异兽强度倍率，1000 == 1.0x
	PerMille yield_mul{};          // 资源产出倍率
	PerMille raid_freq_mul{};      // 兽袭/敌袭频率倍率
	std::string_view name{};
	std::string_view note{};
};

inline constexpr std::size_t DIFFICULTY_COUNT = static_cast<std::size_t>(Difficulty::Count);

inline constexpr std::array<DifficultyDef, DIFFICULTY_COUNT> DIFFICULTY_DEFS = {{
	{
		.id = Difficulty::Comfort,
		.permadeath_tactics = false,
		.permadeath_tribulation = false,
		.beast_power_mul = 850,
		.yield_mul = 1150,
		.raid_freq_mul = 750,
		.name = "安居",
		.note = "战棋倒地=重伤休养，渡劫失败=道基受损；异兽与兽袭压力显著降低，资源更宽裕",
	},
	{
		.id = Difficulty::Standard,
		.permadeath_tactics = false,
		.permadeath_tribulation = false,
		.beast_power_mul = 1000,
		.yield_mul = 1000,
		.raid_freq_mul = 1000,
		.name = "标准",
		.note = "基准难度；不死于战棋与渡劫，但自然死亡、饥荒与兽袭照常",
	},
	{
		.id = Difficulty::Primordial,
		.permadeath_tactics = true,
		.permadeath_tribulation = true,
		.beast_power_mul = 1300,
		.yield_mul = 850,
		.raid_freq_mul = 1350,
		.name = "洪荒",
		.note = "战棋与渡劫均永久死亡，渡劫失败掉落雷击舍利；异兽更强、产出更紧、兽袭更频",
	},
}};

[[nodiscard]] constexpr const DifficultyDef& difficulty_def(Difficulty difficulty) noexcept {
	return DIFFICULTY_DEFS[static_cast<std::size_t>(difficulty)];
}

[[nodiscard]] consteval bool validate_difficulty_defs() noexcept {
	if (DIFFICULTY_DEFS.size() != DIFFICULTY_COUNT) {
		return false;
	}
	for (std::size_t i = 0; i < DIFFICULTY_DEFS.size(); ++i) {
		if (static_cast<std::size_t>(DIFFICULTY_DEFS[i].id) != i) {
			return false;
		}
		// Multipliers must stay in a sane band so balance work cannot silently
		// produce absurd economies through a typo.
		if (DIFFICULTY_DEFS[i].beast_power_mul < 500 || DIFFICULTY_DEFS[i].beast_power_mul > 2000) {
			return false;
		}
		if (DIFFICULTY_DEFS[i].yield_mul < 500 || DIFFICULTY_DEFS[i].yield_mul > 2000) {
			return false;
		}
		if (DIFFICULTY_DEFS[i].raid_freq_mul < 500 || DIFFICULTY_DEFS[i].raid_freq_mul > 2000) {
			return false;
		}
	}
	// Only Primordial enables permanent death (plan §0 Q13).
	if (DIFFICULTY_DEFS[static_cast<std::size_t>(Difficulty::Comfort)].permadeath_tactics ||
		DIFFICULTY_DEFS[static_cast<std::size_t>(Difficulty::Standard)].permadeath_tactics) {
		return false;
	}
	if (!DIFFICULTY_DEFS[static_cast<std::size_t>(Difficulty::Primordial)].permadeath_tactics ||
		!DIFFICULTY_DEFS[static_cast<std::size_t>(Difficulty::Primordial)].permadeath_tribulation) {
		return false;
	}
	return true;
}

static_assert(validate_difficulty_defs());

} // namespace core::data
