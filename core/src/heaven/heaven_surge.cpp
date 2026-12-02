// 聚灵潮汐实现（plan §2.2 / doc/code_artifact.md §1.2.1 / P1.5）。
//
// 调度口径（天 = tick）:
//   * 每 surge_interval_min~max 天调度一次（默认 30~45），周期再按
//     surge_frequency_mul 缩放（1000 == 1.0x，越大越频繁）；
//   * 候选点 = 16 个随机格，对每格打分后取最高分（tournament selection）。
//     打分**只读** tile.qi / tile.blight：不读 tile.settlement、不读势力 / 物种数据，
//     因此候选点不偏向任何势力（plan §2.2 硬要求）；
//   * 打分用整数 per-mille（见 heaven_internal.h）：灵气项 - 熵项，
//     熵项由 blight 与半径内 qi 标准差（整数平方根）近似；
//   * 半径 rng.range(radius_min, radius_max)（默认 3~5），天材地宝随机 2~4 件。
//
// 生命周期（各阶段长度 = 阶段 tick 数）:
//   Warning(warn_ticks) → Active(active_ticks) → Fading(warn_ticks) → Done 并移出。
//   进入 Warning 的第一个 tick 播报 Warned，转 Active 播报 Burst，转 Fading 播报 Faded。
//   事件按 state.surges 的存储顺序产出，而该顺序恒为聚灵 id 升序（只 append + 保序 erase）。
//
// 确定性（G4/A6）: 所有随机只走调用方传入的 core::Rng；阶段推进只由 elapsed + 快照字段
// 决定，不依赖浮点比较。Stage 推进不消耗随机（rng / tick 形参当前不参与）。

#include "heaven/heaven_law.h"

#include "heaven_internal.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/rng.h"
#include "world/map_types.h"
#include "world/world_map.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <span>
#include <vector>

namespace core::heaven {
namespace {

using core::world::MapTile;
using core::world::WorldMap;

inline constexpr std::size_t SURGE_SAMPLE_COUNT = static_cast<std::size_t>(detail::SURGE_CANDIDATE_SAMPLES);

// 中心格 / 邻域平均的 qi 千分位换算成「满灵气 100 的千分比」[0, 1000]。
[[nodiscard]] int32_t per_mille_of_full(int64_t milli_value) noexcept {
	const int64_t scaled = milli_value * detail::PER_MILLE_SCALE / detail::QI_MILLI_FULL;
	if (scaled <= 0) {
		return 0;
	}
	if (scaled >= detail::PER_MILLE_SCALE) {
		return detail::PER_MILLE_SCALE;
	}
	return static_cast<int32_t>(scaled);
}

// 候选点打分结果（R3：字段有名字的聚合，不用 pair）。
struct CandidateScore {
	TilePos pos{};
	int64_t weight{};
};

// 打分 = 灵气项 - 熵项（全整数）。半径内只统计越界裁剪后的有效格。
[[nodiscard]] CandidateScore score_candidate(const WorldMap& map, TilePos center, int32_t radius) noexcept {
	const int32_t width = static_cast<int32_t>(map.width());
	const int32_t height = static_cast<int32_t>(map.height());
	const std::span<const MapTile> tiles = map.tiles();

	int64_t qi_sum = 0;
	int64_t qi_square_sum = 0;
	int64_t blight_sum = 0;
	int64_t tile_count = 0;
	int64_t center_qi = 0;

	for (int32_t dy = -radius; dy <= radius; ++dy) {
		const int32_t y = center.y + dy;
		if (y < 0 || y >= height) {
			continue;
		}
		for (int32_t dx = -radius; dx <= radius; ++dx) {
			const int32_t x = center.x + dx;
			if (x < 0 || x >= width) {
				continue;
			}
			const std::size_t index =
				static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
			const MapTile& tile = tiles[index];
			const int64_t qi = detail::qi_milli(tile.qi);
			qi_sum += qi;
			qi_square_sum += qi * qi;
			blight_sum += detail::qi_milli(tile.blight);
			++tile_count;
			if (dx == 0 && dy == 0) {
				center_qi = qi;
			}
		}
	}

	if (tile_count <= 0) {
		return CandidateScore{.pos = center, .weight = 0};
	}

	// 中心项：全图灵气总量（中心格）与半径内灵气密度（邻域均值）的乘积。
	const int64_t neighbor_qi = qi_sum / tile_count;
	const int64_t qi_term =
		static_cast<int64_t>(per_mille_of_full(center_qi)) * per_mille_of_full(neighbor_qi) / detail::PER_MILLE_SCALE;

	// 熵项：局部煞气 + qi 标准差（方差用整数运算，开方用整数 Newton）。
	const int64_t mean = neighbor_qi;
	int64_t variance = qi_square_sum / tile_count - mean * mean;
	if (variance < 0) {
		variance = 0;
	}
	const int64_t stddev = static_cast<int64_t>(detail::isqrt_u64(static_cast<uint64_t>(variance)));
	const int64_t entropy =
		(static_cast<int64_t>(per_mille_of_full(blight_sum / tile_count)) + per_mille_of_full(stddev)) / 2;

	return CandidateScore{.pos = center, .weight = qi_term - entropy};
}

// 调度周期：interval * 1000 / frequency_mul（四舍五入，clamp ≥ 1 tick）。
// 注：契约原文写作 interval * (1000 / mul)，mul 整除 1000 时两者等价；这里用等价的
// 乘法式，避免 mul > 1000（例如 2000）时 1000/mul 截断成 0 而坍缩到 1 tick。
[[nodiscard]] int64_t surge_period_ticks(int64_t raw_interval, PerMille frequency_mul) noexcept {
	if (raw_interval < 0) {
		raw_interval = 0;
	}
	if (raw_interval > detail::MAX_SURGE_PERIOD_TICKS) {
		raw_interval = detail::MAX_SURGE_PERIOD_TICKS;
	}
	const int64_t mul = frequency_mul > 0 ? static_cast<int64_t>(frequency_mul) : static_cast<int64_t>(PER_MILLE_ONE);
	const int64_t period = detail::divide_round(raw_interval * static_cast<int64_t>(PER_MILLE_ONE), mul);
	return period < 1 ? 1 : period;
}

// 把 [surge_interval_min, surge_interval_max]（uint32）夹进 int32 可安全转换的区间。
[[nodiscard]] int32_t interval_bound(uint32_t value) noexcept {
	constexpr uint32_t MAX_INTERVAL = 1'000'000u;
	return static_cast<int32_t>(value > MAX_INTERVAL ? MAX_INTERVAL : value);
}

void push_surge_event(std::vector<SurgeEvent>& events, SurgeEvent::Kind kind, const QiSurge& surge) noexcept {
	events.push_back(SurgeEvent{
		.kind = kind,
		.surge = surge.id,
		.center = surge.center,
		.radius = surge.radius,
	});
}

// Active 期间对半径内所有格轻度抬升灵气（每 tick +0.5，封顶 100）。
// 返回是否真的改了地图（决定要不要 refresh_after_external_edit）。
[[nodiscard]] bool raise_qi_in_radius(
	std::span<MapTile> tiles,
	uint32_t width,
	uint32_t height,
	TilePos center,
	int32_t radius
) noexcept {
	bool changed = false;
	const int32_t max_x = static_cast<int32_t>(width) - 1;
	const int32_t max_y = static_cast<int32_t>(height) - 1;
	const int32_t left = std::max(0, center.x - radius);
	const int32_t right = std::min(max_x, center.x + radius);
	const int32_t top = std::max(0, center.y - radius);
	const int32_t bottom = std::min(max_y, center.y + radius);
	if (left > right || top > bottom) {
		return false;
	}
	for (int32_t y = top; y <= bottom; ++y) {
		for (int32_t x = left; x <= right; ++x) {
			MapTile& tile = tiles[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
			const float raised = tile.qi + detail::SURGE_ACTIVE_QI_GAIN;
			const float capped = raised > detail::QI_CAP ? detail::QI_CAP : raised;
			if (capped > tile.qi) {
				tile.qi = capped;
				changed = true;
			}
		}
	}
	return changed;
}

[[nodiscard]] std::expected<QiSurgeId, core::Error> commit_surge(
	HeavenState& state,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config,
	TilePos center,
	int32_t radius
) noexcept {
	const uint32_t raw_id = state.next_surge_raw_id;
	++state.next_surge_raw_id; // 回绕到 0 时由调用方检查拒绝

	QiSurge surge{};
	surge.id = QiSurgeId::from(raw_id);
	surge.center = center;
	surge.radius = static_cast<uint8_t>(radius);
	surge.warn_ticks = config.surge_warn_ticks;
	surge.active_ticks = config.surge_active_ticks;
	surge.elapsed = 0;
	surge.phase = SurgePhase::Warning;
	surge.treasures = {};
	surge.treasure_count = 0;
	surge.contested_by = 0; // 争夺势力数由上层 AI 层回填，本模块不读势力数据

	const int32_t pick = rng.range(static_cast<int32_t>(detail::TREASURE_PICK_MIN),
								   static_cast<int32_t>(detail::TREASURE_PICK_MAX));
	const int32_t pick_clamped = std::clamp(pick, 1, static_cast<int32_t>(TREASURE_SLOTS));
	surge.treasure_count = static_cast<uint8_t>(pick_clamped);
	for (std::size_t i = 0; i < static_cast<std::size_t>(surge.treasure_count); ++i) {
		surge.treasures[i] = static_cast<TreasureKind>(rng.below(static_cast<uint32_t>(TreasureKind::Count)));
	}

	state.surges.push_back(surge);

	const int64_t raw_interval = static_cast<int64_t>(
		rng.range(interval_bound(config.surge_interval_min), interval_bound(config.surge_interval_max))
	);
	state.next_surge_tick = tick + surge_period_ticks(raw_interval, config.surge_frequency_mul);
	return surge.id;
}

} // namespace

std::expected<QiSurgeId, core::Error> schedule_surge(
	HeavenState& state,
	const WorldMap& map,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config
) noexcept {
	// id 发号器回绕保护：0 是 INVALID，耗尽后拒绝而不是发出非法 id。
	if (state.next_surge_raw_id == 0u) {
		return std::unexpected(Error::CapacityExceeded);
	}
	const uint32_t width = map.width();
	const uint32_t height = map.height();
	if (width == 0u || height == 0u
		|| map.tiles().size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
		return std::unexpected(Error::InvalidState);
	}

	// 抽签顺序（写进注释以便复现）：半径 → 16×(x, y) → 周期 → 宝物件数与种类。
	// 半径先抽是因为打分要按半径取邻域。
	const int32_t radius_lo = std::clamp(
		static_cast<int32_t>(config.surge_radius_min), 1, detail::MAX_SURGE_RADIUS_TILES);
	const int32_t radius_hi = std::clamp(
		static_cast<int32_t>(config.surge_radius_max), radius_lo, detail::MAX_SURGE_RADIUS_TILES);
	const int32_t radius = rng.range(radius_lo, radius_hi);

	std::array<CandidateScore, SURGE_SAMPLE_COUNT> candidates{};
	for (CandidateScore& candidate : candidates) {
		const TilePos pos{
			.x = static_cast<int32_t>(rng.below(width)),
			.y = static_cast<int32_t>(rng.below(height)),
		};
		candidate = score_candidate(map, pos, radius);
	}
	std::size_t best = 0;
	for (std::size_t i = 1; i < candidates.size(); ++i) {
		// 严格大于：并列时保留先抽到的候选，保证同 seed 同序列。
		if (candidates[i].weight > candidates[best].weight) {
			best = i;
		}
	}

	return commit_surge(state, rng, tick, config, candidates[best].pos, radius);
}

std::expected<QiSurgeId, core::Error> schedule_surge_near(
	HeavenState& state,
	const WorldMap& map,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config,
	TilePos anchor,
	int32_t min_radius,
	int32_t max_radius
) noexcept {
	if (state.next_surge_raw_id == 0u) {
		return std::unexpected(Error::CapacityExceeded);
	}
	const uint32_t width = map.width();
	const uint32_t height = map.height();
	if (width == 0u || height == 0u
		|| map.tiles().size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
		return std::unexpected(Error::InvalidState);
	}

	const int32_t w = static_cast<int32_t>(width);
	const int32_t h = static_cast<int32_t>(height);
	const int32_t lo_r = std::max(1, min_radius);
	const int32_t hi_r = std::max(lo_r, max_radius);

	const int32_t radius_lo = std::clamp(
		static_cast<int32_t>(config.surge_radius_min), 1, detail::MAX_SURGE_RADIUS_TILES);
	const int32_t radius_hi = std::clamp(
		static_cast<int32_t>(config.surge_radius_max), radius_lo, detail::MAX_SURGE_RADIUS_TILES);
	const int32_t radius = rng.range(radius_lo, radius_hi);

	std::array<CandidateScore, SURGE_SAMPLE_COUNT> candidates{};
	std::size_t collected = 0;

	const auto try_collect = [&](int32_t r_min, int32_t r_max, uint32_t attempts) noexcept {
		for (uint32_t i = 0; i < attempts && collected < candidates.size(); ++i) {
			const int32_t dx = rng.range(-r_max, r_max);
			const int32_t dy = rng.range(-r_max, r_max);
			const int32_t dist = std::max(std::abs(dx), std::abs(dy));
			if (dist < r_min) {
				continue;
			}
			const TilePos pos{.x = anchor.x + dx, .y = anchor.y + dy};
			if (!core::tile_in_bounds(pos, w, h)) {
				continue;
			}
			if (map.tile_at(pos.x, pos.y).biome == core::world::Biome::Water) {
				continue;
			}
			candidates[collected] = score_candidate(map, pos, radius);
			++collected;
		}
	};

	try_collect(lo_r, hi_r, 64u);
	if (collected == 0) {
		try_collect(1, hi_r + 4, 64u);
	}

	TilePos chosen = anchor;
	if (collected > 0) {
		std::size_t best = 0;
		for (std::size_t i = 1; i < collected; ++i) {
			if (candidates[i].weight > candidates[best].weight) {
				best = i;
			}
		}
		chosen = candidates[best].pos;
	} else {
		// 极端纯水地图兜底：向最近陆地格回退。
		for (int32_t r = 1; r <= hi_r + 8; ++r) {
			bool found = false;
			for (int32_t dy = -r; dy <= r && !found; ++dy) {
				for (int32_t dx = -r; dx <= r; ++dx) {
					const TilePos pos{.x = anchor.x + dx, .y = anchor.y + dy};
					if (core::tile_in_bounds(pos, w, h)
						&& map.tile_at(pos.x, pos.y).biome != core::world::Biome::Water) {
						chosen = pos;
						found = true;
						break;
					}
				}
			}
			if (found) {
				break;
			}
		}
	}

	return commit_surge(state, rng, tick, config, chosen, radius);
}

void step_surges(
	HeavenState& state,
	WorldMap& map,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config,
	std::vector<SurgeEvent>& events
) noexcept {
	// 阶段推进完全由快照字段（warn_ticks / active_ticks）+ elapsed 决定：
	// rng（不抽随机）、tick（QiSurge 没有绝对时间字段）、config（时长已在调度时快照）不参与。
	(void)rng;
	(void)tick;
	(void)config;

	uint32_t width = map.width();
	uint32_t height = map.height();
	std::span<MapTile> tiles = map.tiles_mutable();
	const bool map_writable = width > 0u && height > 0u
		&& tiles.size() >= static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
	if (!map_writable) {
		tiles = std::span<MapTile>{};
		width = 0u;
		height = 0u;
	}

	bool map_changed = false;
	for (QiSurge& surge : state.surges) {
		// 预警首 tick 播报（调度只写状态，事件统一从这里按 id 升序产出）。
		if (surge.phase == SurgePhase::Warning && surge.elapsed == 0) {
			push_surge_event(events, SurgeEvent::Kind::Warned, surge);
		}

		const uint32_t warn = surge.warn_ticks;
		const uint32_t active = surge.active_ticks;
		const uint32_t fade = surge.warn_ticks;

		++surge.elapsed;
		const uint32_t elapsed = surge.elapsed;

		// 每个阶段占满自己的 tick 数后推进到下一阶段：
		//   Warning  : elapsed ∈ [1, warn]
		//   Active   : elapsed ∈ [warn+1, warn+active]
		//   Fading   : elapsed ∈ [warn+active+1, warn+active+fade]
		switch (surge.phase) {
			case SurgePhase::Warning:
				if (elapsed > warn) {
					surge.phase = SurgePhase::Active;
					push_surge_event(events, SurgeEvent::Kind::Burst, surge);
				}
				break;
			case SurgePhase::Active:
				if (elapsed > warn + active) {
					surge.phase = SurgePhase::Fading;
					push_surge_event(events, SurgeEvent::Kind::Faded, surge);
				}
				break;
			case SurgePhase::Fading:
				if (elapsed > warn + active + fade) {
					surge.phase = SurgePhase::Done;
				}
				break;
			case SurgePhase::Done:
			case SurgePhase::Count:
				break;
		}

		// 爆发期轻度抬升半径内灵气；只在真的有格变化时刷新一次地图派生量。
		if (surge.phase == SurgePhase::Active && map_writable) {
			if (raise_qi_in_radius(tiles, width, height, surge.center, static_cast<int32_t>(surge.radius))) {
				map_changed = true;
			}
		}
	}

	if (map_changed) {
		map.refresh_after_external_edit();
	}

	// erase-remove：保序（vector 顺序恒为 id 升序），只移除本 tick 走完的聚灵点。
	std::erase_if(state.surges, [](const QiSurge& surge) { return surge.phase == SurgePhase::Done; });
}

bool inside_surge(std::span<const QiSurge> surges, TilePos pos) noexcept {
	for (const QiSurge& surge : surges) {
		// Done（已走完、等待本 tick 移除）不再算范围内；Warning 起即可感知（15 格广播由上层做）。
		if (surge.phase == SurgePhase::Done || surge.phase == SurgePhase::Count) {
			continue;
		}
		if (tile_chebyshev(pos, surge.center) <= static_cast<int32_t>(surge.radius)) {
			return true;
		}
	}
	return false;
}

std::size_t count_active_surges(const HeavenState& state) noexcept {
	std::size_t count = 0;
	for (const QiSurge& surge : state.surges) {
		if (surge.phase == SurgePhase::Active) {
			++count;
		}
	}
	return count;
}

} // namespace core::heaven
