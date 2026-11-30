#pragma once

// P2.6 围猎与副本流程：把 P2.4 战场生成、P2.5 AI / 妖王部位、P2.1–P2.3 战棋核
// 串成「建场 → 双方 AI 自动战斗 → 结算（胜负 / 伤亡 / 撤离 / 贡献度 / 部位）」
// 的端到端流程，并提供副本逐层推进（层间不完全回血、倒地不复活）。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.4 / §4.4；doc/code_artifact.md §5.3
//          「双重战棋：野外围猎 / 单人刷副本」；doc/chieftain/execution_phases.md P2.6；
//          doc/chieftain/open_questions.md Q29（部位执行入口缺口）。
//
// 流程口径（全部整数 / 千分比，无浮点，随机只从 BattleSim::rng() 消耗）：
//   1. 建场：generate_battlefield(FieldRequest{seed,kind,size,world_center,map,layout,
//      domain,dungeon_layer,dungeon_layers})；单位位置依次取 player_deploy / enemy_deploy，
//      超出部署格容量时按 odd-r offset 行主序补可走格（跳过已占用 / 阻挡格）。
//      玩家与友军都映射为 Team::Player，异兽映射为 Team::Enemy（BattleUnit 只有两方）。
//   2. 战斗：每一「战术回合」由 CTB 当前单位经 decide_unit_action() 决策并执行一个动作
//      （Move / Attack / Skill / Defend / Flee），随后 end_turn()；执行失败一律
//      Defend → wait 兜底，绝不崩溃。回合计数使用 BattleSim::outcome().turns
//      （每次 end_turn / retreat 各 +1）。
//   3. 胜负：敌方全部 hp==0 或 extracted → Player 胜；玩家方（含友军）全部
//      hp==0 或 extracted → Enemy 胜；回合数达到 max_turns 仍分不出胜负 →
//      超时判负（winner = Enemy, finished = true）。本流程恒返回 finished=true。
//   4. 贡献度：按「小队」累计对敌方的实际 HP 损失（含技能溅射 / 连锁 / 借机攻击，
//      按一次动作的 HP 差计）与「使敌方失去战斗能力」的次数（hp==0 或 extracted）；
//      score = damage + kills * 100。敌方小队不参与贡献度。
//      说明：敌方 AI 在自身回合自行撤离（驱逐）会计入 HuntResult::enemy_killed，
//      但没有「攻击者」可记功，因此贡献度 kills 只记由玩家方动作造成的失能。
//   5. 撤离：AI 在 low hp（< retreat_hp_per_mille）且 aggression < 75 时自行
//      Flee → BattleSim::retreat()（边界格）。玩家结果数组分别记录 hp / 存活 /
//      是否撤离；撤离者不算死亡，hp 保持撤离时的值。
//   6. 副本：run_dungeon 逐层 run_hunt；每层结束把存活玩家 hp +=
//      hp_max * heal_per_mille / 1000（封顶 hp_max），倒地者保持 0 且不再加入下层；
//      某层未胜或队伍全灭立即停止；全部层通过 → cleared = true。
//      玩家队伍状态跨层携带；友军（allies）按各层 HuntSetup 的配置逐层刷新（不跨层）。
//
// Q29 workaround（妖王部位，本阶段不实现多格占位 / 推挤）：
//   * 仅在 enemy.is_boss 且 species_def.body_size in {3,4,7} 时 make_boss_parts()；
//     部位数 = 物种体型（3/4/7），不改变 BattleUnit 的单格占位；
//   * 妖王回合开始时 step_boss_part_timeline(parts, 1)；有部位到期则尝试用该部位
//     技能对最近玩家单位 use_skill，成功则消耗妖王本回合行动；
//   * 部位破坏（简化但确定）：妖王一次动作受到的单次伤害 ≥ 目标部位当前 hp 的
//     250‰ 时，对 (攻击者小队 + 当前回合数) % part_count 部位调用 damage_boss_part()；
//     该口子用于在没有「逐次命中回调」的契约下近似「单次伤害」。
//   * make_boss_parts() 需要可写 BattleUnit&（断翼回写 flying），但 BattleSim 只暴露
//     const 单位视图：本流程用局部 owner 快照驱动部位表，断翼的飞行失效无法回写
//     BattleSim 内部单位（契约缺口，P2.8 需要 sim 侧提供部位 / 可写单位入口）。
//
// 确定性（gate G4 / A6）：同 HuntSetup 两次 run_hunt() 的 battle_hash、turns、
// 全部结果数组与贡献度逐位一致（AI 平局随机与战斗结算都只消耗 BattleSim::rng()）。
//
// 契约缺口（不修改已有头，实现内注释对应位置）：
//   * BattleUnit 没有技能栏字段：技能栏由 battle_roles::skill_bar(武器) 推导，
//     HuntFighter::skills / skill_count 只做合法性校验后忽略；
//   * HuntFighter 没有 aggression / taunt 字段：人类取 50，异兽取 SpeciesDef.aggression；
//   * BattleSim::retreat() 只认棋盘边缘格，P2.4 的 objectives（撤离格 / 宝箱）不可撤离；
//   * BattleSim::move() 寻路未使用飞行标记（battlefield / HexBoard 支持，sim 未接），
//     飞行只影响 AI 决策侧口径；
//   * HuntSetup 没有副本层号字段：run_hunt 单跑副本时按 layer 0 / 2 层生成，
//     run_dungeon 内部逐层传 layer（公开 run_hunt 无法表达层号）。
//
// 本头文件只放声明与常量；实现见 core/src/tactics/hunt_flow.cpp。

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>

#include "base/error.h"
#include "base/grid.h"
#include "base/hex.h"
#include "base/ids.h"
#include "data/defs_common.h"
#include "data/skill_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_types.h"
#include "tactics/battlefield.h"

namespace core::world {
class WorldMap;
class DomainLayout;
} // namespace core::world

namespace core::tactics {

// 容量常量（与 HuntSetup / HuntResult 内数组一致）。
inline constexpr uint8_t HUNT_PLAYER_CAPACITY = 12;
inline constexpr uint8_t HUNT_ALLY_CAPACITY = 8;
inline constexpr uint8_t HUNT_ENEMY_CAPACITY = 8;
inline constexpr uint8_t HUNT_FIGHTER_CAPACITY = 28; // 12 + 8 + 8
inline constexpr uint8_t HUNT_SQUAD_CAPACITY = 8;    // 小队 0..7
inline constexpr uint8_t HUNT_FLOOR_CAPACITY = 3;    // 副本 2~3 层
inline constexpr uint32_t HUNT_KILL_SCORE = 100;     // 贡献度：每次击杀 = 100 分

// 参战者：由 sim 层从 Human / Beast 转换而来（本层不依赖 sim / agent）。
struct HuntFighter {
	core::EntityRef source{};                                  // 战果回写用
	uint8_t squad{0};                                          // 小队 0..7（贡献度分配单位）
	Team team{Team::Player};                                   // 不参与组队；由数组归属决定阵营
	core::data::Species species{core::data::Species::Count};    // 人类 = Count
	uint8_t body_size{1};
	std::array<uint16_t, 6> attrs{};                            // 力/体/敏/神/悟/血脉（异兽四维映射）
	uint16_t hp{0};
	uint16_t hp_max{0};
	core::data::Weapon weapon{core::data::Weapon::Count};
	std::array<core::data::Skill, 4> skills{};
	uint8_t skill_count{0};
	bool flying{false};
	bool is_boss{false};
};

struct HuntSetup {
	uint64_t seed{0};
	BattleKind kind{BattleKind::Hunt};
	FieldSize size{FieldSize::Medium};
	core::TilePos world_center{};
	const core::world::WorldMap* map{nullptr};
	const core::world::DomainLayout* layout{nullptr};
	core::data::Domain domain{core::data::Domain::FertilePlains};
	std::array<HuntFighter, HUNT_PLAYER_CAPACITY> players{};
	uint8_t player_count{0};
	std::array<HuntFighter, HUNT_ALLY_CAPACITY> allies{};   // 友族 AI 同场（squad 从 4 起由调用方分配）
	uint8_t ally_count{0};
	std::array<HuntFighter, HUNT_ENEMY_CAPACITY> enemies{};
	uint8_t enemy_count{0};
	uint32_t max_turns{400};
};

struct HuntContribution {
	uint8_t squad{0};
	uint32_t damage{0};
	uint32_t kills{0};
	uint32_t score{0};      // damage + kills*100（整数口径）
};

struct HuntResult {
	bool finished{};
	Team winner{Team::Player};
	uint32_t turns{};
	uint32_t battle_hash{};                 // 结束时 BattleSim::state_hash()
	std::array<uint16_t, HUNT_PLAYER_CAPACITY> player_hp{};    // 结束时 hp（0 = 倒地/死亡）
	std::array<bool, HUNT_PLAYER_CAPACITY> player_survived{};  // 存活或成功撤离
	std::array<bool, HUNT_PLAYER_CAPACITY> player_extracted{};
	std::array<bool, HUNT_ENEMY_CAPACITY> enemy_killed{};      // hp==0 或 extracted
	std::array<core::data::Species, HUNT_ENEMY_CAPACITY> killed_species{};
	uint8_t killed_species_count{0};
	uint32_t part_break_mask{0};            // bit i = 第 i 部位被破坏
	std::array<HuntContribution, HUNT_SQUAD_CAPACITY> contributions{};
	uint8_t contribution_count{0};
};

// 围猎 / 单层副本：双方全部由 AI 驱动打完一场；超时（turns >= max_turns）判 Player 未胜。
[[nodiscard]] std::expected<HuntResult, core::Error> run_hunt(const HuntSetup& setup) noexcept;

// 建场快照（附加 API，只增不改）：与 run_hunt 内部使用的战场 / 单位装配完全一致，
// 供单测校验「单位数 / 位置在部署区 / 敌方数」与 P2.8 自动战斗 / 战斗预览复用。
// units 顺序固定：players（0..player_count-1）→ allies → enemies；id = 下标 + 1。
struct HuntBattle {
	Battlefield field{};
	std::array<BattleUnit, HUNT_FIGHTER_CAPACITY> units{};
	uint8_t unit_count{0};
	uint8_t player_count{0};
	uint8_t ally_count{0};
	uint8_t enemy_count{0};
};

// 只做建场（== run_hunt 第一步）：失败口径与 run_hunt 相同。
[[nodiscard]] std::expected<HuntBattle, core::Error> build_hunt_battle(
	const HuntSetup& setup
) noexcept;

// 副本：2~3 层；层间恢复 heal_per_mille；倒地者不复活；层数由调用方按 generate_dungeon
// 的层数填 2~3（floor_count）。各层 player_count 必须一致（同一支队伍）。
struct DungeonRunSetup {
	std::array<HuntSetup, HUNT_FLOOR_CAPACITY> floors{};
	uint8_t floor_count{0};                 // 由调用方按 generate_dungeon 的层数填 2~3
	uint16_t heal_per_mille{300};           // 层间恢复（<‰ max hp）
};

struct DungeonRunResult {
	std::array<HuntResult, HUNT_FLOOR_CAPACITY> floors{};
	uint8_t floor_count{0};                 // 实际打完的层数（中途团灭则小于 setup.floor_count）
	bool cleared{false};
	uint32_t total_damage{0};
	uint32_t total_kills{0};
};
[[nodiscard]] std::expected<DungeonRunResult, core::Error> run_dungeon(
	const DungeonRunSetup& setup
) noexcept;

} // namespace core::tactics
