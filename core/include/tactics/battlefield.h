#pragma once

// P2.4 战场生成：把大地图交战点采样成六边形战场（围猎），或按模板生成 2~3 层副本。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.4「战棋回合制」；§0 Q3（大地图方格 /
//          战棋六边形，从大地图局部采样生成）；doc/chieftain/execution_phases.md P2.4；
//          doc/code_artifact.md §5.3「双重战棋：野外围猎 / 单人刷副本」。
//
// 与 P2.1–P2.3 已有类型的适配（本文件不改任何已有头）：
//   * 六边形坐标直接使用 core::HexPos（base/hex.h）。本仓没有 core::hex::Hex 类型，
//     它就是 P2.1 契约里的六边形坐标；数组元素类型统一换成 core::HexPos。
//   * 棋盘 / 地块 / 地形 / 元素复用 tactics/battle_types.h 的
//     HexBoard / BattleTile / Terrain / GroundElement；尺寸用 HexBoard::reset(width, height)。
//   * 大地图类型来自 world/world_map.h（WorldMap / MapTile / Biome / SurfaceFlag）与
//     world/region_types.h（DomainLayout）；这里只前置声明，避免头文件耦合。
//   * 尺寸枚举 FieldSize 与 plan 一致：Small 13×11 / Medium 17×13 / Large 21×17
//     （13×11 到 21×17 即 plan §2.4「棋盘」与 execution_phases.md P2.4 的区间）。
//
// 确定性（gate G4 / A6）：同 seed + 同参数逐位一致。
//   * 影响布局的分支只用整数 / 千分比 / SplitMix64 整数 hash，不出现浮点；
//   * 随机数只用 core::Rng::from_stream(seed ^ layer, RngStream::Tactics) 一条流；
//   * 高度平滑噪声、密林/泥沼散布等用 core::splitmix64_mix 整数 hash 派生；
//   * 副本逐层种子：模板几何用 seed + layer * 0x9E37 派生（§7 口径），RNG 仍按 seed ^ layer。
//
// 生成保证（P2.4 出口门）：
//   * 尺寸与 size 对应；玩家 / 敌人各 8~12 个部署格且部署区高度差 ≤ 1；
//   * 1~2 个目标格（撤离格），位于远离敌方部署区的一侧，从玩家部署区可达；
//   * 全部可站立格两两连通（无卡死格 / 孤岛），battlefield_connected() 恒为 true；
//   * 生成耗时 ≤ 5 ms/次（P2.4 出口门；单测按 10 ms 宽松断言防 CI 抖动）。
//
// 契约缺口与最小 workaround（不修改已有头，实现里注释对应位置）：
//   * GroundElement 只有 None/Soaked/Burning/Poisoned，没有 plan §2.4 的「岩浆」与
//     「灵气」：岩浆用 Terrain::Lava 地块表达（地块本身仍可通行，AP 5）；
//     灵脉域的「灵气」没有对应态，用 高地/森林地形密度 + 积水元素代理（汇报中标注）。
//   * world::Biome 只有 Water/Wasteland/Plains/LushGrassland/Forest/Mountain，
//     没有「沼泽 / 焦土」：大泽域的水畔草地映射为 Terrain::Swamp，
//     荒原 biome 映射为 Terrain::Lava（焦土裂谷）。
//   * 深水阻挡：没有浅水地形，用 Terrain::Water 表达，8 邻域水体 ≥6 时视为深水并置
//     BattleTile::blocks = true；其余为浅水（可通行，AP 4）。
//   * BattleSetup::tiles 只接受行主序 BattleTile；Battlefield::board 可直接取 tiles() 填。
//
// 本头文件只放声明与常量；实现见 core/src/tactics/battlefield.cpp。

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>

#include "base/error.h"
#include "base/grid.h"
#include "base/hex.h"
#include "data/defs_common.h"
#include "tactics/battle_types.h"

namespace core::world {
class WorldMap;
class DomainLayout;
} // namespace core::world

namespace core::tactics {

// 战斗类型：围猎（大地图采样）/ 副本（模板生成）。
enum class BattleKind : uint8_t {
	Hunt = 0,
	Dungeon = 1,
	Count = 2,
};

// 战场尺寸（宽度 × 高度，单位为六边形格）。与 plan §2.4 的 13×11 ~ 21×17 一致。
enum class FieldSize : uint8_t {
	Small = 0,  // 13 × 11
	Medium = 1, // 17 × 13
	Large = 2,  // 21 × 17
	Count = 3,
};

// 战场分区，供 UI / AI / 部署规则查询。
enum class FieldZone : uint8_t {
	DeployPlayer = 0,
	DeployEnemy = 1,
	Objective = 2, // 撤离格 / 宝箱
	None = 3,
	Count = 4,
};

// 容量常量（与 Battlefield 内数组一致）。
inline constexpr uint8_t FIELD_PLAYER_DEPLOY_CAPACITY = 16;
inline constexpr uint8_t FIELD_ENEMY_DEPLOY_CAPACITY = 32;
inline constexpr uint8_t FIELD_OBJECTIVE_CAPACITY = 4;
inline constexpr uint8_t FIELD_LAYER_CAPACITY = 3;
inline constexpr std::size_t FIELD_MAX_TILES = 21u * 17u; // Large 尺寸上界

// 部署格数量区间（plan §4.4：每侧 8~12 个可达格）。
inline constexpr uint8_t FIELD_DEPLOY_MIN = 8;
inline constexpr uint8_t FIELD_DEPLOY_MAX = 12;

struct FieldSizeSpec {
	uint32_t width{};
	uint32_t height{};
};

inline constexpr std::array<FieldSizeSpec, static_cast<std::size_t>(FieldSize::Count)> FIELD_SIZE_SPECS = {{
	{.width = 13u, .height = 11u},
	{.width = 17u, .height = 13u},
	{.width = 21u, .height = 17u},
}};

// 尺寸 → 宽高。非法枚举返回 {0, 0}（调用方应先校验）。
[[nodiscard]] constexpr FieldSizeSpec field_size_spec(FieldSize size) noexcept {
	const std::size_t index = static_cast<std::size_t>(size);
	return index < FIELD_SIZE_SPECS.size() ? FIELD_SIZE_SPECS[index] : FieldSizeSpec{};
}

// 生成请求。
struct FieldRequest {
	uint64_t seed{0};
	BattleKind kind{BattleKind::Hunt};
	FieldSize size{FieldSize::Medium};
	core::TilePos world_center{};              // 大地图交战点（用于采样 biome）
	const core::world::WorldMap* map{nullptr}; // 可为 nullptr（副本模板 / 无大地图时用域权重合成）
	const core::world::DomainLayout* layout{nullptr}; // 可为 nullptr；有效时以交战点实际所属域为准
	core::data::Domain domain{core::data::Domain::FertilePlains};
	uint8_t dungeon_layer{0};  // 副本层号（0 起）
	uint8_t dungeon_layers{1}; // 总层数，generate_dungeon 会 clamp 到 2~3
};

struct Battlefield {
	HexBoard board{}; // 尺寸 == size 对应宽高；tile 含高度 / 地形 / 元素 / 阻挡
	std::array<core::HexPos, FIELD_PLAYER_DEPLOY_CAPACITY> player_deploy{};
	uint8_t player_deploy_count{0};
	std::array<core::HexPos, FIELD_ENEMY_DEPLOY_CAPACITY> enemy_deploy{};
	uint8_t enemy_deploy_count{0};
	std::array<core::HexPos, FIELD_OBJECTIVE_CAPACITY> objectives{}; // 撤离格 / 祭坛
	uint8_t objective_count{0};

	// 供 UI / AI 查询：优先匹配玩家部署 → 敌方部署 → 目标格；越界 / 未命中返回 None。
	[[nodiscard]] FieldZone zone_at(core::HexPos hex) const noexcept;

	BattleKind kind{BattleKind::Hunt};
	FieldSize size{FieldSize::Medium};
	uint8_t layer{0};  // 副本层号（围猎恒 0）
	uint8_t layers{1}; // 总层数（围猎恒 1）
};

// 生成单层战场：布局确定（同 seed 同参数逐位一致），部署区 / 目标区连通可达。
// 失败：kind/size/domain 枚举非法 → InvalidArgument；生成后连通性校验失败 → GenerationFailed。
[[nodiscard]] std::expected<Battlefield, core::Error> generate_battlefield(
	const FieldRequest& request
) noexcept;

// 副本：2~3 层（层数由 request.dungeon_layers 指定，clamp 到 2..3），逐层生成。
// request.kind 会被强制为 BattleKind::Dungeon；每层 dungeon_layer 依次为 0..layer_count-1。
struct DungeonLayout {
	std::array<Battlefield, FIELD_LAYER_CAPACITY> layers{};
	uint8_t layer_count{0};
};

[[nodiscard]] std::expected<DungeonLayout, core::Error> generate_dungeon(
	const FieldRequest& request
) noexcept;

// 连通性校验：按六边形 6 邻接（4 横 + 2 斜，即 odd-r offset 的 4+2 邻接）BFS。
// 口径：忽略移动 AP 成本 / 高度差（它们只影响移动代价，不影响拓扑连通），
//       但尊重 blocks 与不可通行地形（深水 / 山岩）；要求
//       (1) 所有部署格 / 目标格都在界内且可站立；
//       (2) 全部可站立格同属一个连通分量（无孤岛 / 无卡死格），且部署格 / 目标格在该分量内。
// 生成器保证上述条件，因此对 generate_battlefield / generate_dungeon 的结果恒为 true。
[[nodiscard]] bool battlefield_connected(const Battlefield& field) noexcept;

// 统计 / 验收辅助：可达格数、阻挡格数、目标是否可达（独立于 battlefield_connected 的验收口径）。
//   walkable  = 可站立格数（HexBoard::move_cost != IMPASSABLE_MOVE_COST）
//   blocked   = 总格数 - walkable（深水 / 山岩 / blocks）
//   reachable = 从 player_deploy[0] 出发按 6 邻接可走到的格数
//   objectives_reachable = objective_count > 0 且每个目标格都可站立且可达
struct FieldStats {
	uint16_t walkable{0};
	uint16_t blocked{0};
	uint16_t reachable{0};
	bool objectives_reachable{false};
};

[[nodiscard]] FieldStats field_stats(const Battlefield& field) noexcept;

} // namespace core::tactics
