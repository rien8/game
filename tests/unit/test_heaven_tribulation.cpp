// 个体天罚（雷劫）单测（P1.5 出口门）：
//   A5 硬约束：落雷后除 target.hp 外，所有个体字段 + 自造"库存/建筑哈希"快照不变；
//   触发阈值：六维 79 不触发、80 触发、95 或血脉 80 升六九；妖王 kills 达阈值触发；
//   落雷次数：Minor3 = 3 道、Major6 = 6 道；
//   抗雷 / 伤害公式：resist 越高伤害越低、难度倍率线性、response 加成正确；
//   结算：预警期 hp 不变、逐道落雷 hp 递减、succeeded / target_died 正确、异兽 hp 不越界。

#include "heaven/heaven_law.h"

#include "agent/attributes.h"
#include "agent/beast.h"
#include "agent/human.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/hash.h"
#include "base/ids.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/species_defs.h"
#include "data/weapon_defs.h"
#include "test_framework.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {

using core::data::Attr;
using core::data::Species;
using core::heaven::HeavenConfig;
using core::heaven::HeavenState;
using core::heaven::LightningContext;
using core::heaven::LightningReport;
using core::heaven::TribulationCandidate;
using core::heaven::TribulationCause;
using core::heaven::TribulationResponse;
using core::heaven::TribulationTier;

// 六维默认 40、体魄 40、血脉纯度 10；测试按需覆写单项。
[[nodiscard]] core::agent::Human make_human(uint32_t raw_id, int32_t hp) {
	core::agent::Human human{};
	human.id = core::HumanId::from(raw_id);
	human.tribe = core::TribeId::from(7);
	human.settlement = core::SettlementId::from(3);
	human.pos = core::TilePos{.x = static_cast<int32_t>(raw_id) * 2, .y = 9};
	human.age_years = static_cast<uint16_t>(20u + raw_id);
	human.age_days = static_cast<uint16_t>(raw_id * 3u);
	human.sex = core::agent::Sex::Female;
	for (std::size_t index = 0; index < core::agent::ATTR_COUNT; ++index) {
		human.attrs.values[index] = 40;
	}
	human.attrs.set(Attr::Con, 40);
	human.attrs.set(Attr::Bld, 10);
	human.bloodline_slots[0] = core::data::Bloodline::ShenNongHerbBody;
	human.loadout.main_hand = core::data::Weapon::BoneSplittingAxe;
	human.loadout.off_hand = core::data::Weapon::XuanGuiRoundShield;
	human.loadout.off_hand_used = true;
	human.hp = hp;
	human.health = core::agent::HealthState::Healthy;
	human.injury_days = 2;
	for (std::size_t index = 0; index < core::agent::PROFICIENCY_COUNT; ++index) {
		human.proficiency[index] = static_cast<uint8_t>(raw_id + index);
	}
	human.intent.kind = core::agent::IntentKind::Guard;
	human.intent.target = core::TilePos{.x = 1, .y = 2};
	human.intent.committed_until = 40;
	human.intent.timeout_count = 1;
	human.alive = true;
	return human;
}

[[nodiscard]] core::agent::Beast make_beast(uint32_t raw_id, Species species, uint16_t kills, uint32_t hp) {
	core::agent::Beast beast{};
	beast.id = core::BeastId::from(raw_id);
	beast.species = species;
	beast.pos = core::TilePos{.x = static_cast<int32_t>(raw_id), .y = 4};
	beast.territory_center = core::TilePos{.x = static_cast<int32_t>(raw_id) + 1, .y = 5};
	beast.territory_radius = 3;
	beast.hp = hp;
	beast.hp_max = hp;
	beast.age_years = 120;
	beast.kills = kills;
	beast.mutation_mask = 0x00FFu;
	beast.alive = true;
	return beast;
}

// 逐字段比较（A5 用）：Human / Beast 没有 operator==，这里显式覆盖全部字段。
[[nodiscard]] bool same_attrs(const core::agent::AttrBlock& left, const core::agent::AttrBlock& right) {
	return left.values == right.values;
}

[[nodiscard]] bool same_loadout(const core::agent::Loadout& left, const core::agent::Loadout& right) {
	return left.main_hand == right.main_hand
		&& left.off_hand == right.off_hand
		&& left.off_hand_used == right.off_hand_used;
}

[[nodiscard]] bool same_intent(const core::agent::IntentState& left, const core::agent::IntentState& right) {
	return left.kind == right.kind
		&& left.target == right.target
		&& left.target_entity == right.target_entity
		&& left.committed_until == right.committed_until
		&& left.timeout_count == right.timeout_count;
}

[[nodiscard]] bool same_human(const core::agent::Human& left, const core::agent::Human& right) {
	return left.id == right.id
		&& left.tribe == right.tribe
		&& left.settlement == right.settlement
		&& left.pos == right.pos
		&& left.age_years == right.age_years
		&& left.age_days == right.age_days
		&& left.sex == right.sex
		&& same_attrs(left.attrs, right.attrs)
		&& left.bloodline_slots == right.bloodline_slots
		&& same_loadout(left.loadout, right.loadout)
		&& left.hp == right.hp
		&& left.health == right.health
		&& left.injury_days == right.injury_days
		&& left.proficiency == right.proficiency
		&& same_intent(left.intent, right.intent)
		&& left.alive == right.alive;
}

[[nodiscard]] bool same_beast(const core::agent::Beast& left, const core::agent::Beast& right) {
	return left.id == right.id
		&& left.species == right.species
		&& left.pos == right.pos
		&& left.territory_center == right.territory_center
		&& left.territory_radius == right.territory_radius
		&& left.hp == right.hp
		&& left.hp_max == right.hp_max
		&& left.age_years == right.age_years
		&& left.kills == right.kills
		&& left.mutation_mask == right.mutation_mask
		&& left.alive == right.alive;
}

[[nodiscard]] LightningContext make_context(
	std::span<core::agent::Human> humans,
	std::span<core::agent::Beast> beasts,
	core::PerMille resist_mul
) {
	LightningContext context{};
	context.humans = humans;
	context.beasts = beasts;
	context.tribulation_resist_mul = resist_mul;
	return context;
}

// A5 的"建筑侧"替身：不引入 tribe 依赖，自造建筑表 + 库存数组，结算前后比对哈希/快照。
struct FakeBuilding {
	uint16_t tx{};
	uint16_t ty{};
	uint16_t kind{};
	int32_t integrity{};
};

[[nodiscard]] uint64_t buildings_hash(const std::array<FakeBuilding, 4>& buildings) {
	core::StableHash hasher{};
	for (const FakeBuilding& building : buildings) {
		hasher.u16(building.tx);
		hasher.u16(building.ty);
		hasher.u16(building.kind);
		hasher.i32(building.integrity);
	}
	return hasher.digest();
}

// 预警期 tick 数：严格等于 wake warn_ticks。
[[nodiscard]] int32_t warning_days(const HeavenConfig& config) {
	return static_cast<int32_t>(config.tribulation_warn_ticks);
}

} // namespace

// ---------------------------------------------------------------------------
// A5：落雷只命中个体（plan §2.2 硬约束 / §5 A5）
// ---------------------------------------------------------------------------
TEST_CASE(heaven_tribulation, lightning_only_touches_target_hp_a5) {
	const HeavenConfig config{};
	HeavenState state{};

	// 目标"站在祭坛旁"：容器里其它个体与自造建筑/库存都是不可变快照。
	std::vector<core::agent::Human> humans{};
	humans.push_back(make_human(1, 260));
	core::agent::Human target = make_human(2, 310);
	target.attrs.set(Attr::Str, 80); // 触发天罚
	humans.push_back(target);
	humans.push_back(make_human(3, 275));
	humans.push_back(make_human(4, 199));

	std::vector<core::agent::Beast> beasts{};
	beasts.push_back(make_beast(1, Species::Zheng, 3, 120));
	beasts.push_back(make_beast(2, Species::QiongQi, 40, 560));

	const std::vector<core::agent::Human> humans_before = humans;
	const std::vector<core::agent::Beast> beasts_before = beasts;
	std::array<FakeBuilding, 4> buildings = {{
		FakeBuilding{.tx = 12, .ty = 13, .kind = 3, .integrity = 900},
		FakeBuilding{.tx = 12, .ty = 14, .kind = 5, .integrity = 500},
		FakeBuilding{.tx = 13, .ty = 13, .kind = 8, .integrity = 750},
		FakeBuilding{.tx = 14, .ty = 15, .kind = 11, .integrity = 1000},
	}};
	const uint64_t buildings_hash_before = buildings_hash(buildings);
	std::array<int32_t, 6> stockpile = {120, 80, 50, 30, 10, 5};
	const std::array<int32_t, 6> stockpile_before = stockpile;

	const auto candidate = core::heaven::evaluate_human_tribulation(humans[1], config);
	ASSERT_TRUE(candidate.has_value());
	const auto tribulation_id = core::heaven::begin_tribulation(state, *candidate, 0, config);
	ASSERT_OK(tribulation_id);

	LightningContext context = make_context(humans, beasts, core::PER_MILLE_ONE);
	core::Rng rng = core::Rng::from_stream(20261201ull, core::RngStream::Heaven);

	// 预警 warn_ticks + 落雷 bolt_count 个 tick 后结算完毕。
	const int32_t total_ticks = warning_days(config)
		+ static_cast<int32_t>(core::heaven::bolt_count(candidate->tier));
	for (int32_t day = 1; day <= total_ticks; ++day) {
		const LightningReport report = core::heaven::step_tribulation(state, context, rng, day, config);
		ASSERT_TRUE(static_cast<int>(report.hit_count) <= 1); // 落雷清单最多一个个体
	}
	ASSERT_TRUE(state.tribulations.empty());

	// 只有 target.hp 变了；target 的其它字段、其余个体、建筑哈希、库存全部不变。
	ASSERT_TRUE(humans[1].hp < humans_before[1].hp);
	ASSERT_FALSE(same_human(humans[1], humans_before[1]));
	core::agent::Human target_after = humans[1];
	target_after.hp = humans_before[1].hp; // hp 归一到快照值后，必须与快照逐字段相同
	ASSERT_TRUE(same_human(target_after, humans_before[1]));
	for (std::size_t index = 0; index < humans.size(); ++index) {
		if (index == 1) {
			continue;
		}
		ASSERT_TRUE(same_human(humans[index], humans_before[index]));
	}
	for (std::size_t index = 0; index < beasts.size(); ++index) {
		ASSERT_TRUE(same_beast(beasts[index], beasts_before[index]));
	}
	ASSERT_EQ(buildings_hash(buildings), buildings_hash_before);
	ASSERT_TRUE(stockpile == stockpile_before);
}

// ---------------------------------------------------------------------------
// 触发阈值
// ---------------------------------------------------------------------------
TEST_CASE(heaven_tribulation, human_threshold_triggers_at_eighty_not_seventy_nine) {
	// P1.9 平衡把默认阈值调到 68；本用例验证 80 阈值语义，显式指定。
	HeavenConfig config{};
	config.stat_threshold = 80;
	core::agent::Human human = make_human(1, 300);

	// 六维最高 40：不触发。
	ASSERT_FALSE(core::heaven::evaluate_human_tribulation(human, config).has_value());
	human.attrs.set(Attr::Str, 79);
	ASSERT_FALSE(core::heaven::evaluate_human_tribulation(human, config).has_value());

	human.attrs.set(Attr::Str, 80);
	const auto minor = core::heaven::evaluate_human_tribulation(human, config);
	ASSERT_TRUE(minor.has_value());
	ASSERT_EQ(static_cast<int>(minor->cause), static_cast<int>(TribulationCause::StatBreakthrough));
	ASSERT_EQ(static_cast<int>(minor->tier), static_cast<int>(TribulationTier::Minor3));
	ASSERT_EQ(static_cast<int>(minor->target.kind), static_cast<int>(core::EntityKind::Human));
	ASSERT_EQ(minor->target.index, 1u);

	// 六维 94：仍是三九；95 升六九。
	human.attrs.set(Attr::Str, 94);
	const auto still_minor = core::heaven::evaluate_human_tribulation(human, config);
	ASSERT_TRUE(still_minor.has_value());
	ASSERT_EQ(static_cast<int>(still_minor->tier), static_cast<int>(TribulationTier::Minor3));
	human.attrs.set(Attr::Str, 95);
	const auto major = core::heaven::evaluate_human_tribulation(human, config);
	ASSERT_TRUE(major.has_value());
	ASSERT_EQ(static_cast<int>(major->tier), static_cast<int>(TribulationTier::Major6));

	// 血脉纯度 ≥ 80 也升六九（用 attributes.values 里的 Bld 项）。
	core::agent::Human blood = make_human(2, 300);
	blood.attrs.set(Attr::Str, 80);
	blood.attrs.set(Attr::Bld, 79);
	const auto blood_minor = core::heaven::evaluate_human_tribulation(blood, config);
	ASSERT_TRUE(blood_minor.has_value());
	ASSERT_EQ(static_cast<int>(blood_minor->tier), static_cast<int>(TribulationTier::Minor3));
	blood.attrs.set(Attr::Bld, 80);
	const auto blood_major = core::heaven::evaluate_human_tribulation(blood, config);
	ASSERT_TRUE(blood_major.has_value());
	ASSERT_EQ(static_cast<int>(blood_major->tier), static_cast<int>(TribulationTier::Major6));

	// 阈值可配置。
	HeavenConfig lower_threshold{};
	lower_threshold.stat_threshold = 70;
	core::agent::Human seventy = make_human(3, 300);
	seventy.attrs.set(Attr::Con, 70);
	const auto custom = core::heaven::evaluate_human_tribulation(seventy, lower_threshold);
	ASSERT_TRUE(custom.has_value());

	// 死者不再触发。
	core::agent::Human dead = make_human(4, 300);
	dead.attrs.set(Attr::Str, 99);
	dead.alive = false;
	ASSERT_FALSE(core::heaven::evaluate_human_tribulation(dead, config).has_value());
}

TEST_CASE(heaven_tribulation, beast_kills_threshold_and_tier_select_cause) {
	const HeavenConfig config{};

	// 狰（凶兽，图鉴 evolve_threshold = 12）：11 不触发，12 触发三九 + BeastEvolve。
	core::agent::Beast fierce = make_beast(1, Species::Zheng, 11, 200);
	ASSERT_FALSE(core::heaven::evaluate_beast_tribulation(fierce, config).has_value());
	fierce.kills = 12;
	const auto evolve = core::heaven::evaluate_beast_tribulation(fierce, config);
	ASSERT_TRUE(evolve.has_value());
	ASSERT_EQ(static_cast<int>(evolve->cause), static_cast<int>(TribulationCause::BeastEvolve));
	ASSERT_EQ(static_cast<int>(evolve->tier), static_cast<int>(TribulationTier::Minor3));
	ASSERT_EQ(static_cast<int>(evolve->target.kind), static_cast<int>(core::EntityKind::Beast));
	ASSERT_EQ(evolve->target.index, 1u);

	// 穷奇（妖王，evolve_threshold = 40）：39 不触发，40 触发六九 + BeastRankUp。
	core::agent::Beast king = make_beast(2, Species::QiongQi, 39, 560);
	ASSERT_FALSE(core::heaven::evaluate_beast_tribulation(king, config).has_value());
	king.kills = 40;
	const auto rank_up = core::heaven::evaluate_beast_tribulation(king, config);
	ASSERT_TRUE(rank_up.has_value());
	ASSERT_EQ(static_cast<int>(rank_up->cause), static_cast<int>(TribulationCause::BeastRankUp));
	ASSERT_EQ(static_cast<int>(rank_up->tier), static_cast<int>(TribulationTier::Major6));

	// 祥兽即使 kills 达标也不触发（鹿蜀阈值 60，阶位不在 Fierce/YaoKing）。
	ASSERT_FALSE(core::heaven::evaluate_beast_tribulation(make_beast(3, Species::LuShu, 60, 100), config)
					 .has_value());
	// 死者不触发。
	king.alive = false;
	ASSERT_FALSE(core::heaven::evaluate_beast_tribulation(king, config).has_value());
}

TEST_CASE(heaven_tribulation, begin_tribulation_fills_tier_bolts_and_power) {
	const HeavenConfig config{};
	HeavenState state{};

	const TribulationCandidate minor{
		.target = core::EntityRef::human(core::HumanId::from(1)),
		.cause = TribulationCause::StatBreakthrough,
		.tier = TribulationTier::Minor3,
	};
	const auto minor_id = core::heaven::begin_tribulation(state, minor, 5, config);
	ASSERT_OK(minor_id);
	ASSERT_EQ(state.tribulations.size(), 1u);
	ASSERT_EQ(state.tribulations[0].id.value, minor_id->value);
	ASSERT_EQ(static_cast<int>(state.tribulations[0].bolts_total), 3);
	ASSERT_EQ(static_cast<int>(state.tribulations[0].bolts_left), 3);
	ASSERT_EQ(state.tribulations[0].bolt_power, 18); // bolt_base_power 18 * 1.0
	ASSERT_EQ(state.tribulations[0].warn_ticks, static_cast<uint16_t>(7));
	ASSERT_EQ(state.tribulations[0].elapsed, static_cast<uint16_t>(0));
	ASSERT_FALSE(state.tribulations[0].resolved);
	ASSERT_EQ(static_cast<int>(state.tribulations[0].response), static_cast<int>(TribulationResponse::None));

	const TribulationCandidate major{
		.target = core::EntityRef::beast(core::BeastId::from(2)),
		.cause = TribulationCause::BeastRankUp,
		.tier = TribulationTier::Major6,
	};
	const auto major_id = core::heaven::begin_tribulation(state, major, 6, config);
	ASSERT_OK(major_id);
	ASSERT_EQ(state.tribulations.size(), 2u);
	ASSERT_EQ(static_cast<int>(state.tribulations[1].bolts_total), 6);
	ASSERT_EQ(static_cast<int>(state.tribulations[1].bolts_left), 6);
	ASSERT_EQ(state.tribulations[1].bolt_power, 27); // 18 * 1.5
	ASSERT_EQ(state.tribulations[1].id.value, major_id->value);

	// 非法候选：无 kind / index 为 0。
	const TribulationCandidate no_kind{
		.target = core::EntityRef{.kind = core::EntityKind::None, .index = 1},
		.cause = TribulationCause::StatBreakthrough,
		.tier = TribulationTier::Minor3,
	};
	ASSERT_ERR(core::heaven::begin_tribulation(state, no_kind, 7, config));
	const TribulationCandidate no_index{
		.target = core::EntityRef{.kind = core::EntityKind::Human, .index = 0},
		.cause = TribulationCause::StatBreakthrough,
		.tier = TribulationTier::Minor3,
	};
	ASSERT_ERR(core::heaven::begin_tribulation(state, no_index, 8, config));
}

// ---------------------------------------------------------------------------
// 抗雷与伤害公式
// ---------------------------------------------------------------------------
TEST_CASE(heaven_tribulation, resistance_response_bonus_and_damage_monotonicity) {
	core::agent::Human human = make_human(1, 300);
	const int32_t base = core::heaven::tribulation_resistance_per_mille(
		human, TribulationResponse::None, 0);

	// response 加成：换装 +150、巫祝 +150、避雷图腾 +200、渡劫台 +100。
	ASSERT_EQ(core::heaven::tribulation_resistance_per_mille(human, TribulationResponse::GearSwapped, 0), base + 150);
	ASSERT_EQ(core::heaven::tribulation_resistance_per_mille(human, TribulationResponse::ShamanBuff, 0), base + 150);
	ASSERT_EQ(core::heaven::tribulation_resistance_per_mille(human, TribulationResponse::LightningWard, 0), base + 200);
	ASSERT_EQ(core::heaven::tribulation_resistance_per_mille(human, TribulationResponse::MovedToPlatform, 0), base + 100);
	// external_bonus 加算。
	ASSERT_EQ(core::heaven::tribulation_resistance_per_mille(human, TribulationResponse::None, 500), base + 500);

	// 体魄越高抗雷越高；堆到上限后夹在契约上限 3000。
	core::agent::Human strong = make_human(2, 300);
	strong.attrs.set(Attr::Con, 90);
	ASSERT_TRUE(core::heaven::tribulation_resistance_per_mille(strong, TribulationResponse::None, 0) > base);
	core::agent::Human capped = make_human(3, 300);
	capped.attrs.set(Attr::Con, 100);
	capped.attrs.set(Attr::Bld, 100);
	ASSERT_EQ(core::heaven::tribulation_resistance_per_mille(capped, TribulationResponse::LightningWard, 5000), 3000);

	// 伤害公式：resist 越高伤害越低；难度倍率严格线性；抗雷地板 300；下限 1。
	ASSERT_EQ(core::heaven::compute_lightning_damage(30, 1000, 1000), 30);
	ASSERT_EQ(core::heaven::compute_lightning_damage(30, 1000, 2000), 60);
	ASSERT_EQ(core::heaven::compute_lightning_damage(30, 1000, 500), 15);
	ASSERT_EQ(core::heaven::compute_lightning_damage(30, 2000, 1000), 15);
	ASSERT_EQ(core::heaven::compute_lightning_damage(30, 0, 1000),
			  core::heaven::compute_lightning_damage(30, 300, 1000));
	ASSERT_EQ(core::heaven::compute_lightning_damage(1, 3000, 1000), 1);

	int32_t previous = core::heaven::compute_lightning_damage(50, 300, 1000);
	for (int32_t resist = 350; resist <= 3000; resist += 50) {
		const int32_t damage = core::heaven::compute_lightning_damage(50, resist, 1000);
		ASSERT_TRUE(damage <= previous);
		previous = damage;
	}
}

// ---------------------------------------------------------------------------
// 结算：预警期不伤害、逐道落雷、成功 / 死亡
// ---------------------------------------------------------------------------
TEST_CASE(heaven_tribulation, warning_ticks_do_not_damage_then_one_bolt_per_tick) {
	const HeavenConfig config{};
	HeavenState state{};
	core::agent::Human target = make_human(1, 500);
	target.attrs.set(Attr::Str, 80);
	std::vector<core::agent::Human> humans{target};
	std::vector<core::agent::Beast> beasts{};

	const auto candidate = core::heaven::evaluate_human_tribulation(humans[0], config);
	ASSERT_TRUE(candidate.has_value());
	ASSERT_EQ(static_cast<int>(candidate->tier), static_cast<int>(TribulationTier::Minor3));
	ASSERT_OK(core::heaven::begin_tribulation(state, *candidate, 0, config));

	const int32_t resist = core::heaven::tribulation_resistance_per_mille(
		humans[0], TribulationResponse::None, 0);
	const int32_t expected_damage = core::heaven::compute_lightning_damage(
		state.tribulations[0].bolt_power, resist, core::PER_MILLE_ONE);
	ASSERT_TRUE(expected_damage >= 1);

	LightningContext context = make_context(humans, beasts, core::PER_MILLE_ONE);
	core::Rng rng = core::Rng::from_stream(31, core::RngStream::Heaven);
	const int32_t hp_before = humans[0].hp;

	// 预警期：只累计时间，hp 一点不掉，报告始终未结算。
	for (int32_t day = 1; day <= warning_days(config); ++day) {
		const LightningReport report = core::heaven::step_tribulation(state, context, rng, day, config);
		ASSERT_FALSE(report.resolved);
		ASSERT_EQ(report.total_damage, 0);
		ASSERT_EQ(static_cast<int>(report.hit_count), 0);
		ASSERT_EQ(humans[0].hp, hp_before);
	}
	ASSERT_EQ(state.tribulations.size(), 1u);

	// 之后每 tick 一道雷：hp 单调递减且每道伤害固定。
	const int32_t bolts = static_cast<int32_t>(core::heaven::bolt_count(candidate->tier));
	int32_t hp_before_bolt = humans[0].hp;
	for (int32_t bolt = 1; bolt <= bolts; ++bolt) {
		const LightningReport report = core::heaven::step_tribulation(
			state, context, rng, warning_days(config) + bolt, config);
		ASSERT_EQ(report.total_damage, expected_damage);
		ASSERT_EQ(humans[0].hp, hp_before_bolt - expected_damage);
		hp_before_bolt = humans[0].hp;
		if (bolt < bolts) {
			ASSERT_FALSE(report.resolved);
		} else {
			ASSERT_TRUE(report.resolved);
			ASSERT_TRUE(report.succeeded);
			ASSERT_FALSE(report.target_died);
			ASSERT_EQ(static_cast<int>(report.hit_count), 1);
			ASSERT_TRUE(report.hit_entities[0] == core::EntityRef::human(humans[0].id));
		}
	}
	ASSERT_EQ(humans[0].hp, hp_before - bolts * expected_damage);
	ASSERT_TRUE(state.tribulations.empty());
	// 本模块只写 hp：存活标记与伤病状态保持原样，由 sim 层按难度分支处理。
	ASSERT_TRUE(humans[0].alive);
	ASSERT_EQ(static_cast<int>(humans[0].health), static_cast<int>(core::agent::HealthState::Healthy));
}

TEST_CASE(heaven_tribulation, human_target_dies_when_hp_reaches_zero) {
	const HeavenConfig config{};
	HeavenState state{};
	// 20 血 < 单道雷伤害，第一道雷即见底。
	core::agent::Human target = make_human(1, 20);
	target.attrs.set(Attr::Str, 80);
	std::vector<core::agent::Human> humans{target};
	std::vector<core::agent::Beast> beasts{};

	const auto candidate = core::heaven::evaluate_human_tribulation(humans[0], config);
	ASSERT_TRUE(candidate.has_value());
	ASSERT_OK(core::heaven::begin_tribulation(state, *candidate, 0, config));

	LightningContext context = make_context(humans, beasts, core::PER_MILLE_ONE);
	core::Rng rng = core::Rng::from_stream(32, core::RngStream::Heaven);

	for (int32_t day = 1; day <= warning_days(config); ++day) {
		(void)core::heaven::step_tribulation(state, context, rng, day, config);
	}
	ASSERT_EQ(humans[0].hp, 20);

	// 第一道雷把 hp 打到 0，并登记进 hit_entities（只登记个体）。
	const LightningReport first = core::heaven::step_tribulation(
		state, context, rng, warning_days(config) + 1, config);
	ASSERT_EQ(static_cast<int>(first.hit_count), 1);
	ASSERT_TRUE(first.hit_entities[0] == core::EntityRef::human(humans[0].id));
	ASSERT_EQ(humans[0].hp, 0);
	ASSERT_FALSE(first.resolved);

	// 剩下两道雷：目标已倒，不再重复扣血；最后结算为失败 + 阵亡。
	for (int32_t bolt = 2; bolt <= static_cast<int32_t>(core::heaven::bolt_count(candidate->tier)); ++bolt) {
		(void)core::heaven::step_tribulation(
			state, context, rng, warning_days(config) + bolt, config);
	}
	ASSERT_EQ(humans[0].hp, 0);
	ASSERT_TRUE(state.tribulations.empty());
	ASSERT_TRUE(humans[0].alive); // 只写 hp，死亡处置由 sim 层按难度分支完成

	// 复盘最后一条报告（重新跑一遍同样的场景，检查 resolved / succeeded / target_died）。
	HeavenState replay_state{};
	std::vector<core::agent::Human> replay_humans{target};
	std::vector<core::agent::Beast> replay_beasts{};
	ASSERT_OK(core::heaven::begin_tribulation(replay_state, *candidate, 0, config));
	LightningContext replay_context = make_context(replay_humans, replay_beasts, core::PER_MILLE_ONE);
	core::Rng replay_rng = core::Rng::from_stream(32, core::RngStream::Heaven);
	LightningReport last{};
	const int32_t replay_ticks =
		warning_days(config) + static_cast<int32_t>(core::heaven::bolt_count(candidate->tier));
	for (int32_t day = 1; day <= replay_ticks; ++day) {
		last = core::heaven::step_tribulation(replay_state, replay_context, replay_rng, day, config);
	}
	ASSERT_TRUE(last.resolved);
	ASSERT_FALSE(last.succeeded);
	ASSERT_TRUE(last.target_died);
	ASSERT_TRUE(last.hit_count == 0); // 最后一道雷落在已倒地的目标上，不再登记命中
	ASSERT_TRUE(replay_state.tribulations.empty());
}

TEST_CASE(heaven_tribulation, beast_hp_clamps_at_zero_without_underflow) {
	const HeavenConfig config{};
	HeavenState state{};
	core::agent::Beast beast = make_beast(1, Species::Zheng, 12, 5);
	std::vector<core::agent::Beast> beasts{beast};
	std::vector<core::agent::Human> humans{};

	const auto candidate = core::heaven::evaluate_beast_tribulation(beasts[0], config);
	ASSERT_TRUE(candidate.has_value());
	ASSERT_EQ(static_cast<int>(candidate->tier), static_cast<int>(TribulationTier::Minor3));
	ASSERT_OK(core::heaven::begin_tribulation(state, *candidate, 0, config));

	// 异兽抗雷 = difficulty_beast_power_mul / 2 → 每道雷 36 点，5 血一道即死。
	const int32_t beast_resist = config.difficulty_beast_power_mul / 2;
	const int32_t expected_damage = core::heaven::compute_lightning_damage(
		state.tribulations[0].bolt_power, beast_resist, core::PER_MILLE_ONE);
	ASSERT_TRUE(expected_damage > 5);

	LightningContext context = make_context(humans, beasts, core::PER_MILLE_ONE);
	core::Rng rng = core::Rng::from_stream(33, core::RngStream::Heaven);
	for (int32_t day = 1; day <= warning_days(config); ++day) {
		(void)core::heaven::step_tribulation(state, context, rng, day, config);
	}
	ASSERT_EQ(beasts[0].hp, 5u);

	const LightningReport first = core::heaven::step_tribulation(
		state, context, rng, warning_days(config) + 1, config);
	ASSERT_EQ(first.total_damage, expected_damage);
	// uint32 下溢保护：hp 停在 0，不会回绕成 42 亿。
	ASSERT_EQ(beasts[0].hp, 0u);
	ASSERT_FALSE(first.resolved);

	for (int32_t bolt = 2; bolt <= static_cast<int32_t>(core::heaven::bolt_count(candidate->tier)); ++bolt) {
		(void)core::heaven::step_tribulation(
			state, context, rng, warning_days(config) + bolt, config);
	}
	ASSERT_EQ(beasts[0].hp, 0u);
	ASSERT_TRUE(state.tribulations.empty());
	ASSERT_TRUE(beasts[0].alive); // 只写 hp，死亡处置由生态层完成
}

TEST_CASE(heaven_tribulation, apply_response_is_validated_and_overrides) {
	const HeavenConfig config{};
	HeavenState state{};
	const TribulationCandidate candidate{
		.target = core::EntityRef::human(core::HumanId::from(1)),
		.cause = TribulationCause::StatBreakthrough,
		.tier = TribulationTier::Minor3,
	};
	const auto id = core::heaven::begin_tribulation(state, candidate, 0, config);
	ASSERT_OK(id);

	ASSERT_OK(core::heaven::apply_tribulation_response(state, *id, TribulationResponse::LightningWard));
	ASSERT_EQ(static_cast<int>(state.tribulations[0].response), static_cast<int>(TribulationResponse::LightningWard));
	// 准备动作互斥：后设的覆盖先设的。
	ASSERT_OK(core::heaven::apply_tribulation_response(state, *id, TribulationResponse::MovedToPlatform));
	ASSERT_EQ(static_cast<int>(state.tribulations[0].response), static_cast<int>(TribulationResponse::MovedToPlatform));

	// 未知 id / 非法 response。
	ASSERT_ERR(core::heaven::apply_tribulation_response(state, core::TribulationId::from(999), TribulationResponse::GearSwapped));
	ASSERT_ERR(core::heaven::apply_tribulation_response(state, *id, TribulationResponse::Count));
	ASSERT_ERR(core::heaven::apply_tribulation_response(state, core::TribulationId{}, TribulationResponse::GearSwapped));
}

TEST_CASE(heaven_tribulation, response_reduces_damage_and_multi_targets_aggregate) {
	const HeavenConfig config{};
	HeavenState state{};

	// 两个同体质人族：一个竖避雷图腾（+200 抗雷），一个毫无准备，同时渡劫。
	core::agent::Human unprepared = make_human(1, 500);
	unprepared.attrs.set(Attr::Str, 80);
	core::agent::Human warded = make_human(2, 500);
	warded.attrs.set(Attr::Str, 80);
	std::vector<core::agent::Human> humans{unprepared, warded};
	std::vector<core::agent::Beast> beasts{};

	const auto first_candidate = core::heaven::evaluate_human_tribulation(humans[0], config);
	const auto second_candidate = core::heaven::evaluate_human_tribulation(humans[1], config);
	ASSERT_TRUE(first_candidate.has_value());
	ASSERT_TRUE(second_candidate.has_value());
	const auto first_id = core::heaven::begin_tribulation(state, *first_candidate, 0, config);
	const auto second_id = core::heaven::begin_tribulation(state, *second_candidate, 0, config);
	ASSERT_OK(first_id);
	ASSERT_OK(second_id);
	ASSERT_OK(core::heaven::apply_tribulation_response(state, *second_id, TribulationResponse::LightningWard));

	LightningContext context = make_context(humans, beasts, core::PER_MILLE_ONE);
	core::Rng rng = core::Rng::from_stream(34, core::RngStream::Heaven);

	int32_t strike_damage_unprepared = 0;
	int32_t strike_damage_warded = 0;
	for (int32_t day = 1; day <= warning_days(config) + 1; ++day) {
		const LightningReport report = core::heaven::step_tribulation(state, context, rng, day, config);
		if (day == warning_days(config) + 1) {
			// 两道雷落下的 tick：共命中两个个体，伤害各自可分辨。
			ASSERT_EQ(static_cast<int>(report.hit_count), 2);
			strike_damage_unprepared = 500 - humans[0].hp;
			strike_damage_warded = 500 - humans[1].hp;
		}
	}
	ASSERT_TRUE(strike_damage_unprepared > strike_damage_warded);
	ASSERT_TRUE(strike_damage_warded >= 1);

	// 第 2 道雷：仍未结算；第 3 道雷：两条天罚都结算成功并被移出。
	{
		const LightningReport second = core::heaven::step_tribulation(
			state, context, rng, warning_days(config) + 2, config);
		ASSERT_FALSE(second.resolved);
	}
	{
		const LightningReport last = core::heaven::step_tribulation(
			state, context, rng, warning_days(config) + 3, config);
		ASSERT_TRUE(last.resolved);
		ASSERT_TRUE(last.succeeded);
		ASSERT_FALSE(last.target_died);
	}
	ASSERT_TRUE(state.tribulations.empty());
}
