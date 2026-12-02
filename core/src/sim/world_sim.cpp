// WorldSim 门面实现（P1.7）：把 base/data/world/agent/tribe/heaven 各子系统装配成
// 一条确定性的 7 步 tick 流水线。
//
// 设计约束（见 core/include/sim/world_sim.h 与 plan §2.6 / §5 A6）:
//   * 每个 tick 的固定顺序：聚灵 → 天罚 → 部落 → 个体 → 生态 → 先遣队 → 结算；
//   * 随机数只来自 m_rng_* 六条独立流，同 seed + 同指令序列 → state_hash 逐位一致；
//   * 分支与 state_hash 不依赖浮点不确定性：浮点只出现在既有模块（qi/blight、声望、
//     研究进度、聚居煞气）里，且只以 bit_cast<uint32> 形式进哈希；
//   * 公开头已冻结，WorldSim 不能新增成员。跨步骤需要传递的信息一律走**本 tick 的
//     事件日志**（m_events 在 tick 开头清空）：
//       - Starvation（step 3 产生）→ step 4 的饥荒死亡掷骰；
//       - TribulationResolved（step 2 产生）→ step 7 的属性/死亡/掉落结算；
//       - BeastRaid（step 5 产生）→ step 7 的兽袭抽象结算。
//     这三条链路各自只在本 tick 内读一次，因此事件日志同时充当内部消息总线；报告
//     里记录了「无法新增 m_pending_raids 私有成员」的契约缺口。
//   * 先遣队抵达只发 VanguardArrived 事件，不自动定居：定居是玩家指令
//     （SettleVanguard），这样 FormVanguard → 行军 → SettleVanguard 的流程与 P1.6
//     单测口径一致（world_sim.h 的 submit 语义也要求 Settle 是独立指令）。

#include "sim/world_sim.h"

#include "agent/attributes.h"
#include "agent/beast.h"
#include "agent/beast_ecology.h"
#include "agent/human.h"
#include "agent/intent.h"
#include "agent/utility_ai.h"
#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/hash.h"
#include "base/ids.h"
#include "base/rng.h"
#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/difficulty_defs.h"
#include "data/domain_defs.h"
#include "data/scale_defs.h"
#include "data/tech_defs.h"
#include "heaven/heaven_law.h"
#include "heaven/heaven_types.h"
#include "sim/battle_hook.h"
#include "sim/combat_resolver.h"
#include "sim/commands.h"
#include "sim/events.h"
#include "sim/snapshot.h"
#include "sim/start_config.h"
#include "tribe/policy.h"
#include "tribe/research.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"
#include "tribe/vanguard.h"
#include "world/map_types.h"
#include "world/region_types.h"
#include "world/spawn_guarantee.h"
#include "world/world_gen.h"
#include "world/world_map.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace core::sim {
namespace {

namespace agent = core::agent;
namespace data = core::data;
namespace heaven = core::heaven;
namespace tribe = core::tribe;
namespace world = core::world;

using core::EntityKind;
using core::EntityRef;
using core::HumanId;
using core::PerMille;
using core::SettlementId;
using core::Tick;
using core::Ticks;
using core::TilePos;
using core::TribeId;
using core::VanguardId;

// --- 节奏常量（P1.7 初始值；P1.9 允许调数值不改结构） ----------------------

// Utility AI 决策间隔：4 天一次，与 P1.3 打分器的承诺期（6 天）配合。
inline constexpr Tick AI_DECISION_INTERVAL_TICKS = 4;
// 天罚候选扫描间隔：30 天一次，避免每天全量扫 1500 人 + 300 兽。
inline constexpr Tick TRIBULATION_SCAN_INTERVAL_TICKS = 30;
// 兽袭评估间隔：30 天一次。
inline constexpr Tick RAID_SCAN_INTERVAL_TICKS = 30;
// 饥荒死亡：每个挨饿族人每天 0.6%。P1.9：1.0% → 0.6%，与更高出生率配对。
inline constexpr int32_t STARVATION_DEATH_PER_MILLE = 6;
// P1.9/A3：洪荒档开局 30 天后饥荒致死 ×3（「加大 30 天之后的压力」）。
// 不建食物建筑的摆烂部落在荒原瘴渊会饿死，而会建猎人营地/农田的首领能活。
inline constexpr int32_t PRIMORDIAL_STARVATION_LATE_MUL = 3000;
// 出生：每 tick 概率 = 人口 × 3‰（需住房余量）。P1.9：2 → 3，
// 让小型氏族在 5 年内能稳定跨过 15 人的先遣队门槛。
inline constexpr int32_t BIRTH_PER_MILLE_PER_PERSON = 3;
// 渡劫失败（非洪荒）的虚弱天数。
inline constexpr uint16_t TRIBULATION_FAILURE_INJURY_DAYS = 30;
// 寿元上限 55~75 岁：Human 没有 mem 位，用 (id ^ seed) 的稳定散列推导，保证可重放。
inline constexpr uint16_t LIFESPAN_MIN_YEARS = 55;
inline constexpr uint16_t LIFESPAN_SPAN_YEARS = 21;
// 抽象结算换算：
//   兽袭：enemy_power = 兽数 × 55 × 难度；防守方取最强 5 人，单人 power/10。
//   围猎：enemy_power = beast_max_hp × 1；参战者单人 power/4。
// P1.9：55 → 42。默认值下 5 年长跑里兽袭是人口净减主因（大泽 240 场/5 年，死亡 ≈ 出生 2 倍）。
inline constexpr int32_t RAID_ENEMY_POWER_PER_BEAST = 42;
inline constexpr int32_t RAID_DEFENDER_POWER_DIVISOR = 10;
inline constexpr int32_t HUNT_DEFENDER_POWER_DIVISOR = 4;
inline constexpr int32_t HUNT_ENEMY_POWER_PER_HP = 1;
// Q18：每名守卫降低兽袭损失 10%（per-mille），上限 80%。
inline constexpr int32_t GUARD_MITIGATION_PER_GUARD = 120;
inline constexpr int32_t GUARD_MITIGATION_CAP = 800;
// 单 tick 内事件里最多回读的天罚/兽袭条数（防御性上限；正常远小于此值）。
inline constexpr std::size_t MAX_TRIBULATION_OUTCOMES = 64;
inline constexpr std::size_t MAX_RAID_OUTCOMES = 16;
inline constexpr std::size_t MAX_STARVING_SETTLEMENTS = 16;

// --- 小工具 ----------------------------------------------------------------

void push_event(
	EventLog& log,
	EventKind kind,
	Tick tick,
	EntityRef primary = EntityRef{},
	TilePos pos = TilePos{},
	TribeId tribe_id = TribeId{},
	SettlementId settlement_id = SettlementId{},
	int32_t value = 0,
	int32_t aux = 0
) noexcept {
	log.push(Event{
		.kind = kind,
		.tick = tick,
		.primary = primary,
		.pos = pos,
		.tribe = tribe_id,
		.settlement = settlement_id,
		.value = value,
		.aux = aux,
	});
}

[[nodiscard]] bool tile_is_land(const world::WorldMap& map, TilePos pos) noexcept {
	if (!core::tile_in_bounds(pos, static_cast<int32_t>(map.width()), static_cast<int32_t>(map.height()))) {
		return false;
	}
	return map.tile_at(pos.x, pos.y).biome != world::Biome::Water;
}

// 聚落中心 ±2 格内挑一块陆地（出生点本身一定可站，兜底返回中心）。
[[nodiscard]] TilePos choose_land_tile_near(
	const world::WorldMap& map,
	TilePos center,
	core::Rng& rng
) noexcept {
	for (int32_t attempt = 0; attempt < 16; ++attempt) {
		const TilePos candidate{
			.x = center.x + rng.range(-2, 2),
			.y = center.y + rng.range(-2, 2),
		};
		if (tile_is_land(map, candidate)) {
			return candidate;
		}
	}
	return center;
}

// 相邻格（先四方向后八方向）的第一块陆地，用于先遣队测试/指令的默认落点。
[[nodiscard]] TilePos choose_cardinal_land(const world::WorldMap& map, TilePos center) noexcept {
	for (const TilePos& delta : core::TILE_CARDINALS) {
		const TilePos candidate = core::tile_add(center, delta);
		if (tile_is_land(map, candidate)) {
			return candidate;
		}
	}
	for (const TilePos& delta : core::TILE_NEIGHBORS8) {
		const TilePos candidate = core::tile_add(center, delta);
		if (tile_is_land(map, candidate)) {
			return candidate;
		}
	}
	return center;
}

[[nodiscard]] uint16_t human_lifespan_years(HumanId id, uint64_t seed) noexcept {
	const uint64_t mixed = core::splitmix64_mix(static_cast<uint64_t>(id.raw()) ^ seed);
	return static_cast<uint16_t>(LIFESPAN_MIN_YEARS + (mixed % LIFESPAN_SPAN_YEARS));
}

[[nodiscard]] tribe::Tribe* find_tribe_in(std::span<tribe::Tribe> tribes, TribeId id) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (tribe::Tribe& item : tribes) {
		if (item.id == id) {
			return &item;
		}
	}
	return nullptr;
}

[[nodiscard]] const tribe::Tribe* find_tribe_in(
	std::span<const tribe::Tribe> tribes,
	TribeId id
) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (const tribe::Tribe& item : tribes) {
		if (item.id == id) {
			return &item;
		}
	}
	return nullptr;
}

[[nodiscard]] agent::Human* find_human_in(std::span<agent::Human> humans, HumanId id) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (agent::Human& human : humans) {
		if (human.id == id) {
			return &human;
		}
	}
	return nullptr;
}

[[nodiscard]] const agent::Human* find_human_in(
	std::span<const agent::Human> humans,
	HumanId id
) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (const agent::Human& human : humans) {
		if (human.id == id) {
			return &human;
		}
	}
	return nullptr;
}

[[nodiscard]] agent::Beast* find_beast_in(std::span<agent::Beast> beasts, core::BeastId id) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (agent::Beast& beast : beasts) {
		if (beast.id == id) {
			return &beast;
		}
	}
	return nullptr;
}

[[nodiscard]] const agent::Beast* find_beast_in(
	std::span<const agent::Beast> beasts,
	core::BeastId id
) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (const agent::Beast& beast : beasts) {
		if (beast.id == id) {
			return &beast;
		}
	}
	return nullptr;
}

[[nodiscard]] tribe::Vanguard* find_vanguard_in(
	std::span<tribe::Vanguard> vanguards,
	VanguardId id
) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (tribe::Vanguard& vanguard : vanguards) {
		if (vanguard.id == id) {
			return &vanguard;
		}
	}
	return nullptr;
}

// 把存活族人收集成 HumanId 列表（岗位分配/统计用），按 m_humans 顺序。
void collect_alive_ids(
	std::span<const agent::Human> humans,
	SettlementId settlement,
	std::vector<HumanId>& out
) noexcept {
	out.clear();
	for (const agent::Human& human : humans) {
		if (human.alive && human.settlement == settlement) {
			out.push_back(human.id);
		}
	}
}

[[nodiscard]] uint16_t count_alive_humans(
	std::span<const agent::Human> humans,
	SettlementId settlement
) noexcept {
	uint32_t count = 0;
	for (const agent::Human& human : humans) {
		if (human.alive && human.settlement == settlement) {
			++count;
		}
	}
	return static_cast<uint16_t>(count > 0xFFFFu ? 0xFFFFu : count);
}

// 族人死亡：统一置 alive=false、扣聚落人口、从岗位表移除、发 Death 事件。
// settlement 无效（先遣队成员）时跳过聚落侧维护。
void kill_human(
	agent::Human& human,
	std::vector<tribe::Settlement>& settlements,
	EventLog& events,
	Tick tick,
	uint64_t& deaths,
	EventKind kind = EventKind::Death
) noexcept {
	if (!human.alive) {
		return;
	}
	human.alive = false;
	human.hp = 0;
	++deaths;
	if (human.settlement.valid()) {
		for (tribe::Settlement& settlement : settlements) {
			if (settlement.id != human.settlement) {
				continue;
			}
			if (settlement.population > 0) {
				--settlement.population;
			}
			std::erase_if(settlement.jobs, [&human](const tribe::JobAssignment& job) noexcept {
				return job.human == human.id;
			});
			break;
		}
	}
	push_event(
		events,
		kind,
		tick,
		EntityRef::human(human.id),
		human.pos,
		human.tribe,
		human.settlement,
		0,
		0
	);
}

void kill_beast(agent::Beast& beast, EventLog& events, Tick tick, EventKind kind) noexcept {
	if (!beast.alive) {
		return;
	}
	beast.alive = false;
	beast.hp = 0;
	push_event(events, kind, tick, EntityRef::beast(beast.id), beast.pos, TribeId{}, SettlementId{}, 0, 0);
}

[[nodiscard]] bool tribulation_present(
	const heaven::HeavenState& state,
	core::TribulationId id
) noexcept {
	for (const heaven::Tribulation& tribulation : state.tribulations) {
		if (tribulation.id == id) {
			return true;
		}
	}
	return false;
}

// 天罚落下最后一道雷后的成败判定：只看目标个体的存活状态（与 heaven 的
// LightningReport.succeeded 同口径：目标 hp > 0 即成功）。
[[nodiscard]] bool tribulation_target_survived(
	std::span<const agent::Human> humans,
	std::span<const agent::Beast> beasts,
	EntityRef target
) noexcept {
	if (target.kind == EntityKind::Human) {
		const agent::Human* human = find_human_in(humans, HumanId::from(target.index));
		return human != nullptr && human->alive && human->hp > 0;
	}
	if (target.kind == EntityKind::Beast) {
		const agent::Beast* beast = find_beast_in(beasts, core::BeastId::from(target.index));
		return beast != nullptr && beast->alive && beast->hp > 0;
	}
	return false;
}

[[nodiscard]] CmdError map_core_error(core::Error error) noexcept {
	switch (error) {
		case core::Error::None: return CmdError::None;
		case core::Error::InvalidArgument: return CmdError::InvalidArgument;
		case core::Error::OutOfBounds: return CmdError::InvalidTarget;
		case core::Error::NotFound: return CmdError::NotFound;
		case core::Error::AlreadyExists: return CmdError::AlreadyExists;
		case core::Error::InvalidState: return CmdError::InvalidTarget;
		case core::Error::Unsupported: return CmdError::Unsupported;
		case core::Error::CapacityExceeded: return CmdError::CapacityExceeded;
		case core::Error::InsufficientResource: return CmdError::InsufficientResource;
		case core::Error::InsufficientPopulation: return CmdError::InsufficientPopulation;
		case core::Error::PrerequisiteMissing: return CmdError::PrerequisiteMissing;
		case core::Error::PathBlocked: return CmdError::InvalidTarget;
		case core::Error::TargetUnreachable: return CmdError::InvalidTarget;
		case core::Error::EntityDead: return CmdError::InvalidTarget;
		case core::Error::TickOverflow: return CmdError::InvalidArgument;
		case core::Error::GenerationFailed: return CmdError::Unsupported;
		case core::Error::SeedMismatch: return CmdError::InvalidArgument;
		case core::Error::SnapshotMismatch: return CmdError::InvalidArgument;
	}
	return CmdError::InvalidArgument;
}

[[nodiscard]] constexpr bool is_tick_multiple(Tick tick, Tick interval) noexcept {
	return interval > 0 && (tick % interval) == 0;
}

// 防守方按「战力从高到低、同分 id 从小到大」稳定取前 N 名（确定性）。
struct DefenderSelection {
	std::array<HumanId, 5> ids{};
	std::array<int32_t, 5> powers{};
	uint8_t count{};
};

void consider_defender(DefenderSelection& selection, HumanId id, int32_t power) noexcept {
	constexpr std::size_t SLOTS = 5;
	if (selection.count == SLOTS && power < selection.powers[SLOTS - 1]) {
		return;
	}
	std::size_t position = 0;
	while (position < selection.count) {
		const int32_t other_power = selection.powers[position];
		if (other_power < power || (other_power == power && id.raw() < selection.ids[position].raw())) {
			break;
		}
		++position;
	}
	if (position >= SLOTS) {
		return;
	}
	std::size_t last = selection.count < SLOTS ? static_cast<std::size_t>(selection.count) : SLOTS - 1;
	for (std::size_t index = last; index > position; --index) {
		selection.powers[index] = selection.powers[index - 1];
		selection.ids[index] = selection.ids[index - 1];
	}
	selection.powers[position] = power;
	selection.ids[position] = id;
	if (selection.count < SLOTS) {
		++selection.count;
	}
}

} // namespace

// --- 创建 ------------------------------------------------------------------

std::expected<WorldSim, core::Error> WorldSim::create(const StartConfig& config) noexcept {
	const StartConfigValidation validation = validate_start_config(config);
	if (!validation.valid) {
		return std::unexpected{
			validation.error == core::Error::None ? core::Error::InvalidArgument : validation.error
		};
	}
	const data::DifficultyDef& difficulty = data::difficulty_def(config.difficulty);

	WorldSim sim{};
	// P2.8：StartConfig::tactical_battles（默认 false）随整体配置进入 m_config；
	// false = P1.9 抽象结算快路径（A7 基准口径），true 才在围猎/兽袭里跑战棋核。
	sim.m_config = config;

	// 2) 六条子系统独立种子流（plan §2.2；同 seed 同序列）。
	sim.m_rng_world = core::Rng::from_stream(config.seed ^ 0x1ull, core::RngStream::World);
	sim.m_rng_terrain = core::Rng::from_stream(config.seed ^ 0x2ull, core::RngStream::Terrain);
	sim.m_rng_agent = core::Rng::from_stream(config.seed ^ 0x3ull, core::RngStream::Agent);
	sim.m_rng_tribe = core::Rng::from_stream(config.seed ^ 0x4ull, core::RngStream::Tribe);
	sim.m_rng_heaven = core::Rng::from_stream(config.seed ^ 0x5ull, core::RngStream::Heaven);
	sim.m_rng_loot = core::Rng::from_stream(config.seed ^ 0x6ull, core::RngStream::Loot);

	// 随机域：从 World 流抽（+25 气运已在 validate_start_config 里计过）。
	sim.m_player_domain = config.random_domain
		? static_cast<data::Domain>(
			  sim.m_rng_world.below(static_cast<uint32_t>(data::Domain::Count))
		  )
		: config.domain;

	// 3) 世界生成（2~3 个 AI 邻族）。randomize_player_domain 已在外层解析，避免双重随机。
	const world::WorldGenConfig world_config{
		.width = config.width,
		.height = config.height,
		.seed = config.seed,
		.player_domain = sim.m_player_domain,
		.neighbor_count = static_cast<uint8_t>(2u + sim.m_rng_world.below(2u)),
		.randomize_player_domain = false,
	};
	auto generated = world::generate_world(sim.m_map, world_config);
	if (!generated) {
		return std::unexpected{generated.error()};
	}
	sim.m_world_gen = std::move(*generated);
	sim.m_layout = sim.m_world_gen.layout;
	sim.m_player_spawn = sim.m_world_gen.player_spawn;

	// 4) 部落：玩家（id=1）+ 2~3 个邻族（id 从 2 递增）。
	tribe::Tribe player_tribe{};
	player_tribe.id = TribeId::from(1u);
	player_tribe.is_player = true;
	player_tribe.relation = data::Relation::Neutral;
	player_tribe.focus = data::DevFocus::Farming;
	player_tribe.faith_pool = 0.0f;
	player_tribe.fate_points = validation.fate_remaining;
	player_tribe.totem_id = static_cast<uint16_t>(static_cast<uint8_t>(sim.m_player_domain) + 1u);
	player_tribe.researching = data::Tech::Count;
	sim.m_tribes.push_back(player_tribe);
	for (uint8_t index = 0; index < sim.m_world_gen.neighbor_count; ++index) {
		tribe::Tribe neighbor{};
		neighbor.id = TribeId::from(static_cast<uint32_t>(index) + 2u);
		neighbor.is_player = false;
		neighbor.relation = data::Relation::Neutral;
		neighbor.focus = data::DevFocus::Farming;
		neighbor.faith_pool = 0.0f;
		neighbor.fate_points = 0;
		neighbor.totem_id = static_cast<uint16_t>(index + 2u);
		neighbor.researching = data::Tech::Count;
		sim.m_tribes.push_back(neighbor);
	}
	sim.m_next_tribe_raw = static_cast<uint32_t>(sim.m_tribes.size()) + 1u;
	sim.m_next_settlement_raw = 1u;
	sim.m_next_human_raw = 1u;
	sim.m_next_beast_raw = 1u;

	// 5~7) 玩家聚落 + 族人 + 邻族聚落。
	const auto population_spawned = sim.spawn_world_population();
	if (!population_spawned) {
		return std::unexpected{population_spawned.error()};
	}

	// 8) 初始兽群：目标数量按地图面积折算（192×192 ↔ 300 只）。
	sim.place_beast_spawns();

	// 9) 天道配置：难度缩放异兽强度；首次聚灵在 30~45 天后（保底开局提前到 18~28 天）。
	sim.m_heaven_config = heaven::HeavenConfig{};
	sim.m_heaven_config.difficulty_beast_power_mul = difficulty.beast_power_mul;
	sim.m_heaven_config.tribulation_frequency_mul = config.tuning.tribulation_freq_mul;
	sim.m_heaven_config.stat_threshold = config.tuning.tribulation_threshold;
	sim.m_heaven_config.surge_frequency_mul = core::PER_MILLE_ONE;
	sim.m_heaven.next_surge_tick = config.tutorial_safe_start
		? static_cast<Tick>(sim.m_rng_heaven.range(18, 28))
		: static_cast<Tick>(sim.m_rng_heaven.range(30, 45));

	// 10) 其余子系统默认值。
	sim.m_ai = agent::UtilityAi{};
	sim.m_vanguard_rules = tribe::VanguardRules{};
	sim.m_vanguard_rules.default_supplies = static_cast<uint8_t>(std::clamp<int32_t>(
		apply_per_mille_32(static_cast<int32_t>(sim.m_vanguard_rules.default_supplies), config.tuning.vanguard_supplies_mul),
		1,
		255
	));
	return sim;
}

// --- 初始种群 --------------------------------------------------------------

std::expected<void, core::Error> WorldSim::spawn_world_population() noexcept {
	const auto player_colony = spawn_player_colony();
	if (!player_colony) {
		return std::unexpected{player_colony.error()};
	}
	spawn_neighbor_colonies();
	// A7 基准专用注入：正常开局 extra_population 恒 0，见 start_config.h。
	if (m_config.extra_population > 0 && !m_settlements.empty()) {
		tribe::Settlement& capital = m_settlements.front();
		const data::Bloodline bloodline = data::domain_def(m_player_domain).innate_bloodline;
		for (uint16_t index = 0; index < m_config.extra_population; ++index) {
			agent::Human extra =
				make_human(capital.id, capital.owner, capital.center, bloodline, m_rng_agent);
			extra.pos = choose_land_tile_near(m_map, capital.center, m_rng_agent);
			extra.hp = agent::human_stats(extra).max_hp;
			m_humans.push_back(extra);
			++capital.population;
		}
	}
	return {};
}

std::expected<void, core::Error> WorldSim::spawn_player_colony() noexcept {
	const data::ScaleDef& scale = data::scale_def(m_config.scale);
	const TribeId player_id = TribeId::from(1u);

	tribe::Settlement settlement{};
	settlement.id = SettlementId::from(m_next_settlement_raw);
	++m_next_settlement_raw;
	settlement.owner = player_id;
	settlement.center = m_player_spawn;
	settlement.territory_radius = 1;
	settlement.population = m_config.population;
	settlement.is_capital = true;
	settlement.mode = tribe::GovernorMode::Direct;
	settlement.governor_order = tribe::GovernorOrder::Balanced;

	const auto applied = tribe::apply_starter_kit(settlement, scale.kit);
	if (!applied) {
		return std::unexpected{applied.error()};
	}

	const SettlementId settlement_id = settlement.id;
	m_settlements.push_back(std::move(settlement));
	if (tribe::Tribe* owner = player_tribe(); owner != nullptr) {
		owner->settlements.push_back(settlement_id);
	}

	const data::Bloodline bloodline = data::domain_def(m_player_domain).innate_bloodline;
	std::vector<HumanId> members{};
	members.reserve(m_config.population);
	for (uint16_t index = 0; index < m_config.population; ++index) {
		const TilePos pos = choose_land_tile_near(m_map, m_player_spawn, m_rng_agent);
		const agent::Human human = make_human(settlement_id, player_id, pos, bloodline, m_rng_agent);
		members.push_back(human.id);
		m_humans.push_back(human);
	}

	tribe::Settlement* created = find_settlement(settlement_id);
	if (created != nullptr) {
		const auto assigned = tribe::assign_jobs(*created, members);
		if (!assigned) {
			return std::unexpected{assigned.error()};
		}
	}
	return {};
}

void WorldSim::spawn_neighbor_colonies() noexcept {
	for (uint8_t index = 0; index < m_world_gen.neighbor_count; ++index) {
		const world::WorldGenNeighbor& neighbor = m_world_gen.neighbors[index];
		const TribeId owner_id = TribeId::from(static_cast<uint32_t>(index) + 2u);

		tribe::Settlement settlement{};
		settlement.id = SettlementId::from(m_next_settlement_raw);
		++m_next_settlement_raw;
		settlement.owner = owner_id;
		settlement.center = neighbor.spawn;
		settlement.territory_radius = 1;
		settlement.is_capital = true;
		const uint16_t population = static_cast<uint16_t>(m_rng_tribe.range(12, 15));
		settlement.population = population;

		// 初始建筑包失败（非法 kit）时跳过该邻族聚落：generate_world 已保证邻族数 ≥2。
		const auto applied = tribe::apply_starter_kit(settlement, data::StarterKitId::SmallClanBrief);
		if (!applied) {
			continue;
		}
		const SettlementId settlement_id = settlement.id;
		m_settlements.push_back(std::move(settlement));
		if (tribe::Tribe* owner = find_tribe_in(std::span<tribe::Tribe>(m_tribes), owner_id);
			owner != nullptr) {
			owner->settlements.push_back(settlement_id);
		}

		const data::Bloodline bloodline = data::domain_def(neighbor.domain).innate_bloodline;
		std::vector<HumanId> members{};
		members.reserve(population);
		for (uint16_t member = 0; member < population; ++member) {
			const TilePos pos = choose_land_tile_near(m_map, neighbor.spawn, m_rng_agent);
			const agent::Human human = make_human(settlement_id, owner_id, pos, bloodline, m_rng_agent);
			members.push_back(human.id);
			m_humans.push_back(human);
		}
		tribe::Settlement* created = find_settlement(settlement_id);
		if (created != nullptr) {
			(void)tribe::assign_jobs(*created, members);
		}
	}
}

core::agent::Human WorldSim::make_human(
	SettlementId settlement,
	TribeId tribe,
	TilePos pos,
	core::data::Bloodline bloodline,
	core::Rng& rng
) noexcept {
	agent::Human human{};
	human.id = HumanId::from(m_next_human_raw);
	++m_next_human_raw;
	human.tribe = tribe;
	human.settlement = settlement;
	human.pos = pos;
	human.age_years = static_cast<uint16_t>(rng.range(16, 45));
	human.age_days = static_cast<uint16_t>(rng.range(0, 359));
	human.generation = 1;
	human.sex = static_cast<agent::Sex>(rng.below(static_cast<uint32_t>(agent::Sex::Count)));
	for (std::size_t index = 0; index < agent::ATTR_COUNT; ++index) {
		human.attrs.values[index] = static_cast<int16_t>(rng.range(30, 70));
	}
	human.bloodline_slots = {
		bloodline,
		data::Bloodline::None,
		data::Bloodline::None,
	};
	human.proficiency.fill(0);
	human.loadout = agent::Loadout{};
	human.hp = agent::human_stats(human).max_hp;
	human.health = agent::HealthState::Healthy;
	human.injury_days = 0;
	human.traits = agent::HumanTrait::NONE;
	human.intent = agent::IntentState{};
	human.intent.kind = agent::IntentKind::Idle;
	human.intent.target = pos;
	human.intent.target_entity = EntityRef{};
	human.intent.committed_until = 0;
	human.intent.timeout_count = 0;
	human.alive = true;
	return human;
}

void WorldSim::place_beast_spawns() noexcept {
	const uint64_t area = static_cast<uint64_t>(m_map.width()) * static_cast<uint64_t>(m_map.height());
	const uint64_t reference_area = 192ull * 192ull;
	const uint64_t target = (300ull * area) / reference_area;
	m_ecology_config = agent::BeastEcologyConfig{};
	const uint64_t tuned_target = apply_per_mille(static_cast<int64_t>(target), m_config.tuning.fauna_mul);
	m_ecology_config.target_beasts = static_cast<uint32_t>(tuned_target == 0 ? 0 : tuned_target);
	m_ecology_config.difficulty_beast_power = data::difficulty_def(m_config.difficulty).beast_power_mul;
	m_ecology_config.difficulty_raid_freq = apply_per_mille_32(
		data::difficulty_def(m_config.difficulty).raid_freq_mul,
		m_config.tuning.raid_size_mul
	);
	m_ecology_config.scale_threat_attraction = data::scale_def(m_config.scale).threat_attraction;
	m_ecology_config.player_spawn = m_player_spawn;
	m_ecology_config.no_raid_until_tick = world::NO_RAID_DAYS;
	m_ecology_config.first_raid_pop_cap = world::FIRST_RAID_POP_CAP;
	agent::spawn_initial_fauna(m_beasts, m_map, m_layout, m_rng_agent, m_ecology_config);
}

// --- tick 主循环 -----------------------------------------------------------

void WorldSim::step(uint32_t ticks) noexcept {
	for (uint32_t index = 0; index < ticks; ++index) {
		step_once();
	}
}

void WorldSim::step_once() noexcept {
	// 事件日志每 tick 清空：bridge/CLI 只消费「本 tick 发生了什么」。
	m_events.clear();
	step_heaven();                  // 1) 聚灵  2) 天罚判定 + 落雷
	step_tribes();                  // 3) 部落每日结算
	step_individuals();             // 4) 个体 AI / 生命周期 / 移动
	step_ecology();                 // 5) 异兽生态 + 兽袭
	step_vanguards();               // 6) 先遣队行军
	resolve_tribulation_outcomes(); // 7) 天罚结果（属性/死亡/掉落）
	resolve_raids();                // 7) 兽袭抽象结算
	++m_tick;
}

// --- 1)+2) 天道 -------------------------------------------------------------

void WorldSim::step_heaven() noexcept {
	// 1) 聚灵：到点调度一个（周期 30~45 天），再推进所有聚灵点的阶段。
	if (m_tick >= m_heaven.next_surge_tick) {
		if (m_config.tutorial_safe_start && !m_milestones.first_surge_guided) {
			(void)heaven::schedule_surge_near(
				m_heaven,
				m_map,
				m_rng_world,
				m_tick,
				m_heaven_config,
				m_player_spawn,
				6,
				16
			);
			m_milestones.first_surge_guided = true;
		} else {
			(void)heaven::schedule_surge(m_heaven, m_map, m_rng_world, m_tick, m_heaven_config);
		}
	}
	std::vector<heaven::SurgeEvent> surge_events{};
	heaven::step_surges(m_heaven, m_map, m_rng_world, m_tick, m_heaven_config, surge_events);
	for (const heaven::SurgeEvent& surge_event : surge_events) {
		EventKind kind = EventKind::None;
		switch (surge_event.kind) {
			case heaven::SurgeEvent::Kind::Warned: kind = EventKind::QiSurgeWarned; break;
			case heaven::SurgeEvent::Kind::Burst: kind = EventKind::QiSurgeBurst; break;
			case heaven::SurgeEvent::Kind::Faded: kind = EventKind::QiSurgeFaded; break;
			case heaven::SurgeEvent::Kind::Count: continue;
		}
		const EntityRef primary{
			.kind = EntityKind::QiSurge,
			.index = surge_event.surge.raw(),
		};
		push_event(
			m_events,
			kind,
			m_tick,
			primary,
			surge_event.center,
			TribeId{},
			SettlementId{},
			static_cast<int32_t>(surge_event.radius),
			0
		);
		if (kind == EventKind::QiSurgeWarned && !m_milestones.first_spirit_gather_emitted) {
			m_milestones.first_spirit_gather_emitted = true;
			push_event(
				m_events,
				EventKind::MilestoneFirstSpiritGather,
				m_tick,
				primary,
				surge_event.center,
				TribeId{},
				SettlementId{},
				static_cast<int32_t>(surge_event.radius),
				0
			);
		}
	}

	// 2) 天罚候选：每 30 tick 扫描一次，最多开 1 个新天罚 / tick（避免每天全扫）。
	if (is_tick_multiple(m_tick, TRIBULATION_SCAN_INTERVAL_TICKS)) {
		bool begun = false;
		for (const agent::Human& human : m_humans) {
			if (begun) {
				break;
			}
			if (!human.alive) {
				continue;
			}
			const std::optional<heaven::TribulationCandidate> candidate =
				heaven::evaluate_human_tribulation(human, m_heaven_config);
			if (!candidate.has_value()) {
				continue;
			}
			const auto started = heaven::begin_tribulation(m_heaven, *candidate, m_tick, m_heaven_config);
			if (!started.has_value()) {
				continue;
			}
			begun = true;
			push_event(
				m_events,
				EventKind::TribulationBegun,
				m_tick,
				candidate->target,
				human.pos,
				human.tribe,
				human.settlement,
				static_cast<int32_t>(heaven::bolt_count(candidate->tier)),
				static_cast<int32_t>(candidate->cause)
			);
			if (!m_milestones.first_tribulation_warn_emitted) {
				m_milestones.first_tribulation_warn_emitted = true;
				push_event(
					m_events,
					EventKind::MilestoneFirstTribulationWarn,
					m_tick,
					candidate->target,
					human.pos,
					human.tribe,
					human.settlement,
					static_cast<int32_t>(candidate->target.kind),
					static_cast<int32_t>(candidate->cause)
				);
			}
		}
		if (!begun) {
			for (const agent::Beast& beast : m_beasts.beasts) {
				if (!beast.alive) {
					continue;
				}
				const std::optional<heaven::TribulationCandidate> candidate =
					heaven::evaluate_beast_tribulation(beast, m_heaven_config);
				if (!candidate.has_value()) {
					continue;
				}
				const auto started = heaven::begin_tribulation(m_heaven, *candidate, m_tick, m_heaven_config);
				if (!started.has_value()) {
					continue;
				}
				begun = true;
				push_event(
					m_events,
					EventKind::TribulationBegun,
					m_tick,
					candidate->target,
					beast.pos,
					TribeId{},
					SettlementId{},
					static_cast<int32_t>(heaven::bolt_count(candidate->tier)),
					static_cast<int32_t>(candidate->cause)
				);
				if (!m_milestones.first_tribulation_warn_emitted) {
					m_milestones.first_tribulation_warn_emitted = true;
					push_event(
						m_events,
						EventKind::MilestoneFirstTribulationWarn,
						m_tick,
						candidate->target,
						beast.pos,
						TribeId{},
						SettlementId{},
						static_cast<int32_t>(candidate->target.kind),
						static_cast<int32_t>(candidate->cause)
					);
				}
				break;
			}
		}
	}

	// 2b) 逐道落雷。step_tribulation 一次推进所有未完成天罚并在结算后移出，
	//     因此事件所需的「本 tick 每道雷的伤害」在调用前按同一整数公式复算。
	//     这不是重新实现规则：抗雷/伤害都直接调用 heaven_law 的公开函数。
	struct StrikeSnapshot {
		core::TribulationId id{};
		EntityRef target{};
		int32_t damage{};
		bool warned_only{};
	};
	std::vector<StrikeSnapshot> snapshots{};
	snapshots.reserve(m_heaven.tribulations.size());
	for (const heaven::Tribulation& tribulation : m_heaven.tribulations) {
		StrikeSnapshot snapshot{};
		snapshot.id = tribulation.id;
		snapshot.target = tribulation.target;
		snapshot.warned_only = tribulation.elapsed < tribulation.warn_ticks;
		if (!snapshot.warned_only && tribulation.bolts_left > 0) {
			if (tribulation.target.kind == EntityKind::Human) {
				const agent::Human* human =
					find_human_in(std::span<const agent::Human>(m_humans), HumanId::from(tribulation.target.index));
				if (human != nullptr && human->alive && human->hp > 0) {
					const int32_t resist =
						heaven::tribulation_resistance_per_mille(*human, tribulation.response, 0);
					snapshot.damage =
						heaven::compute_lightning_damage(tribulation.bolt_power, resist, core::PER_MILLE_ONE);
				}
			} else if (tribulation.target.kind == EntityKind::Beast) {
				const agent::Beast* beast = find_beast_in(
					std::span<const agent::Beast>(m_beasts.beasts),
					core::BeastId::from(tribulation.target.index)
				);
				if (beast != nullptr && beast->alive && beast->hp > 0) {
					const int32_t resist = m_heaven_config.difficulty_beast_power_mul / 2;
					snapshot.damage =
						heaven::compute_lightning_damage(tribulation.bolt_power, resist, core::PER_MILLE_ONE);
				}
			}
		}
		snapshots.push_back(snapshot);
	}

	const heaven::LightningContext lightning_context{
		.humans = m_humans,
		.beasts = m_beasts.beasts,
		.tribulation_resist_mul = core::PER_MILLE_ONE,
	};
	const heaven::LightningReport lightning_report =
		heaven::step_tribulation(m_heaven, lightning_context, m_rng_heaven, m_tick, m_heaven_config);
	(void)lightning_report;

	for (const StrikeSnapshot& snapshot : snapshots) {
		if (!snapshot.warned_only && snapshot.damage > 0) {
			push_event(
				m_events,
				EventKind::TribulationStruck,
				m_tick,
				snapshot.target,
				TilePos{},
				TribeId{},
				SettlementId{},
				snapshot.damage,
				0
			);
		}
		if (tribulation_present(m_heaven, snapshot.id)) {
			continue;
		}
		// 已结算：成败只看目标个体最终是否存活（与 heaven 报告的 succeeded 同口径）。
		const bool survived = tribulation_target_survived(
			std::span<const agent::Human>(m_humans),
			std::span<const agent::Beast>(m_beasts.beasts),
			snapshot.target
		);
		push_event(
			m_events,
			EventKind::TribulationResolved,
			m_tick,
			snapshot.target,
			TilePos{},
			TribeId{},
			SettlementId{},
			survived ? 1 : 0,
			snapshot.damage
		);
	}
}

// --- 3) 部落 ---------------------------------------------------------------

void WorldSim::step_tribes() noexcept {
	const data::DifficultyDef& difficulty = data::difficulty_def(m_config.difficulty);
	std::vector<HumanId> alive_ids{};
	alive_ids.reserve(64);

	for (tribe::Settlement& settlement : m_settlements) {
		// 人口以存活个体为准：昨夜出生/死亡、先遣队抽调都会改变实际人数。
		collect_alive_ids(std::span<const agent::Human>(m_humans), settlement.id, alive_ids);
		settlement.population = static_cast<uint16_t>(
			alive_ids.size() > 0xFFFFu ? 0xFFFFu : alive_ids.size()
		);

		// Q19：SettlementContext 没有 Tribe 参数，把 DevFocus 对采集/生产通道的加成
		// 取平均折进 yield_mul（精确 per-channel 加成需要 amend settlement.h）。
		const data::DevFocus focus = [&settlement, this]() noexcept -> data::DevFocus {
			if (const tribe::Tribe* owner =
					find_tribe_in(std::span<const tribe::Tribe>(m_tribes), settlement.owner);
				owner != nullptr) {
				return owner->focus;
			}
			return data::DevFocus::Farming;
		}();
		const int32_t channel_bonus =
			(tribe::channel_bonus_per_mille(tribe::LaborChannel::Forage, focus) +
			 tribe::channel_bonus_per_mille(tribe::LaborChannel::Produce, focus)) /
			2;
		const PerMille focus_mul = static_cast<PerMille>(core::PER_MILLE_ONE + channel_bonus);
		// P1.9：平衡参数 yield 也要进聚落结算（此前只有难度 yield_mul）。
		const PerMille yield_mul = static_cast<PerMille>(core::apply_per_mille(
			core::apply_per_mille(static_cast<int64_t>(difficulty.yield_mul), focus_mul),
			m_config.tuning.yield_mul
		));

		const tribe::SettlementContext context{
			.tick = m_tick,
			.yield_mul = yield_mul,
			.beast_power_mul = difficulty.beast_power_mul,
			.blight_penalty_mul = core::PER_MILLE_ONE,
			.player_spawn = m_player_spawn,
		};
		const tribe::ProductionReport report =
			tribe::step_settlement(settlement, m_map, m_layout, m_rng_tribe, context);
		if (settlement.population > 0) {
			if (tribe::Tribe* owner = find_tribe_in(std::span<tribe::Tribe>(m_tribes), settlement.owner);
				owner != nullptr) {
				const float center_qi = m_map.tile_at(settlement.center.x, settlement.center.y).qi;
				const float qi_factor = 1.0f + std::clamp(center_qi, 0.0f, 100.0f) * 0.01f;
				owner->faith_pool += static_cast<float>(settlement.population) * 0.01f * qi_factor;
			}
		}
		if (report.starving > 0) {
			// 饥荒事件是 step 4 死亡掷骰的输入（事件总线，见文件头说明）。
			push_event(
				m_events,
				EventKind::Starvation,
				m_tick,
				EntityRef::settlement(settlement.id),
				settlement.center,
				settlement.owner,
				settlement.id,
				static_cast<int32_t>(report.starving),
				static_cast<int32_t>(settlement.population)
			);
		}

		const uint8_t radius_before = settlement.territory_radius;
		const auto completed = tribe::step_build_queue(settlement, report.workers);
		if (completed.has_value() && *completed != data::Building::Count) {
			push_event(
				m_events,
				EventKind::BuildingCompleted,
				m_tick,
				EntityRef::settlement(settlement.id),
				settlement.center,
				settlement.owner,
				settlement.id,
				static_cast<int32_t>(*completed),
				0
			);
		}
		// step_settlement 内已按威望自动扩张；这里再调一次保持接口口径（剩余威望 < 100
		// 时是 no-op），扩张事件用前后半径差检测。
		(void)tribe::grow_territory(settlement);
		if (settlement.territory_radius != radius_before) {
			push_event(
				m_events,
				EventKind::TerritoryGrown,
				m_tick,
				EntityRef::settlement(settlement.id),
				settlement.center,
				settlement.owner,
				settlement.id,
				static_cast<int32_t>(settlement.territory_radius),
				static_cast<int32_t>(radius_before)
			);
		}
		// 聚居煞气由 step_settlement 内部更新（update_crowd_blight）；此处不再重复调用，
		// 否则人口 ≤80 的每日 -0.5 会被算两次（契约口径差异见最终汇报）。

		// 岗位同步：职位表始终与存活族人一一对应，供生产/研究/兽袭守卫结算消费。
		(void)tribe::assign_jobs(settlement, alive_ids);
	}

	// 部落层：科研劳力 → 文明点数 → 研究进度（A9：没有任何“启迪”入口）。
	for (tribe::Tribe& tribe_item : m_tribes) {
		const uint32_t culture = tribe::culture_per_day(tribe_item, m_settlements);
		const data::Tech researching_before = tribe_item.researching;
		const auto completed = tribe::step_research(
			tribe_item,
			tribe::ResearchContext{.culture_points = culture, .speed_mul = core::PER_MILLE_ONE}
		);
		if (completed.has_value() && *completed) {
			push_event(
				m_events,
				EventKind::TechResearched,
				m_tick,
				EntityRef{.kind = EntityKind::Tribe, .index = tribe_item.id.raw()},
				TilePos{},
				tribe_item.id,
				SettlementId{},
				static_cast<int32_t>(researching_before),
				0
			);
		}
	}
}

// --- 4) 个体 ---------------------------------------------------------------

void WorldSim::step_individuals() noexcept {
	m_ai.begin_tick(static_cast<Ticks>(m_tick));
	const data::DifficultyDef& difficulty = data::difficulty_def(m_config.difficulty);

	// 4a) Utility AI：每 4 天一次决策，把 intent 写回个体（承诺期由打分器维护）。
	if (is_tick_multiple(m_tick, AI_DECISION_INTERVAL_TICKS)) {
		const std::span<const agent::Beast> beasts_view = m_beasts.beasts;
		for (agent::Human& human : m_humans) {
			if (!human.alive) {
				continue;
			}
			TilePos home = human.pos;
			for (const tribe::Settlement& settlement : m_settlements) {
				if (settlement.id == human.settlement) {
					home = settlement.center;
					break;
				}
			}
			const agent::AiWorldView view{
				.map = &m_map,
				.layout = &m_layout,
				.tick = static_cast<Ticks>(m_tick),
				.home = home,
				.difficulty_beast_power = difficulty.beast_power_mul,
				.nearby_beasts = beasts_view,
				.nearby_humans = std::span<const agent::Human>(m_humans),
			};
			const agent::AiDecision decision = m_ai.decide(human, view);
			human.intent = decision.intent;
		}
	}

	// 4b) 年龄 +1/360 天；到达个人寿元（55~75 岁，按 id 稳定推导）老死。
	for (agent::Human& human : m_humans) {
		if (!human.alive) {
			continue;
		}
		if (human.age_days < 359) {
			++human.age_days;
		} else {
			human.age_days = 0;
			if (human.age_years < 0xFFFF) {
				++human.age_years;
			}
		}
		// P1.9/Q24：每 10 年六维成长（给 A4 一个天罚触发源；默认 0 = 关闭）。
		if (m_config.tuning.attr_growth_per_decade > 0 && m_tick > 0 &&
			m_tick % static_cast<Tick>(core::TICKS_PER_YEAR * 10u) == 0) {
			for (int16_t& attr_value : human.attrs.values) {
				const int32_t grown = static_cast<int32_t>(attr_value) + m_config.tuning.attr_growth_per_decade;
				attr_value = static_cast<int16_t>(grown > 100 ? 100 : grown);
			}
		}
		int32_t base_lifespan = static_cast<int32_t>(human_lifespan_years(human.id, m_config.seed));
		if ((human.traits & agent::HumanTrait::LONGEVITY) != 0u) {
			base_lifespan += 15;
		}
		const int32_t lifespan = apply_per_mille_32(base_lifespan, m_config.tuning.lifespan_mul);
		if (human.age_years >= static_cast<uint16_t>(lifespan)) {
			kill_human(human, m_settlements, m_events, m_tick, m_deaths);
		}
	}

	// 4c) 饥荒死亡：step 3 的 Starvation 事件给出挨饿聚落，挨饿族人每天 1% 死亡。
	std::array<SettlementId, MAX_STARVING_SETTLEMENTS> starving{};
	std::size_t starving_count = 0;
	for (const Event& event : m_events.events()) {
		if (event.kind != EventKind::Starvation) {
			continue;
		}
		if (starving_count >= starving.size()) {
			break;
		}
		starving[starving_count] = event.settlement;
		++starving_count;
	}
	if (starving_count > 0) {
		for (agent::Human& human : m_humans) {
			if (!human.alive || !human.settlement.valid()) {
				continue;
			}
			bool is_starving = false;
			for (std::size_t index = 0; index < starving_count; ++index) {
				if (starving[index] == human.settlement) {
					is_starving = true;
					break;
				}
			}
			if (!is_starving) {
				continue;
			}
			// P1.9/A3：洪荒 30 天后饥荒致死率 ×3，制造「摆烂必死」的压力。
			const bool primordial_pressure =
				m_config.difficulty == data::Difficulty::Primordial &&
				m_tick > static_cast<Tick>(m_config.tuning.pressure_start_day);
			const int32_t starvation_chance = apply_per_mille_32(
				apply_per_mille_32(STARVATION_DEATH_PER_MILLE, m_config.tuning.starvation_death_mul),
				primordial_pressure ? PRIMORDIAL_STARVATION_LATE_MUL : PER_MILLE_ONE
			);
			if (m_rng_agent.chance_per_mille(starvation_chance)) {
				kill_human(human, m_settlements, m_events, m_tick, m_deaths);
			}
		}
	}

	// 4d) 人类位置：intent 有目标时每天朝目标走 1 格（Phase 1 简化，不做寻路）。
	//     先遣队成员的位置由 step 6 与队伍同步，这里跳过。
	for (agent::Human& human : m_humans) {
		if (!human.alive || !human.settlement.valid()) {
			continue;
		}
		if (human.intent.kind == agent::IntentKind::Idle) {
			continue;
		}
		const TilePos target = human.intent.target;
		if (target == human.pos) {
			continue;
		}
		TilePos next = human.pos;
		if (target.x != human.pos.x) {
			next.x += target.x > human.pos.x ? 1 : -1;
		} else {
			next.y += target.y > human.pos.y ? 1 : -1;
		}
		if (tile_is_land(m_map, next)) {
			human.pos = next;
		}
		if (human.pos.x >= 0 && human.pos.y >= 0 &&
			static_cast<uint32_t>(human.pos.x) < m_map.width() &&
			static_cast<uint32_t>(human.pos.y) < m_map.height()) {
			const world::MapTile& current_tile = m_map.tile_at(human.pos.x, human.pos.y);
			if ((current_tile.surface_flags & world::SurfaceFlag::SPIRIT_VEIN) != 0u) {
				const uint32_t tile_index =
					static_cast<uint32_t>(human.pos.y) * m_map.width() + static_cast<uint32_t>(human.pos.x);
				const uint64_t key =
					(static_cast<uint64_t>(human.tribe.raw()) << 32) | static_cast<uint64_t>(tile_index);
				if (std::ranges::find(m_discovered_veins, key) == m_discovered_veins.end()) {
					m_discovered_veins.push_back(key);
					if (tribe::Tribe* owner = find_tribe_in(std::span<tribe::Tribe>(m_tribes), human.tribe);
						owner != nullptr) {
						owner->faith_pool += 5.0f;
					}
					push_event(
						m_events,
						EventKind::SpiritVeinDiscovered,
						m_tick,
						EntityRef::human(human.id),
						human.pos,
						human.tribe,
						human.settlement,
						0,
						0
					);
				}
			}
		}
	}

	// 4e) 出生：住房有余量时，每聚落每 tick 概率 = 人口 × 2‰。
	for (tribe::Settlement& settlement : m_settlements) {
		if (settlement.population == 0) {
			continue;
		}
		const uint32_t capacity = tribe::settlement_capacity(settlement);
		if (capacity <= settlement.population) {
			continue;
		}
		const int32_t chance = apply_per_mille_32(
			static_cast<int32_t>(settlement.population) * BIRTH_PER_MILLE_PER_PERSON,
			m_config.tuning.birth_mul
		);
		if (!m_rng_agent.chance_per_mille(chance)) {
			continue;
		}
		const agent::Human* parent = nullptr;
		for (const agent::Human& candidate : m_humans) {
			if (!candidate.alive || candidate.settlement != settlement.id) {
				continue;
			}
			if (candidate.age_years >= 16u && candidate.sex == agent::Sex::Female) {
				parent = &candidate;
				break;
			}
			if (parent == nullptr) {
				parent = &candidate;
			}
		}
		const data::Bloodline bloodline =
			data::domain_def(m_layout.domain_at(settlement.center)).innate_bloodline;
		agent::Human child =
			make_human(settlement.id, settlement.owner, settlement.center, bloodline, m_rng_agent);
		// 新生儿：年龄归零、代数继承父母 +1，并继承/变异先天特质。
		child.age_years = 0;
		child.age_days = 0;
		child.generation = parent != nullptr
			? static_cast<uint16_t>(std::min<uint32_t>(0xFFFFu, static_cast<uint32_t>(parent->generation) + 1u))
			: 1u;
		if (parent != nullptr && parent->traits != agent::HumanTrait::NONE) {
			for (uint32_t bit_idx = 0; bit_idx < agent::HumanTrait::TRAIT_COUNT; ++bit_idx) {
				const uint32_t bit = 1u << bit_idx;
				if ((parent->traits & bit) != 0u && m_rng_agent.chance_per_mille(500)) {
					child.traits |= bit;
				}
			}
		}
		if (m_rng_agent.chance_per_mille(80)) {
			const uint32_t bit =
				1u << static_cast<uint32_t>(m_rng_agent.range(0, static_cast<int32_t>(agent::HumanTrait::TRAIT_COUNT - 1u)));
			if ((child.traits & bit) == 0u) {
				child.traits |= bit;
				push_event(
					m_events,
					EventKind::TraitMutated,
					m_tick,
					EntityRef::human(child.id),
					settlement.center,
					settlement.owner,
					settlement.id,
					static_cast<int32_t>(bit),
					static_cast<int32_t>(child.generation)
				);
			}
		}
		child.hp = agent::human_stats(child).max_hp;
		push_event(
			m_events,
			EventKind::Birth,
			m_tick,
			EntityRef::human(child.id),
			settlement.center,
			settlement.owner,
			settlement.id,
			0,
			0
		);
		++m_births;
		settlement.population = static_cast<uint16_t>(settlement.population + 1);
		m_humans.push_back(child);
	}

	// 4f) P2.8 战棋伤病恢复（仅 tactical_battles 路径）：战棋把倒地写成
	//     「重伤 30 天」（battle_hook 回写 injury_days），这里按天递减；归零时恢复
	//     健康并回满气血，避免战后 hp 只降不升。默认 false 时整段跳过，
	//     A7 基准与 P1.9 基线的快路径完全不受影响。
	if (m_config.tactical_battles) {
		for (agent::Human& human : m_humans) {
			if (!human.alive || human.injury_days == 0) {
				continue;
			}
			--human.injury_days;
			if (human.injury_days == 0) {
				human.health = agent::HealthState::Healthy;
				human.hp = agent::human_stats(human).max_hp;
			}
		}
	}
}

// --- 5) 生态 ---------------------------------------------------------------

void WorldSim::step_ecology() noexcept {
	// 新手保底开局：前 1~2 分钟内（第 5 天起）在主聚落视野边缘稳刷 1 头低威胁度凶兽作为首猎目标。
	if (m_config.tutorial_safe_start && !m_milestones.first_hunt_beast_spawned && m_tick >= 5) {
		m_milestones.first_hunt_beast_spawned = true;
		TilePos beast_pos{};
		bool found_pos = false;
		const int32_t w = static_cast<int32_t>(m_map.width());
		const int32_t h = static_cast<int32_t>(m_map.height());
		for (int32_t attempt = 0; attempt < 32; ++attempt) {
			const int32_t dx = m_rng_agent.range(-6, 6);
			const int32_t dy = m_rng_agent.range(-6, 6);
			const int32_t dist = std::max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy);
			if (dist < 3) {
				continue;
			}
			const TilePos candidate{.x = m_player_spawn.x + dx, .y = m_player_spawn.y + dy};
			if (core::tile_in_bounds(candidate, w, h) && tile_is_land(m_map, candidate)) {
				beast_pos = candidate;
				found_pos = true;
				break;
			}
		}
		if (!found_pos) {
			for (int32_t r = 2; r <= 8 && !found_pos; ++r) {
				for (int32_t dy = -r; dy <= r && !found_pos; ++dy) {
					for (int32_t dx = -r; dx <= r; ++dx) {
						if (std::max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy) < 2) {
							continue;
						}
						const TilePos candidate{.x = m_player_spawn.x + dx, .y = m_player_spawn.y + dy};
						if (core::tile_in_bounds(candidate, w, h) && tile_is_land(m_map, candidate)) {
							beast_pos = candidate;
							found_pos = true;
							break;
						}
					}
				}
			}
		}
		if (!found_pos) {
			beast_pos = choose_cardinal_land(m_map, m_player_spawn);
		}

		data::Species chosen_species = data::Species::Bo;
		const data::DomainDef& dom = data::domain_def(m_player_domain);
		for (uint8_t slot = 0; slot < dom.fauna_count; ++slot) {
			const data::Species candidate_species = dom.fauna[slot].species;
			if (data::species_def(candidate_species).tier == data::BeastTier::Fierce) {
				chosen_species = candidate_species;
				break;
			}
		}

		uint32_t next_raw = m_beasts.next_id.raw();
		if (next_raw == 0u) {
			for (const agent::Beast& existing : m_beasts.beasts) {
				if (existing.id.raw() >= next_raw) {
					next_raw = existing.id.raw() + 1u;
				}
			}
			if (next_raw == 0u) {
				next_raw = 1u;
			}
		}
		const core::BeastId assigned_id = core::BeastId::from(next_raw);
		m_beasts.next_id = core::BeastId::from(next_raw + 1u);

		const uint32_t full_hp = agent::beast_max_hp(chosen_species);
		const uint32_t low_threat_hp = std::max<uint32_t>(40u, full_hp / 2u);
		agent::Beast tutorial_beast{};
		tutorial_beast.id = assigned_id;
		tutorial_beast.species = chosen_species;
		tutorial_beast.pos = beast_pos;
		tutorial_beast.territory_center = beast_pos;
		tutorial_beast.territory_radius = 2;
		tutorial_beast.hp_max = low_threat_hp;
		tutorial_beast.hp = low_threat_hp;
		tutorial_beast.age_years = 1;
		tutorial_beast.kills = 0;
		tutorial_beast.mutation_mask = 0;
		tutorial_beast.alive = true;
		m_beasts.beasts.push_back(tutorial_beast);
		m_milestones.tutorial_beast = assigned_id;
	}

	agent::step_beast_ecology(
		m_beasts,
		m_map,
		m_layout,
		m_rng_agent,
		static_cast<Ticks>(m_tick),
		m_ecology_config
	);

	// 兽袭评估：每 30 天一次，保护期之后；规模由人口/难度/“盛世招妖”决定。
	if (!is_tick_multiple(m_tick, RAID_SCAN_INTERVAL_TICKS) ||
		m_tick <= m_ecology_config.no_raid_until_tick) {
		return;
	}
	for (const tribe::Settlement& settlement : m_settlements) {
		const uint32_t raid_size =
			agent::compute_raid_size(settlement.population, m_ecology_config, static_cast<Ticks>(m_tick));
		if (raid_size == 0) {
			continue;
		}
		const auto leader = agent::spawn_raid(
			m_beasts,
			m_map,
			m_layout,
			m_rng_agent,
			settlement.center,
			raid_size,
			m_ecology_config
		);
		if (!leader.has_value()) {
			continue;
		}
		++m_raid_count;
		// 兽袭挂起（m_pending_raids 无法新增成员，改用事件总线）：头兽 id 之后的
		// 连续 id 就是本次兽潮生成的全部个体（spawn_raid 追加式写入）。
		uint32_t spawned = 0;
		for (const agent::Beast& beast : m_beasts.beasts) {
			if (beast.id.raw() >= leader->raw()) {
				++spawned;
			}
		}
		push_event(
			m_events,
			EventKind::BeastRaid,
			m_tick,
			EntityRef::beast(*leader),
			settlement.center,
			settlement.owner,
			settlement.id,
			static_cast<int32_t>(raid_size),
			static_cast<int32_t>(spawned)
		);
	}
}

// --- 6) 先遣队 -------------------------------------------------------------

void WorldSim::step_vanguards() noexcept {
	for (tribe::Vanguard& vanguard : m_vanguards.vanguards) {
		if (vanguard.settled || !vanguard.alive) {
			continue;
		}
		const bool was_arrived = vanguard.arrived;
		const uint8_t members_before = vanguard.member_count;
		// P1.9：独木舟科技让先遣队可涉水（大泽域水网/岛屿地图）。
		tribe::VanguardRules march_rules = m_vanguard_rules;
		march_rules.water_travel = false;
		if (const tribe::Settlement* origin = find_settlement(vanguard.origin); origin != nullptr) {
			if (const tribe::Tribe* owner_tribe =
				find_tribe_in(std::span<const tribe::Tribe>(m_tribes), origin->owner);
				owner_tribe != nullptr) {
				march_rules.water_travel = tribe::has_tech(*owner_tribe, data::Tech::DugoutCanoe);
			}
		}
		const tribe::VanguardStepResult result =
			tribe::step_vanguard(m_vanguards, vanguard.id, m_map, m_layout, m_rng_tribe, march_rules);

		// 遭遇战败：被削减的成员（member_count 之后的尾部槽位）死亡。
		if (result.encounter.occurred && result.encounter.members_lost > 0 &&
			vanguard.member_count < members_before) {
			for (uint8_t index = vanguard.member_count; index < members_before; ++index) {
				agent::Human* human = find_human(vanguard.members[index]);
				if (human != nullptr) {
					kill_human(*human, m_settlements, m_events, m_tick, m_deaths);
				}
			}
		}

		// 幸存成员随队移动（Human.pos 与 Vanguard.pos 保持同步）。
		if (vanguard.alive) {
			for (uint8_t index = 0; index < vanguard.member_count; ++index) {
				agent::Human* human = find_human(vanguard.members[index]);
				if (human != nullptr && human->alive) {
					human->pos = vanguard.pos;
				}
			}
		}

		if (result.arrived && !was_arrived) {
			push_event(
				m_events,
				EventKind::VanguardArrived,
				m_tick,
				EntityRef{.kind = EntityKind::Vanguard, .index = vanguard.id.raw()},
				vanguard.pos,
				TribeId{},
				vanguard.origin,
				static_cast<int32_t>(vanguard.member_count),
				static_cast<int32_t>(vanguard.travel_days)
			);
		}
		if (!vanguard.alive) {
			// 口粮/遭遇归零：剩余成员全部损失，队伍失活。
			for (uint8_t index = 0; index < vanguard.member_count; ++index) {
				agent::Human* human = find_human(vanguard.members[index]);
				if (human != nullptr) {
					kill_human(*human, m_settlements, m_events, m_tick, m_deaths);
				}
			}
			push_event(
				m_events,
				EventKind::VanguardLost,
				m_tick,
				EntityRef{.kind = EntityKind::Vanguard, .index = vanguard.id.raw()},
				vanguard.pos,
				TribeId{},
				vanguard.origin,
				static_cast<int32_t>(vanguard.member_count),
				0
			);
		}
	}
}

// --- 7a) 天罚结果结算 -------------------------------------------------------

void WorldSim::resolve_tribulation_outcomes() noexcept {
	struct Outcome {
		EntityRef target{};
		bool succeeded{false};
	};
	std::array<Outcome, MAX_TRIBULATION_OUTCOMES> outcomes{};
	std::size_t count = 0;
	for (const Event& event : m_events.events()) {
		if (event.kind != EventKind::TribulationResolved) {
			continue;
		}
		if (count >= outcomes.size()) {
			break;
		}
		outcomes[count] = Outcome{.target = event.primary, .succeeded = event.value != 0};
		++count;
	}
	if (count == 0) {
		return;
	}
	const bool permadeath = data::difficulty_def(m_config.difficulty).permadeath_tribulation;

	for (std::size_t index = 0; index < count; ++index) {
		const Outcome& outcome = outcomes[index];
		if (outcome.target.kind == EntityKind::Human) {
			agent::Human* human = find_human(HumanId::from(outcome.target.index));
			if (human == nullptr || !human->alive) {
				continue;
			}
			if (outcome.succeeded) {
				// 成功：全属性 +30%（整数 per-mille）。
				for (std::size_t attr = 0; attr < agent::ATTR_COUNT; ++attr) {
					int32_t boosted = core::apply_per_mille_32(
						static_cast<int32_t>(human->attrs.values[attr]),
						heaven::TRIBULATION_SUCCESS_ATTR_BONUS
					);
					boosted = std::clamp<int32_t>(boosted, -32768, 32767);
					human->attrs.values[attr] = static_cast<int16_t>(boosted);
				}
				if (human->hp <= 0) {
					human->hp = 1;
				}
			} else if (permadeath) {
				// 洪荒：陨落（雷击舍利掉落是 P2.7 物品系统的事，P1.7 只记死亡）。
				kill_human(*human, m_settlements, m_events, m_tick, m_deaths);
			} else {
				// 安居/标准：道基受损（属性 -20% + 重伤休养 30 天，不死）。
				for (std::size_t attr = 0; attr < agent::ATTR_COUNT; ++attr) {
					int32_t reduced = core::apply_per_mille_32(
						static_cast<int32_t>(human->attrs.values[attr]),
						heaven::TRIBULATION_FAILURE_ATTR_MUL
					);
					reduced = std::clamp<int32_t>(reduced, -32768, 32767);
					human->attrs.values[attr] = static_cast<int16_t>(reduced);
				}
				human->health = agent::HealthState::Wounded;
				human->injury_days = TRIBULATION_FAILURE_INJURY_DAYS;
				if (human->hp <= 0) {
					human->hp = 1;
				}
			}
		} else if (outcome.target.kind == EntityKind::Beast) {
			agent::Beast* beast = find_beast_in(
				std::span<agent::Beast>(m_beasts.beasts),
				core::BeastId::from(outcome.target.index)
			);
			if (beast == nullptr || !beast->alive) {
				continue;
			}
			if (outcome.succeeded) {
				// 异兽渡劫成功：雷淬后回满（进化词条留给 P5）。
				beast->hp = beast->hp_max;
			} else {
				// 失败：hp 归零并死亡（plan §2.2“异兽失败重伤濒死”）。
				kill_beast(*beast, m_events, m_tick, EventKind::Death);
			}
		}
	}
}

// --- 7b) 兽袭结算 -----------------------------------------------------------

void WorldSim::resolve_raids() noexcept {
	struct RaidOutcome {
		SettlementId settlement{};
		core::BeastId leader{};
		int32_t raid_size{0};
		int32_t spawned{0};
	};
	std::array<RaidOutcome, MAX_RAID_OUTCOMES> raids{};
	std::size_t count = 0;
	for (const Event& event : m_events.events()) {
		if (event.kind != EventKind::BeastRaid) {
			continue;
		}
		if (count >= raids.size()) {
			break;
		}
		raids[count] = RaidOutcome{
			.settlement = event.settlement,
			.leader = core::BeastId::from(event.primary.index),
			.raid_size = event.value,
			.spawned = event.aux,
		};
		++count;
	}
	if (count == 0) {
		return;
	}
	const data::DifficultyDef& difficulty = data::difficulty_def(m_config.difficulty);

	for (std::size_t raid_index = 0; raid_index < count; ++raid_index) {
		const RaidOutcome& raid = raids[raid_index];
		tribe::Settlement* settlement = find_settlement(raid.settlement);
		if (settlement == nullptr) {
			continue;
		}
		// Q18：守卫人数折成减伤；守卫归属在 sim 层统一结算。
		uint32_t guards = 0;
		for (const tribe::JobAssignment& job : settlement->jobs) {
			if (job.channel == tribe::LaborChannel::Guard) {
				++guards;
			}
		}
		// P1.9：防御建筑也参与减伤（木栅栏 +150‰/座、瞭望哨塔 +150‰），
		// 让「建墙的首领」比「摆烂对照组」更能扛住兽袭（A3 的区分度来源）。
		int32_t defense_bonus = 0;
		uint32_t palisades = 0;
		uint32_t towers = 0;
		for (const tribe::TileImprovement& improvement : settlement->improvements) {
			if (improvement.kind == data::Building::WoodenPalisade) {
				++palisades;
			} else if (improvement.kind == data::Building::Watchtower) {
				++towers;
			}
		}
		defense_bonus += static_cast<int32_t>(std::min<uint32_t>(palisades, 3)) * 200;
		defense_bonus += static_cast<int32_t>(std::min<uint32_t>(towers, 2)) * 150;
		const int32_t mitigation = apply_per_mille_32(
			std::min<int32_t>(
				GUARD_MITIGATION_CAP,
				static_cast<int32_t>(guards) * GUARD_MITIGATION_PER_GUARD + defense_bonus
			),
			m_config.tuning.guard_mitigation_mul
		);

		// 防守方 = 聚落最强 5 名活人（战力整数折算，确定性排序）。
		DefenderSelection defenders{};
		for (const agent::Human& human : m_humans) {
			if (!human.alive || human.settlement != settlement->id) {
				continue;
			}
			const int32_t power =
				agent::human_stats(human).power / RAID_DEFENDER_POWER_DIVISOR;
			consider_defender(defenders, human.id, power);
		}

		AbstractCombatInput input{};
		for (uint8_t index = 0; index < defenders.count; ++index) {
			input.party_power[index] = defenders.powers[index];
		}
		input.party_count = defenders.count;
		const PerMille late_pressure =
			m_tick > static_cast<Tick>(m_config.tuning.pressure_start_day) ? m_config.tuning.late_pressure_mul : PER_MILLE_ONE;
		int32_t raid_power = raid.raid_size * RAID_ENEMY_POWER_PER_BEAST;
		raid_power = apply_per_mille_32(raid_power, m_config.tuning.raid_power_mul);
		// P1.9：难度强度倍率必须进兽袭结算，否则「洪荒」只是兽袭更频繁而单场不变强。
		raid_power = apply_per_mille_32(raid_power, difficulty.beast_power_mul);
		raid_power = apply_per_mille_32(raid_power, late_pressure);
		input.enemy_power = raid_power;
		input.difficulty_mul = difficulty.beast_power_mul;
		input.scale = CombatScale::Skirmish;
		input.seed = m_rng_loot.next_u64();
		const AbstractCombatResult result = resolve_abstract_combat(input);

		// 损失 = 抽象结算伤亡 × (1000 - 守卫减伤)；安居/标准=重伤，洪荒=永久死亡。
		const uint32_t effective_casualties_32 =
			(static_cast<uint32_t>(result.party_casualties) *
			 static_cast<uint32_t>(core::PER_MILLE_ONE - mitigation) +
			 999u) /
			1000u;
		const uint8_t effective_casualties = static_cast<uint8_t>(
			std::min<uint32_t>(effective_casualties_32, result.party_casualties)
		);

		// P2.8：玩家部落的聚落兽袭改走战棋核（守军 = 聚落战力前 8 活人；
		// 异兽 = 本次兽潮生成的头兽 + 同批个体，最多 8 只）。抽象结算先算（消耗与
		// 默认路径完全相同的一次 Loot 流抽取，且提供 Q18 减伤后的伤亡预算），
		// 战棋负责过程 / 击杀 / 掉落 / 事件；单场永久死亡数按抽象伤亡预算封顶
		// （战棋核还是 P2.6 hero-scale 数值，全量回写会打崩洪荒人口，见
		// battle_hook.h HuntBridgeOptions 的平衡缺口说明）。AI 邻族仍走抽象结算。
		if (m_config.tactical_battles) {
			const tribe::Tribe* owner =
				find_tribe_in(std::span<const tribe::Tribe>(m_tribes), settlement->owner);
			if (owner != nullptr && owner->is_player) {
				std::array<core::BeastId, 8> raid_targets{};
				uint8_t raid_target_count = 0;
				for (const agent::Beast& beast : m_beasts.beasts) {
					if (!beast.alive || beast.id.raw() < raid.leader.raw()) {
						continue;
					}
					if (raid.spawned > 0 &&
						beast.id.raw() >=
							raid.leader.raw() + static_cast<uint32_t>(raid.spawned)) {
						continue;
					}
					if (raid_target_count >= raid_targets.size()) {
						break;
					}
					raid_targets[raid_target_count] = beast.id;
					++raid_target_count;
				}
				const HuntBridgeResult bridged = run_hunt_battle(
					*this,
					settlement->id,
					std::span<const core::BeastId>{raid_targets.data(), raid_target_count},
					input.seed,
					HuntBridgeOptions{.permadeath_cap = effective_casualties}
				);
				if (bridged.resolved) {
					// 残余兽潮溃散：与抽象路径同样的防累积清理（不计击杀、不给掉落）。
					for (agent::Beast& beast : m_beasts.beasts) {
						if (!beast.alive || beast.id.raw() < raid.leader.raw()) {
							continue;
						}
						if (raid.spawned > 0 &&
							beast.id.raw() >=
								raid.leader.raw() + static_cast<uint32_t>(raid.spawned)) {
							continue;
						}
						beast.alive = false;
						beast.hp = 0;
					}
					continue; // 本场兽袭已由战棋结算（CombatResolved/HuntResolved 已发）
				}
				// 战棋失败（无人可战 / 目标全灭 / 建场异常）→ 退回下面的抽象回写。
			}
		}
		uint32_t human_deaths = 0;
		for (uint8_t index = 0; index < effective_casualties; ++index) {
			const AbstractCasualty& casualty = result.casualties[index];
			if (casualty.member_index >= defenders.count) {
				continue;
			}
			agent::Human* human = find_human(defenders.ids[casualty.member_index]);
			if (human == nullptr || !human->alive) {
				continue;
			}
			if (difficulty.permadeath_tactics) {
				kill_human(*human, m_settlements, m_events, m_tick, m_deaths);
				++human_deaths;
			} else {
				human->health = agent::HealthState::Wounded;
				human->injury_days = static_cast<uint16_t>(
					std::max<int32_t>(3, static_cast<int32_t>(casualty.injury_days))
				);
				push_event(
					m_events,
					EventKind::Injured,
					m_tick,
					EntityRef::human(human->id),
					human->pos,
					human->tribe,
					human->settlement,
					static_cast<int32_t>(human->injury_days),
					0
				);
			}
		}

		// 异兽累计击杀回写：Phase 1 没有战棋核，抽象结算里死在兽潮中的人数就是
		// 头兽的 kills（P1.5 天罚用 kills ≥ evolve_threshold 触发异兽进化/阶位跃升）。
		if (human_deaths > 0) {
			for (agent::Beast& beast : m_beasts.beasts) {
				if (beast.id != raid.leader) {
					continue;
				}
				const uint32_t updated = static_cast<uint32_t>(beast.kills) + human_deaths;
				beast.kills = static_cast<uint16_t>(std::min<uint32_t>(updated, 0xFFFFu));
				break;
			}
		}

		// 兽群损失：玩家胜则按抽象结算的 enemy_casualties 击杀头批兽潮个体并播报
		// BeastSlain；随后无论胜负，残余兽潮一律溃散（直接标记死亡、不播报）。
		//
		// 为什么必须清理：spawn_raid 是应急刷怪，不校验“单域单物种生态上限”，
		// 若把兽潮残兵留在全图，兽数会随兽袭线性累积并突破 A4 的“异兽不触顶失控”
		// 约束（192² 十年长跑曾累积到 851 只，目标仅 300）。清理后生态层的
		// “缓慢补足 1 只/tick”会自然把存活数拉回 target_beasts。
		uint8_t killed = 0;
		if (result.player_won) {
			for (agent::Beast& beast : m_beasts.beasts) {
				if (killed >= result.enemy_casualties) {
					break;
				}
				if (!beast.alive || beast.id.raw() < raid.leader.raw()) {
					continue;
				}
				if (raid.spawned > 0 &&
					beast.id.raw() >= raid.leader.raw() + static_cast<uint32_t>(raid.spawned)) {
					continue;
				}
				kill_beast(beast, m_events, m_tick, EventKind::BeastSlain);
				++killed;
			}
		}
		for (agent::Beast& beast : m_beasts.beasts) {
			if (!beast.alive || beast.id.raw() < raid.leader.raw()) {
				continue;
			}
			if (raid.spawned > 0 &&
				beast.id.raw() >= raid.leader.raw() + static_cast<uint32_t>(raid.spawned)) {
				continue;
			}
			beast.alive = false; // 兽潮溃散：不计击杀、不给掉落
			beast.hp = 0;
		}

		push_event(
			m_events,
			EventKind::CombatResolved,
			m_tick,
			EntityRef::settlement(settlement->id),
			settlement->center,
			settlement->owner,
			settlement->id,
			raid.raid_size,
			result.player_won ? 1 : 0
		);
	}
}

// --- 指令总线 ---------------------------------------------------------------

std::expected<CommandAck, CmdError> WorldSim::submit(const Command& command) noexcept {
	const int32_t command_index = static_cast<int32_t>(command.index());
	const std::expected<CommandAck, CmdError> result = apply_command(command);
	if (result.has_value()) {
		push_event(
			m_events,
			EventKind::CommandAccepted,
			m_tick,
			result->entity,
			TilePos{},
			TribeId{},
			SettlementId{},
			command_index,
			0
		);
	} else {
		push_event(
			m_events,
			EventKind::CommandRejected,
			m_tick,
			EntityRef{},
			TilePos{},
			TribeId{},
			SettlementId{},
			command_index,
			static_cast<int32_t>(result.error())
		);
	}
	return result;
}

std::expected<CommandAck, CmdError> WorldSim::apply_command(const Command& command) noexcept {
	const auto accept = [this](EntityRef entity) noexcept -> std::expected<CommandAck, CmdError> {
		return CommandAck{.accepted = true, .tick = m_tick, .entity = entity};
	};

	return std::visit(
		[this, &accept](const auto& concrete) noexcept -> std::expected<CommandAck, CmdError> {
			using CommandType = std::decay_t<decltype(concrete)>;

			if constexpr (std::is_same_v<CommandType, SetLaborPolicyCmd>) {
				tribe::Settlement* settlement = find_settlement(concrete.settlement);
				if (settlement == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				tribe::LaborPolicy policy{};
				policy.weights = concrete.weights;
				if (!tribe::policy_valid(policy)) {
					return std::unexpected{CmdError::InvalidArgument};
				}
				settlement->labor = policy;
				return accept(EntityRef::settlement(settlement->id));
			} else if constexpr (std::is_same_v<CommandType, QueueBuildCmd>) {
				tribe::Settlement* settlement = find_settlement(concrete.settlement);
				if (settlement == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				const tribe::Tribe* owner =
					find_tribe_in(std::span<const tribe::Tribe>(m_tribes), settlement->owner);
				if (owner == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				const auto queued = tribe::queue_build(*settlement, *owner, concrete.building);
				if (!queued) {
					return std::unexpected{map_core_error(queued.error())};
				}
				return accept(EntityRef::settlement(settlement->id));
			} else if constexpr (std::is_same_v<CommandType, CancelBuildCmd>) {
				tribe::Settlement* settlement = find_settlement(concrete.settlement);
				if (settlement == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				const auto cancelled =
					tribe::cancel_build(*settlement, static_cast<std::size_t>(concrete.index));
				if (!cancelled) {
					return std::unexpected{map_core_error(cancelled.error())};
				}
				return accept(EntityRef::settlement(settlement->id));
			} else if constexpr (std::is_same_v<CommandType, ImproveCmd>) {
				tribe::Settlement* settlement = find_settlement(concrete.settlement);
				if (settlement == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				if (!core::tile_in_bounds(
						concrete.pos,
						static_cast<int32_t>(m_map.width()),
						static_cast<int32_t>(m_map.height())
					)) {
					return std::unexpected{CmdError::InvalidTarget};
				}
				if (!tile_is_land(m_map, concrete.pos)) {
					return std::unexpected{CmdError::InvalidTarget};
				}
				const tribe::Tribe* owner =
					find_tribe_in(std::span<const tribe::Tribe>(m_tribes), settlement->owner);
				if (owner == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				const auto placed = tribe::place_improvement(*settlement, *owner, concrete.kind, concrete.pos);
				if (!placed) {
					return std::unexpected{map_core_error(placed.error())};
				}
				push_event(
					m_events,
					EventKind::ImprovementBuilt,
					m_tick,
					EntityRef::settlement(settlement->id),
					concrete.pos,
					settlement->owner,
					settlement->id,
					static_cast<int32_t>(concrete.kind),
					0
				);
				return accept(EntityRef::settlement(settlement->id));
			} else if constexpr (std::is_same_v<CommandType, SetResearchCmd>) {
				tribe::Tribe* player = player_tribe();
				if (player == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				const auto started = tribe::set_research(*player, concrete.tech);
				if (!started) {
					return std::unexpected{map_core_error(started.error())};
				}
				return accept(EntityRef{.kind = EntityKind::Tribe, .index = player->id.raw()});
			} else if constexpr (std::is_same_v<CommandType, SetFocusCmd>) {
				if (static_cast<std::size_t>(concrete.focus) >=
					static_cast<std::size_t>(data::DevFocus::Count)) {
					return std::unexpected{CmdError::InvalidArgument};
				}
				tribe::Tribe* player = player_tribe();
				if (player == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				player->focus = concrete.focus;
				m_milestones.focus_selected = true;
				return accept(EntityRef{.kind = EntityKind::Tribe, .index = player->id.raw()});
			} else if constexpr (std::is_same_v<CommandType, SetGovernorCmd>) {
				if (static_cast<std::size_t>(concrete.mode) >=
						static_cast<std::size_t>(tribe::GovernorMode::Count) ||
					static_cast<std::size_t>(concrete.order) >=
						static_cast<std::size_t>(tribe::GovernorOrder::Count)) {
					return std::unexpected{CmdError::InvalidArgument};
				}
				tribe::Settlement* settlement = find_settlement(concrete.settlement);
				if (settlement == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				settlement->mode = static_cast<tribe::GovernorMode>(concrete.mode);
				const auto applied = tribe::apply_governor_order(
					*settlement,
					static_cast<tribe::GovernorOrder>(concrete.order)
				);
				if (!applied) {
					return std::unexpected{map_core_error(applied.error())};
				}
				return accept(EntityRef::settlement(settlement->id));
			} else if constexpr (std::is_same_v<CommandType, FormVanguardCmd>) {
				tribe::Settlement* origin = find_settlement(concrete.origin);
				if (origin == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				if (concrete.member_count == 0 ||
					static_cast<std::size_t>(concrete.member_count) > tribe::VANGUARD_MEMBER_SLOTS) {
					return std::unexpected{CmdError::InvalidArgument};
				}
				const tribe::Tribe* owner =
					find_tribe_in(std::span<const tribe::Tribe>(m_tribes), origin->owner);
				if (owner == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				const std::span<const HumanId> members{
					concrete.members.data(),
					static_cast<std::size_t>(concrete.member_count),
				};
				const auto formed =
					tribe::form_vanguard(m_vanguards, *origin, *owner, members, concrete.target);
				if (!formed) {
					return std::unexpected{map_core_error(formed.error())};
				}
				// 成员离开聚落：settlement 置空（不计人口/岗位），位置由 step 6 与队伍同步。
				for (uint8_t index = 0; index < concrete.member_count; ++index) {
					agent::Human* human = find_human(concrete.members[index]);
					if (human == nullptr) {
						continue;
					}
					human->settlement = SettlementId{};
					human->pos = origin->center;
					human->intent = agent::IntentState{};
					human->intent.kind = agent::IntentKind::Idle;
					human->intent.target = human->pos;
				}
				push_event(
					m_events,
					EventKind::VanguardFormed,
					m_tick,
					EntityRef{.kind = EntityKind::Vanguard, .index = formed->raw()},
					origin->center,
					origin->owner,
					origin->id,
					static_cast<int32_t>(concrete.member_count),
					static_cast<int32_t>(concrete.target.x)
				);
				return accept(EntityRef{.kind = EntityKind::Vanguard, .index = formed->raw()});
			} else if constexpr (std::is_same_v<CommandType, MoveVanguardCmd>) {
				const auto moved = tribe::move_vanguard(m_vanguards, concrete.vanguard, concrete.target);
				if (!moved) {
					return std::unexpected{map_core_error(moved.error())};
				}
				return accept(EntityRef{.kind = EntityKind::Vanguard, .index = concrete.vanguard.raw()});
			} else if constexpr (std::is_same_v<CommandType, SettleVanguardCmd>) {
				tribe::Vanguard* vanguard = find_vanguard_in(m_vanguards.vanguards, concrete.vanguard);
				if (vanguard == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				// 找母城所属部落（定居需求 owner.id）；缺失时兜底玩家部落。
				tribe::Tribe* owner_tribe = nullptr;
				if (const tribe::Settlement* origin = find_settlement(vanguard->origin);
					origin != nullptr) {
					owner_tribe = find_tribe_in(std::span<tribe::Tribe>(m_tribes), origin->owner);
				}
				if (owner_tribe == nullptr) {
					owner_tribe = player_tribe();
				}
				if (owner_tribe == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				const auto settled = tribe::settle_vanguard(
					m_vanguards,
					concrete.vanguard,
					m_settlements,
					*owner_tribe
				);
				if (!settled) {
					return std::unexpected{map_core_error(settled.error())};
				}
				tribe::Settlement* founded = find_settlement(*settled);
				if (founded == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				// 幸存成员迁入新聚落（Human.settlement / pos 同步）。
				const uint8_t survivor_count = vanguard->member_count;
				// Q21：settle_vanguard 会清空新聚落库存（不重复发初始包资源），直接定居
				// 会当天饥荒。把队伍剩余口粮 supplies_days × 幸存人数折算成起始粮入库。
				const uint32_t carried_grain = static_cast<uint32_t>(apply_per_mille_32(
					static_cast<int32_t>(vanguard->supplies_days) *
						static_cast<int32_t>(survivor_count),
					m_config.tuning.settle_grain_mul
				));
				if (carried_grain > 0) {
					tribe::stock_add(
						founded->stock,
						data::ResourceKind::Grain,
						static_cast<int32_t>(carried_grain)
					);
				}
				for (uint8_t index = 0; index < survivor_count; ++index) {
					agent::Human* human = find_human(vanguard->members[index]);
					if (human == nullptr) {
						continue;
					}
					human->settlement = founded->id;
					human->pos = founded->center;
					human->intent = agent::IntentState{};
					human->intent.kind = agent::IntentKind::Idle;
					human->intent.target = human->pos;
				}
				owner_tribe->settlements.push_back(founded->id);
				push_event(
					m_events,
					EventKind::VanguardSettled,
					m_tick,
					EntityRef::settlement(founded->id),
					founded->center,
					owner_tribe->id,
					founded->id,
					static_cast<int32_t>(founded->population),
					static_cast<int32_t>(survivor_count)
				);
				if (owner_tribe->is_player && !m_milestones.first_sub_tribe_built_emitted) {
					m_milestones.first_sub_tribe_built_emitted = true;
					push_event(
						m_events,
						EventKind::MilestoneFirstSubTribeBuilt,
						m_tick,
						EntityRef::settlement(founded->id),
						founded->center,
						owner_tribe->id,
						founded->id,
						static_cast<int32_t>(founded->population),
						static_cast<int32_t>(survivor_count)
					);
				}
				return accept(EntityRef::settlement(founded->id));
			} else if constexpr (std::is_same_v<CommandType, PrepareTribulationCmd>) {
				if (static_cast<std::size_t>(concrete.response) >=
					static_cast<std::size_t>(heaven::TribulationResponse::Count)) {
					return std::unexpected{CmdError::InvalidArgument};
				}
				const auto applied = heaven::apply_tribulation_response(
					m_heaven,
					concrete.tribulation,
					static_cast<heaven::TribulationResponse>(concrete.response)
				);
				if (!applied) {
					return std::unexpected{map_core_error(applied.error())};
				}
				return accept(EntityRef{
					.kind = EntityKind::Tribulation,
					.index = concrete.tribulation.raw(),
				});
			} else if constexpr (std::is_same_v<CommandType, StartHuntCmd>) {
				tribe::Settlement* origin = find_settlement(concrete.origin);
				if (origin == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				agent::Beast* beast = find_beast_in(std::span<agent::Beast>(m_beasts.beasts), concrete.target);
				if (beast == nullptr || !beast->alive) {
					return std::unexpected{CmdError::InvalidTarget};
				}
				if (concrete.member_count == 0 || concrete.member_count > 5) {
					return std::unexpected{CmdError::InvalidArgument};
				}
				AbstractCombatInput input{};
				for (uint8_t index = 0; index < concrete.member_count; ++index) {
					for (uint8_t other = 0; other < index; ++other) {
						if (concrete.members[other] == concrete.members[index]) {
							return std::unexpected{CmdError::InvalidArgument};
						}
					}
					const agent::Human* human = find_human_in(
						std::span<const agent::Human>(m_humans),
						concrete.members[index]
					);
					if (human == nullptr || !human->alive) {
						return std::unexpected{CmdError::InvalidTarget};
					}
					input.party_power[index] =
						agent::human_stats(*human).power / HUNT_DEFENDER_POWER_DIVISOR;
				}
				// P2.8：tactical_battles 开启时用战棋核打「聚落猎队 vs 目标异兽」，
				// 战果（hp/伤病/死亡/掉落/事件）由 battle_hook 回写；建场/配队失败
				// 才退回下面的抽象结算。默认 false 时永远走抽象结算（A7 快路径）。
				if (m_config.tactical_battles) {
					const std::array<core::BeastId, 1> hunt_targets{concrete.target};
					const uint64_t bridge_seed = m_rng_loot.next_u64();
					const HuntBridgeResult bridged = run_hunt_battle(
						*this,
						concrete.origin,
						std::span<const core::BeastId>{hunt_targets},
						bridge_seed
					);
					if (bridged.resolved) {
						if (bridged.player_won) {
							++m_milestones.battles_won;
							if (!m_milestones.first_battle_win_emitted) {
								m_milestones.first_battle_win_emitted = true;
								push_event(
									m_events,
									EventKind::MilestoneFirstBattleWin,
									m_tick,
									EntityRef::beast(concrete.target),
									beast->pos,
									origin->owner,
									origin->id,
									1,
									static_cast<int32_t>(bridged.loot_amount)
								);
							}
						}
						return accept(EntityRef::beast(concrete.target));
					}
					// 退回抽象结算：目标可能已被战棋打残？——bridge 失败时无任何写回。
				}
				input.party_count = concrete.member_count;
				input.enemy_power = static_cast<int32_t>(
					agent::beast_max_hp(beast->species) * static_cast<uint32_t>(HUNT_ENEMY_POWER_PER_HP)
				);
				input.difficulty_mul =
					data::difficulty_def(m_config.difficulty).beast_power_mul;
				input.scale = CombatScale::Hunt;
				input.seed = m_rng_loot.next_u64();
				const AbstractCombatResult result = resolve_abstract_combat(input);
				const bool won = result.player_won && concrete.member_count > 0;
				const data::DifficultyDef& difficulty = data::difficulty_def(m_config.difficulty);
				uint32_t hunt_deaths = 0;
				for (uint8_t index = 0; index < result.party_casualties; ++index) {
					const AbstractCasualty& casualty = result.casualties[index];
					if (casualty.member_index >= concrete.member_count) {
						continue;
					}
					agent::Human* human = find_human(concrete.members[casualty.member_index]);
					if (human == nullptr || !human->alive) {
						continue;
					}
					if (difficulty.permadeath_tactics) {
						kill_human(*human, m_settlements, m_events, m_tick, m_deaths);
						++hunt_deaths;
					} else {
						human->health = agent::HealthState::Wounded;
						human->injury_days = static_cast<uint16_t>(
							std::max<int32_t>(3, static_cast<int32_t>(casualty.injury_days))
						);
						push_event(
							m_events,
							EventKind::Injured,
							m_tick,
							EntityRef::human(human->id),
							human->pos,
							human->tribe,
							human->settlement,
							static_cast<int32_t>(human->injury_days),
							0
						);
					}
				}
				// 异兽累计击杀回写（围猎中有人陨落时；Phase 1 没有战棋核）。
				if (hunt_deaths > 0) {
					const uint32_t updated = static_cast<uint32_t>(beast->kills) + hunt_deaths;
					beast->kills = static_cast<uint16_t>(std::min<uint32_t>(updated, 0xFFFFu));
				}
				if (result.player_won) {
					kill_beast(*beast, m_events, m_tick, EventKind::BeastSlain);
					const int32_t loot = static_cast<int32_t>(
						std::min<uint32_t>(result.loot_units, 1000000u)
					);
					if (loot > 0) {
						tribe::stock_add(origin->stock, data::ResourceKind::BeastMaterial, loot);
					}
				}
				push_event(
					m_events,
					EventKind::HuntResolved,
					m_tick,
					EntityRef::beast(concrete.target),
					beast->pos,
					origin->owner,
					origin->id,
					won ? 1 : 0,
					static_cast<int32_t>(result.loot_units)
				);
				if (won) {
					++m_milestones.battles_won;
					if (!m_milestones.first_battle_win_emitted) {
						m_milestones.first_battle_win_emitted = true;
						push_event(
							m_events,
							EventKind::MilestoneFirstBattleWin,
							m_tick,
							EntityRef::beast(concrete.target),
							beast->pos,
							origin->owner,
							origin->id,
							1,
							static_cast<int32_t>(result.loot_units)
						);
					}
				}
				return accept(EntityRef::beast(concrete.target));
			} else if constexpr (std::is_same_v<CommandType, TransferResourceCmd>) {
				tribe::Settlement* from = find_settlement(concrete.from);
				if (from == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				tribe::Settlement* to = find_settlement(concrete.to);
				if (to == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				tribe::Tribe* player = player_tribe();
				if (player == nullptr) {
					return std::unexpected{CmdError::NotFound};
				}
				const auto transferred =
					tribe::transfer_resources(*player, *from, *to, concrete.kind, concrete.amount);
				if (!transferred) {
					return std::unexpected{map_core_error(transferred.error())};
				}
				return accept(EntityRef::settlement(from->id));
			} else {
				// Command 变体全集已在上面覆盖；保留防御性分支。
				return std::unexpected{CmdError::Unsupported};
			}
		},
		command
	);
}

// --- 查询 -------------------------------------------------------------------

TilePos WorldSim::player_spawn() const noexcept {
	return m_player_spawn;
}

core::tribe::Settlement* WorldSim::find_settlement(SettlementId id) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (tribe::Settlement& settlement : m_settlements) {
		if (settlement.id == id) {
			return &settlement;
		}
	}
	return nullptr;
}

const core::tribe::Settlement* WorldSim::find_settlement(SettlementId id) const noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (const tribe::Settlement& settlement : m_settlements) {
		if (settlement.id == id) {
			return &settlement;
		}
	}
	return nullptr;
}

core::tribe::Tribe* WorldSim::player_tribe() noexcept {
	for (tribe::Tribe& item : m_tribes) {
		if (item.is_player) {
			return &item;
		}
	}
	return nullptr;
}

const core::tribe::Tribe* WorldSim::player_tribe() const noexcept {
	for (const tribe::Tribe& item : m_tribes) {
		if (item.is_player) {
			return &item;
		}
	}
	return nullptr;
}

core::agent::Human* WorldSim::find_human(HumanId id) noexcept {
	return find_human_in(std::span<agent::Human>(m_humans), id);
}

void WorldSim::collect_events() noexcept {
	// 事件在产生点即时写入 EventLog；本钩子为冻结接口保留（当前无额外汇总动作）。
}

// --- 统计 / 快照 / 哈希 -----------------------------------------------------

SimStats WorldSim::stats() const noexcept {
	SimStats stats{};
	stats.tick = m_tick;
	uint32_t humans = 0;
	uint16_t max_generation = 0;
	for (const agent::Human& human : m_humans) {
		if (human.alive) {
			++humans;
			if (human.generation > max_generation) {
				max_generation = human.generation;
			}
		}
	}
	stats.humans = humans;
	stats.max_generation = max_generation;
	uint32_t beasts = 0;
	for (const agent::Beast& beast : m_beasts.beasts) {
		if (beast.alive) {
			++beasts;
		}
	}
	stats.beasts = beasts;
	stats.settlements = static_cast<uint32_t>(m_settlements.size());
	stats.tribes = static_cast<uint32_t>(m_tribes.size());
	stats.surges = m_heaven.next_surge_raw_id > 0u ? m_heaven.next_surge_raw_id - 1u : 0u;
	stats.tribulations =
		m_heaven.next_tribulation_raw_id > 0u ? m_heaven.next_tribulation_raw_id - 1u : 0u;
	stats.vanguards = static_cast<uint32_t>(m_vanguards.vanguards.size());
	int64_t grain = 0;
	int64_t wood = 0;
	for (const tribe::Settlement& settlement : m_settlements) {
		grain += static_cast<int64_t>(tribe::stock_amount(settlement.stock, data::ResourceKind::Grain));
		wood += static_cast<int64_t>(tribe::stock_amount(settlement.stock, data::ResourceKind::Wood));
	}
	stats.grain_total = grain;
	stats.wood_total = wood;
	if (const tribe::Tribe* player = player_tribe(); player != nullptr) {
		stats.tech_mask_player = player->tech_mask;
		stats.prestige_player = player->prestige;
	}
	float faith_total = 0.0f;
	for (const tribe::Tribe& tribe_item : m_tribes) {
		faith_total += tribe_item.faith_pool;
	}
	stats.faith_total = faith_total;
	return stats;
}

TutorialStateSnapshot WorldSim::tutorial_state() const noexcept {
	TutorialStateSnapshot snap{};
	snap.has_selected_focus = m_milestones.focus_selected;
	snap.battles_won = m_milestones.battles_won;
	snap.has_crafted_or_imprinted = m_milestones.crafted_or_imprinted;
	snap.tutorial_beast = m_milestones.tutorial_beast;

	const tribe::Tribe* player = player_tribe();
	const TribeId player_id = player != nullptr ? player->id : TribeId{};

	uint32_t role_mask = 0u;
	for (const agent::Human& human : m_humans) {
		if (!human.alive || human.tribe != player_id) {
			continue;
		}
		const bool has_weapon =
			human.loadout.main_hand != data::Weapon::XuanGuiRoundShield || human.loadout.off_hand_used;
		if (has_weapon) {
			const data::CombatRole role = agent::derive_role(human.loadout);
			const uint32_t bit = static_cast<uint32_t>(role);
			if (bit < 32u) {
				role_mask |= (1u << bit);
			}
		}
		if (human.bloodline_slots[1] != data::Bloodline::None ||
			human.bloodline_slots[2] != data::Bloodline::None) {
			snap.has_crafted_or_imprinted = true;
		}
	}
	uint32_t roles_count = 0u;
	for (uint32_t bits = role_mask; bits != 0u; bits &= bits - 1u) {
		++roles_count;
	}
	snap.equipped_weapon_roles = roles_count;

	for (const tribe::Settlement& settlement : m_settlements) {
		if (settlement.owner != player_id) {
			continue;
		}
		if (settlement.is_capital) {
			snap.capital_id = settlement.id;
			snap.capital_pos = settlement.center;
		} else {
			++snap.sub_tribe_count;
		}
		if (settlement.population >= m_vanguard_rules.min_population &&
			static_cast<uint32_t>(tribe::stock_amount(settlement.stock, data::ResourceKind::Grain)) >= m_vanguard_rules.cost_grain &&
			static_cast<uint32_t>(tribe::stock_amount(settlement.stock, data::ResourceKind::Wood)) >= m_vanguard_rules.cost_wood &&
			static_cast<uint32_t>(tribe::stock_amount(settlement.stock, data::ResourceKind::Stone)) >= m_vanguard_rules.cost_stone) {
			snap.has_surplus_for_vanguard = true;
		}
	}

	if (m_milestones.tutorial_beast.valid()) {
		if (const agent::Beast* beast = find_beast_in(
				std::span<const agent::Beast>(m_beasts.beasts),
				m_milestones.tutorial_beast
			);
			beast != nullptr && beast->alive) {
			snap.tutorial_beast_alive = true;
			snap.tutorial_beast_pos = beast->pos;
		}
	}
	return snap;
}

bool WorldSim::grant_starting_supplies(int32_t grain, int32_t wood) noexcept {
	const tribe::Tribe* player = player_tribe();
	if (player == nullptr) {
		return false;
	}
	for (tribe::Settlement& settlement : m_settlements) {
		if (settlement.owner == player->id && settlement.is_capital) {
			if (grain > 0) {
				tribe::stock_add(settlement.stock, data::ResourceKind::Grain, grain);
			}
			if (wood > 0) {
				tribe::stock_add(settlement.stock, data::ResourceKind::Wood, wood);
			}
			return true;
		}
	}
	return false;
}

Snapshot WorldSim::snapshot() const {
	Snapshot snapshot{};
	snapshot.tick = m_tick;
	snapshot.width = m_map.width();
	snapshot.height = m_map.height();
	const std::size_t tile_count = snapshot.tile_count();

	snapshot.biome.resize(tile_count, 0u);
	snapshot.surface_flags.resize(tile_count, 0u);
	snapshot.domain.resize(tile_count, 0u);
	snapshot.qi.resize(tile_count, 0.0f);
	snapshot.blight.resize(tile_count, 0.0f);
	const std::span<const world::MapTile> tiles = m_map.tiles();
	for (std::size_t index = 0; index < tile_count && index < tiles.size(); ++index) {
		snapshot.biome[index] = static_cast<uint8_t>(tiles[index].biome);
		snapshot.surface_flags[index] = tiles[index].surface_flags;
		snapshot.qi[index] = tiles[index].qi;
		snapshot.blight[index] = tiles[index].blight;
	}
	if (m_layout.valid() && m_layout.tile_domains().size() == tile_count) {
		const std::span<const uint8_t> domains = m_layout.tile_domains();
		for (std::size_t index = 0; index < tile_count; ++index) {
			snapshot.domain[index] = domains[index];
		}
	}

	snapshot.human_id.reserve(m_humans.size());
	for (const agent::Human& human : m_humans) {
		if (!human.alive) {
			continue;
		}
		snapshot.human_id.push_back(human.id.raw());
		snapshot.human_tribe.push_back(human.tribe.raw());
		snapshot.human_settlement.push_back(human.settlement.raw());
		snapshot.human_x.push_back(human.pos.x);
		snapshot.human_y.push_back(human.pos.y);
		snapshot.human_hp.push_back(human.hp);
		snapshot.human_hp_max.push_back(agent::human_stats(human).max_hp);
		snapshot.human_state.push_back(static_cast<uint8_t>(human.health));
		snapshot.human_age.push_back(
			static_cast<uint8_t>(human.age_years > 255 ? 255 : human.age_years)
		);
	}

	snapshot.beast_id.reserve(m_beasts.beasts.size());
	for (const agent::Beast& beast : m_beasts.beasts) {
		if (!beast.alive) {
			continue;
		}
		snapshot.beast_id.push_back(beast.id.raw());
		snapshot.beast_x.push_back(beast.pos.x);
		snapshot.beast_y.push_back(beast.pos.y);
		snapshot.beast_hp.push_back(static_cast<int32_t>(
			beast.hp > 0x7FFFFFFFu ? 0x7FFFFFFFu : beast.hp
		));
		snapshot.beast_hp_max.push_back(static_cast<int32_t>(
			beast.hp_max > 0x7FFFFFFFu ? 0x7FFFFFFFu : beast.hp_max
		));
		snapshot.beast_species.push_back(static_cast<uint8_t>(beast.species));
	}

	snapshot.settlement_id.reserve(m_settlements.size());
	for (const tribe::Settlement& settlement : m_settlements) {
		snapshot.settlement_id.push_back(settlement.id.raw());
		snapshot.settlement_tribe.push_back(settlement.owner.raw());
		snapshot.settlement_x.push_back(settlement.center.x);
		snapshot.settlement_y.push_back(settlement.center.y);
		snapshot.settlement_population.push_back(settlement.population);
		snapshot.settlement_radius.push_back(settlement.territory_radius);
	}

	snapshot.tribe_id.reserve(m_tribes.size());
	for (const tribe::Tribe& tribe_item : m_tribes) {
		snapshot.tribe_id.push_back(tribe_item.id.raw());
		snapshot.tribe_tech_mask.push_back(tribe_item.tech_mask);
		snapshot.tribe_prestige.push_back(tribe_item.prestige);
		snapshot.tribe_relation.push_back(static_cast<uint8_t>(tribe_item.relation));
	}
	return snapshot;
}

uint64_t WorldSim::state_hash() const noexcept {
	core::StableHash hasher;
	hasher.u64(static_cast<uint64_t>(m_tick));
	hasher.u64(static_cast<uint64_t>(m_config.seed));
	hasher.u8(static_cast<uint8_t>(m_player_domain));
	hasher.i32(m_player_spawn.x);
	hasher.i32(m_player_spawn.y);

	// --- 五域归属（DomainLayout，行主序） ---
	hasher.u32(m_layout.width());
	hasher.u32(m_layout.height());
	const std::span<const uint8_t> domains = m_layout.tile_domains();
	hasher.u64(static_cast<uint64_t>(domains.size()));
	for (const uint8_t value : domains) {
		hasher.u8(value);
	}

	// --- 地图：biome / surface_flags / qi / blight（浮点取 bit pattern） ---
	hasher.u32(m_map.width());
	hasher.u32(m_map.height());
	hasher.u64(m_map.seed());
	const std::span<const world::MapTile> tiles = m_map.tiles();
	hasher.u64(static_cast<uint64_t>(tiles.size()));
	for (const world::MapTile& tile : tiles) {
		hasher.u8(static_cast<uint8_t>(tile.biome));
		hasher.u8(tile.surface_flags);
		hasher.float_bits(tile.qi);
		hasher.float_bits(tile.blight);
	}

	// --- 全部人类（含死者：死亡本身必须改变哈希） ---
	hasher.u64(static_cast<uint64_t>(m_humans.size()));
	for (const agent::Human& human : m_humans) {
		hasher.u32(human.id.raw());
		hasher.u32(human.tribe.raw());
		hasher.u32(human.settlement.raw());
		hasher.i32(human.pos.x);
		hasher.i32(human.pos.y);
		hasher.u16(human.age_years);
		hasher.u16(human.age_days);
		hasher.u16(human.generation);
		hasher.u8(static_cast<uint8_t>(human.sex));
		for (const int16_t value : human.attrs.values) {
			hasher.value<int16_t>(value);
		}
		for (const data::Bloodline bloodline : human.bloodline_slots) {
			hasher.u8(static_cast<uint8_t>(bloodline));
		}
		hasher.u8(static_cast<uint8_t>(human.loadout.main_hand));
		hasher.u8(static_cast<uint8_t>(human.loadout.off_hand));
		hasher.u8(human.loadout.off_hand_used ? 1u : 0u);
		hasher.i32(human.hp);
		hasher.u8(static_cast<uint8_t>(human.health));
		hasher.u16(human.injury_days);
		hasher.u32(human.traits);
		for (const uint8_t proficiency : human.proficiency) {
			hasher.u8(proficiency);
		}
		hasher.u8(static_cast<uint8_t>(human.intent.kind));
		hasher.i32(human.intent.target.x);
		hasher.i32(human.intent.target.y);
		hasher.u8(static_cast<uint8_t>(human.intent.target_entity.kind));
		hasher.u32(human.intent.target_entity.index);
		hasher.u64(static_cast<uint64_t>(human.intent.committed_until));
		hasher.u8(human.intent.timeout_count);
		hasher.u8(human.alive ? 1u : 0u);
	}

	// --- 全部异兽 ---
	hasher.u64(static_cast<uint64_t>(m_beasts.beasts.size()));
	for (const agent::Beast& beast : m_beasts.beasts) {
		hasher.u32(beast.id.raw());
		hasher.u8(static_cast<uint8_t>(beast.species));
		hasher.i32(beast.pos.x);
		hasher.i32(beast.pos.y);
		hasher.i32(beast.territory_center.x);
		hasher.i32(beast.territory_center.y);
		hasher.u8(beast.territory_radius);
		hasher.u32(beast.hp);
		hasher.u32(beast.hp_max);
		hasher.u16(beast.age_years);
		hasher.u16(beast.kills);
		hasher.u16(beast.mutation_mask);
		hasher.u8(beast.alive ? 1u : 0u);
	}

	// --- 聚落（id/center/radius/pop/stock + 建造/改良/政令/煞气/威望） ---
	hasher.u64(static_cast<uint64_t>(m_settlements.size()));
	for (const tribe::Settlement& settlement : m_settlements) {
		hasher.u32(settlement.id.raw());
		hasher.u32(settlement.owner.raw());
		hasher.i32(settlement.center.x);
		hasher.i32(settlement.center.y);
		hasher.u8(settlement.territory_radius);
		hasher.u16(settlement.population);
		for (const int32_t amount : settlement.stock.amounts) {
			hasher.i32(amount);
		}
		hasher.u8(static_cast<uint8_t>(settlement.mode));
		hasher.u8(static_cast<uint8_t>(settlement.governor_order));
		hasher.u8(settlement.is_capital ? 1u : 0u);
		for (const uint16_t weight : settlement.labor.weights) {
			hasher.u16(weight);
		}
		hasher.u64(static_cast<uint64_t>(settlement.build_queue.size()));
		for (const tribe::BuildOrder& order : settlement.build_queue) {
			hasher.u8(static_cast<uint8_t>(order.building));
			hasher.u16(order.work_days_done);
			hasher.u8(order.completed ? 1u : 0u);
		}
		hasher.u64(static_cast<uint64_t>(settlement.improvements.size()));
		for (const tribe::TileImprovement& improvement : settlement.improvements) {
			hasher.u32(improvement.id.raw());
			hasher.i32(improvement.pos.x);
			hasher.i32(improvement.pos.y);
			hasher.u8(static_cast<uint8_t>(improvement.kind));
		}
		hasher.u64(static_cast<uint64_t>(settlement.jobs.size()));
		for (const tribe::JobAssignment& job : settlement.jobs) {
			hasher.u32(job.human.raw());
			hasher.u8(static_cast<uint8_t>(job.channel));
		}
		hasher.float_bits(settlement.crowd_blight);
		hasher.float_bits(settlement.prestige);
	}

	// --- 部落（tech_mask / researching / research_progress） ---
	hasher.u64(static_cast<uint64_t>(m_tribes.size()));
	for (const tribe::Tribe& tribe_item : m_tribes) {
		hasher.u32(tribe_item.id.raw());
		hasher.u8(tribe_item.is_player ? 1u : 0u);
		hasher.u8(static_cast<uint8_t>(tribe_item.relation));
		hasher.u64(tribe_item.tech_mask);
		hasher.u8(static_cast<uint8_t>(tribe_item.researching));
		hasher.float_bits(tribe_item.research_progress);
		hasher.u8(static_cast<uint8_t>(tribe_item.focus));
		hasher.float_bits(tribe_item.prestige);
		hasher.float_bits(tribe_item.faith_pool);
		hasher.value<int16_t>(tribe_item.fate_points);
		hasher.u16(tribe_item.totem_id);
		hasher.u64(static_cast<uint64_t>(tribe_item.settlements.size()));
		for (const SettlementId settlement_id : tribe_item.settlements) {
			hasher.u32(settlement_id.raw());
		}
	}
	hasher.u64(static_cast<uint64_t>(m_discovered_veins.size()));

	// --- 天道：聚灵 / 天罚 ---
	hasher.u64(static_cast<uint64_t>(m_heaven.next_surge_tick));
	hasher.u32(m_heaven.next_surge_raw_id);
	hasher.u32(m_heaven.next_tribulation_raw_id);
	hasher.u64(static_cast<uint64_t>(m_heaven.surges.size()));
	for (const heaven::QiSurge& surge : m_heaven.surges) {
		hasher.u32(surge.id.raw());
		hasher.i32(surge.center.x);
		hasher.i32(surge.center.y);
		hasher.u8(surge.radius);
		hasher.u16(surge.warn_ticks);
		hasher.u16(surge.active_ticks);
		hasher.u16(surge.elapsed);
		hasher.u8(static_cast<uint8_t>(surge.phase));
		for (const heaven::TreasureKind treasure : surge.treasures) {
			hasher.u8(static_cast<uint8_t>(treasure));
		}
		hasher.u8(surge.treasure_count);
		hasher.u8(surge.contested_by);
	}
	hasher.u64(static_cast<uint64_t>(m_heaven.tribulations.size()));
	for (const heaven::Tribulation& tribulation : m_heaven.tribulations) {
		hasher.u32(tribulation.id.raw());
		hasher.u8(static_cast<uint8_t>(tribulation.target.kind));
		hasher.u32(tribulation.target.index);
		hasher.u8(static_cast<uint8_t>(tribulation.tier));
		hasher.u8(static_cast<uint8_t>(tribulation.cause));
		hasher.u8(static_cast<uint8_t>(tribulation.response));
		hasher.u16(tribulation.warn_ticks);
		hasher.u16(tribulation.elapsed);
		hasher.u8(tribulation.bolts_left);
		hasher.u8(tribulation.bolts_total);
		hasher.i32(tribulation.bolt_power);
		hasher.i32(tribulation.accumulated_damage);
		hasher.u8(tribulation.resolved ? 1u : 0u);
		hasher.u8(tribulation.succeeded ? 1u : 0u);
	}

	// --- 先遣队（pos / arrived / alive / member_count） ---
	hasher.u64(static_cast<uint64_t>(m_vanguards.vanguards.size()));
	for (const tribe::Vanguard& vanguard : m_vanguards.vanguards) {
		hasher.u32(vanguard.id.raw());
		hasher.u32(vanguard.origin.raw());
		for (const HumanId member : vanguard.members) {
			hasher.u32(member.raw());
		}
		hasher.u8(vanguard.member_count);
		hasher.i32(vanguard.pos.x);
		hasher.i32(vanguard.pos.y);
		hasher.i32(vanguard.target.x);
		hasher.i32(vanguard.target.y);
		hasher.u8(vanguard.supplies_days);
		hasher.u16(vanguard.travel_days);
		hasher.u8(vanguard.days_since_encounter);
		hasher.u8(vanguard.arrived ? 1u : 0u);
		hasher.u8(vanguard.settled ? 1u : 0u);
		hasher.u8(vanguard.alive ? 1u : 0u);
	}

	// --- 六条 RNG 流的原始状态：任何随机序列偏移都会改哈希（A6） ---
	hasher.u64(m_rng_world.raw_state());
	hasher.u64(m_rng_terrain.raw_state());
	hasher.u64(m_rng_agent.raw_state());
	hasher.u64(m_rng_tribe.raw_state());
	hasher.u64(m_rng_heaven.raw_state());
	hasher.u64(m_rng_loot.raw_state());

	// --- 发号器与累计计数（确定性整数） ---
	hasher.u32(m_next_human_raw);
	hasher.u32(m_next_tribe_raw);
	hasher.u32(m_next_settlement_raw);
	hasher.u32(m_next_beast_raw);
	hasher.u64(m_raid_count);
	hasher.u64(m_births);
	hasher.u64(m_deaths);
	return hasher.digest();
}

// --- P2.8 私有访问辅助（battle_hook 的冻结头 workaround） --------------------
//
// world_sim.h 是冻结契约（不能加成员 / 友元），而战棋桥接需要写回个体 / 聚落 /
// 部落 / 事件日志。公开 getter 只给 span<const T> / const& 视图，但底层对象本身
// 不是 const 成员（视图的 const 不是对象的 const），因此这里把视图转成可写视图：
// 只去掉 span 元素指针的 const，不改变对象 const 性，属于合法用法
// （tests/unit/test_sim_world.cpp 里也用同一手法注入测试资源）。
namespace detail {

std::span<agent::Human> mutable_humans(WorldSim& sim) noexcept {
	const std::span<const agent::Human> view = sim.humans();
	return std::span<agent::Human>{
		const_cast<agent::Human*>(view.data()),
		view.size(),
	};
}

std::span<agent::Beast> mutable_beasts(WorldSim& sim) noexcept {
	const std::span<const agent::Beast> view = sim.beasts();
	return std::span<agent::Beast>{
		const_cast<agent::Beast*>(view.data()),
		view.size(),
	};
}

std::span<tribe::Settlement> mutable_settlements(WorldSim& sim) noexcept {
	const std::span<const tribe::Settlement> view = sim.settlements();
	return std::span<tribe::Settlement>{
		const_cast<tribe::Settlement*>(view.data()),
		view.size(),
	};
}

tribe::Tribe* mutable_tribe(WorldSim& sim, TribeId id) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	const std::span<const tribe::Tribe> view = sim.tribes();
	for (std::size_t index = 0; index < view.size(); ++index) {
		if (view[index].id == id) {
			return const_cast<tribe::Tribe*>(&view[index]);
		}
	}
	return nullptr;
}

void emit_event(
	WorldSim& sim,
	EventKind kind,
	EntityRef primary,
	TilePos pos,
	TribeId tribe_id,
	SettlementId settlement_id,
	int32_t value,
	int32_t aux
) noexcept {
	EventLog& log = const_cast<EventLog&>(sim.events());
	push_event(log, kind, sim.tick(), primary, pos, tribe_id, settlement_id, value, aux);
}

} // namespace detail

} // namespace core::sim
