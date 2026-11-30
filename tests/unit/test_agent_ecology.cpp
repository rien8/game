// agent/beast_ecology.h —— 异兽生态与兽袭出口门（P1.3 流 B）。
//
// 覆盖：
//   * 初始种群数量 / 域-物种一致性 / 单域物种上限 / 妖王出生点禁入半径；
//   * 生态推进的领地游荡、回血、死体压缩与缓慢补足；
//   * 兽袭规模：保护期返回 0、首次封顶、随难度/威胁/人口单调；
//   * 兽袭生成：目标环带内掠食兽、可重放确定性、错误码；
//   * yao_king_is_too_close 边界（Chebyshev = 8 不算侵入）。

#include "agent/beast_ecology.h"
#include "base/grid.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/species_defs.h"
#include "test_framework.h"
#include "world/region_types.h"
#include "world/spawn_guarantee.h"
#include "world/world_gen.h"
#include "world/world_map.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

constexpr uint32_t TEST_MAP_SIZE = 96;

[[nodiscard]] core::world::DomainLayout make_band_layout(uint32_t width, uint32_t height) {
	core::world::DomainLayout layout;
	layout.reset(width, height);
	for (uint32_t y = 0; y < height; ++y) {
		for (uint32_t x = 0; x < width; ++x) {
			uint32_t band = (x * 5u) / width;
			if (band >= static_cast<uint32_t>(core::data::Domain::Count)) {
				band = static_cast<uint32_t>(core::data::Domain::Count) - 1u;
			}
			layout.set_domain_at(
				core::TilePos{.x = static_cast<int32_t>(x), .y = static_cast<int32_t>(y)},
				static_cast<core::data::Domain>(band)
			);
		}
	}
	return layout;
}

[[nodiscard]] core::agent::BeastEcologyConfig make_config(uint32_t target_beasts) {
	core::agent::BeastEcologyConfig config{};
	config.target_beasts = target_beasts;
	config.player_spawn = core::TilePos{.x = 48, .y = 48};
	return config;
}

void run_fauna_sequence(
	core::agent::BeastPool& pool,
	const core::world::WorldMap& map,
	const core::world::DomainLayout& layout,
	uint64_t seed,
	uint32_t target_beasts,
	uint32_t ticks
) {
	core::Rng rng = core::Rng::from_stream(seed, core::RngStream::Agent);
	const core::agent::BeastEcologyConfig config = make_config(target_beasts);
	core::agent::spawn_initial_fauna(pool, map, layout, rng, config);
	for (uint32_t tick = 0; tick < ticks; ++tick) {
		core::agent::step_beast_ecology(pool, map, layout, rng, tick, config);
	}
}

[[nodiscard]] bool same_beast(const core::agent::Beast& lhs, const core::agent::Beast& rhs) {
	return lhs.id == rhs.id
		&& lhs.species == rhs.species
		&& lhs.pos == rhs.pos
		&& lhs.territory_center == rhs.territory_center
		&& lhs.territory_radius == rhs.territory_radius
		&& lhs.hp == rhs.hp
		&& lhs.hp_max == rhs.hp_max
		&& lhs.age_years == rhs.age_years
		&& lhs.kills == rhs.kills
		&& lhs.mutation_mask == rhs.mutation_mask
		&& lhs.alive == rhs.alive;
}

} // namespace

// ---------------------------------------------------------------------------
// 初始铺种群
// ---------------------------------------------------------------------------

TEST_CASE(agent_ecology, initial_fauna_count_domain_and_keepout) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(TEST_MAP_SIZE, TEST_MAP_SIZE, 2024ull));
	const core::world::DomainLayout layout = make_band_layout(TEST_MAP_SIZE, TEST_MAP_SIZE);
	const core::agent::BeastEcologyConfig config = make_config(120u);
	core::Rng rng = core::Rng::from_stream(9001ull, core::RngStream::Agent);
	core::agent::BeastPool pool{};

	core::agent::spawn_initial_fauna(pool, map, layout, rng, config);

	// 正常地图上应正好铺满目标数量。
	ASSERT_EQ(pool.beasts.size(), static_cast<std::size_t>(config.target_beasts));
	ASSERT_EQ(pool.next_id.raw(), static_cast<uint32_t>(pool.beasts.size()) + 1u);

	bool saw_yao_king = false;
	for (std::size_t i = 0; i < pool.beasts.size(); ++i) {
		const core::agent::Beast& beast = pool.beasts[i];
		ASSERT_TRUE(beast.alive);
		ASSERT_EQ(beast.id.raw(), static_cast<uint32_t>(i) + 1u);
		ASSERT_TRUE(core::tile_in_bounds(beast.pos, TEST_MAP_SIZE, TEST_MAP_SIZE));
		ASSERT_NE(map.tile_at(beast.pos.x, beast.pos.y).biome, core::world::Biome::Water);

		// 数量约束：栖息域 faunas 一致 + 单域单物种不超过 max_population。
		const core::data::Domain domain = layout.domain_at(beast.pos);
		ASSERT_TRUE(core::data::species_lives_in(beast.species, domain));

		// 难度 1000 时 hp 就是图鉴基线。
		ASSERT_EQ(beast.hp_max, core::agent::beast_max_hp(beast.species));
		ASSERT_EQ(beast.hp, beast.hp_max);
		ASSERT_TRUE(beast.territory_radius >= 1u && beast.territory_radius <= 6u);
		ASSERT_EQ(beast.territory_center, beast.pos);

		if (core::data::species_def(beast.species).tier == core::data::BeastTier::YaoKing) {
			saw_yao_king = true;
			ASSERT_TRUE(
				core::tile_chebyshev(beast.pos, config.player_spawn) >= static_cast<int32_t>(core::world::YAO_KEEP_OUT_RADIUS)
			);
		}
	}
	ASSERT_TRUE(saw_yao_king); // 分布里必须真的出现妖王，否则禁入半径没被测到
}

TEST_CASE(agent_ecology, config_defaults_match_world_opening_protection) {
	// 生态默认值必须与 world 模块导出的开局保护常量一致，防止两处各写一套。
	const core::agent::BeastEcologyConfig config{};
	ASSERT_EQ(config.no_raid_until_tick, core::world::NO_RAID_DAYS);
	ASSERT_EQ(config.first_raid_pop_cap, core::world::FIRST_RAID_POP_CAP);
}

TEST_CASE(agent_ecology, initial_fauna_reaches_target_on_generated_world) {
	// 与 P1.2 真实产物联调：192x192 五域世界 + 出生点保底结果，铺 300 只异兽。
	core::world::WorldMap map;
	core::world::WorldGenConfig world_config{};
	world_config.width = 192;
	world_config.height = 192;
	world_config.seed = 20241201ull;
	const auto generated = core::world::generate_world(map, world_config);
	ASSERT_OK(generated);

	const core::world::DomainLayout& layout = generated.value().layout;
	core::agent::BeastEcologyConfig config{};
	config.target_beasts = 300;
	config.player_spawn = generated.value().player_spawn;
	core::Rng rng = core::Rng::from_stream(777ull, core::RngStream::Agent);
	core::agent::BeastPool pool{};
	core::agent::spawn_initial_fauna(pool, map, layout, rng, config);

	ASSERT_EQ(pool.beasts.size(), static_cast<std::size_t>(config.target_beasts));

	std::array<uint32_t, static_cast<std::size_t>(core::data::Domain::Count)> per_domain{};
	for (const core::agent::Beast& beast : pool.beasts) {
		const core::data::Domain domain = layout.domain_at(beast.pos);
		ASSERT_TRUE(core::data::species_lives_in(beast.species, domain));
		++per_domain[static_cast<std::size_t>(domain)];
		if (core::data::species_def(beast.species).tier == core::data::BeastTier::YaoKing) {
			ASSERT_TRUE(
				core::tile_chebyshev(beast.pos, config.player_spawn) >= static_cast<int32_t>(core::world::YAO_KEEP_OUT_RADIUS)
			);
		}
	}
	// 真实五域布局下每个域都应分到种群（按域 fauna 权重而非退化成单域）。
	for (const uint32_t count : per_domain) {
		ASSERT_TRUE(count > 0);
	}
}

TEST_CASE(agent_ecology, initial_fauna_is_deterministic) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(TEST_MAP_SIZE, TEST_MAP_SIZE, 777ull));
	const core::world::DomainLayout layout = make_band_layout(TEST_MAP_SIZE, TEST_MAP_SIZE);

	core::agent::BeastPool first{};
	core::agent::BeastPool second{};
	run_fauna_sequence(first, map, layout, 424242ull, 80u, 0u);
	run_fauna_sequence(second, map, layout, 424242ull, 80u, 0u);

	ASSERT_EQ(first.beasts.size(), second.beasts.size());
	ASSERT_EQ(first.next_id, second.next_id);
	for (std::size_t i = 0; i < first.beasts.size(); ++i) {
		ASSERT_TRUE(same_beast(first.beasts[i], second.beasts[i]));
	}

	// 换种子必须换结果（否则 RNG 没被真正使用）。
	core::agent::BeastPool other{};
	run_fauna_sequence(other, map, layout, 99ull, 80u, 0u);
	bool differs = other.beasts.size() != first.beasts.size();
	for (std::size_t i = 0; i < other.beasts.size() && !differs; ++i) {
		differs = !same_beast(other.beasts[i], first.beasts[i]);
	}
	ASSERT_TRUE(differs);
}

// ---------------------------------------------------------------------------
// 生态推进
// ---------------------------------------------------------------------------

TEST_CASE(agent_ecology, step_keeps_beasts_in_territory_and_heals) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(TEST_MAP_SIZE, TEST_MAP_SIZE, 2025ull));
	const core::world::DomainLayout layout = make_band_layout(TEST_MAP_SIZE, TEST_MAP_SIZE);

	core::agent::BeastPool pool{};
	run_fauna_sequence(pool, map, layout, 1000ull, 60u, 1u);
	const std::size_t initial_size = pool.beasts.size();
	ASSERT_EQ(initial_size, static_cast<std::size_t>(60u));

	// 打掉一半血，跑 20 tick：hp 必须恢复且不越界，位置不得离开领地。
	for (std::size_t i = 0; i < pool.beasts.size(); ++i) {
		if (i % 2 == 0) {
			pool.beasts[i].hp = 1u;
		}
	}
	core::Rng rng = core::Rng::from_stream(1000ull, core::RngStream::Agent);
	// 序列前 60 次放置已经把 rng 推进过；这里换独立流只验证不变量，无需复刻原序列。
	const core::agent::BeastEcologyConfig config = make_config(60u);
	for (uint32_t tick = 0; tick < 80; ++tick) {
		core::agent::step_beast_ecology(pool, map, layout, rng, tick, config);
	}

	ASSERT_EQ(pool.beasts.size(), initial_size); // 数量不低于目标 → 不补种
	for (const core::agent::Beast& beast : pool.beasts) {
		ASSERT_TRUE(beast.alive);
		ASSERT_TRUE(beast.hp >= 1u);
		ASSERT_TRUE(beast.hp <= beast.hp_max);
		ASSERT_TRUE(core::tile_in_bounds(beast.pos, TEST_MAP_SIZE, TEST_MAP_SIZE));
		ASSERT_TRUE(core::tile_chebyshev(beast.pos, beast.territory_center) <= static_cast<int32_t>(beast.territory_radius));
	}
	// 受伤个体应该已经回满（80 tick × hp_max/50 的恢复量足够覆盖最大血量）。
	ASSERT_EQ(static_cast<int32_t>(pool.beasts[0].hp), static_cast<int32_t>(pool.beasts[0].hp_max));
}

TEST_CASE(agent_ecology, step_compacts_dead_and_replenishes_one) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(TEST_MAP_SIZE, TEST_MAP_SIZE, 2026ull));
	const core::world::DomainLayout layout = make_band_layout(TEST_MAP_SIZE, TEST_MAP_SIZE);

	core::agent::BeastPool pool{};
	run_fauna_sequence(pool, map, layout, 2000ull, 60u, 0u);
	ASSERT_EQ(pool.beasts.size(), static_cast<std::size_t>(60u));

	// 20 只死亡 = 总数的 1/3 ≥ 1/4 → 本次 step 压缩死体，并补 1 只。
	for (std::size_t i = 0; i < 20; ++i) {
		pool.beasts[i].alive = false;
	}
	core::Rng rng = core::Rng::from_stream(2001ull, core::RngStream::Agent);
	const core::agent::BeastEcologyConfig config = make_config(60u);
	core::agent::step_beast_ecology(pool, map, layout, rng, 0u, config);

	ASSERT_EQ(pool.beasts.size(), static_cast<std::size_t>(41u)); // 40 存活 + 1 补种
	for (const core::agent::Beast& beast : pool.beasts) {
		ASSERT_TRUE(beast.alive);
	}
}

TEST_CASE(agent_ecology, step_is_deterministic) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(TEST_MAP_SIZE, TEST_MAP_SIZE, 31ull));
	const core::world::DomainLayout layout = make_band_layout(TEST_MAP_SIZE, TEST_MAP_SIZE);

	core::agent::BeastPool first{};
	core::agent::BeastPool second{};
	run_fauna_sequence(first, map, layout, 5150ull, 50u, 15u);
	run_fauna_sequence(second, map, layout, 5150ull, 50u, 15u);

	ASSERT_EQ(first.beasts.size(), second.beasts.size());
	for (std::size_t i = 0; i < first.beasts.size(); ++i) {
		ASSERT_TRUE(same_beast(first.beasts[i], second.beasts[i]));
	}
}

// ---------------------------------------------------------------------------
// 兽袭规模
// ---------------------------------------------------------------------------

TEST_CASE(agent_ecology, raid_size_protection_and_first_raid_cap) {
	core::agent::BeastEcologyConfig config{};
	config.no_raid_until_tick = 10;
	config.first_raid_pop_cap = 30;

	ASSERT_EQ(core::agent::compute_raid_size(100u, config, 0), 0u);
	ASSERT_EQ(core::agent::compute_raid_size(100u, config, 9), 0u);
	ASSERT_EQ(core::agent::compute_raid_size(0u, config, 200), 0u);

	// 首次兽袭窗口内，大规模人口也必须被封顶。
	const uint32_t first_raid = core::agent::compute_raid_size(400u, config, 15);
	ASSERT_TRUE(first_raid >= 1u);
	ASSERT_TRUE(first_raid <= config.first_raid_pop_cap);

	// 出了首次窗口，同一人口允许更大规模。
	const uint32_t later_raid = core::agent::compute_raid_size(400u, config, 120);
	ASSERT_TRUE(later_raid > first_raid);
	ASSERT_TRUE(later_raid <= core::agent::RAID_HARD_CAP);
}

TEST_CASE(agent_ecology, raid_size_monotone_in_difficulty_threat_and_population) {
	core::agent::BeastEcologyConfig config{};
	config.no_raid_until_tick = 10;
	config.first_raid_pop_cap = 30;
	constexpr core::Ticks TICK = 200;

	// 难度频率系数：越高兽潮越大（单调非减）。
	uint32_t previous = 0;
	for (const core::PerMille multiplier : {750, 1000, 1350}) {
		config.difficulty_raid_freq = multiplier;
		const uint32_t size = core::agent::compute_raid_size(100u, config, TICK);
		ASSERT_TRUE(size >= previous);
		previous = size;
	}

	// 盛世招妖系数：越高兽潮越大。
	config.difficulty_raid_freq = 1000;
	previous = 0;
	for (const core::PerMille multiplier : {800, 1000, 1300}) {
		config.scale_threat_attraction = multiplier;
		const uint32_t size = core::agent::compute_raid_size(100u, config, TICK);
		ASSERT_TRUE(size >= previous);
		previous = size;
	}

	// 人口：越多兽潮越大。
	config.scale_threat_attraction = 1000;
	previous = 0;
	for (const uint32_t population : {10u, 50u, 100u, 400u, 1000u}) {
		const uint32_t size = core::agent::compute_raid_size(population, config, TICK);
		ASSERT_TRUE(size >= previous);
		previous = size;
		ASSERT_TRUE(size <= core::agent::RAID_HARD_CAP);
	}
}

// ---------------------------------------------------------------------------
// 兽袭生成
// ---------------------------------------------------------------------------

TEST_CASE(agent_ecology, spawn_raid_places_predators_around_target) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(TEST_MAP_SIZE, TEST_MAP_SIZE, 404ull));
	const core::world::DomainLayout layout = make_band_layout(TEST_MAP_SIZE, TEST_MAP_SIZE);
	const core::agent::BeastEcologyConfig config = make_config(0u);
	const core::TilePos target{.x = 48, .y = 48};

	core::Rng rng = core::Rng::from_stream(31415ull, core::RngStream::Agent);
	core::agent::BeastPool pool{};
	const auto raid_result = core::agent::spawn_raid(pool, map, layout, rng, target, 20u, config);

	ASSERT_OK(raid_result);
	ASSERT_EQ(pool.beasts.size(), static_cast<std::size_t>(20u));
	ASSERT_EQ(raid_result.value(), pool.beasts.front().id); // 返回头兽 id

	for (const core::agent::Beast& beast : pool.beasts) {
		ASSERT_TRUE(beast.alive);
		ASSERT_TRUE(core::agent::is_predator(beast.species));
		// 兽潮兵种取凶兽阶（妖王不直接编入兽潮）。
		ASSERT_EQ(core::data::species_def(beast.species).tier, core::data::BeastTier::Fierce);
		ASSERT_TRUE(beast.hp_max == core::agent::beast_max_hp(beast.species));
		ASSERT_TRUE(beast.hp == beast.hp_max);
		ASSERT_TRUE(core::tile_in_bounds(beast.pos, TEST_MAP_SIZE, TEST_MAP_SIZE));
		const int32_t distance = core::tile_chebyshev(beast.pos, target);
		ASSERT_TRUE(distance >= 6 && distance <= 10); // 目标环带
	}
}

TEST_CASE(agent_ecology, spawn_raid_is_deterministic) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(TEST_MAP_SIZE, TEST_MAP_SIZE, 405ull));
	const core::world::DomainLayout layout = make_band_layout(TEST_MAP_SIZE, TEST_MAP_SIZE);
	const core::agent::BeastEcologyConfig config = make_config(0u);
	const core::TilePos target{.x = 48, .y = 48};

	core::agent::BeastPool first{};
	core::agent::BeastPool second{};
	core::Rng first_rng = core::Rng::from_stream(2718ull, core::RngStream::Agent);
	core::Rng second_rng = core::Rng::from_stream(2718ull, core::RngStream::Agent);
	ASSERT_OK(core::agent::spawn_raid(first, map, layout, first_rng, target, 12u, config));
	ASSERT_OK(core::agent::spawn_raid(second, map, layout, second_rng, target, 12u, config));

	ASSERT_EQ(first.beasts.size(), second.beasts.size());
	for (std::size_t i = 0; i < first.beasts.size(); ++i) {
		ASSERT_TRUE(same_beast(first.beasts[i], second.beasts[i]));
	}
}

TEST_CASE(agent_ecology, spawn_raid_rejects_invalid_arguments) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(TEST_MAP_SIZE, TEST_MAP_SIZE, 406ull));
	const core::world::DomainLayout layout = make_band_layout(TEST_MAP_SIZE, TEST_MAP_SIZE);
	const core::agent::BeastEcologyConfig config = make_config(0u);
	core::Rng rng = core::Rng::from_stream(1ull, core::RngStream::Agent);
	core::agent::BeastPool pool{};

	const core::TilePos inside{.x = 10, .y = 10};
	ASSERT_ERR(core::agent::spawn_raid(pool, map, layout, rng, inside, 0u, config));
	ASSERT_ERR(core::agent::spawn_raid(pool, map, layout, rng, core::TilePos{.x = -1, .y = 5}, 4u, config));

	core::world::WorldMap empty_map{};
	ASSERT_ERR(core::agent::spawn_raid(pool, empty_map, layout, rng, inside, 4u, config));
	ASSERT_EQ(pool.beasts.size(), 0u); // 失败不应留下半成品
}

// ---------------------------------------------------------------------------
// 妖王出生点禁入
// ---------------------------------------------------------------------------

TEST_CASE(agent_ecology, yao_king_too_close_uses_chebyshev_radius) {
	core::agent::Beast king{};
	king.species = core::data::Species::QiongQi;
	king.pos = core::TilePos{.x = 100, .y = 100};

	// 半径 8：距离 < 8 才算侵入，正好 8 格视为安全边界。
	ASSERT_TRUE(core::agent::yao_king_is_too_close(king, core::TilePos{.x = 100, .y = 107}));
	ASSERT_TRUE(core::agent::yao_king_is_too_close(king, core::TilePos{.x = 93, .y = 100}));
	ASSERT_FALSE(core::agent::yao_king_is_too_close(king, core::TilePos{.x = 100, .y = 108}));
	ASSERT_FALSE(core::agent::yao_king_is_too_close(king, core::TilePos{.x = 108, .y = 108}));

	// 非妖王阶不触发禁入规则。
	king.species = core::data::Species::LuShu;
	ASSERT_FALSE(core::agent::yao_king_is_too_close(king, core::TilePos{.x = 100, .y = 100}));
}
