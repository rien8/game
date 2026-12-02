#pragma once

// 部落 / 聚落 / 势力数据结构 (plan §2.6).

#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/tech_defs.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace core::tribe {

using core::data::Building;
using core::data::DevFocus;
using core::data::Relation;
using core::data::ResourceKind;
using core::data::Tech;

// 劳力政令的五条通道 (plan §2.6: 采集/生产/科研/守卫/狩猎).
enum class LaborChannel : uint8_t {
	Forage = 0,  // 采集：野果/草药/鱼
	Produce = 1, // 生产：伐木/采石/采矿/工艺
	Research = 2,
	Guard = 3,
	Hunt = 4,
	Count = 5,
};

inline constexpr std::size_t LABOR_CHANNEL_COUNT = static_cast<std::size_t>(LaborChannel::Count);

[[nodiscard]] constexpr std::size_t index_of(LaborChannel channel) noexcept {
	return static_cast<std::size_t>(channel);
}

// 六类战略资源库存 (plan §2.6 Stockpile).
struct Stock {
	std::array<int32_t, static_cast<std::size_t>(ResourceKind::Count)> amounts{};

	[[nodiscard]] int32_t get(ResourceKind kind) const noexcept {
		return amounts[static_cast<std::size_t>(kind)];
	}
	void add(ResourceKind kind, int32_t delta) noexcept {
		amounts[static_cast<std::size_t>(kind)] += delta;
	}
};

// 劳力配比：权重在 distribute_workers 里归一化，权重全零视为非法.
struct LaborPolicy {
	std::array<uint16_t, LABOR_CHANNEL_COUNT> weights{20, 30, 20, 20, 10};

	[[nodiscard]] uint16_t weight(LaborChannel channel) const noexcept {
		return weights[index_of(channel)];
	}
};

// 每名族人的岗位指派。tribe 层不写 Human 内部字段（避免与 agent 模块耦合），
// 而是持有一张 (HumanId -> channel) 的表，由 sim 层在 step 时同步。
struct JobAssignment {
	HumanId human{};
	LaborChannel channel{LaborChannel::Forage};
};

struct BuildOrder {
	Building building{Building::ThatchHut};
	uint16_t work_days_done{};
	bool completed{false};
};

struct TileImprovement {
	ImprovementId id{};
	TilePos pos{};
	Building kind{Building::Farmland};
};

enum class GovernorMode : uint8_t {
	Direct = 0,   // 直辖：玩家可逐条下政令
	Delegated = 1, // 委任总督：只接受宏观指令
	Count = 2,
};

// 总督宏观指令 (plan §2.6 / design doc §4.3).
enum class GovernorOrder : uint8_t {
	Balanced = 0,     // 均衡发展
	MaxGrain = 1,     // 全力产粮支援主城
	MaxOre = 2,       // 专注开采陨铁
	Fortify = 3,      // 爆兵防守边境
	Colonize = 4,     // 攒资源组建先遣队
	Count = 5,
};

struct Settlement {
	SettlementId id{};
	TribeId owner{};
	TilePos center{};
	uint8_t territory_radius{1}; // 1..4 (plan §2.6)
	Stock stock{};
	LaborPolicy labor{};
	std::vector<BuildOrder> build_queue{};
	std::vector<TileImprovement> improvements{};
	std::vector<JobAssignment> jobs{};
	GovernorMode mode{GovernorMode::Direct};
	GovernorOrder governor_order{GovernorOrder::Balanced};
	float crowd_blight{0.0f};  // 聚居煞气：人口 > 80 后飙升
	float prestige{0.0f};      // 累积部落威望（每 100 点扩张 1 格）
	uint16_t population{0};
	bool is_capital{false};
};

struct Tribe {
	TribeId id{};
	bool is_player{false};
	Relation relation{Relation::Neutral};
	uint64_t tech_mask{0}; // bit_of(index_of(Tech))
	Tech researching{Tech::Count};
	float research_progress{0.0f};
	DevFocus focus{DevFocus::Farming};
	float prestige{0.0f};
	float faith_pool{0.0f}; // 香火 / 天道本源点数
	int16_t fate_points{0};
	uint16_t totem_id{0};   // 图腾编号
	std::vector<SettlementId> settlements{};
};

inline constexpr uint32_t MAX_TERRITORY_RADIUS = 4;
inline constexpr float PRESTIGE_PER_TERRITORY_TILE = 100.0f;
inline constexpr uint16_t CROWD_BLIGHT_POPULATION = 80;

[[nodiscard]] constexpr bool has_tech(const Tribe& tribe, Tech tech) noexcept {
	return (tribe.tech_mask & core::data::bit_of(static_cast<std::size_t>(tech))) != 0;
}

} // namespace core::tribe
