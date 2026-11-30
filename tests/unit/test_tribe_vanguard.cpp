// P1.6 出口门: 扩张与多聚落（先遣开拓队 Vanguard）。
//   1) 组建校验：人口 / 交通科技 / 资源 / 成员合法性与归属；
//   2) 组建成功后的主城人口、库存、岗位表与队伍字段；
//   3) 行军：先 x 后 y、遇水换轴、两轴皆堵原地等待、到达后停止耗粮；
//   4) 遭遇：胜/败分支、战败损员与口粮折损、全员损失失活；
//   5) 口粮归零 → 队伍失活；
//   6) 定居：新聚落字段、建筑包（资源不重复发）、id 分配与错误路径；
//   7) 多聚落调拨：驿道商路门槛、all-or-nothing、库存不足；
//   8) 同 seed 同指令序列 → 逐位一致（P1.7 A6 前置）。

#include "test_framework.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/scale_defs.h"
#include "data/tech_defs.h"
#include "tribe/policy.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"
#include "tribe/vanguard.h"
#include "world/map_types.h"
#include "world/region_types.h"
#include "world/world_map.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

using core::HumanId;
using core::SettlementId;
using core::TilePos;
using core::TribeId;
using core::VanguardId;
using namespace core::tribe;

namespace {

namespace data = core::data;
using core::world::DomainLayout;
using core::world::WorldMap;

inline constexpr std::size_t WORLD_SIDE = 32;

// 全平原测试地图：所有地块可通行（水域由 set_water 单独覆盖）。
[[nodiscard]] bool setup_world(WorldMap& map, DomainLayout& layout) {
	const auto generated = map.generate(WORLD_SIDE, WORLD_SIDE, 0x51EEDull);
	if (!generated.has_value()) {
		return false;
	}
	for (core::world::MapTile& tile : map.tiles_mutable()) {
		tile.biome = core::world::Biome::Plains;
		tile.herb_food = 60.0f;
		tile.meat_food = 30.0f;
	}
	map.refresh_after_external_edit();
	layout.reset(WORLD_SIDE, WORLD_SIDE);
	return layout.valid();
}

void set_water(WorldMap& map, int32_t x, int32_t y) {
	if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= map.width() ||
		static_cast<uint32_t>(y) >= map.height()) {
		return;
	}
	core::world::MapTile& tile =
		map.tiles_mutable()[static_cast<std::size_t>(y) * static_cast<std::size_t>(map.width()) +
							static_cast<std::size_t>(x)];
	tile.biome = core::world::Biome::Water;
	map.refresh_after_external_edit();
}

[[nodiscard]] std::vector<HumanId> make_humans(uint16_t count) {
	std::vector<HumanId> humans{};
	humans.reserve(count);
	for (uint16_t index = 0; index < count; ++index) {
		humans.push_back(HumanId::from(static_cast<uint32_t>(index) + 1u));
	}
	return humans;
}

[[nodiscard]] Settlement make_origin(int32_t x, int32_t y, uint16_t population) {
	Settlement settlement{};
	settlement.id = SettlementId::from(1);
	settlement.owner = TribeId::from(1);
	settlement.center = TilePos{.x = x, .y = y};
	settlement.population = population;
	return settlement;
}

[[nodiscard]] Tribe make_tribe() {
	Tribe tribe{};
	tribe.id = TribeId::from(1);
	tribe.is_player = true;
	return tribe;
}

[[nodiscard]] uint64_t tech_bit(data::Tech tech) noexcept {
	return static_cast<uint64_t>(data::bit_of(data::index_of(tech)));
}

void give_resources(Settlement& origin, int32_t grain, int32_t wood, int32_t stone) {
	stock_add(origin.stock, data::ResourceKind::Grain, grain);
	stock_add(origin.stock, data::ResourceKind::Wood, wood);
	stock_add(origin.stock, data::ResourceKind::Stone, stone);
}

// 把 population 名族人按默认政令登记到岗位表（form_vanguard 的归属校验依赖它）。
[[nodiscard]] bool assign_population(Settlement& origin) {
	const std::vector<HumanId> humans = make_humans(origin.population);
	return assign_jobs(origin, humans).has_value();
}

[[nodiscard]] bool stock_is_zero(const Stock& stock) noexcept {
	return stock_non_negative(stock) && stock_amount(stock, data::ResourceKind::Grain) == 0 &&
		   stock_amount(stock, data::ResourceKind::Wood) == 0 &&
		   stock_amount(stock, data::ResourceKind::Stone) == 0 &&
		   stock_amount(stock, data::ResourceKind::Ore) == 0 &&
		   stock_amount(stock, data::ResourceKind::SpiritStone) == 0 &&
		   stock_amount(stock, data::ResourceKind::BeastMaterial) == 0;
}

[[nodiscard]] bool same_vanguard(const Vanguard& lhs, const Vanguard& rhs) noexcept {
	if (lhs.id != rhs.id || lhs.origin != rhs.origin) {
		return false;
	}
	if (lhs.member_count != rhs.member_count || lhs.pos != rhs.pos || lhs.target != rhs.target) {
		return false;
	}
	if (lhs.supplies_days != rhs.supplies_days || lhs.travel_days != rhs.travel_days ||
		lhs.days_since_encounter != rhs.days_since_encounter) {
		return false;
	}
	if (lhs.arrived != rhs.arrived || lhs.settled != rhs.settled || lhs.alive != rhs.alive) {
		return false;
	}
	for (std::size_t slot = 0; slot < VANGUARD_MEMBER_SLOTS; ++slot) {
		if (lhs.members[slot] != rhs.members[slot]) {
			return false;
		}
	}
	return true;
}

[[nodiscard]] bool same_encounter(const VanguardEncounter& lhs, const VanguardEncounter& rhs) noexcept {
	return lhs.occurred == rhs.occurred && lhs.enemy_power == rhs.enemy_power &&
		   lhs.party_won == rhs.party_won && lhs.members_lost == rhs.members_lost &&
		   lhs.supplies_lost == rhs.supplies_lost;
}

} // namespace

TEST_CASE(tribe_vanguard, form_validation_errors) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout));
	(void)map;
	(void)layout;

	const std::vector<HumanId> humans = make_humans(20);

	// 成员数必须在 1..5。
	{
		VanguardPool pool{};
		Settlement origin = make_origin(5, 5, 20);
		Tribe tribe = make_tribe();
		std::span<const HumanId> no_one{};
		const auto no_members = form_vanguard(pool, origin, tribe, no_one, TilePos{.x = 9, .y = 5});
		ASSERT_FALSE(no_members.has_value());
		ASSERT_TRUE(no_members.error() == core::Error::InvalidArgument);

		std::array<HumanId, 6> too_many{};
		for (std::size_t index = 0; index < too_many.size(); ++index) {
			too_many[index] = humans[index];
		}
		const auto six = form_vanguard(pool, origin, tribe, too_many, TilePos{.x = 9, .y = 5});
		ASSERT_FALSE(six.has_value());
		ASSERT_TRUE(six.error() == core::Error::InvalidArgument);
	}

	// 人口 < 15 → InsufficientPopulation。
	{
		VanguardPool pool{};
		Settlement origin = make_origin(5, 5, 10);
		Tribe tribe = make_tribe();
		tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
		const auto result =
			form_vanguard(pool, origin, tribe, std::span(humans).first(3), TilePos{.x = 9, .y = 5});
		ASSERT_FALSE(result.has_value());
		ASSERT_TRUE(result.error() == core::Error::InsufficientPopulation);
	}

	// 没有木轮推车/独木舟 → PrerequisiteMissing。
	{
		VanguardPool pool{};
		Settlement origin = make_origin(5, 5, 20);
		Tribe tribe = make_tribe();
		const auto result =
			form_vanguard(pool, origin, tribe, std::span(humans).first(3), TilePos{.x = 9, .y = 5});
		ASSERT_FALSE(result.has_value());
		ASSERT_TRUE(result.error() == core::Error::PrerequisiteMissing);
	}

	// 科技已解锁但资源不足 → InsufficientResource（且不改动主城状态）。
	{
		VanguardPool pool{};
		Settlement origin = make_origin(5, 5, 20);
		Tribe tribe = make_tribe();
		tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
		const auto result =
			form_vanguard(pool, origin, tribe, std::span(humans).first(3), TilePos{.x = 9, .y = 5});
		ASSERT_FALSE(result.has_value());
		ASSERT_TRUE(result.error() == core::Error::InsufficientResource);
		ASSERT_EQ(origin.population, 20u);
		ASSERT_TRUE(pool.vanguards.empty());
	}

	// 成员重复 / 非法 id → InvalidArgument；成员不在岗位表 → NotFound。
	{
		VanguardPool pool{};
		Settlement origin = make_origin(5, 5, 20);
		Tribe tribe = make_tribe();
		tribe.tech_mask = tech_bit(data::Tech::DugoutCanoe); // 独木舟也可
		give_resources(origin, 500, 300, 200);
		ASSERT_TRUE(assign_population(origin));

		const std::array<HumanId, 2> duplicate = {{humans[0], humans[0]}};
		const auto Repeated =
			form_vanguard(pool, origin, tribe, duplicate, TilePos{.x = 9, .y = 5});
		ASSERT_FALSE(Repeated.has_value());
		ASSERT_TRUE(Repeated.error() == core::Error::InvalidArgument);

		const std::array<HumanId, 2> invalid_member = {{humans[0], HumanId{}}};
		const auto invalid =
			form_vanguard(pool, origin, tribe, invalid_member, TilePos{.x = 9, .y = 5});
		ASSERT_FALSE(invalid.has_value());
		ASSERT_TRUE(invalid.error() == core::Error::InvalidArgument);

		const std::array<HumanId, 1> stranger = {{HumanId::from(500)}};
		const auto not_found = form_vanguard(pool, origin, tribe, stranger, TilePos{.x = 9, .y = 5});
		ASSERT_FALSE(not_found.has_value());
		ASSERT_TRUE(not_found.error() == core::Error::NotFound);

		ASSERT_EQ(origin.population, 20u);
		ASSERT_EQ(origin.jobs.size(), 20u);
		ASSERT_TRUE(pool.vanguards.empty());
	}
}

TEST_CASE(tribe_vanguard, form_success_deducts_population_and_resources) {
	VanguardPool pool{};
	Settlement origin = make_origin(5, 5, 20);
	Tribe tribe = make_tribe();
	tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
	give_resources(origin, 500, 300, 200);
	ASSERT_TRUE(assign_population(origin));

	const std::vector<HumanId> humans = make_humans(20);
	const std::span<const HumanId> members = std::span(humans).first(3);
	const TilePos target{.x = 14, .y = 10};
	const auto formed = form_vanguard(pool, origin, tribe, members, target);
	ASSERT_OK(formed);

	// 主城：人口 -3、资源按 200/100/50 扣除、岗位表同步移除。
	ASSERT_EQ(origin.population, 17u);
	ASSERT_EQ(origin.jobs.size(), 17u);
	ASSERT_EQ(stock_amount(origin.stock, data::ResourceKind::Grain), 300);
	ASSERT_EQ(stock_amount(origin.stock, data::ResourceKind::Wood), 200);
	ASSERT_EQ(stock_amount(origin.stock, data::ResourceKind::Stone), 150);

	// 队伍字段。
	ASSERT_EQ(pool.vanguards.size(), 1u);
	const Vanguard& vanguard = pool.vanguards[0];
	ASSERT_TRUE(vanguard.id == *formed);
	ASSERT_TRUE(vanguard.id.valid());
	ASSERT_TRUE(vanguard.origin == origin.id);
	ASSERT_EQ(vanguard.member_count, 3);
	ASSERT_TRUE(vanguard.members[0] == humans[0]);
	ASSERT_TRUE(vanguard.members[1] == humans[1]);
	ASSERT_TRUE(vanguard.members[2] == humans[2]);
	ASSERT_TRUE(vanguard.pos == origin.center);
	ASSERT_TRUE(vanguard.target == target);
	ASSERT_EQ(vanguard.supplies_days, 40); // P1.9/Q20：20 → 40 // default_supplies
	ASSERT_EQ(vanguard.travel_days, 0);
	ASSERT_EQ(vanguard.days_since_encounter, 0);
	ASSERT_FALSE(vanguard.arrived);
	ASSERT_FALSE(vanguard.settled);
	ASSERT_TRUE(vanguard.alive);

	// 第二支队伍 id 单调递增。
	give_resources(origin, 500, 300, 200);
	ASSERT_TRUE(assign_population(origin));
	const auto second =
		form_vanguard(pool, origin, tribe, std::span(humans).first(2), TilePos{.x = 20, .y = 20});
	ASSERT_OK(second);
	ASSERT_EQ(pool.vanguards.size(), 2u);
	ASSERT_TRUE(second->raw() > formed->raw());

	// 岗位表为空的聚落（sim 层尚未同步）不做归属校验，仍可组建。
	{
		VanguardPool fresh_pool{};
		Settlement fresh = make_origin(8, 8, 16);
		Tribe fresh_tribe = make_tribe();
		fresh_tribe.tech_mask = tech_bit(data::Tech::DugoutCanoe);
		give_resources(fresh, 500, 300, 200);
		const auto result =
			form_vanguard(fresh_pool, fresh, fresh_tribe, std::span(humans).first(5), TilePos{.x = 9, .y = 9});
		ASSERT_OK(result);
		ASSERT_EQ(fresh.population, 11u);
		ASSERT_TRUE(fresh.jobs.empty());
	}
}

TEST_CASE(tribe_vanguard, move_retargets_and_reports_errors) {
	VanguardPool pool{};
	Settlement origin = make_origin(5, 5, 20);
	Tribe tribe = make_tribe();
	tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
	give_resources(origin, 500, 300, 200);
	const std::vector<HumanId> humans = make_humans(20);
	const auto formed =
		form_vanguard(pool, origin, tribe, std::span(humans).first(2), TilePos{.x = 9, .y = 5});
	ASSERT_OK(formed);

	ASSERT_OK(move_vanguard(pool, *formed, TilePos{.x = 20, .y = 20}));
	ASSERT_TRUE(pool.vanguards[0].target == (TilePos{.x = 20, .y = 20}));
	ASSERT_FALSE(pool.vanguards[0].arrived);

	// 目标 = 当前位置 → 立即视为抵达。
	ASSERT_OK(move_vanguard(pool, *formed, origin.center));
	ASSERT_TRUE(pool.vanguards[0].arrived);

	const auto missing = move_vanguard(pool, VanguardId::from(99), origin.center);
	ASSERT_FALSE(missing.has_value());
	ASSERT_TRUE(missing.error() == core::Error::NotFound);

	pool.vanguards[0].alive = false;
	const auto dead = move_vanguard(pool, *formed, TilePos{.x = 1, .y = 1});
	ASSERT_FALSE(dead.has_value());
	ASSERT_TRUE(dead.error() == core::Error::EntityDead);

	pool.vanguards[0].alive = true;
	pool.vanguards[0].settled = true;
	const auto settled = move_vanguard(pool, *formed, TilePos{.x = 1, .y = 1});
	ASSERT_FALSE(settled.has_value());
	ASSERT_TRUE(settled.error() == core::Error::InvalidState);
}

TEST_CASE(tribe_vanguard, step_moves_along_axes_and_arrives) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout));

	VanguardPool pool{};
	Settlement origin = make_origin(5, 5, 20);
	Tribe tribe = make_tribe();
	tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
	give_resources(origin, 500, 300, 200);
	const std::vector<HumanId> humans = make_humans(20);
	const auto formed =
		form_vanguard(pool, origin, tribe, std::span(humans).first(3), TilePos{.x = 9, .y = 5});
	ASSERT_OK(formed);

	VanguardRules rules{};
	rules.encounter_chance_per_mille = 0; // 本用例只测移动
	core::Rng rng = core::Rng::from_stream(7, core::RngStream::Tribe);

	// (5,5) → (9,5)：4 天走完，每天口粮 -1、travel_days +1。
	for (int day = 1; day <= 3; ++day) {
		const VanguardStepResult result = step_vanguard(pool, *formed, map, layout, rng, rules);
		ASSERT_FALSE(result.arrived);
		ASSERT_FALSE(result.encounter.occurred);
		ASSERT_TRUE(pool.vanguards[0].pos == (TilePos{.x = 5 + day, .y = 5}));
		ASSERT_EQ(pool.vanguards[0].supplies_days, static_cast<uint8_t>(40 - day));
		ASSERT_EQ(pool.vanguards[0].travel_days, static_cast<uint16_t>(day));
	}
	const VanguardStepResult arrival = step_vanguard(pool, *formed, map, layout, rng, rules);
	ASSERT_TRUE(arrival.arrived);
	ASSERT_TRUE(pool.vanguards[0].arrived);
	ASSERT_TRUE(pool.vanguards[0].pos == (TilePos{.x = 9, .y = 5}));
	ASSERT_EQ(pool.vanguards[0].supplies_days, 36);
	ASSERT_EQ(pool.vanguards[0].travel_days, 4);

	// 已抵达：原地不耗粮。
	const VanguardStepResult idle = step_vanguard(pool, *formed, map, layout, rng, rules);
	ASSERT_TRUE(idle.arrived);
	ASSERT_EQ(pool.vanguards[0].supplies_days, 36);
	ASSERT_EQ(pool.vanguards[0].travel_days, 4);

	// 未知 id 返回全零结果（不崩溃）。
	const VanguardStepResult unknown = step_vanguard(pool, VanguardId::from(99), map, layout, rng, rules);
	ASSERT_FALSE(unknown.arrived);
	ASSERT_FALSE(unknown.settled);
	ASSERT_FALSE(unknown.encounter.occurred);
}

TEST_CASE(tribe_vanguard, step_detours_around_water_and_waits_when_blocked) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout));

	VanguardPool pool{};
	Settlement origin = make_origin(5, 5, 20);
	Tribe tribe = make_tribe();
	tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
	give_resources(origin, 500, 300, 200);
	const std::vector<HumanId> humans = make_humans(20);
	const auto formed =
		form_vanguard(pool, origin, tribe, std::span(humans).first(3), TilePos{.x = 7, .y = 7});
	ASSERT_OK(formed);

	// x 轴正前方是水 → 改走 y 轴。
	set_water(map, 6, 5);
	VanguardRules rules{};
	rules.encounter_chance_per_mille = 0;
	core::Rng rng = core::Rng::from_stream(11, core::RngStream::Tribe);
	(void)step_vanguard(pool, *formed, map, layout, rng, rules);
	ASSERT_TRUE(pool.vanguards[0].pos == (TilePos{.x = 5, .y = 6}));
	ASSERT_EQ(pool.vanguards[0].supplies_days, 39);

	// 两轴都被水挡住 → 原地等待一天，口粮照常 -1。
	VanguardPool blocked_pool{};
	Settlement blocked_origin = make_origin(10, 10, 20);
	give_resources(blocked_origin, 500, 300, 200);
	const auto blocked = form_vanguard(
		blocked_pool,
		blocked_origin,
		tribe,
		std::span(humans).first(3),
		TilePos{.x = 12, .y = 12}
	);
	ASSERT_OK(blocked);
	set_water(map, 11, 10);
	set_water(map, 10, 11);
	(void)step_vanguard(blocked_pool, *blocked, map, layout, rng, rules);
	ASSERT_TRUE(blocked_pool.vanguards[0].pos == (TilePos{.x = 10, .y = 10}));
	ASSERT_EQ(blocked_pool.vanguards[0].supplies_days, 39);
	ASSERT_EQ(blocked_pool.vanguards[0].travel_days, 1);
}

TEST_CASE(tribe_vanguard, supplies_exhaustion_kills_party) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout));

	VanguardPool pool{};
	Settlement origin = make_origin(5, 1, 20);
	Tribe tribe = make_tribe();
	tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
	give_resources(origin, 500, 300, 200);
	const std::vector<HumanId> humans = make_humans(20);
	const auto formed =
		form_vanguard(pool, origin, tribe, std::span(humans).first(3), TilePos{.x = 5, .y = 55});
	ASSERT_OK(formed);

	VanguardRules rules{};
	rules.encounter_chance_per_mille = 0;
	core::Rng rng = core::Rng::from_stream(13, core::RngStream::Tribe);
	for (int day = 0; day < 40; ++day) {
		const VanguardStepResult result = step_vanguard(pool, *formed, map, layout, rng, rules);
		ASSERT_FALSE(result.arrived);
		ASSERT_FALSE(result.encounter.occurred);
	}
	ASSERT_EQ(pool.vanguards[0].supplies_days, 0);
	ASSERT_FALSE(pool.vanguards[0].alive);
	ASSERT_FALSE(pool.vanguards[0].arrived);

	// 失活后不再移动、不再耗粮。
	const TilePos frozen = pool.vanguards[0].pos;
	const VanguardStepResult after_death = step_vanguard(pool, *formed, map, layout, rng, rules);
	ASSERT_FALSE(after_death.arrived);
	ASSERT_TRUE(pool.vanguards[0].pos == frozen);
	ASSERT_EQ(pool.vanguards[0].supplies_days, 0);
}

TEST_CASE(tribe_vanguard, encounter_victory_and_defeat) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout));

	// 胜利：5 人满编 party_power = 150 + 口粮 > 119（enemy 上限），必胜。
	{
		VanguardPool pool{};
		Settlement origin = make_origin(3, 3, 20);
		Tribe tribe = make_tribe();
		tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
		give_resources(origin, 500, 300, 200);
		const std::vector<HumanId> humans = make_humans(20);
		const auto formed =
			form_vanguard(pool, origin, tribe, std::span(humans).first(5), TilePos{.x = 3, .y = 25});
		ASSERT_OK(formed);

		VanguardRules rules{};
		rules.encounter_chance_per_mille = 1000; // 必定遭遇
		core::Rng rng = core::Rng::from_stream(17, core::RngStream::Tribe);
		const VanguardStepResult result = step_vanguard(pool, *formed, map, layout, rng, rules);
		ASSERT_TRUE(result.encounter.occurred);
		ASSERT_TRUE(result.encounter.party_won);
		ASSERT_EQ(result.encounter.members_lost, 0);
		ASSERT_FALSE(result.encounter.supplies_lost);
		ASSERT_TRUE(result.encounter.enemy_power >= 40u && result.encounter.enemy_power < 120u);
		ASSERT_EQ(pool.vanguards[0].member_count, 5);
		ASSERT_TRUE(pool.vanguards[0].alive);
		ASSERT_EQ(pool.vanguards[0].days_since_encounter, 0); // 遭遇后清零
	}

	// 战败：1 人 + 口粮 8 → party_power = 30 + 8 = 38 < 40（enemy 下限），必败且全损。
	{
		VanguardPool pool{};
		Settlement origin = make_origin(20, 3, 20);
		Tribe tribe = make_tribe();
		tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
		give_resources(origin, 500, 300, 200);
		const std::vector<HumanId> humans = make_humans(20);
		const auto formed =
			form_vanguard(pool, origin, tribe, std::span(humans).first(1), TilePos{.x = 20, .y = 25});
		ASSERT_OK(formed);
		pool.vanguards[0].member_count = 1;
		pool.vanguards[0].supplies_days = 9;

		VanguardRules rules{};
		rules.encounter_chance_per_mille = 1000;
		core::Rng rng = core::Rng::from_stream(19, core::RngStream::Tribe);
		const VanguardStepResult result = step_vanguard(pool, *formed, map, layout, rng, rules);
		ASSERT_TRUE(result.encounter.occurred);
		ASSERT_FALSE(result.encounter.party_won);
		ASSERT_EQ(result.encounter.members_lost, 1); // ceil(1 × 300‰) = 1
		ASSERT_TRUE(result.encounter.supplies_lost);
		ASSERT_EQ(pool.vanguards[0].member_count, 0);
		ASSERT_EQ(pool.vanguards[0].supplies_days, 5); // (9-1) × 2/3 = 5
		ASSERT_FALSE(pool.vanguards[0].alive);
	}
}

TEST_CASE(tribe_vanguard, settle_creates_new_settlement) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout));

	VanguardPool pool{};
	Settlement origin = make_origin(5, 5, 20);
	Tribe tribe = make_tribe();
	tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);
	give_resources(origin, 500, 300, 200);
	const std::vector<HumanId> humans = make_humans(20);
	const auto formed =
		form_vanguard(pool, origin, tribe, std::span(humans).first(3), TilePos{.x = 6, .y = 5});
	ASSERT_OK(formed);
	VanguardRules rules{};
	rules.encounter_chance_per_mille = 0;
	core::Rng rng = core::Rng::from_stream(23, core::RngStream::Tribe);
	(void)step_vanguard(pool, *formed, map, layout, rng, rules);
	ASSERT_TRUE(pool.vanguards[0].arrived);

	// 预先放一座 id=5 的聚落，验证新 id 从 6 起。
	std::vector<Settlement> settlements{};
	Settlement existing{};
	existing.id = SettlementId::from(5);
	existing.center = TilePos{.x = 20, .y = 20};
	settlements.push_back(existing);

	const auto settled = settle_vanguard(pool, *formed, settlements, tribe);
	ASSERT_OK(settled);
	ASSERT_EQ(settled->raw(), 6u);
	ASSERT_EQ(settlements.size(), 2u);
	ASSERT_TRUE(pool.vanguards[0].settled);

	const Settlement& founded = settlements[1];
	ASSERT_TRUE(founded.center == (TilePos{.x = 6, .y = 5}));
	ASSERT_TRUE(founded.owner == tribe.id);
	ASSERT_EQ(founded.population, 3);
	ASSERT_EQ(founded.territory_radius, 1);
	ASSERT_FALSE(founded.is_capital);
	// 初始建筑包只取建筑：小型氏族 4 座（图腾柱 + 2 茅草屋 + 小型粮窖），资源不入库。
	ASSERT_EQ(founded.improvements.size(), 4u);
	ASSERT_TRUE(stock_is_zero(founded.stock));
	// 幸存成员直接落到岗位上。
	ASSERT_EQ(founded.jobs.size(), 3u);
	ASSERT_EQ(settlement_capacity(founded), 16); // P1.9：BASE_CAMP_CAPACITY 4 → 8

	// 重复定居 → AlreadyExists。
	const auto twice = settle_vanguard(pool, *formed, settlements, tribe);
	ASSERT_FALSE(twice.has_value());
	ASSERT_TRUE(twice.error() == core::Error::AlreadyExists);

	// 未知 id → NotFound。
	const auto missing = settle_vanguard(pool, VanguardId::from(99), settlements, tribe);
	ASSERT_FALSE(missing.has_value());
	ASSERT_TRUE(missing.error() == core::Error::NotFound);

	// 未抵达 → InvalidState。
	{
		VanguardPool far_pool{};
		Settlement far_origin = make_origin(15, 15, 20);
		give_resources(far_origin, 500, 300, 200);
		const auto far = form_vanguard(
			far_pool,
			far_origin,
			tribe,
			std::span(humans).first(2),
			TilePos{.x = 25, .y = 25}
		);
		ASSERT_OK(far);
		const auto not_there = settle_vanguard(far_pool, *far, settlements, tribe);
		ASSERT_FALSE(not_there.has_value());
		ASSERT_TRUE(not_there.error() == core::Error::InvalidState);
	}

	// 失活 → EntityDead；目标格已有聚落 → AlreadyExists。
	{
		VanguardPool dead_pool{};
		Settlement dead_origin = make_origin(8, 20, 20);
		give_resources(dead_origin, 500, 300, 200);
		const auto dead_party = form_vanguard(
			dead_pool,
			dead_origin,
			tribe,
			std::span(humans).first(2),
			TilePos{.x = 9, .y = 20}
		);
		ASSERT_OK(dead_party);
		dead_pool.vanguards[0].alive = false;
		const auto dead_result = settle_vanguard(dead_pool, *dead_party, settlements, tribe);
		ASSERT_FALSE(dead_result.has_value());
		ASSERT_TRUE(dead_result.error() == core::Error::EntityDead);
	}
	{
		VanguardPool occupied_pool{};
		Settlement occupied_origin = make_origin(25, 5, 20);
		give_resources(occupied_origin, 500, 300, 200);
		const auto occupied_party = form_vanguard(
			occupied_pool,
			occupied_origin,
			tribe,
			std::span(humans).first(2),
			TilePos{.x = 20, .y = 20}
		);
		ASSERT_OK(occupied_party);
		occupied_pool.vanguards[0].pos = TilePos{.x = 20, .y = 20};
		occupied_pool.vanguards[0].arrived = true;
		const auto occupied_result =
			settle_vanguard(occupied_pool, *occupied_party, settlements, tribe);
		ASSERT_FALSE(occupied_result.has_value());
		ASSERT_TRUE(occupied_result.error() == core::Error::AlreadyExists);
	}
}

TEST_CASE(tribe_vanguard, transfer_resources_gate_and_amounts) {
	Tribe tribe = make_tribe();
	Settlement capital = make_origin(5, 5, 20);
	Settlement branch{};
	branch.id = SettlementId::from(2);
	branch.owner = tribe.id;
	branch.center = TilePos{.x = 20, .y = 20};

	// 未解锁驿道商路 → PrerequisiteMissing（且库存不变）。
	stock_add(capital.stock, data::ResourceKind::Grain, 100);
	const auto locked = transfer_resources(
		tribe,
		capital,
		branch,
		data::ResourceKind::Grain,
		40
	);
	ASSERT_FALSE(locked.has_value());
	ASSERT_TRUE(locked.error() == core::Error::PrerequisiteMissing);
	ASSERT_EQ(stock_amount(capital.stock, data::ResourceKind::Grain), 100);

	tribe.tech_mask = tech_bit(data::Tech::PostRoads);

	// 非法资源 / 自调拨 → InvalidArgument。
	const auto bad_kind = transfer_resources(
		tribe,
		capital,
		branch,
		static_cast<data::ResourceKind>(9),
		1
	);
	ASSERT_FALSE(bad_kind.has_value());
	ASSERT_TRUE(bad_kind.error() == core::Error::InvalidArgument);
	const auto self = transfer_resources(tribe, capital, capital, data::ResourceKind::Grain, 1);
	ASSERT_FALSE(self.has_value());
	ASSERT_TRUE(self.error() == core::Error::InvalidArgument);

	// 库存不足 → InsufficientResource，all-or-nothing。
	const auto short_amount = transfer_resources(
		tribe,
		capital,
		branch,
		data::ResourceKind::Grain,
		101
	);
	ASSERT_FALSE(short_amount.has_value());
	ASSERT_TRUE(short_amount.error() == core::Error::InsufficientResource);
	ASSERT_EQ(stock_amount(capital.stock, data::ResourceKind::Grain), 100);
	ASSERT_EQ(stock_amount(branch.stock, data::ResourceKind::Grain), 0);

	// 成功：扣/加各一笔；amount 0 是 no-op。
	ASSERT_OK(transfer_resources(tribe, capital, branch, data::ResourceKind::Grain, 40));
	ASSERT_EQ(stock_amount(capital.stock, data::ResourceKind::Grain), 60);
	ASSERT_EQ(stock_amount(branch.stock, data::ResourceKind::Grain), 40);
	ASSERT_OK(transfer_resources(tribe, capital, branch, data::ResourceKind::Grain, 0));
	ASSERT_EQ(stock_amount(capital.stock, data::ResourceKind::Grain), 60);
	ASSERT_EQ(stock_amount(branch.stock, data::ResourceKind::Grain), 40);
}

TEST_CASE(tribe_vanguard, total_population_sums_owned_settlements) {
	Tribe tribe = make_tribe();
	std::array<Settlement, 3> settlements{};
	settlements[0] = make_origin(5, 5, 20);
	settlements[1] = make_origin(10, 10, 7);
	settlements[1].owner = tribe.id;
	settlements[2] = make_origin(15, 15, 100);
	settlements[2].owner = TribeId::from(2); // 别的部落，不计入

	std::array<Settlement, 3> all = settlements;
	ASSERT_EQ(total_population(tribe, all), 27u);

	// 饱和到 uint16。
	std::array<Settlement, 1> huge{};
	huge[0] = make_origin(0, 0, 65535);
	ASSERT_EQ(total_population(tribe, huge), 65535u);
}

TEST_CASE(tribe_vanguard, same_seed_produces_identical_march) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout));

	Tribe tribe = make_tribe();
	tribe.tech_mask = tech_bit(data::Tech::Wheelbarrow);

	auto build_party = [&tribe](VanguardPool& pool, Settlement& origin) -> VanguardId {
		origin = make_origin(5, 5, 20);
		give_resources(origin, 500, 300, 200);
		const std::vector<HumanId> humans = make_humans(20);
		(void)assign_jobs(origin, humans);
		const auto formed = form_vanguard(
			pool,
			origin,
			tribe,
			std::span(humans).first(2),
			TilePos{.x = 5, .y = 28}
		);
		if (!formed.has_value()) {
			return VanguardId{};
		}
		// 压成 2 人 + 15 天口粮：遭遇会随 enemy 掷骰在胜/败之间变化，能真正测到随机分支。
		pool.vanguards[0].supplies_days = 15;
		return *formed;
	};

	VanguardPool pool_a{};
	VanguardPool pool_b{};
	Settlement origin_a{};
	Settlement origin_b{};
	const VanguardId id_a = build_party(pool_a, origin_a);
	const VanguardId id_b = build_party(pool_b, origin_b);
	ASSERT_TRUE(id_a.valid());
	ASSERT_TRUE(id_a == id_b);
	ASSERT_TRUE(same_vanguard(pool_a.vanguards[0], pool_b.vanguards[0]));

	VanguardRules rules{};
	rules.encounter_chance_per_mille = 1000; // 每步必遭遇，放大随机路径覆盖面
	core::Rng rng_a = core::Rng::from_stream(0xDEADBEEFull, core::RngStream::Tribe);
	core::Rng rng_b = core::Rng::from_stream(0xDEADBEEFull, core::RngStream::Tribe);

	bool saw_encounter = false;
	bool saw_arrival = false;
	for (int day = 0; day < 15; ++day) {
		const VanguardStepResult result_a = step_vanguard(pool_a, id_a, map, layout, rng_a, rules);
		const VanguardStepResult result_b = step_vanguard(pool_b, id_b, map, layout, rng_b, rules);
		ASSERT_EQ(result_a.arrived, result_b.arrived);
		ASSERT_EQ(result_a.settled, result_b.settled);
		ASSERT_TRUE(same_encounter(result_a.encounter, result_b.encounter));
		ASSERT_TRUE(same_vanguard(pool_a.vanguards[0], pool_b.vanguards[0]));
		ASSERT_EQ(rng_a.calls(), rng_b.calls());
		if (result_a.encounter.occurred) {
			saw_encounter = true;
		}
		if (result_a.arrived) {
			saw_arrival = true;
			break;
		}
	}
	ASSERT_TRUE(saw_encounter); // 15 步内必触发遭遇，避免测试空转
	(void)saw_arrival;
}


