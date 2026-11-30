// 妖王多部位实现 (P2.5)：部位生成 / 独立血条 / 断裂禁飞 / 独立时间轴。

#include "tactics/boss_part.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "base/rng.h"
#include "data/skill_defs.h"
#include "tactics/battle_types.h"

namespace core::tactics {

namespace {

// 异兽部位战技池：固定表 + (部位, 槽位) 确定性指派，保证 8 部位 × 3 槽位不重号。
// 主题化部位技能表属于 data 层缺口（Q16 同类），P2.6/P2.7 需要时只换这张池表。
constexpr std::array<core::data::Skill, 24> PART_SKILL_POOL = {{
	core::data::Skill::NineHeadBite,
	core::data::Skill::TerrorRoar,
	core::data::Skill::GaleRend,
	core::data::Skill::ThunderDrum,
	core::data::Skill::LavaSurge,
	core::data::Skill::EarthBurst,
	core::data::Skill::PoisonMist,
	core::data::Skill::FangFlurry,
	core::data::Skill::FireCrow,
	core::data::Skill::TidalSweep,
	core::data::Skill::DevourShield,
	core::data::Skill::BoneSplit,
	core::data::Skill::FiveTailFrenzy,
	core::data::Skill::FoxFireCharm,
	core::data::Skill::SkyFire,
	core::data::Skill::RamQuake,
	core::data::Skill::Backstab,
	core::data::Skill::ArmorBreak,
	core::data::Skill::SweepingCleave,
	core::data::Skill::MountainCleave,
	core::data::Skill::ThunderCharge,
	core::data::Skill::PoisonJavelin,
	core::data::Skill::FrostSpike,
	core::data::Skill::RepeaterBolt,
}};

// 部位 CTB 间隔：1000 / speed（speed 下限 1，与 CtbTimeline 同口径）。
[[nodiscard]] constexpr uint32_t part_interval(uint16_t speed) noexcept {
	return 1000u / (speed == 0 ? 1u : static_cast<uint32_t>(speed));
}

[[nodiscard]] constexpr uint32_t saturating_add32(uint32_t lhs, uint32_t rhs) noexcept {
	constexpr uint32_t LIMIT = 0xFFFFFFFFu;
	return LIMIT - lhs < rhs ? LIMIT : lhs + rhs;
}

// 确定性 seed 混合：同一 (seed, species, part) 永远得到同一组部位数值。
[[nodiscard]] uint64_t part_mix(uint64_t seed, uint8_t species_raw, uint8_t part_index) noexcept {
	return core::splitmix64_mix(
		seed ^ (static_cast<uint64_t>(species_raw) << 32)
		^ (static_cast<uint64_t>(part_index) + 1u) * core::SPLITMIX_GAMMA
	);
}

[[nodiscard]] constexpr int32_t clamp_i32(int32_t value, int32_t lo, int32_t hi) noexcept {
	return value < lo ? lo : (value > hi ? hi : value);
}

} // namespace

std::expected<BossPartSetup, core::Error> make_boss_parts(
	const core::data::SpeciesDef& species,
	BattleUnit& unit,
	uint64_t seed
) noexcept {
	BossPartSetup setup{};
	setup.owner = &unit;

	// 飞行是物种特性，与是否有独立部位无关（体型 1 的蛊雕/毕方也会飞）。
	const bool flying_species = species_is_flying(species.id);
	unit.flying = flying_species;
	unit.flight_disabled = false;

	const uint8_t body_size = species.body_size;
	if (body_size == 1) {
		return setup; // 祥兽/凶兽没有独立部位
	}
	if (body_size != 3 && body_size != 4 && body_size != 7) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	const uint8_t part_count = body_size; // 3/4/7 均 <= BOSS_PART_CAPACITY
	setup.part_count = part_count;
	// 断翼部位：首个部位（双翼/头部）；体型 3/4/7 的妖王里只有穷奇带「飞/翼」signature。
	const uint8_t flight_part = flying_species ? uint8_t{0} : BOSS_PART_NONE;

	for (uint8_t index = 0; index < part_count; ++index) {
		BossPart& part = setup.parts[index];
		part.index = index;
		part.body_slot = index; // 3/4/7 格占位时一个部位对应一个躯体槽（P2.6 装配）
		part.destroyed = false;
		part.disables_flight = index == flight_part;

		const uint64_t mixed =
			part_mix(seed, static_cast<uint8_t>(species.id), index);

		// 部位血量：体/力/神三维修正 × [900, 1100]‰ 扰动（整数，无浮点）。
		const int32_t hp_base =
			static_cast<int32_t>(species.base_con) * 6
			+ static_cast<int32_t>(species.base_str) * 3
			+ static_cast<int32_t>(species.base_spi) * 2;
		const int32_t hp_variance = 900 + static_cast<int32_t>(mixed % 201u);
		const int32_t hp_max = clamp_i32(hp_base * hp_variance / 1000, 1, 0x7FFFFFFF);
		part.hp_max = hp_max;
		part.hp = hp_max;

		// 部位速度：物种敏 ± 4，保证各部位时间轴独立（快部位行动更频繁）。
		const int32_t speed_delta = static_cast<int32_t>((mixed >> 16) % 9u) - 4;
		const int32_t speed = clamp_i32(
			static_cast<int32_t>(species.base_agi) + speed_delta,
			1,
			255
		);
		part.speed = static_cast<uint16_t>(speed);
		part.next_act = static_cast<uint16_t>(part_interval(part.speed));

		// 部位技能：头部/核心 3 个，其余 2 个；池下标 (i*3 + k) 在 24 项内天然不重号。
		const uint8_t skill_count = index == 0 ? uint8_t{3} : uint8_t{2};
		part.skill_count = skill_count;
		for (uint8_t slot = 0; slot < skill_count; ++slot) {
			const std::size_t pool_index =
				(static_cast<std::size_t>(index) * 3u + static_cast<std::size_t>(slot))
				% PART_SKILL_POOL.size();
			part.skill_ids[slot] =
				static_cast<uint32_t>(PART_SKILL_POOL[pool_index]);
		}
	}
	return setup;
}

bool damage_boss_part(
	BossPartSetup& setup,
	uint8_t part_index,
	int32_t damage
) noexcept {
	if (!boss_part_index_valid(setup, part_index)) {
		return false;
	}
	BossPart& part = setup.parts[part_index];
	if (part.destroyed) {
		part.hp = 0;
		return true; // 已毁部位重复结算：保持幂等 true
	}
	if (damage < 0) {
		damage = 0;
	}
	const int64_t remaining =
		static_cast<int64_t>(part.hp) - static_cast<int64_t>(damage);
	if (remaining > 0) {
		part.hp = static_cast<int32_t>(remaining);
		return false;
	}
	part.hp = 0;
	part.destroyed = true;
	if (part.disables_flight && setup.owner != nullptr) {
		// 断翼 → 禁飞：flying 立刻失效，flight_disabled 记录「被断翼」用于 UI/掉落。
		setup.owner->flying = false;
		setup.owner->flight_disabled = true;
	}
	return true;
}

uint8_t step_boss_part_timeline(
	BossPartSetup& setup,
	uint16_t tick_advance
) noexcept {
	if (setup.part_count == 0) {
		return BOSS_PART_NONE;
	}
	setup.clock = saturating_add32(setup.clock, tick_advance);

	// 到期部位里取 next_act 最小者；并列按 index 升序（稳定 tie-break）。
	int32_t acting = -1;
	for (uint8_t index = 0; index < setup.part_count; ++index) {
		if (static_cast<std::size_t>(index) >= BOSS_PART_CAPACITY) {
			break;
		}
		const BossPart& part = setup.parts[index];
		if (part.destroyed) {
			continue;
		}
		if (static_cast<uint32_t>(part.next_act) > setup.clock) {
			continue;
		}
		if (acting < 0
			|| part.next_act
				   < setup.parts[static_cast<std::size_t>(acting)].next_act) {
			acting = index;
		}
	}
	if (acting < 0) {
		return BOSS_PART_NONE;
	}

	BossPart& part = setup.parts[static_cast<std::size_t>(acting)];
	const uint32_t next = static_cast<uint32_t>(part.next_act) + part_interval(part.speed);
	part.next_act = static_cast<uint16_t>(next > 0xFFFFu ? 0xFFFFu : next);
	return static_cast<uint8_t>(acting);
}

const BossPart* boss_part_at(
	const BossPartSetup& setup,
	uint8_t part_index
) noexcept {
	if (!boss_part_index_valid(setup, part_index)) {
		return nullptr;
	}
	return &setup.parts[part_index];
}

bool boss_part_skill_available(
	const BossPartSetup& setup,
	uint8_t part_index,
	uint32_t skill_id
) noexcept {
	const BossPart* part = boss_part_at(setup, part_index);
	if (part == nullptr || part->destroyed) {
		return false;
	}
	for (uint8_t slot = 0; slot < part->skill_count && slot < 4; ++slot) {
		if (part->skill_ids[slot] == skill_id) {
			return true;
		}
	}
	return false;
}

bool boss_skill_available(
	const BossPartSetup& setup,
	uint32_t skill_id
) noexcept {
	for (uint8_t index = 0; index < setup.part_count; ++index) {
		if (boss_part_skill_available(setup, index, skill_id)) {
			return true;
		}
	}
	return false;
}

uint8_t boss_flight_part(const BossPartSetup& setup) noexcept {
	for (uint8_t index = 0; index < setup.part_count; ++index) {
		if (static_cast<std::size_t>(index) >= BOSS_PART_CAPACITY) {
			break;
		}
		if (setup.parts[index].disables_flight) {
			return index;
		}
	}
	return BOSS_PART_NONE;
}

bool species_is_flying(core::data::Species species) noexcept {
	const std::size_t index = static_cast<std::size_t>(species);
	if (index >= core::data::SPECIES_DEFS.size()) {
		return false;
	}
	// 数据驱动：signature 里带「飞」或「翼」的物种会飞（穷奇/蛊雕/毕方…）。
	const std::string_view signature = core::data::SPECIES_DEFS[index].signature;
	return signature.find("飞") != std::string_view::npos
		   || signature.find("翼") != std::string_view::npos;
}

} // namespace core::tactics
