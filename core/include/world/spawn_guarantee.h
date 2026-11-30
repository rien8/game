#pragma once

// 出生点保底校验与局部地形雕刻 (plan §2.1).
//
// Flow (P1.2): pick candidate tiles inside the player's domain, run every hard
// requirement of that domain's SpawnTemplate, and if one fails "carve" the local
// terrain to satisfy it. After N candidates give up and reroll the domain layout.
//
// The "半径 8 格内无妖王" requirement cannot be checked here because beasts do
// not exist yet; instead YAO_KEEP_OUT_RADIUS is exported and the beast ecology
// layer (P1.3) must never place a 妖王 inside it. Same for the opening raid
// protection constants below.

#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/rng.h"
#include "base/error.h"
#include "data/defs_common.h"
#include "world/region_types.h"
#include "world/world_map.h"

#include <array>
#include <cstdint>
#include <expected>

namespace core::world {

// --- 全局开局保护 (plan §2.1 last row) -------------------------------------

inline constexpr uint32_t YAO_KEEP_OUT_RADIUS = 8;      // 出生点半径 8 格内不得有妖王
inline constexpr uint32_t NO_RAID_RADIUS = 12;          // 前 10 天出生点半径 R 内不刷掠食兽潮
inline constexpr Ticks NO_RAID_DAYS = 10;
inline constexpr uint32_t FIRST_RAID_POP_CAP = 30;      // 首次兽袭规模按人口封顶的基准值

// --- 雕刻动作 ---------------------------------------------------------------

struct SpawnCarve {
	enum class Kind : uint8_t {
		None = 0,
		DigRiver = 1,      // 引水成河（沃野：3 格内淡水）
		LayFertile = 2,    // 铺肥沃黑土（沃野：≥4 格）
		ShapeValley = 3,   // 围山成谷，只留 1~2 格窄口（山林）
		PlantSpring = 4,   // 谷内山泉（山林）
		ExposeOre = 5,     // 露天矿脉（山林）
		RingWater = 6,     // 四周环水成沙洲（大泽）
		SeedFishReeds = 7, // 浅水鱼群与芦苇（大泽）
		RaiseSanctuary = 8, // 上古结界（灵脉）
		BuryRelics = 9,    // 古战场遗骸（瘴渊）
		DigHotSpring = 10, // 地热温泉眼（瘴渊）
		ClearBlight = 11,  // 降低候选点周围煞气（所有域的安全底色）
		SiteConstruction = 12, // 该域的一次性原子场地构造（内部含多项特征）
	};

	Kind kind = Kind::None;
	TilePos target{};
	uint8_t radius = 0;
};

// --- 结果 ------------------------------------------------------------------

struct SpawnCandidate {
	TilePos pos{};
	Domain domain{};
	uint8_t carve_count{};
	std::array<SpawnCarve, 16> carves{};
};

struct SpawnReport {
	uint32_t candidates_tried{};
	uint32_t candidates_rejected{};
	uint32_t carves_applied{};
	uint32_t layouts_rerolled{};
};

// --- API -------------------------------------------------------------------

// Pure predicate: would a spawn at `pos` satisfy every hard requirement of
// `domain`'s template on the *current* terrain (no carving)?
[[nodiscard]] bool meets_spawn_requirements(
	const WorldMap& map,
	const DomainLayout& layout,
	Domain domain,
	TilePos pos
) noexcept;

// Player spawn: searches inside the domain, carves terrain until requirements
// hold, and returns the chosen tile plus the carve record. Consumes `rng`
// draws from the caller's stream (pass Rng::from_stream(seed, RngStream::Terrain)).
[[nodiscard]] std::expected<SpawnCandidate, core::Error> place_player_spawn(
	WorldMap& map,
	const DomainLayout& layout,
	Domain domain,
	Rng& rng,
	SpawnReport& report
) noexcept;

// AI neighbour spawn: relaxed requirements (passable land, correct domain,
// no yao king, minimum distance from other spawns). No carving by design — AI
// tribes are allowed to start on rougher ground.
struct NeighborSpawnRules {
	uint32_t min_distance_between_spawns{24};
};

[[nodiscard]] std::expected<SpawnCandidate, core::Error> place_neighbor_spawn(
	const WorldMap& map,
	const DomainLayout& layout,
	Domain domain,
	Rng& rng,
	const NeighborSpawnRules& rules,
	const std::array<TilePos, 4>& taken_spawns,
	uint8_t taken_count
) noexcept;

} // namespace core::world
