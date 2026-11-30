// P2.4 战场生成实现：围猎（大地图窗口采样）与副本（中央房间 + 随机走廊模板）。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.4 / §4.4；
//          doc/chieftain/execution_phases.md P2.4；doc/code_artifact.md §5.3。
//
// 确定性口径（gate G4）：
//   * 随机数只取一条 core::Rng::from_stream(seed ^ layer, RngStream::Tactics) 流；
//   * 高度平滑噪声、密林 / 泥沼散布用 core::splitmix64_mix 整数 hash（纯整数、无浮点）；
//   * 所有布局分支只依赖整数 / 千分比；同 seed + 同参数逐位一致。
//
// 统计口径（P2.4 出口门）：
//   * 玩家 / 敌方部署格：Small 10 格、Medium 12 格、Large 12 格（各 8~12 区间内）；
//   * 部署区高度差 ≤ 1（生成后强制归一）；
//   * 1~2 个目标格（撤离 / 宝箱）放在远离敌方部署的一侧；
//   * 生成收尾统一做「孤岛架桥」：把每个可站立连通分量用整数最短步行桥接到主分量，
//     因此全部可站立格单连通，battlefield_connected() 恒真（无卡死格）。
//
// 契约缺口 workaround（详见 battlefield.h 头注释）：
//   * 没有「岩浆」元素态 → 用 Terrain::Lava 地块表达；
//   * 没有「灵气」元素态 → 灵脉域用高地 / 森林地形密度 + 积水元素代理；
//   * 没有「沼泽 / 焦土」biome → 大泽域水畔草地 → Terrain::Swamp，荒原 biome → Terrain::Lava；
//   * 没有浅水地形 → Terrain::Water + 8 邻域水体 ≥6 时 blocks=true（深水阻挡），否则浅水 AP4。

#include "tactics/battlefield.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <utility>

#include "base/rng.h"
#include "world/map_types.h"
#include "world/region_types.h"
#include "world/world_map.h"

namespace core::tactics {
namespace {

using core::HexPos;

// 最大棋盘（Large 21×17）的格数；所有中间缓冲都是定长数组，生成期零堆分配。
inline constexpr std::size_t MAX_FIELD_TILES = FIELD_MAX_TILES;
inline constexpr uint8_t MAX_TILE_HEIGHT = 3;
// 副本逐层种子步长（plan/P2.4 口径：seed + layer * 0x9E37）。
inline constexpr uint64_t LAYER_SEED_STEP = 0x9E37ull;

// 元素掷骰口径：0 = 积水 Soaked，1 = 燃烧 Burning，2 = 毒雾 Poisoned，3 = 岩浆 Magma。
enum class ElementRoll : uint8_t {
	Soaked = 0,
	Burning = 1,
	Poisoned = 2,
	Magma = 3,
	Count = 4,
};

// 无大地图时按域权重合成 biome（千分比，顺序与 world::Biome 枚举一致：
// Water / Wasteland / Plains / LushGrassland / Forest / Mountain，每行合计 1000）。
inline constexpr std::array<std::array<uint16_t, 6>, 5> SYNTHETIC_BIOME_WEIGHTS = {{
	// FertilePlains 沃野平原
	{{60, 40, 520, 220, 120, 40}},
	// VerdantForest 苍莽山林
	{{90, 30, 180, 100, 460, 140}},
	// GreatMarsh 天堑大泽
	{{360, 40, 220, 260, 100, 20}},
	// SpiritVein 先天灵脉
	{{60, 60, 180, 120, 260, 320}},
	// BlightWaste 荒原瘴渊
	{{40, 480, 240, 40, 140, 60}},
}};

// 元素密度（千分比）：8%~15% 陆地格带元素（plan §4.4 / P2.4 规则 4）。
inline constexpr std::array<int32_t, 5> DOMAIN_ELEMENT_DENSITY_PER_MILLE = {
	100, // FertilePlains
	90,  // VerdantForest
	120, // GreatMarsh
	140, // SpiritVein
	150, // BlightWaste
};

// 域元素种类权重（千分比，顺序 Soaked / Burning / Poisoned / Magma，每行合计 1000）。
// 大泽多积水、灵脉多「灵气」（无对应态，用积水代理 + 高地/森林地形密度体现）、瘴渊多毒雾。
inline constexpr std::array<std::array<uint16_t, 4>, 5> DOMAIN_ELEMENT_WEIGHTS = {{
	{{400, 200, 150, 250}}, // FertilePlains
	{{250, 250, 250, 250}}, // VerdantForest
	{{550, 100, 250, 100}}, // GreatMarsh
	{{450, 150, 100, 300}}, // SpiritVein
	{{50, 250, 550, 150}},  // BlightWaste
}};

// hash 盐：不同用途的整数 hash 分支互不串扰。
inline constexpr uint64_t SCATTER_SALT = 0x51ED270B5F5C3A7Bull;
inline constexpr uint64_t NOISE_SALT = 0x243F6A8885A308D3ull;

// --- 小工具 -----------------------------------------------------------------

[[nodiscard]] constexpr bool valid_domain(core::data::Domain domain) noexcept {
	return static_cast<std::size_t>(domain) < static_cast<std::size_t>(core::data::Domain::Count);
}

[[nodiscard]] constexpr bool valid_size(FieldSize size) noexcept {
	return static_cast<std::size_t>(size) < static_cast<std::size_t>(FieldSize::Count);
}

[[nodiscard]] constexpr bool valid_kind(BattleKind kind) noexcept {
	return static_cast<std::size_t>(kind) < static_cast<std::size_t>(BattleKind::Count);
}

[[nodiscard]] std::size_t board_flat_of(const HexBoard& board, HexPos pos) noexcept {
	const auto column = static_cast<std::size_t>(core::hex_offset_col(pos));
	const auto row = static_cast<std::size_t>(core::hex_offset_row(pos));
	return row * static_cast<std::size_t>(board.width()) + column;
}

[[nodiscard]] HexPos board_hex_of(const HexBoard& board, std::size_t flat) noexcept {
	const std::size_t width = static_cast<std::size_t>(board.width());
	return core::hex_from_offset(static_cast<int32_t>(flat % width), static_cast<int32_t>(flat / width));
}

// 可站立：非 blocks 且地形不是山岩（深水 / 山岩都不可站立）。
[[nodiscard]] bool tile_walkable(const BattleTile& tile) noexcept {
	return !tile.blocks && tile.terrain != Terrain::Rock && tile.terrain != Terrain::Count;
}

[[nodiscard]] bool board_walkable(const HexBoard& board, HexPos pos) noexcept {
	return board.move_cost(pos) != IMPASSABLE_MOVE_COST;
}

// 世界坐标窗口：棋盘中心对齐 world_center，越界由 WorldMap::tile_at 夹取。
[[nodiscard]] core::TilePos world_tile_of(
	const FieldRequest& request,
	uint32_t width,
	uint32_t height,
	int32_t column,
	int32_t row
) noexcept {
	const int32_t base_x = request.world_center.x - static_cast<int32_t>(width / 2u);
	const int32_t base_y = request.world_center.y - static_cast<int32_t>(height / 2u);
	return core::TilePos{.x = base_x + column, .y = base_y + row};
}

// 6 邻接（4+2 odd-r）邻居的扁平下标；越界方向直接丢弃。
struct NeighborSet {
	std::array<uint16_t, core::HEX_DIRECTION_COUNT> flats{};
	uint8_t count{};
};

[[nodiscard]] NeighborSet board_neighbors(const HexBoard& board, HexPos pos) noexcept {
	NeighborSet result{};
	for (std::size_t direction = 0; direction < core::HEX_DIRECTION_COUNT; ++direction) {
		const HexPos next = core::hex_neighbor(pos, direction);
		if (!board.in_bounds(next)) {
			continue;
		}
		result.flats[result.count] = static_cast<uint16_t>(board_flat_of(board, next));
		++result.count;
	}
	return result;
}

// --- BFS / 连通分量 ----------------------------------------------------------

struct ReachResult {
	std::array<uint8_t, MAX_FIELD_TILES> visited{};
	uint16_t count{};
};

[[nodiscard]] ReachResult reachable_from(const HexBoard& board, HexPos start) noexcept {
	ReachResult result{};
	const std::size_t total = board.tiles().size();
	if (total == 0 || total > MAX_FIELD_TILES || !board.in_bounds(start) || !board_walkable(board, start)) {
		return result;
	}
	std::array<uint16_t, MAX_FIELD_TILES> queue{};
	std::size_t head = 0;
	std::size_t tail = 0;
	const std::size_t start_flat = board_flat_of(board, start);
	queue[tail] = static_cast<uint16_t>(start_flat);
	++tail;
	result.visited[start_flat] = 1;
	while (head < tail) {
		const HexPos pos = board_hex_of(board, queue[head]);
		++head;
		const NeighborSet neighbors = board_neighbors(board, pos);
		for (uint8_t index = 0; index < neighbors.count; ++index) {
			const std::size_t next = neighbors.flats[index];
			if (result.visited[next] != 0) {
				continue;
			}
			if (!board_walkable(board, board_hex_of(board, next))) {
				continue;
			}
			result.visited[next] = 1;
			queue[tail] = static_cast<uint16_t>(next);
			++tail;
		}
	}
	result.count = static_cast<uint16_t>(tail);
	return result;
}

struct ComponentLabels {
	std::array<uint16_t, MAX_FIELD_TILES> label{};
	uint16_t count{};
};

[[nodiscard]] ComponentLabels label_components(const HexBoard& board) noexcept {
	ComponentLabels result{};
	const std::size_t total = board.tiles().size();
	if (total == 0 || total > MAX_FIELD_TILES) {
		return result;
	}
	std::array<uint16_t, MAX_FIELD_TILES> queue{};
	for (std::size_t start = 0; start < total; ++start) {
		if (result.label[start] != 0) {
			continue;
		}
		if (!board_walkable(board, board_hex_of(board, start))) {
			continue;
		}
		++result.count;
		const uint16_t label = result.count;
		std::size_t head = 0;
		std::size_t tail = 0;
		queue[tail] = static_cast<uint16_t>(start);
		++tail;
		result.label[start] = label;
		while (head < tail) {
			const HexPos pos = board_hex_of(board, queue[head]);
			++head;
			const NeighborSet neighbors = board_neighbors(board, pos);
			for (uint8_t index = 0; index < neighbors.count; ++index) {
				const std::size_t next = neighbors.flats[index];
				if (result.label[next] != 0) {
					continue;
				}
				if (!board_walkable(board, board_hex_of(board, next))) {
					continue;
				}
				result.label[next] = label;
				queue[tail] = static_cast<uint16_t>(next);
				++tail;
			}
		}
	}
	return result;
}

// 把不可站立格改成平地（架桥 / 部署区整地）；已有可站立格不动。
void make_walkable_tile(BattleTile& tile) noexcept {
	if (!tile_walkable(tile) || tile.terrain == Terrain::Water) {
		tile.terrain = Terrain::Plain;
		tile.blocks = false;
		if (tile.height > 1) {
			tile.height = 1;
		}
	}
	tile.element = GroundElement::None;
}

// 整数桥接：每步选一个离目标 hex 距离更小的邻居（并列取方向下标小者），
// 途中不可站立格改成平地。方向搜索保证每步距离严格递减，不会死循环。
void carve_bridge(HexBoard& board, uint16_t from_flat, uint16_t to_flat) noexcept {
	HexPos cursor = board_hex_of(board, from_flat);
	const HexPos target = board_hex_of(board, to_flat);
	for (std::size_t step = 0; step < 64; ++step) {
		if (cursor == target) {
			return;
		}
		const int32_t current_distance = core::hex_distance(cursor, target);
		bool advanced = false;
		for (std::size_t direction = 0; direction < core::HEX_DIRECTION_COUNT; ++direction) {
			const HexPos candidate = core::hex_neighbor(cursor, direction);
			if (!board.in_bounds(candidate)) {
				continue;
			}
			if (core::hex_distance(candidate, target) >= current_distance) {
				continue;
			}
			cursor = candidate;
			advanced = true;
			break;
		}
		if (!advanced) {
			return;
		}
		BattleTile* tile = board.tile_mut(cursor);
		if (tile == nullptr) {
			return;
		}
		if (!tile_walkable(*tile)) {
			make_walkable_tile(*tile);
		}
	}
}

// 收尾架桥：把所有可站立连通分量接到 anchor 所在的主分量上，返回是否全部连通。
[[nodiscard]] bool bridge_walkable_components(HexBoard& board, HexPos anchor) noexcept {
	if (!board.in_bounds(anchor) || !board_walkable(board, anchor)) {
		return false;
	}
	const std::size_t anchor_flat = board_flat_of(board, anchor);
	for (int32_t pass = 0; pass < 4; ++pass) {
		const ComponentLabels labels = label_components(board);
		const uint16_t main_label = labels.label[anchor_flat];
		if (main_label == 0) {
			return false;
		}
		std::array<uint16_t, MAX_FIELD_TILES> representatives{};
		std::array<uint8_t, MAX_FIELD_TILES + 1> component_seen{};
		std::size_t representative_count = 0;
		for (std::size_t flat = 0; flat < board.tiles().size(); ++flat) {
			const uint16_t label = labels.label[flat];
			if (label == 0 || label == main_label) {
				continue;
			}
			if (component_seen[label] != 0) {
				continue;
			}
			component_seen[label] = 1;
			representatives[representative_count] = static_cast<uint16_t>(flat);
			++representative_count;
		}
		if (representative_count == 0) {
			return true;
		}
		for (std::size_t index = 0; index < representative_count; ++index) {
			const uint16_t from_flat = representatives[index];
			const HexPos from = board_hex_of(board, from_flat);
			uint16_t best_flat = static_cast<uint16_t>(anchor_flat);
			int32_t best_distance = core::hex_distance(from, anchor);
			for (std::size_t flat = 0; flat < board.tiles().size(); ++flat) {
				if (labels.label[flat] != main_label) {
					continue;
				}
				const int32_t distance = core::hex_distance(from, board_hex_of(board, flat));
				if (distance < best_distance) {
					best_distance = distance;
					best_flat = static_cast<uint16_t>(flat);
				}
			}
			carve_bridge(board, from_flat, best_flat);
		}
	}
	const ComponentLabels labels = label_components(board);
	return labels.count <= 1;
}

// --- 高度 / 散布 hash --------------------------------------------------------

// 平滑高度噪声：3×3 格共享一个 ±1 偏移（整数 hash 派生，无浮点、跨编译器一致）。
[[nodiscard]] int32_t smooth_height_noise(uint64_t seed, uint8_t layer, int32_t column, int32_t row) noexcept {
	const auto block_x = static_cast<uint64_t>(static_cast<uint32_t>(column)) / 3ull;
	const auto block_y = static_cast<uint64_t>(static_cast<uint32_t>(row)) / 3ull;
	const uint64_t key = seed ^ (static_cast<uint64_t>(layer) << 56) ^ (block_x << 32) ^
						 (block_y * 0x9E3779B97F4A7C15ull) ^ NOISE_SALT;
	return static_cast<int32_t>(core::splitmix64_mix(key) % 3ull) - 1;
}

// 逐格散布 hash（密林阻挡 / 水畔泥沼判定），与噪声独立加盐。
[[nodiscard]] uint64_t tile_scatter_hash(
	uint64_t seed,
	uint8_t layer,
	int32_t column,
	int32_t row,
	uint64_t salt
) noexcept {
	const uint64_t key = seed ^ (static_cast<uint64_t>(layer) << 56) ^
						 (static_cast<uint64_t>(static_cast<uint32_t>(column)) << 32) ^
						 static_cast<uint64_t>(static_cast<uint32_t>(row)) ^ (salt * 0x51ED270B5F5C3A7Bull);
	return core::splitmix64_mix(key);
}

// --- 地形映射 ----------------------------------------------------------------

// 由拦截值还原基础高度：Plain/Forest/Swamp 1，Hill 2，Rock 3，Water/Lava 0。
[[nodiscard]] constexpr uint8_t base_height_of(Terrain terrain) noexcept {
	switch (terrain) {
		case Terrain::Plain:
		case Terrain::Forest:
		case Terrain::Swamp:
			return 1;
		case Terrain::Hill:
			return 2;
		case Terrain::Rock:
			return 3;
		case Terrain::Water:
		case Terrain::Lava:
		case Terrain::Count:
			return 0;
	}
	return 0;
}

// 地形基础高度 + ±1 噪声，clamp 到 0..3。水面固定 0（避免把湖面做起伏）。
[[nodiscard]] uint8_t height_from_terrain(Terrain terrain, int32_t noise) noexcept {
	if (terrain == Terrain::Water) {
		return 0;
	}
	int32_t height = static_cast<int32_t>(base_height_of(terrain)) + noise;
	if (height < 0) {
		height = 0;
	}
	if (height > static_cast<int32_t>(MAX_TILE_HEIGHT)) {
		height = static_cast<int32_t>(MAX_TILE_HEIGHT);
	}
	return static_cast<uint8_t>(height);
}

// 大地图采样水位：窗口外的世界格被 tile_at 夹取，边界处仍给出稳定答案。
[[nodiscard]] uint32_t water_neighbors_on_map(const core::world::WorldMap& map, core::TilePos world) noexcept {
	uint32_t count = 0;
	for (const core::TilePos offset : core::TILE_NEIGHBORS8) {
		if (map.tile_at(world.x + offset.x, world.y + offset.y).biome == core::world::Biome::Water) {
			++count;
		}
	}
	return count;
}

// 合成地形水位：棋盘内 8 邻域（offset 网格）水体计数。
[[nodiscard]] uint32_t water_neighbors_in_grid(
	const std::array<core::world::Biome, MAX_FIELD_TILES>& biomes,
	uint32_t width,
	uint32_t height,
	int32_t column,
	int32_t row
) noexcept {
	uint32_t count = 0;
	for (const core::TilePos offset : core::TILE_NEIGHBORS8) {
		const int32_t next_column = column + offset.x;
		const int32_t next_row = row + offset.y;
		if (next_column < 0 || next_row < 0 || next_column >= static_cast<int32_t>(width)
			|| next_row >= static_cast<int32_t>(height)) {
			continue;
		}
		const std::size_t flat = static_cast<std::size_t>(next_row) * static_cast<std::size_t>(width)
							   + static_cast<std::size_t>(next_column);
		if (biomes[flat] == core::world::Biome::Water) {
			++count;
		}
	}
	return count;
}

struct HuntSample {
	core::world::Biome biome{core::world::Biome::Plains};
	uint8_t surface_flags{};
	uint8_t settlement{};
	uint32_t water_neighbors{};
};

// biome → hex 地形映射（规则 2）：
//   Plains → 草地 Plain(h1)；LushGrassland → 草地；Forest → 树林(h1, 25% 密林阻挡)；
//   Mountain → 高地 Hill(h2~3)；Water → 浅水 / 深水(阻挡)；Wasteland → 焦土 Lava(h0)；
//   大泽域水畔草地 → 泥沼 Swamp（移动耗 3）。
// 叠加：聚落墙体（Hill + blocks）、灵脉（隆起）、煞气焦土（Lava）、矿脉（Rock 阻挡）、
//       温泉（积水）、煞气裂隙（毒雾）。
[[nodiscard]] BattleTile make_hunt_tile(
	const HuntSample& sample,
	core::data::Domain domain,
	int32_t height_noise,
	uint64_t scatter_hash
) noexcept {
	BattleTile tile{};
	tile.element = GroundElement::None;

	constexpr uint8_t SETTLEMENT_SMALL_ACTIVE =
		static_cast<uint8_t>(core::world::SettlementState::SmallActive);
	constexpr uint8_t SETTLEMENT_LARGE_ACTIVE =
		static_cast<uint8_t>(core::world::SettlementState::LargeActive);
	constexpr uint8_t SETTLEMENT_SMALL_RUINED =
		static_cast<uint8_t>(core::world::SettlementState::SmallRuined);
	constexpr uint8_t SETTLEMENT_LARGE_RUINED =
		static_cast<uint8_t>(core::world::SettlementState::LargeRuined);

	// 聚落：活跃聚落生成围墙（不可通行），废墟按焦土平地处理。
	if (sample.settlement == SETTLEMENT_SMALL_ACTIVE || sample.settlement == SETTLEMENT_LARGE_ACTIVE) {
		tile.terrain = Terrain::Hill;
		tile.blocks = true;
		tile.height = 2;
		return tile;
	}
	const bool ruined_settlement =
		sample.settlement == SETTLEMENT_SMALL_RUINED || sample.settlement == SETTLEMENT_LARGE_RUINED;

	if (ruined_settlement) {
		tile.terrain = Terrain::Plain;
		tile.height = height_from_terrain(Terrain::Plain, height_noise);
	} else {
		switch (sample.biome) {
			case core::world::Biome::Water: {
				tile.terrain = Terrain::Water;
				tile.height = 0;
				// 8 邻域水体 ≥6 → 深水（阻挡）；否则浅水（可通行 AP4）。
				tile.blocks = sample.water_neighbors >= 6u;
				break;
			}
			case core::world::Biome::Wasteland: {
				// 契约缺口：Terrain 没有「焦土」，用 Lava（焦土裂谷）表达。
				tile.terrain = Terrain::Lava;
				tile.height = height_from_terrain(Terrain::Lava, height_noise);
				break;
			}
			case core::world::Biome::Plains: {
				const bool marsh = domain == core::data::Domain::GreatMarsh && sample.water_neighbors > 0u
								&& (scatter_hash % 100ull) < 25ull;
				tile.terrain = marsh ? Terrain::Swamp : Terrain::Plain;
				tile.height = height_from_terrain(tile.terrain, height_noise);
				break;
			}
			case core::world::Biome::LushGrassland: {
				// 契约缺口：Biome 没有「沼泽」；大泽域的富饶草地直接映射泥沼。
				tile.terrain = domain == core::data::Domain::GreatMarsh ? Terrain::Swamp : Terrain::Plain;
				tile.height = height_from_terrain(tile.terrain, height_noise);
				break;
			}
			case core::world::Biome::Forest: {
				tile.terrain = Terrain::Forest;
				// 25% 密林提供阻挡（掩护其余由 Forest 地形本身表达 AP2）。
				tile.blocks = (scatter_hash % 100ull) < 25ull;
				tile.height = height_from_terrain(Terrain::Forest, height_noise);
				break;
			}
			case core::world::Biome::Mountain: {
				tile.terrain = Terrain::Hill;
				tile.height = height_from_terrain(Terrain::Hill, height_noise);
				break;
			}
			default:
				break;
		}
	}

	// SurfaceFlags：按采样结果自然体现，不做额外手绘。
	const uint8_t flags = sample.surface_flags;
	if ((flags & core::world::SurfaceFlag::BLIGHT_SCORCHED) != 0u) {
		tile.terrain = Terrain::Lava;
		tile.blocks = false;
		tile.height = height_from_terrain(Terrain::Lava, height_noise);
	}
	if ((flags & core::world::SurfaceFlag::ORE_DEPOSIT) != 0u) {
		tile.terrain = Terrain::Rock;
		tile.blocks = false;
		tile.height = MAX_TILE_HEIGHT;
	}
	if ((flags & core::world::SurfaceFlag::SPIRIT_VEIN) != 0u && tile.terrain != Terrain::Water
		&& tile.terrain != Terrain::Rock) {
		// 灵脉地脉隆起：高度 +1，草地高出即为高地。
		if (tile.height < MAX_TILE_HEIGHT) {
			++tile.height;
		}
		if (tile.terrain == Terrain::Plain && tile.height >= 2) {
			tile.terrain = Terrain::Hill;
		}
	}
	const bool land = tile_walkable(tile) && tile.terrain != Terrain::Water;
	if (land && (flags & core::world::SurfaceFlag::HOT_SPRING) != 0u) {
		tile.element = GroundElement::Soaked;
	}
	if (land && (flags & core::world::SurfaceFlag::BLIGHT_RIFT) != 0u) {
		tile.element = GroundElement::Poisoned;
	}
	return tile;
}

// --- 元素布置 ----------------------------------------------------------------

// 落地元素（规则 4）：8~15% 陆地格，千分比判定；元素格必须可站立 / 不被阻挡。
// 岩浆没有元素态 → 直接把地块改成 Terrain::Lava（契约缺口 workaround）。
[[nodiscard]] bool apply_element_kind(BattleTile& tile, std::size_t kind) noexcept {
	switch (static_cast<ElementRoll>(kind)) {
		case ElementRoll::Soaked:
			if (tile.terrain == Terrain::Lava) {
				return false;
			}
			tile.element = GroundElement::Soaked;
			return true;
		case ElementRoll::Burning:
			tile.element = GroundElement::Burning;
			return true;
		case ElementRoll::Poisoned:
			if (tile.terrain == Terrain::Lava) {
				return false;
			}
			tile.element = GroundElement::Poisoned;
			return true;
		case ElementRoll::Magma:
			// 焦土裂缝上不再叠岩浆；森林 / 泥沼被岩浆吞没也不合语义，跳过。
			if (tile.terrain == Terrain::Forest || tile.terrain == Terrain::Swamp) {
				return false;
			}
			tile.terrain = Terrain::Lava;
			if (tile.height > 1) {
				tile.height = 1;
			}
			tile.element = GroundElement::None;
			return true;
		case ElementRoll::Count:
		default:
			return false;
	}
}

void apply_elements(Battlefield& field, core::data::Domain domain, core::Rng& rng) noexcept {
	const auto domain_index = static_cast<std::size_t>(domain);
	const int32_t density = DOMAIN_ELEMENT_DENSITY_PER_MILLE[domain_index];
	const std::array<uint16_t, static_cast<std::size_t>(ElementRoll::Count)>& weights =
		DOMAIN_ELEMENT_WEIGHTS[domain_index];
	const std::size_t total = field.board.tiles().size();
	for (std::size_t flat = 0; flat < total; ++flat) {
		const HexPos pos = board_hex_of(field.board, flat);
		BattleTile* tile = field.board.tile_mut(pos);
		if (tile == nullptr) {
			continue;
		}
		// 只对「陆地、可站立、未被阻挡」的格掷骰；水面 / 山岩 / blocks 上不落元素。
		if (!tile_walkable(*tile) || tile->terrain == Terrain::Water) {
			continue;
		}
		if (!rng.chance_per_mille(density)) {
			continue;
		}
		const uint32_t roll = rng.below(1000u);
		uint32_t cumulative = 0;
		std::size_t chosen = 0;
		for (std::size_t kind = 0; kind < weights.size(); ++kind) {
			cumulative += weights[kind];
			if (roll < cumulative) {
				chosen = kind;
				break;
			}
		}
		// 地形限制（深水不可燃等，简化版）：不合法就循环顺延到下一个元素种类。
		for (std::size_t attempt = 0; attempt < weights.size(); ++attempt) {
			const std::size_t kind = (chosen + attempt) % weights.size();
			if (apply_element_kind(*tile, kind)) {
				break;
			}
		}
	}
}

// --- 部署区 / 目标区 ---------------------------------------------------------

// 部署带宽：左侧 2~3 列；部署格数 Small 10 / Medium 12 / Large 12（8~12 区间内）。
struct DeployBand {
	int32_t column_begin{};
	int32_t columns{};
	int32_t row_begin{};
	int32_t rows{};
};

[[nodiscard]] DeployBand make_deploy_band(
	FieldSize size,
	bool player_side,
	bool dungeon,
	uint8_t layer,
	uint32_t width,
	uint32_t height
) noexcept {
	const int32_t columns = size == FieldSize::Large ? 3 : 2;
	const int32_t target_count = size == FieldSize::Small ? 10 : 12;
	const int32_t rows = target_count / columns;
	int32_t column_begin = 0;
	if (!player_side) {
		column_begin = static_cast<int32_t>(width) - columns;
		if (dungeon) {
			// 副本层号越深，敌方部署越靠近玩家侧（规则 7）。
			column_begin -= 2 * static_cast<int32_t>(layer);
		}
		const int32_t min_column = columns + 2;
		if (column_begin < min_column) {
			column_begin = min_column;
		}
		int32_t max_column = static_cast<int32_t>(width) - columns;
		if (column_begin > max_column) {
			column_begin = max_column;
		}
	}
	int32_t row_begin = (static_cast<int32_t>(height) - rows) / 2;
	if (row_begin < 1) {
		row_begin = 1;
	}
	return DeployBand{
		.column_begin = column_begin,
		.columns = columns,
		.row_begin = row_begin,
		.rows = rows,
	};
}

void fill_deploy_cells(std::span<HexPos> cells, uint8_t& count, const DeployBand& band) noexcept {
	count = 0;
	const std::size_t capacity = cells.size();
	for (int32_t row = band.row_begin; row < band.row_begin + band.rows; ++row) {
		for (int32_t column = band.column_begin; column < band.column_begin + band.columns; ++column) {
			const std::size_t slot = static_cast<std::size_t>(count);
			if (slot >= capacity) {
				return;
			}
			cells[slot] = core::hex_from_offset(column, row);
			++count;
		}
	}
}

// 部署区整地：不可站立 / 水面 / 泥沼 / 焦土改为平地，清元素；再把整片高度压到
// [最低高度, 最低高度 + 1] —— 保证「部署区间高度差 ≤ 1」（规则 3 / 5）。
void normalize_deploy_zone(HexBoard& board, std::span<const HexPos> cells, uint8_t count) noexcept {
	const std::size_t bounded =
		static_cast<std::size_t>(count) < cells.size() ? static_cast<std::size_t>(count) : cells.size();
	uint8_t lowest = MAX_TILE_HEIGHT;
	for (std::size_t index = 0; index < bounded; ++index) {
		BattleTile* tile = board.tile_mut(cells[index]);
		if (tile == nullptr) {
			continue;
		}
		if (!tile_walkable(*tile) || tile->terrain == Terrain::Water || tile->terrain == Terrain::Swamp
			|| tile->terrain == Terrain::Lava) {
			tile->terrain = Terrain::Plain;
			tile->blocks = false;
			tile->height = 1;
		}
		tile->element = GroundElement::None;
		if (tile->height < lowest) {
			lowest = tile->height;
		}
	}
	const uint32_t ceiling = static_cast<uint32_t>(lowest) + 1u;
	for (std::size_t index = 0; index < bounded; ++index) {
		BattleTile* tile = board.tile_mut(cells[index]);
		if (tile == nullptr) {
			continue;
		}
		if (tile->height < lowest) {
			tile->height = lowest;
		}
		if (static_cast<uint32_t>(tile->height) > ceiling) {
			tile->height = static_cast<uint8_t>(ceiling);
		}
	}
}

// 目标格（撤离 / 宝箱）落点：清出可站立平地。
void carve_objective_cell(HexBoard& board, HexPos pos) noexcept {
	BattleTile* tile = board.tile_mut(pos);
	if (tile == nullptr) {
		return;
	}
	if (!tile_walkable(*tile) || tile->terrain == Terrain::Water || tile->terrain == Terrain::Swamp
		|| tile->terrain == Terrain::Lava) {
		tile->terrain = Terrain::Plain;
		tile->blocks = false;
		tile->height = 1;
	}
	tile->element = GroundElement::None;
}

// 部署区 / 目标区落位（规则 5、6、7）：
//   * 玩家：左侧 2 列（Large 3 列），纵向居中整片；
//   * 敌人：对侧同宽纵带；副本层号 > 0 时向玩家侧平移 2 格/层；
//   * 目标：远离敌方部署区的左侧角格；围猎 / 副本首层 1 个，深层 2 个（撤离 + 宝箱）。
void place_zones(Battlefield& field, core::Rng& rng) noexcept {
	const bool dungeon = field.kind == BattleKind::Dungeon;
	const uint32_t width = field.board.width();
	const uint32_t height = field.board.height();

	const DeployBand player_band =
		make_deploy_band(field.size, true, dungeon, field.layer, width, height);
	fill_deploy_cells(
		std::span<HexPos>{field.player_deploy.data(), field.player_deploy.size()},
		field.player_deploy_count,
		player_band
	);
	normalize_deploy_zone(
		field.board,
		std::span<const HexPos>{field.player_deploy.data(), field.player_deploy_count},
		field.player_deploy_count
	);

	const DeployBand enemy_band =
		make_deploy_band(field.size, false, dungeon, field.layer, width, height);
	fill_deploy_cells(
		std::span<HexPos>{field.enemy_deploy.data(), field.enemy_deploy.size()},
		field.enemy_deploy_count,
		enemy_band
	);
	normalize_deploy_zone(
		field.board,
		std::span<const HexPos>{field.enemy_deploy.data(), field.enemy_deploy_count},
		field.enemy_deploy_count
	);

	// 目标区：远离敌方部署的一侧（左缘角格）。
	const uint8_t objective_count = (dungeon && field.layer > 0) ? 2 : 1;
	field.objective_count = objective_count;
	if (objective_count == 1) {
		const int32_t row = rng.chance_per_mille(500) ? 0 : static_cast<int32_t>(height) - 1;
		field.objectives[0] = core::hex_from_offset(0, row);
	} else {
		field.objectives[0] = core::hex_from_offset(0, 0);
		field.objectives[1] = core::hex_from_offset(0, static_cast<int32_t>(height) - 1);
	}
	for (uint8_t index = 0; index < objective_count; ++index) {
		carve_objective_cell(field.board, field.objectives[index]);
	}
}

// --- 围猎：大地图采样 --------------------------------------------------------

void sample_biomes_from_map(
	std::array<core::world::Biome, MAX_FIELD_TILES>& biomes,
	const FieldRequest& request,
	uint32_t width,
	uint32_t height
) noexcept {
	const core::world::WorldMap& map = *request.map;
	for (uint32_t row = 0; row < height; ++row) {
		for (uint32_t column = 0; column < width; ++column) {
			const core::TilePos world = world_tile_of(
				request,
				width,
				height,
				static_cast<int32_t>(column),
				static_cast<int32_t>(row)
			);
			// WorldMap::tile_at 内部夹取到图内（越界夹取，符合 P2.4 规则 2）。
			const std::size_t flat = static_cast<std::size_t>(row) * width + column;
			biomes[flat] = map.tile_at(world.x, world.y).biome;
		}
	}
}

void sample_synthetic_biomes(
	std::array<core::world::Biome, MAX_FIELD_TILES>& biomes,
	uint32_t width,
	uint32_t height,
	core::data::Domain domain,
	core::Rng& rng
) noexcept {
	const auto domain_index = static_cast<std::size_t>(domain);
	const std::array<uint16_t, 6>& weights = SYNTHETIC_BIOME_WEIGHTS[domain_index];
	const uint32_t block_columns = (width + 2u) / 3u;
	const uint32_t block_rows = (height + 2u) / 3u;
	for (uint32_t block_row = 0; block_row < block_rows; ++block_row) {
		for (uint32_t block_column = 0; block_column < block_columns; ++block_column) {
			const uint32_t roll = rng.below(1000u);
			core::world::Biome chosen = core::world::Biome::Plains;
			uint32_t cumulative = 0;
			for (std::size_t biome_index = 0; biome_index < weights.size(); ++biome_index) {
				cumulative += weights[biome_index];
				if (roll < cumulative) {
					chosen = static_cast<core::world::Biome>(biome_index);
					break;
				}
			}
			const uint32_t row_end = block_row * 3u + 3u < height ? block_row * 3u + 3u : height;
			const uint32_t column_end = block_column * 3u + 3u < width ? block_column * 3u + 3u : width;
			for (uint32_t row = block_row * 3u; row < row_end; ++row) {
				for (uint32_t column = block_column * 3u; column < column_end; ++column) {
					biomes[static_cast<std::size_t>(row) * width + column] = chosen;
				}
			}
		}
	}
}

void build_hunt_field(Battlefield& field, const FieldRequest& request, core::data::Domain domain) noexcept {
	const uint32_t width = field.board.width();
	const uint32_t height = field.board.height();
	const std::size_t total = field.board.tiles().size();
	const uint64_t seed = request.seed;
	const uint8_t layer = field.layer;
	// 唯一 RNG 流（P2.4 规则 8）：seed ^ layer 挂到 Tactics 流。
	core::Rng rng = core::Rng::from_stream(seed ^ static_cast<uint64_t>(layer), core::RngStream::Tactics);

	std::array<core::world::Biome, MAX_FIELD_TILES> biomes{};
	const bool has_map = request.map != nullptr && request.map->width() > 0u && request.map->height() > 0u;
	if (has_map) {
		sample_biomes_from_map(biomes, request, width, height);
	} else {
		sample_synthetic_biomes(biomes, width, height, domain, rng);
	}

	for (std::size_t flat = 0; flat < total; ++flat) {
		const auto column = static_cast<int32_t>(flat % width);
		const auto row = static_cast<int32_t>(flat / width);
		HuntSample sample{};
		sample.biome = biomes[flat];
		if (has_map) {
			const core::TilePos world = world_tile_of(request, width, height, column, row);
			const core::world::MapTile& map_tile = request.map->tile_at(world.x, world.y);
			sample.surface_flags = map_tile.surface_flags;
			sample.settlement = static_cast<uint8_t>(map_tile.settlement);
			sample.water_neighbors = water_neighbors_on_map(*request.map, world);
		} else {
			sample.water_neighbors = water_neighbors_in_grid(biomes, width, height, column, row);
		}
		const int32_t height_noise = smooth_height_noise(seed, layer, column, row);
		const uint64_t scatter_hash = tile_scatter_hash(seed, layer, column, row, SCATTER_SALT);
		BattleTile* tile = field.board.tile_mut(core::hex_from_offset(column, row));
		if (tile != nullptr) {
			*tile = make_hunt_tile(sample, domain, height_noise, scatter_hash);
		}
	}

	apply_elements(field, domain, rng);
	place_zones(field, rng);
	(void)bridge_walkable_components(field.board, field.player_deploy[0]);
}

// --- 副本：中央房间 + 随机走廊模板 ------------------------------------------

// 走廊 / 房间挖成可站立格：78% 草地、14% 树林、8% 泥沼（泥沼用低洼积水表达多样性）。
void carve_dungeon_cell(HexBoard& board, HexPos pos, core::Rng& rng) noexcept {
	const uint32_t roll = rng.below(100u);
	BattleTile* tile = board.tile_mut(pos);
	if (tile == nullptr) {
		return;
	}
	if (tile_walkable(*tile)) {
		return;
	}
	tile->blocks = false;
	tile->element = GroundElement::None;
	if (roll < 78u) {
		tile->terrain = Terrain::Plain;
		tile->height = 1;
	} else if (roll < 92u) {
		tile->terrain = Terrain::Forest;
		tile->height = 1;
	} else {
		tile->terrain = Terrain::Swamp;
		tile->height = 1;
	}
}

void build_dungeon_layer(Battlefield& field, const FieldRequest& request, core::data::Domain domain) noexcept {
	const uint32_t width = field.board.width();
	const uint32_t height = field.board.height();
	const std::size_t total = field.board.tiles().size();
	const uint64_t seed = request.seed;
	const uint8_t layer = field.layer;
	// 规则 7：模板几何用 seed + layer * 0x9E37 派生；RNG 仍按规则 8 挂 seed ^ layer。
	const uint64_t layer_seed = seed + static_cast<uint64_t>(layer) * LAYER_SEED_STEP;
	core::Rng rng = core::Rng::from_stream(seed ^ static_cast<uint64_t>(layer), core::RngStream::Tactics);

	// 1) 全图岩壁（不可站立）。
	for (std::size_t flat = 0; flat < total; ++flat) {
		BattleTile tile{};
		tile.terrain = Terrain::Rock;
		tile.height = MAX_TILE_HEIGHT;
		tile.element = GroundElement::None;
		tile.blocks = false;
		BattleTile* target = field.board.tile_mut(board_hex_of(field.board, flat));
		if (target != nullptr) {
			*target = tile;
		}
	}

	// 2) 中央房间（半径随尺寸 / 层号增长；房间中心按逐层种子整数偏移 0~±1）。
	const int32_t size_index = static_cast<int32_t>(field.size);
	const int32_t room_radius = 2 + size_index + (layer >= 2 ? 1 : 0);
	const uint64_t template_seed = core::splitmix64_mix(layer_seed);
	const int32_t room_dx = static_cast<int32_t>(template_seed % 3ull) - 1;
	const int32_t room_dy = static_cast<int32_t>((template_seed >> 8) % 3ull) - 1;
	const HexPos room_center = core::hex_from_offset(
		static_cast<int32_t>(width / 2u) + room_dx,
		static_cast<int32_t>(height / 2u) + room_dy
	);
	std::array<uint16_t, MAX_FIELD_TILES> room_flats{};
	std::size_t room_count = 0;
	for (std::size_t flat = 0; flat < total; ++flat) {
		const HexPos pos = board_hex_of(field.board, flat);
		if (core::hex_distance(pos, room_center) > room_radius) {
			continue;
		}
		room_flats[room_count] = static_cast<uint16_t>(flat);
		++room_count;
		BattleTile* tile = field.board.tile_mut(pos);
		if (tile == nullptr) {
			continue;
		}
		const uint32_t roll = rng.below(100u);
		if (roll < 70u) {
			tile->terrain = Terrain::Plain;
			tile->height = 1;
		} else if (roll < 90u) {
			tile->terrain = Terrain::Forest;
			tile->height = 1;
		} else {
			tile->terrain = Terrain::Hill;
			tile->height = 2;
		}
		tile->blocks = false;
		tile->element = GroundElement::None;
	}

	// 3) 房间石柱：1~3 个孤立方块（六边形房间里单格孤立方块不会切断连通）。
	const uint32_t pillar_count = 1u + rng.below(3u);
	const std::size_t room_center_flat = board_flat_of(field.board, room_center);
	for (uint32_t pillar = 0; pillar < pillar_count && room_count > 0; ++pillar) {
		const std::size_t pick = static_cast<std::size_t>(rng.below(static_cast<uint32_t>(room_count)));
		const uint16_t flat = room_flats[pick];
		if (static_cast<std::size_t>(flat) == room_center_flat) {
			continue;
		}
		BattleTile* tile = field.board.tile_mut(board_hex_of(field.board, flat));
		if (tile == nullptr) {
			continue;
		}
		tile->terrain = Terrain::Rock;
		tile->blocks = false;
		tile->height = MAX_TILE_HEIGHT;
	}

	// 4) 随机走廊：3~5 条，方向不重复；末端挖小房间（半径 1）。
	const uint32_t corridor_count = 3u + rng.below(3u);
	std::array<uint8_t, core::HEX_DIRECTION_COUNT> used_directions{};
	uint32_t corridors_made = 0;
	for (uint32_t corridor = 0; corridor < corridor_count; ++corridor) {
		std::size_t direction = core::HEX_DIRECTION_COUNT;
		for (uint32_t attempt = 0; attempt < core::HEX_DIRECTION_COUNT; ++attempt) {
			const uint32_t pick = rng.below(static_cast<uint32_t>(core::HEX_DIRECTION_COUNT));
			bool used = false;
			for (uint32_t index = 0; index < corridors_made; ++index) {
				if (used_directions[index] == pick) {
					used = true;
					break;
				}
			}
			if (!used) {
				direction = pick;
				break;
			}
		}
		if (direction >= core::HEX_DIRECTION_COUNT) {
			continue;
		}
		used_directions[corridors_made] = static_cast<uint8_t>(direction);
		++corridors_made;
		const int32_t corridor_length = room_radius + 2 + static_cast<int32_t>(rng.below(3u));
		HexPos cursor = room_center;
		for (int32_t step = 0; step < room_radius + 1; ++step) {
			cursor = core::hex_neighbor(cursor, direction);
		}
		for (int32_t step = 0; step < corridor_length; ++step) {
			carve_dungeon_cell(field.board, cursor, rng);
			cursor = core::hex_neighbor(cursor, direction);
		}
		core::hex_spiral_visit(cursor, 1, [&field, &rng](HexPos cell) {
			if (field.board.in_bounds(cell)) {
				carve_dungeon_cell(field.board, cell, rng);
			}
		});
	}

	apply_elements(field, domain, rng);
	place_zones(field, rng);
	(void)bridge_walkable_components(field.board, field.player_deploy[0]);
}

// --- 请求解算 ----------------------------------------------------------------

[[nodiscard]] core::data::Domain resolve_domain(const FieldRequest& request) noexcept {
	core::data::Domain domain = request.domain;
	const core::world::DomainLayout* layout = request.layout;
	if (layout != nullptr && layout->valid() && layout->in_bounds(request.world_center)) {
		const core::data::Domain sampled = layout->domain_at(request.world_center);
		if (valid_domain(sampled)) {
			domain = sampled;
		}
	}
	return domain;
}

[[nodiscard]] uint8_t clamp_dungeon_layers(uint8_t layers) noexcept {
	if (layers < 2) {
		return 2;
	}
	if (layers > FIELD_LAYER_CAPACITY) {
		return FIELD_LAYER_CAPACITY;
	}
	return layers;
}

} // namespace

// --- 公开 API ----------------------------------------------------------------

FieldZone Battlefield::zone_at(HexPos hex) const noexcept {
	if (!board.in_bounds(hex)) {
		return FieldZone::None;
	}
	const uint8_t player_count = player_deploy_count < FIELD_PLAYER_DEPLOY_CAPACITY
									 ? player_deploy_count
									 : FIELD_PLAYER_DEPLOY_CAPACITY;
	for (uint8_t index = 0; index < player_count; ++index) {
		if (player_deploy[index] == hex) {
			return FieldZone::DeployPlayer;
		}
	}
	const uint8_t enemy_count =
		enemy_deploy_count < FIELD_ENEMY_DEPLOY_CAPACITY ? enemy_deploy_count : FIELD_ENEMY_DEPLOY_CAPACITY;
	for (uint8_t index = 0; index < enemy_count; ++index) {
		if (enemy_deploy[index] == hex) {
			return FieldZone::DeployEnemy;
		}
	}
	const uint8_t bounded_objectives =
		objective_count < FIELD_OBJECTIVE_CAPACITY ? objective_count : FIELD_OBJECTIVE_CAPACITY;
	for (uint8_t index = 0; index < bounded_objectives; ++index) {
		if (objectives[index] == hex) {
			return FieldZone::Objective;
		}
	}
	return FieldZone::None;
}

std::expected<Battlefield, core::Error> generate_battlefield(const FieldRequest& request) noexcept {
	if (!valid_kind(request.kind) || !valid_size(request.size) || !valid_domain(request.domain)) {
		return std::unexpected(core::Error::InvalidArgument);
	}
	const FieldSizeSpec spec = field_size_spec(request.size);
	Battlefield field{};
	field.kind = request.kind;
	field.size = request.size;
	field.board.reset(spec.width, spec.height);

	const core::data::Domain domain = resolve_domain(request);
	if (request.kind == BattleKind::Dungeon) {
		field.layers = clamp_dungeon_layers(request.dungeon_layers);
		field.layer = request.dungeon_layer < field.layers
						  ? request.dungeon_layer
						  : static_cast<uint8_t>(field.layers - 1u);
		build_dungeon_layer(field, request, domain);
	} else {
		field.layer = 0;
		field.layers = 1;
		build_hunt_field(field, request, domain);
	}

	if (field.player_deploy_count == 0 || field.enemy_deploy_count == 0 || field.objective_count == 0) {
		return std::unexpected(core::Error::GenerationFailed);
	}
	if (!battlefield_connected(field)) {
		return std::unexpected(core::Error::GenerationFailed);
	}
	return field;
}

std::expected<DungeonLayout, core::Error> generate_dungeon(const FieldRequest& request) noexcept {
	if (!valid_size(request.size) || !valid_domain(request.domain)) {
		return std::unexpected(core::Error::InvalidArgument);
	}
	DungeonLayout dungeon{};
	dungeon.layer_count = clamp_dungeon_layers(request.dungeon_layers);
	for (uint8_t layer = 0; layer < dungeon.layer_count; ++layer) {
		FieldRequest layer_request = request;
		layer_request.kind = BattleKind::Dungeon;
		layer_request.dungeon_layer = layer;
		layer_request.dungeon_layers = dungeon.layer_count;
		std::expected<Battlefield, core::Error> generated = generate_battlefield(layer_request);
		if (!generated.has_value()) {
			return std::unexpected(generated.error());
		}
		generated->layer = layer;
		generated->layers = dungeon.layer_count;
		dungeon.layers[layer] = std::move(generated.value());
	}
	return dungeon;
}

bool battlefield_connected(const Battlefield& field) noexcept {
	const HexBoard& board = field.board;
	const std::size_t total = board.tiles().size();
	if (total == 0 || total > MAX_FIELD_TILES) {
		return false;
	}
	if (field.player_deploy_count == 0 || field.player_deploy_count > FIELD_PLAYER_DEPLOY_CAPACITY
		|| field.enemy_deploy_count > FIELD_ENEMY_DEPLOY_CAPACITY
		|| field.objective_count == 0 || field.objective_count > FIELD_OBJECTIVE_CAPACITY) {
		return false;
	}
	for (uint8_t index = 0; index < field.player_deploy_count; ++index) {
		const HexPos pos = field.player_deploy[index];
		if (!board.in_bounds(pos) || !board_walkable(board, pos)) {
			return false;
		}
	}
	for (uint8_t index = 0; index < field.enemy_deploy_count; ++index) {
		const HexPos pos = field.enemy_deploy[index];
		if (!board.in_bounds(pos) || !board_walkable(board, pos)) {
			return false;
		}
	}
	for (uint8_t index = 0; index < field.objective_count; ++index) {
		const HexPos pos = field.objectives[index];
		if (!board.in_bounds(pos) || !board_walkable(board, pos)) {
			return false;
		}
	}
	const ReachResult reach = reachable_from(board, field.player_deploy[0]);
	if (reach.count == 0) {
		return false;
	}
	// 全部可站立格都必须与玩家部署区连通（无孤岛 / 无卡死格）。
	uint16_t walkable_total = 0;
	for (std::size_t flat = 0; flat < total; ++flat) {
		if (board_walkable(board, board_hex_of(board, flat))) {
			++walkable_total;
		}
	}
	if (reach.count != walkable_total) {
		return false;
	}
	for (uint8_t index = 1; index < field.player_deploy_count; ++index) {
		if (reach.visited[board_flat_of(board, field.player_deploy[index])] == 0) {
			return false;
		}
	}
	for (uint8_t index = 0; index < field.enemy_deploy_count; ++index) {
		if (reach.visited[board_flat_of(board, field.enemy_deploy[index])] == 0) {
			return false;
		}
	}
	for (uint8_t index = 0; index < field.objective_count; ++index) {
		if (reach.visited[board_flat_of(board, field.objectives[index])] == 0) {
			return false;
		}
	}
	return true;
}

FieldStats field_stats(const Battlefield& field) noexcept {
	FieldStats stats{};
	const HexBoard& board = field.board;
	const std::size_t total = board.tiles().size();
	if (total == 0 || total > MAX_FIELD_TILES) {
		return stats;
	}
	for (std::size_t flat = 0; flat < total; ++flat) {
		if (board_walkable(board, board_hex_of(board, flat))) {
			++stats.walkable;
		}
	}
	stats.blocked = static_cast<uint16_t>(total - static_cast<std::size_t>(stats.walkable));

	if (field.player_deploy_count == 0 || field.player_deploy_count > FIELD_PLAYER_DEPLOY_CAPACITY) {
		return stats;
	}
	const HexPos start = field.player_deploy[0];
	if (!board.in_bounds(start) || !board_walkable(board, start)) {
		return stats;
	}
	const ReachResult reach = reachable_from(board, start);
	stats.reachable = reach.count;

	bool all_reachable = field.objective_count > 0 && field.objective_count <= FIELD_OBJECTIVE_CAPACITY;
	for (uint8_t index = 0; index < field.objective_count && index < FIELD_OBJECTIVE_CAPACITY; ++index) {
		const HexPos pos = field.objectives[index];
		if (!board.in_bounds(pos) || !board_walkable(board, pos)
			|| reach.visited[board_flat_of(board, pos)] == 0) {
			all_reachable = false;
		}
	}
	stats.objectives_reachable = all_reachable;
	return stats;
}

} // namespace core::tactics
