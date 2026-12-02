#pragma once

// AI 天道法则：聚灵调度 + 天罚判定 + 落雷结算 (plan §2.2 / P1.5).
//
// 模块依赖：只依赖 base / data / world / agent。天罚结算**只接受个体容器**
// （Human / Beast），从类型层面就接触不到建筑与地块；建筑哈希不变量由调用方
// 在结算前后用 tribe::building_hash 比对（A5）。

#include "agent/beast.h"
#include "agent/human.h"
#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/rng.h"
#include "heaven/heaven_types.h"
#include "world/region_types.h"
#include "world/world_map.h"

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace core::heaven {

using core::world::DomainLayout;
using core::world::WorldMap;

struct HeavenConfig {
	// 聚灵：每 30~45 天一次（plan §2.2）
	uint32_t surge_interval_min{30};
	uint32_t surge_interval_max{45};
	uint16_t surge_warn_ticks{3};
	uint16_t surge_active_ticks{20};
	uint8_t surge_radius_min{SURGE_RADIUS_MIN};
	uint8_t surge_radius_max{SURGE_RADIUS_MAX};
	PerMille surge_frequency_mul{1000};

	// 天罚
	uint16_t tribulation_warn_ticks{TRIBULATION_WARN_TICKS};
	int32_t bolt_base_power{18};
	PerMille tribulation_frequency_mul{1000};
	PerMille difficulty_beast_power_mul{1000};
	// P1.9/Q24：80 → 68。Phase 1 没有属性成长路径，初始六维 30~70 时 80 阈值
	// 永远不会触发；68 让「天生异禀者」自然渡劫（A4 要求天罚有发生）。
	uint8_t stat_threshold{68}; // 六维任意一项达到该值触发天罚候选
};

struct HeavenState {
	std::vector<QiSurge> surges{};
	std::vector<Tribulation> tribulations{};
	Tick next_surge_tick{0};
	uint32_t next_surge_raw_id{1};
	uint32_t next_tribulation_raw_id{1};
};

struct SurgeEvent {
	enum class Kind : uint8_t {
		Warned = 0,
		Burst = 1,
		Faded = 2,
		Count = 3,
	};
	Kind kind{Kind::Warned};
	QiSurgeId surge{};
	TilePos center{};
	uint8_t radius{};
};

// --- 聚灵 ------------------------------------------------------------------

// 按"全图灵气总量 + 熵"加权随机挑选候选点；候选点不偏向任何势力 (plan §2.2)。
[[nodiscard]] std::expected<QiSurgeId, core::Error> schedule_surge(
	HeavenState& state,
	const WorldMap& map,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config
) noexcept;

// 在 anchor 的 [min_radius, max_radius] Chebyshev 环带内按同样灵气-熵口径调度一次聚灵。
[[nodiscard]] std::expected<QiSurgeId, core::Error> schedule_surge_near(
	HeavenState& state,
	const WorldMap& map,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config,
	TilePos anchor,
	int32_t min_radius,
	int32_t max_radius
) noexcept;

// 推进所有聚灵点：预警 → 爆发 → 消退；到期移出并追加事件。
void step_surges(
	HeavenState& state,
	WorldMap& map,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config,
	std::vector<SurgeEvent>& events
) noexcept;

[[nodiscard]] bool inside_surge(std::span<const QiSurge> surges, TilePos pos) noexcept;
[[nodiscard]] std::size_t count_active_surges(const HeavenState& state) noexcept;

// --- 天罚判定 --------------------------------------------------------------

struct TribulationCandidate {
	EntityRef target{};
	TribulationCause cause{TribulationCause::StatBreakthrough};
	TribulationTier tier{TribulationTier::Minor3};
};

[[nodiscard]] std::optional<TribulationCandidate> evaluate_human_tribulation(
	const core::agent::Human& human,
	const HeavenConfig& config
) noexcept;

[[nodiscard]] std::optional<TribulationCandidate> evaluate_beast_tribulation(
	const core::agent::Beast& beast,
	const HeavenConfig& config
) noexcept;

[[nodiscard]] std::expected<TribulationId, core::Error> begin_tribulation(
	HeavenState& state,
	const TribulationCandidate& candidate,
	Tick tick,
	const HeavenConfig& config
) noexcept;

[[nodiscard]] std::expected<void, core::Error> apply_tribulation_response(
	HeavenState& state,
	TribulationId id,
	TribulationResponse response
) noexcept;

// --- 落雷结算 --------------------------------------------------------------

struct LightningContext {
	std::span<core::agent::Human> humans{};
	std::span<core::agent::Beast> beasts{};
	PerMille tribulation_resist_mul{1000}; // 难度/装备/图腾汇总
};

struct LightningReport {
	bool resolved{};
	bool succeeded{};
	bool target_died{};
	int32_t total_damage{};
	// 被落雷影响的**个体**清单（用于事件播报；永远不含建筑/地块）
	std::array<EntityRef, 8> hit_entities{};
	uint8_t hit_count{};
};

// 逐 tick 推进：预警期只累计时间；预警结束逐道落雷；全部落雷后结算。
// 雷击伤害只写 target 的 hp，不触碰任何非个体状态。
[[nodiscard]] LightningReport step_tribulation(
	HeavenState& state,
	const LightningContext& context,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config
) noexcept;

// 抗雷值 = 体魄基础 + 装备 + 巫祝/避雷图腾/渡劫台加成（per-mille，1000 = 无减伤）。
[[nodiscard]] int32_t tribulation_resistance_per_mille(
	const core::agent::Human& human,
	TribulationResponse response,
	PerMille external_bonus
) noexcept;

[[nodiscard]] int32_t compute_lightning_damage(
	int32_t bolt_power,
	int32_t target_resist_per_mille,
	PerMille difficulty_mul
) noexcept;

// 人族天罚成功回报：全属性 +30% 的整数表达（可供 sim 直接叠加）。
inline constexpr PerMille TRIBULATION_SUCCESS_ATTR_BONUS = 1300;
// 失败惩罚（安居/标准：道基受损；洪荒：陨落并掉落雷击舍利）。
inline constexpr PerMille TRIBULATION_FAILURE_ATTR_MUL = 800;

} // namespace core::heaven
