#pragma once

// 战棋内核骨架 (P2.1)：六边形棋盘、地块、单位与 CTB 时间轴。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.4「战棋回合制」；
//          doc/chieftain/execution_phases.md P2.1；doc/code_artifact.md §5.1–5.3。
//
// 数值约定：所有影响分支与状态哈希的量都是整数 / 千分比，禁止浮点（gate G4/A6）。
// 时间轴：CTB（Charge Turn Battle），next_act += 1000 / speed(AGI)，速度大者先动。
// 本头文件只放声明与内联实现；实现见 core/src/tactics/battle_types.cpp。

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "base/hex.h"
#include "base/ids.h"
#include "data/defs_common.h"
#include "data/skill_defs.h"
#include "data/weapon_defs.h"

namespace core::tactics {

// 地形。AP 消耗只看地形（高度 0-3 只影响命中/射程，见 battle_combat.h）。
// Rock 表示山岩/断崖，天然不可通行；BattleTile::blocks 是额外的动态阻挡。
enum class Terrain : uint8_t {
	Plain = 0,
	Forest,
	Hill,
	Water,
	Swamp,
	Lava,
	Rock,
	Count,
};

// 地块的元素状态（元素连锁的地基，见 battle_combat.h / battle_roles.h）。
enum class GroundElement : uint8_t {
	None = 0,
	Soaked,  // 积水（水 / 唤雨术）
	Burning, // 燃烧（火 / 燎原火鸦）
	Poisoned, // 毒雾（毒 / 瘴毒术）
	Count,
};

struct BattleTile {
	Terrain terrain{};
	uint8_t height{}; // 0..3，高低差影响命中与 Ranged 射程
	GroundElement element{};
	bool blocks{}; // 动态阻挡（城墙/巨石）：任何单位都不可通行
};

// 不可通行地块的 move_cost 哨兵值（无异常：越界/阻挡统一返回它）。
inline constexpr uint8_t IMPASSABLE_MOVE_COST = 255;

// 棋盘。存储为 odd-r offset 的行主序数组（hex_from_offset / hex_offset_col 互转），
// 外部接口一律用 axial HexPos，越界查询返回 nullptr / 哨兵，不抛异常。
class HexBoard {
public:
	HexBoard() noexcept = default;

	void reset(uint32_t width, uint32_t height) noexcept;

	[[nodiscard]] uint32_t width() const noexcept { return m_width; }
	[[nodiscard]] uint32_t height() const noexcept { return m_height; }
	[[nodiscard]] bool in_bounds(HexPos pos) const noexcept;

	// 越界返回 nullptr（R2 无异常约定）。
	[[nodiscard]] const BattleTile* tile_at(HexPos pos) const noexcept;
	[[nodiscard]] BattleTile* tile_mut(HexPos pos) noexcept;

	// 进入该格的 AP 消耗：
	//   Plain=1 / Forest=2 / Hill=2 / Swamp=3 / Water=4（无舟）/ Lava=5；
	//   Rock、blocks、越界 = IMPASSABLE_MOVE_COST（blocks 永远不可通行）；
	//   飞行单位忽略地形统一 1，但 Rock / blocks 仍不可通行。
	[[nodiscard]] uint8_t move_cost(HexPos pos, bool is_flying = false) const noexcept;
	[[nodiscard]] bool passable(HexPos pos, bool is_flying = false) const noexcept;

	// 行主序地块视图（state_hash / 渲染 / 桥接层使用）。
	[[nodiscard]] std::span<const BattleTile> tiles() const noexcept { return m_tiles; }

private:
	[[nodiscard]] bool index_of(HexPos pos, std::size_t& index) const noexcept;

	uint32_t m_width = 0;
	uint32_t m_height = 0;
	std::vector<BattleTile> m_tiles;
};

// 战棋单位标签与强类型 id（raw 0 = INVALID）。
struct BattleUnitTag {};
using BattleUnitId = core::StrongId<BattleUnitTag>;

enum class Team : uint8_t {
	Player = 0,
	Ally,
	Enemy,
	Count,
};

// 棋盘上的一个战斗单位（P2.1 只占 1 格；体型 1/3/4/7 的占位由 P2.5 接管）。
// attrs 与 data::Attr 同序：力 / 体 / 敏 / 神 / 悟 / 血脉纯度。
struct BattleUnit {
	BattleUnitId id{};
	Team team{};
	HexPos pos{};
	uint16_t hp{};
	uint16_t hp_max{};
	uint8_t ap{};
	uint8_t ap_max{4};
	uint8_t speed{}; // CTB 速度（AGI 派生）；create() 要求 > 0
	std::array<int16_t, 6> attrs{};
	core::data::Weapon main_hand{};
	core::data::Weapon off_hand{};
	bool off_hand_used{};
	uint8_t body_size{1}; // 1 / 3 / 4 / 7
	uint8_t facing{};     // 0..5，对应 HEX_DIRECTIONS 下标
	uint16_t stance{};    // 架势条
	uint16_t stance_max{100};
	std::array<uint8_t, static_cast<std::size_t>(core::data::Skill::Count)> cooldowns{};
	bool alive{true};

	// --- P2.5 增补（只增不改：只允许在结构体尾部追加带默认值的字段）---
	// 异兽 AI 行为参数由 P2.6 的战场装配从 data::SpeciesDef / 武器表写入；
	// 默认值 = 人族普通单位（低智、攻击性中等、不飞、非部位驱动）。
	uint8_t intelligence{1};  // 0..3：0-1 低智（只受嘲讽/距离影响）；>=2 高智（伤害/弱点/残血）
	uint8_t aggression{50};   // 0..100 攻击性（与 SpeciesDef::aggression 同义，P2.6 行为原语消费）
	uint16_t taunt{};         // 额外嘲讽权重（千分比），叠加 battle_roles::role_taunt_bonus
	uint16_t threat{};        // 仇恨/威胁累积（千分比；P2.6 贡献度与 AI 复用，本阶段只做数据位）
	uint8_t part_owner{0xFF}; // 0xFF = 独立单位；否则为所属 BossPart 下标（部位驱动的躯体槽）
	bool flying{};            // 飞行：移动忽略地形消耗（Rock/blocks 仍不可过）；断翼后置 false
	bool flight_disabled{};   // 断翼禁飞标记：disables_flight 部位被破坏时置位（区分「本不会飞」）
};

// CTB 时间轴条目：next_act 越小越先行动。
struct TimelineEntry {
	BattleUnitId unit{};
	uint32_t next_act{};
};

// CTB 时间轴。约定（确定性）：
//   * 入队 initial next_act = 1000 / max(speed, 1)；
//   * advance() 把当前单位重排为 next_act += 1000 / speed；
//   * 始终按 (next_act, unit.raw()) 升序维护，并列按 id 升序 —— 稳定 tie-break；
//   * 所有查询不分配内存，entries() 返回内部连续数组视图。
class CtbTimeline {
public:
	void clear() noexcept;

	// 已在时间轴内的单位不会被重复插入（幂等）；INVALID id 忽略。
	void push(BattleUnitId unit, uint8_t speed) noexcept;

	// 最小 next_act 的单位；并列按 unit.raw() 升序；空轴返回 INVALID。
	[[nodiscard]] BattleUnitId next() const noexcept;

	// 弹出并重排当前单位（next_act += 1000 / speed）；空轴无操作。
	void advance() noexcept;

	// P2.2 增补：单位死亡 / 撤离时移出时间轴。
	[[nodiscard]] bool remove(BattleUnitId unit) noexcept;

	[[nodiscard]] std::size_t size() const noexcept { return m_entries.size(); }
	[[nodiscard]] std::span<const TimelineEntry> entries() const noexcept {
		return std::span<const TimelineEntry>{m_entries};
	}

private:
	std::vector<TimelineEntry> m_entries;
	std::vector<uint8_t> m_speeds; // 与 m_entries 同序，advance() 重排时需要速度
};

} // namespace core::tactics
