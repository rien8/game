// 聚灵潮汐单测（P1.5 出口门）：
//   1. 30~45 天调度一次（400 tick 至少 8 次）、半径 3~5、天材地宝 2~4 件；
//   2. 预警 3 天 → 爆发 → 消退的三阶段与事件顺序（Warned → Burst → Faded）；
//   3. 事件按聚灵 id 升序产出；
//   4. 同 seed 同序列（确定性 / G4）；
//   5. inside_surge 与 count_active_surges 的阶段语义。

#include "heaven/heaven_law.h"

#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/rng.h"
#include "test_framework.h"
#include "world/map_types.h"
#include "world/world_map.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

using core::Tick;
using core::TilePos;
using core::heaven::HeavenConfig;
using core::heaven::HeavenState;
using core::heaven::QiSurge;
using core::heaven::SurgeEvent;
using core::heaven::SurgePhase;
using core::world::WorldMap;

constexpr uint32_t TEST_MAP_SIDE = 32;

[[nodiscard]] bool build_map(WorldMap& map, uint64_t seed) {
	return map.generate(TEST_MAP_SIDE, TEST_MAP_SIDE, seed).has_value();
}

[[nodiscard]] QiSurge make_surge(
	uint32_t raw_id,
	int32_t x,
	int32_t y,
	uint16_t warn_ticks,
	uint16_t active_ticks,
	SurgePhase phase
) {
	QiSurge surge{};
	surge.id = core::QiSurgeId::from(raw_id);
	surge.center = TilePos{.x = x, .y = y};
	surge.radius = 3;
	surge.warn_ticks = warn_ticks;
	surge.active_ticks = active_ticks;
	surge.elapsed = 0;
	surge.phase = phase;
	surge.treasures = {};
	surge.treasure_count = 0;
	surge.contested_by = 0;
	return surge;
}

// 一段 run 的完整轨迹：每次调度的聚灵点快照、写完的 next_surge_tick、全部事件。
struct SurgeTrace {
	std::vector<QiSurge> scheduled{};
	std::vector<Tick> marked_ticks{};
	std::vector<SurgeEvent> events{};
	uint64_t rng_calls{};
};

[[nodiscard]] SurgeTrace trace(int32_t days, uint64_t seed) {
	SurgeTrace result{};
	WorldMap map{};
	if (!build_map(map, seed * 31u + 7u)) {
		return result;
	}
	HeavenState state{};
	const HeavenConfig config{};
	core::Rng rng = core::Rng::from_stream(seed, core::RngStream::Heaven);
	for (int32_t day = 0; day < days; ++day) {
		const Tick tick = static_cast<Tick>(day);
		if (tick >= state.next_surge_tick) {
			const auto scheduled = core::heaven::schedule_surge(state, map, rng, tick, config);
			if (scheduled.has_value()) {
				result.scheduled.push_back(state.surges.back());
				result.marked_ticks.push_back(state.next_surge_tick);
			}
		}
		core::heaven::step_surges(state, map, rng, tick, config, result.events);
	}
	result.rng_calls = rng.calls();
	return result;
}

} // namespace

TEST_CASE(heaven_surge, schedule_cadence_is_thirty_to_forty_five_days) {
	// 400 tick ≈ 400 天，按 30~45 天一次至少应有 8 次调度（默认频率倍率 1000）。
	const SurgeTrace trace_400 = trace(400, 20261201ull);
	ASSERT_TRUE(trace_400.scheduled.size() >= 8u);
	ASSERT_EQ(trace_400.scheduled.size(), trace_400.marked_ticks.size());

	core::QiSurgeId previous_id{};
	for (const QiSurge& surge : trace_400.scheduled) {
		// 半径与宝物件数落在契约区间内。
		ASSERT_TRUE(surge.radius >= core::heaven::SURGE_RADIUS_MIN);
		ASSERT_TRUE(surge.radius <= core::heaven::SURGE_RADIUS_MAX);
		ASSERT_TRUE(surge.treasure_count >= 2);
		ASSERT_TRUE(surge.treasure_count <= 4);
		ASSERT_EQ(surge.warn_ticks, static_cast<uint16_t>(3));
		ASSERT_EQ(surge.active_ticks, static_cast<uint16_t>(20));
		ASSERT_EQ(surge.elapsed, static_cast<uint16_t>(0));
		ASSERT_EQ(static_cast<int>(surge.phase), static_cast<int>(SurgePhase::Warning));
		ASSERT_TRUE(surge.center.x >= 0);
		ASSERT_TRUE(surge.center.x < static_cast<int32_t>(TEST_MAP_SIDE));
		ASSERT_TRUE(surge.center.y >= 0);
		ASSERT_TRUE(surge.center.y < static_cast<int32_t>(TEST_MAP_SIDE));
		// id 严格递增（state.surges 恒为 id 升序）。
		ASSERT_TRUE(surge.id.raw() > previous_id.raw());
		previous_id = surge.id;
		for (std::size_t slot = 0; slot < static_cast<std::size_t>(surge.treasure_count); ++slot) {
			ASSERT_TRUE(static_cast<uint8_t>(surge.treasures[slot])
						< static_cast<uint8_t>(core::heaven::TreasureKind::Count));
		}
	}

	// 相邻两次调度之间的间隔必须落在 30~45 天（默认 surge_frequency_mul == 1000）。
	for (std::size_t index = 0; index < trace_400.marked_ticks.size(); ++index) {
		const Tick previous = index == 0 ? 0 : trace_400.marked_ticks[index - 1];
		const Tick period = trace_400.marked_ticks[index] - previous;
		ASSERT_TRUE(period >= 30);
		ASSERT_TRUE(period <= 45);
	}
}

TEST_CASE(heaven_surge, warning_three_days_then_burst_then_fade) {
	WorldMap map{};
	ASSERT_TRUE(build_map(map, 424242ull));
	HeavenState state{};
	const HeavenConfig config{};
	core::Rng rng = core::Rng::from_stream(424242ull, core::RngStream::Heaven);
	const auto scheduled = core::heaven::schedule_surge(state, map, rng, 0, config);
	ASSERT_OK(scheduled);
	ASSERT_EQ(state.surges.size(), 1u);
	const QiSurge snapshot = state.surges.front();
	ASSERT_EQ(snapshot.warn_ticks, static_cast<uint16_t>(3));

	// 把中心格灵气压到 50，便于观察 Active 期每 tick +0.5 的抬升。
	const std::size_t center_index = static_cast<std::size_t>(snapshot.center.y) * TEST_MAP_SIDE
		+ static_cast<std::size_t>(snapshot.center.x);
	map.tiles_mutable()[center_index].qi = 50.0f;
	map.refresh_after_external_edit();

	std::vector<SurgeEvent> events;
	Tick tick = 1;

	// 预警第 1 tick：播报 Warned，仍处 Warning。
	core::heaven::step_surges(state, map, rng, tick, config, events);
	ASSERT_EQ(events.size(), 1u);
	ASSERT_EQ(static_cast<int>(events[0].kind), static_cast<int>(SurgeEvent::Kind::Warned));
	ASSERT_EQ(events[0].surge.raw(), snapshot.id.raw());
	ASSERT_EQ(events[0].radius, snapshot.radius);
	ASSERT_EQ(static_cast<int>(state.surges.front().phase), static_cast<int>(SurgePhase::Warning));

	// 预警共 3 天：第 2、3 tick 仍不爆发、不抬升灵气。
	for (int32_t day = 2; day <= 3; ++day) {
		++tick;
		core::heaven::step_surges(state, map, rng, tick, config, events);
		ASSERT_EQ(events.size(), 1u);
		ASSERT_EQ(static_cast<int>(state.surges.front().phase), static_cast<int>(SurgePhase::Warning));
	}
	ASSERT_NEAR(map.tile_at(snapshot.center.x, snapshot.center.y).qi, 50.0f, 0.0001f);

	// 预警 3 天后（第 4 tick）转 Active：播报 Burst 并开始抬升灵气。
	++tick;
	core::heaven::step_surges(state, map, rng, tick, config, events);
	ASSERT_EQ(events.size(), 2u);
	ASSERT_EQ(static_cast<int>(events[1].kind), static_cast<int>(SurgeEvent::Kind::Burst));
	ASSERT_EQ(static_cast<int>(state.surges.front().phase), static_cast<int>(SurgePhase::Active));
	ASSERT_EQ(core::heaven::count_active_surges(state), 1u);
	ASSERT_NEAR(map.tile_at(snapshot.center.x, snapshot.center.y).qi, 50.5f, 0.0001f);
	ASSERT_TRUE(core::heaven::inside_surge(state.surges, snapshot.center));

	// Active 持续 20 tick：到第 4+20 = 24 tick 转 Fading。
	while (tick < 24) {
		++tick;
		core::heaven::step_surges(state, map, rng, tick, config, events);
	}
	ASSERT_EQ(static_cast<int>(state.surges.front().phase), static_cast<int>(SurgePhase::Fading));
	ASSERT_EQ(events.size(), 3u);
	ASSERT_EQ(static_cast<int>(events[2].kind), static_cast<int>(SurgeEvent::Kind::Faded));
	// 20 个 Active tick 各 +0.5，Fading 起不再抬升。
	ASSERT_NEAR(map.tile_at(snapshot.center.x, snapshot.center.y).qi, 60.0f, 0.0001f);
	ASSERT_EQ(core::heaven::count_active_surges(state), 0u);
	ASSERT_TRUE(core::heaven::inside_surge(state.surges, snapshot.center)); // Fading 仍在影响范围

	// Fading 再持续 warn_ticks(3) tick：第 25、26 tick 仍是 Fading，第 27 tick 移除。
	for (int32_t day = 25; day <= 26; ++day) {
		++tick;
		core::heaven::step_surges(state, map, rng, tick, config, events);
		ASSERT_EQ(state.surges.size(), 1u);
		ASSERT_EQ(static_cast<int>(state.surges.front().phase), static_cast<int>(SurgePhase::Fading));
	}
	++tick;
	core::heaven::step_surges(state, map, rng, tick, config, events);
	ASSERT_TRUE(state.surges.empty());
	ASSERT_EQ(events.size(), 3u);
}

TEST_CASE(heaven_surge, events_are_emitted_in_surge_id_order) {
	WorldMap map{};
	ASSERT_TRUE(build_map(map, 777001ull));
	HeavenState state{};
	const HeavenConfig config{};
	core::Rng rng = core::Rng::from_stream(777001ull, core::RngStream::Heaven);

	// 手工放两条同 tick、同相位长度的聚灵点：事件必须按 id 升序（Warned → Burst → Faded）。
	state.surges.push_back(make_surge(1u, 5, 5, 1, 1, SurgePhase::Warning));
	state.surges.push_back(make_surge(2u, 20, 20, 1, 1, SurgePhase::Warning));

	std::vector<SurgeEvent> events;
	for (Tick tick = 1; tick <= 4; ++tick) {
		core::heaven::step_surges(state, map, rng, tick, config, events);
	}
	ASSERT_EQ(events.size(), 6u);
	const std::array<SurgeEvent::Kind, 6> expected_kinds = {
		SurgeEvent::Kind::Warned,
		SurgeEvent::Kind::Warned,
		SurgeEvent::Kind::Burst,
		SurgeEvent::Kind::Burst,
		SurgeEvent::Kind::Faded,
		SurgeEvent::Kind::Faded,
	};
	for (std::size_t index = 0; index < expected_kinds.size(); ++index) {
		ASSERT_EQ(static_cast<int>(events[index].kind), static_cast<int>(expected_kinds[index]));
		// 同一 tick 内按 id 升序；两条聚灵点的 id 分别落在奇数 / 偶数位。
		const uint32_t expected_id = (index % 2u == 0u) ? 1u : 2u;
		ASSERT_EQ(events[index].surge.raw(), expected_id);
	}
	ASSERT_TRUE(state.surges.empty());
}

TEST_CASE(heaven_surge, same_seed_replays_identical_sequence) {
	// 同 seed：调度点、事件、随机抽签次数逐位一致（G4/A6）。
	const SurgeTrace first = trace(200, 99887766ull);
	const SurgeTrace second = trace(200, 99887766ull);
	ASSERT_EQ(first.scheduled.size(), second.scheduled.size());
	ASSERT_EQ(first.events.size(), second.events.size());
	ASSERT_EQ(first.marked_ticks.size(), second.marked_ticks.size());
	ASSERT_EQ(first.rng_calls, second.rng_calls);

	for (std::size_t index = 0; index < first.scheduled.size(); ++index) {
		const QiSurge& left = first.scheduled[index];
		const QiSurge& right = second.scheduled[index];
		ASSERT_EQ(left.id.raw(), right.id.raw());
		ASSERT_EQ(left.center.x, right.center.x);
		ASSERT_EQ(left.center.y, right.center.y);
		ASSERT_EQ(left.radius, right.radius);
		ASSERT_EQ(left.treasure_count, right.treasure_count);
		ASSERT_EQ(left.treasures, right.treasures);
		ASSERT_EQ(first.marked_ticks[index], second.marked_ticks[index]);
	}
	for (std::size_t index = 0; index < first.events.size(); ++index) {
		ASSERT_EQ(static_cast<int>(first.events[index].kind), static_cast<int>(second.events[index].kind));
		ASSERT_EQ(first.events[index].surge.raw(), second.events[index].surge.raw());
		ASSERT_EQ(first.events[index].center.x, second.events[index].center.x);
		ASSERT_EQ(first.events[index].center.y, second.events[index].center.y);
		ASSERT_EQ(first.events[index].radius, second.events[index].radius);
	}

	// 不同 seed：落点/调度序列应当不同（否则说明 seed 没被消费）。
	// 注：调度次数与抽签次数由随机周期与拒绝采样决定，不同 seed 之间不必相等。
	const SurgeTrace other = trace(200, 11111ull);
	ASSERT_TRUE(!other.scheduled.empty());
	bool differs = other.scheduled.size() != first.scheduled.size();
	const std::size_t common = other.scheduled.size() < first.scheduled.size()
		? other.scheduled.size()
		: first.scheduled.size();
	for (std::size_t index = 0; index < common && !differs; ++index) {
		if (other.scheduled[index].center.x != first.scheduled[index].center.x
			|| other.scheduled[index].center.y != first.scheduled[index].center.y
			|| other.scheduled[index].radius != first.scheduled[index].radius) {
			differs = true;
		}
	}
	ASSERT_TRUE(differs);
}

TEST_CASE(heaven_surge, inside_surge_and_active_count_follow_phase) {
	std::array<QiSurge, 1> single = {make_surge(1u, 10, 10, 3, 20, SurgePhase::Active)};
	ASSERT_TRUE(core::heaven::inside_surge(single, TilePos{.x = 10, .y = 10}));
	ASSERT_TRUE(core::heaven::inside_surge(single, TilePos{.x = 10, .y = 13})); // Chebyshev 半径 3
	ASSERT_TRUE(core::heaven::inside_surge(single, TilePos{.x = 13, .y = 13}));
	ASSERT_FALSE(core::heaven::inside_surge(single, TilePos{.x = 10, .y = 14})); // 半径 4
	ASSERT_FALSE(core::heaven::inside_surge(single, TilePos{.x = 14, .y = 14}));

	single[0].phase = SurgePhase::Warning;
	ASSERT_TRUE(core::heaven::inside_surge(single, TilePos{.x = 10, .y = 10})); // 预警期可感知
	single[0].phase = SurgePhase::Done;
	ASSERT_FALSE(core::heaven::inside_surge(single, TilePos{.x = 10, .y = 10})); // Done 不算

	// count_active_surges 只统计 Active 阶段。
	HeavenState state{};
	state.surges.push_back(make_surge(1u, 5, 5, 3, 20, SurgePhase::Warning));
	state.surges.push_back(make_surge(2u, 6, 6, 3, 20, SurgePhase::Active));
	state.surges.push_back(make_surge(3u, 7, 7, 3, 20, SurgePhase::Active));
	state.surges.push_back(make_surge(4u, 8, 8, 3, 20, SurgePhase::Fading));
	ASSERT_EQ(core::heaven::count_active_surges(state), 2u);
	state.surges[1].phase = SurgePhase::Fading;
	ASSERT_EQ(core::heaven::count_active_surges(state), 1u);
}
