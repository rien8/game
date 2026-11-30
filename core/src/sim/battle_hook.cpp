// P2.8 自动战斗 + 世界回写实现：WorldSim 个体 → HuntSetup → run_hunt → 战果回写。
//
// 口径与契约缺口见 battle_hook.h 头注释；本文件只做两件事：
//   1) 装配（WorldSim 个体 → tactics::HuntFighter）；
//   2) 回写（hp / 伤病 / 死亡 / 击杀 / 掉落 / 尤里卡 / 事件）。
//
// 确定性（gate G4 / A6）：
//   * 战斗布局与全部随机来自 run_hunt（BattleSim 的 Tactics 流）；
//   * 掉落随机来自本桥接私有的 Loot 流（battle_seed），不消耗 WorldSim 的 m_rng_*；
//   * 回写只有整数运算，不引入浮点分支；
//   * 同一 (seed, tick, settlement, targets, 世界状态) → 结果逐位一致。

#include "sim/battle_hook.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

#include "agent/attributes.h"
#include "agent/beast.h"
#include "agent/human.h"
#include "base/error.h"
#include "base/ids.h"
#include "base/rng.h"
#include "data/difficulty_defs.h"
#include "data/item_defs.h"
#include "sim/events.h"
#include "tactics/hunt_flow.h"
#include "tribe/loot_flow.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"

namespace core::sim {

namespace {

namespace agent = core::agent;
namespace data = core::data;
namespace tactics = core::tactics;
namespace tribe = core::tribe;

using core::BeastId;
using core::EntityRef;
using core::HumanId;
using core::SettlementId;
using core::TilePos;
using core::TribeId;

// 战棋桥接最多 8v8（HuntSetup 的 player / enemy 容量都是 12 / 8）。
inline constexpr uint8_t TACTICAL_FIGHTER_CAPACITY = 8;
// 非洪荒难度的「战棋倒地 = 重伤休养」天数（与渡劫失败同口径）。
inline constexpr uint16_t TACTICAL_INJURY_DAYS = 30;
// 战棋回合上限（P2.6 默认 400；桥接显式固定，避免默认值漂移影响确定性）。
inline constexpr uint32_t TACTICAL_MAX_TURNS = 400;

// 最近一次桥接战斗的掉落审计（线程局部，单测 / 调试用）。
thread_local HuntLootTrace g_last_loot_trace{};

// --- 参战者构造 -------------------------------------------------------------

[[nodiscard]] constexpr uint16_t clamp_u16(uint32_t value) noexcept {
	return static_cast<uint16_t>(value > 0xFFFFu ? 0xFFFFu : value);
}

// 族人武器：Phase 1 没有装备生成，make_human() 写 Loadout{} = 全默认值（= 未装备）。
// 默认 Loadout 的 main_hand 落到 Weapon 的 0 号（旋龟圆盾，盾是副手定位），不能当
// 猎队主武器；这里把「未装备」映射成 tier-1 短兵「碎骨短斧」（猎户默认武器）。
// 有真实装备后按主手武器参战（HuntFighter 只有一把武器 → 副手不参与）。
[[nodiscard]] core::data::Weapon human_weapon(const agent::Human& human) noexcept {
	const agent::Loadout& loadout = human.loadout;
	const bool weaponless =
		loadout.main_hand == core::data::Weapon::XuanGuiRoundShield && !loadout.off_hand_used;
	return weaponless ? core::data::Weapon::BoneSplittingAxe : loadout.main_hand;
}

// 异兽没有武器 / 技能栏字段（与 Q16 同类的数据缺口）：统一用 tier-1 近战武器
// 「碎骨短斧」作天然爪牙代理，伤害随 力/体 与 SpeciesDef 六维缩放。
[[nodiscard]] constexpr core::data::Weapon beast_weapon() noexcept {
	return core::data::Weapon::BoneSplittingAxe;
}

[[nodiscard]] bool boss_species(core::data::Species species) noexcept {
	const data::BeastTier tier = data::species_def(species).tier;
	return tier == data::BeastTier::YaoKing || tier == data::BeastTier::Calamity;
}

[[nodiscard]] tactics::HuntFighter make_player_fighter(
	const agent::Human& human,
	uint8_t squad
) noexcept {
	const agent::DerivedStats stats = agent::human_stats(human);
	const int32_t max_hp = stats.max_hp < 1 ? 1 : stats.max_hp;
	tactics::HuntFighter fighter{};
	fighter.source = EntityRef::human(human.id);
	fighter.squad = squad;
	fighter.team = tactics::Team::Player;
	fighter.species = data::Species::Count; // 人类哨兵
	fighter.body_size = 1;
	for (std::size_t index = 0; index < fighter.attrs.size(); ++index) {
		const int16_t raw = human.attrs.values[index];
		fighter.attrs[index] = static_cast<uint16_t>(raw < 0 ? 0 : raw);
	}
	const int32_t current_hp = human.hp < 1 ? 1 : (human.hp > max_hp ? max_hp : human.hp);
	fighter.hp_max = clamp_u16(static_cast<uint32_t>(max_hp));
	fighter.hp = clamp_u16(static_cast<uint32_t>(current_hp));
	fighter.weapon = human_weapon(human);
	// skills 留空：技能栏由武器推导（BattleUnit 没有技能字段，P2.6 口径）。
	return fighter;
}

[[nodiscard]] tactics::HuntFighter make_beast_fighter(const agent::Beast& beast) noexcept {
	const data::SpeciesDef& species = data::species_def(beast.species);
	tactics::HuntFighter fighter{};
	fighter.source = EntityRef::beast(beast.id);
	fighter.squad = 0;
	fighter.team = tactics::Team::Enemy;
	fighter.species = beast.species;
	fighter.body_size = species.body_size;
	fighter.attrs = {
		species.base_str,
		species.base_con,
		species.base_agi,
		species.base_spi,
		0,
		0,
	};
	const uint32_t hp_max = beast.hp_max < 1 ? 1u : beast.hp_max;
	uint32_t hp = beast.hp < 1 ? 1u : beast.hp;
	if (hp > hp_max) {
		hp = hp_max;
	}
	fighter.hp_max = clamp_u16(hp_max);
	fighter.hp = clamp_u16(hp);
	fighter.weapon = beast_weapon();
	fighter.is_boss = boss_species(beast.species);
	return fighter;
}

// --- 回写小工具 -------------------------------------------------------------

// 击杀异兽：沿用 world_sim.cpp 的 kill_beast 口径（alive=false / hp=0 + BeastSlain 事件），
// 不物理 erase（BeastId 仍可被天罚 / 事件引用）。
void write_beast_slain(WorldSim& sim, agent::Beast& beast) noexcept {
	if (!beast.alive) {
		return;
	}
	beast.alive = false;
	beast.hp = 0;
	detail::emit_event(
		sim,
		EventKind::BeastSlain,
		EntityRef::beast(beast.id),
		beast.pos,
		TribeId{},
		SettlementId{},
		0,
		0
	);
}

// 永久死亡（仅洪荒）：沿用 world_sim.cpp 的 kill_human 口径——alive=false、hp=0、
// 聚落人口 -1、岗位表移除、Death 事件。契约缺口：m_deaths 是 WorldSim 私有统计量，
// 冻结头下没有访问入口，这里不回写（见 battle_hook.h）。
void write_human_death(WorldSim& sim, agent::Human& human) noexcept {
	if (!human.alive) {
		return;
	}
	human.alive = false;
	human.hp = 0;
	const std::span<tribe::Settlement> settlements = detail::mutable_settlements(sim);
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
	detail::emit_event(
		sim,
		EventKind::Death,
		EntityRef::human(human.id),
		human.pos,
		human.tribe,
		human.settlement,
		0,
		0
	);
}

} // namespace

// --- 公开 API ---------------------------------------------------------------

const HuntLootTrace& last_hunt_loot_trace() noexcept {
	return g_last_loot_trace;
}

HuntBridgeResult run_hunt_battle(
	WorldSim& sim,
	SettlementId settlement_id,
	std::span<const BeastId> targets,
	uint64_t seed
) noexcept {
	// 围猎路径（StartHunt）：倒地按难度全量回写，不设永久死亡预算。
	return run_hunt_battle(sim, settlement_id, targets, seed, HuntBridgeOptions{});
}

HuntBridgeResult run_hunt_battle(
	WorldSim& sim,
	SettlementId settlement_id,
	std::span<const BeastId> targets,
	uint64_t seed,
	const HuntBridgeOptions& options
) noexcept {
	HuntBridgeResult result{};
	g_last_loot_trace = HuntLootTrace{};
	if (!settlement_id.valid()) {
		return result;
	}

	// 1) 聚落（可写视图）。
	tribe::Settlement* settlement = nullptr;
	for (tribe::Settlement& candidate : detail::mutable_settlements(sim)) {
		if (candidate.id == settlement_id) {
			settlement = &candidate;
			break;
		}
	}
	if (settlement == nullptr) {
		return result;
	}

	// 2) 玩家方 = 聚落战力前 8 的活人（战力降序，同分 id 升序，确定性）。
	struct Pick {
		agent::Human* human{nullptr};
		int32_t power{0};
	};
	std::array<Pick, TACTICAL_FIGHTER_CAPACITY> picks{};
	uint8_t player_count = 0;
	for (agent::Human& human : detail::mutable_humans(sim)) {
		if (!human.alive || human.settlement != settlement_id) {
			continue;
		}
		const int32_t power = agent::human_stats(human).power;
		std::size_t position = 0;
		while (position < player_count) {
			const Pick& other = picks[position];
			if (other.power < power
				|| (other.power == power && human.id.raw() < other.human->id.raw())) {
				break;
			}
			++position;
		}
		if (position >= TACTICAL_FIGHTER_CAPACITY) {
			continue;
		}
		const std::size_t last = player_count < TACTICAL_FIGHTER_CAPACITY
									 ? static_cast<std::size_t>(player_count)
									 : TACTICAL_FIGHTER_CAPACITY - 1;
		for (std::size_t index = last; index > position; --index) {
			picks[index] = picks[index - 1];
		}
		picks[position] = Pick{.human = &human, .power = power};
		if (player_count < TACTICAL_FIGHTER_CAPACITY) {
			++player_count;
		}
	}
	if (player_count == 0) {
		return result; // 无人可战 → 调用方退回抽象结算
	}

	// 3) 敌方 = targets 里的活兽（去重、最多 8）。
	std::array<agent::Beast*, TACTICAL_FIGHTER_CAPACITY> enemies{};
	uint8_t enemy_count = 0;
	for (const BeastId wanted : targets) {
		if (enemy_count >= TACTICAL_FIGHTER_CAPACITY) {
			break;
		}
		if (!wanted.valid()) {
			continue;
		}
		bool duplicate = false;
		for (uint8_t index = 0; index < enemy_count; ++index) {
			if (enemies[index]->id == wanted) {
				duplicate = true;
				break;
			}
		}
		if (duplicate) {
			continue;
		}
		agent::Beast* found = nullptr;
		for (agent::Beast& beast : detail::mutable_beasts(sim)) {
			if (beast.id == wanted) {
				found = &beast;
				break;
			}
		}
		if (found == nullptr || !found->alive) {
			continue;
		}
		if (static_cast<std::size_t>(found->species)
			>= static_cast<std::size_t>(data::Species::Count)) {
			continue;
		}
		enemies[enemy_count] = found;
		++enemy_count;
	}
	if (enemy_count == 0) {
		return result; // 目标全灭 → 调用方退回抽象结算
	}

	// 4) 组装 HuntSetup：地图 / 域来自 m_map / m_layout，world_center = 聚落中心。
	const uint64_t battle_seed =
		seed ^ static_cast<uint64_t>(sim.tick()) ^ static_cast<uint64_t>(settlement_id.raw());
	tactics::HuntSetup setup{};
	setup.seed = battle_seed;
	setup.kind = tactics::BattleKind::Hunt;
	setup.size = tactics::FieldSize::Medium;
	setup.world_center = settlement->center;
	setup.map = &sim.map();
	setup.layout = &sim.layout();
	const data::Domain domain = sim.layout().domain_at(settlement->center);
	setup.domain = static_cast<std::size_t>(domain) < static_cast<std::size_t>(data::Domain::Count)
					   ? domain
					   : sim.player_domain();
	setup.max_turns = TACTICAL_MAX_TURNS;
	for (uint8_t index = 0; index < player_count; ++index) {
		setup.players[index] = make_player_fighter(*picks[index].human, index);
	}
	setup.player_count = player_count;
	for (uint8_t index = 0; index < enemy_count; ++index) {
		setup.enemies[index] = make_beast_fighter(*enemies[index]);
	}
	setup.enemy_count = enemy_count;

	// 5) 打一场（AI vs AI）。
	const std::expected<tactics::HuntResult, core::Error> battled = tactics::run_hunt(setup);
	if (!battled.has_value()) {
		return result; // resolved=false，无写回
	}
	const tactics::HuntResult& hunt = *battled;
	result.resolved = true;
	result.player_won = hunt.winner == tactics::Team::Player;
	result.turns = hunt.turns;
	result.battle_hash = hunt.battle_hash;
	result.part_break_mask = hunt.part_break_mask;
	for (uint8_t index = 0; index < hunt.contribution_count; ++index) {
		const tactics::HuntContribution& contribution = hunt.contributions[index];
		if (contribution.squad < result.contribution_damage.size()) {
			result.contribution_damage[contribution.squad] = contribution.damage;
		}
	}
	result.contribution_count = hunt.contribution_count;

	// 6) 玩家方回写：hp / 重伤 / 永久死亡。
	//    options.permadeath_cap 是「本场最多几人伤重不治」的预算：
	//      * 围猎（默认 UINT32_MAX）不限制，hp==0 在洪荒一律永久死亡；
	//      * 兽袭路径传入抽象结算的伤亡预算（见 world_sim.cpp resolve_raids）——
	//        战棋核当前是 hero-scale 数值（P2.6 平衡基线），直接全量回写会把
	//        洪荒人口打崩（A2 复验数据见 P2.8 报告），因此单场永久死亡数按抽象
	//        结算的伤亡上限截断；超出预算的倒地者按「抢回的重伤员」处理
	//        （hp=1 + 重伤 30 天，不死）。这是 P2.8 的平衡缺口 workaround。
	const data::DifficultyDef& difficulty = data::difficulty_def(sim.start_config().difficulty);
	for (uint8_t index = 0; index < player_count; ++index) {
		agent::Human& human = *picks[index].human;
		if (!human.alive) {
			continue; // 防御性：同 tick 内不会发生
		}
		const uint16_t hp = hunt.player_hp[index];
		if (hp > 0) {
			human.hp = static_cast<int32_t>(hp);
			continue;
		}
		const bool fatal =
			difficulty.permadeath_tactics && result.player_dead < options.permadeath_cap;
		if (fatal) {
			++result.player_dead;
			write_human_death(sim, human);
			continue;
		}
		// 安居 / 标准（以及洪荒里超出伤亡预算的倒地者）：战棋倒地 = 重伤休养 30 天
		// （与渡劫失败同口径；hp 回写为 1，避免「alive 且 hp<=0」破坏天罚存活判定）。
		++result.player_wounded;
		human.health = agent::HealthState::Wounded;
		human.injury_days = TACTICAL_INJURY_DAYS;
		human.hp = 1;
		detail::emit_event(
			sim,
			EventKind::Injured,
			EntityRef::human(human.id),
			human.pos,
			human.tribe,
			human.settlement,
			static_cast<int32_t>(TACTICAL_INJURY_DAYS),
			0
		);
	}

	// 7) 敌方回写：战棋 hp==0 → 击杀。HuntResult::enemy_killed 同时覆盖「阵亡」与
	//    「撤离」，而 killed_species 只记阵亡物种（按输入顺序）。按物种序列在候选
	//    目标上顺序回填：同种混合阵亡/撤离时具体个体可能错配（见头注释契约缺口），
	//    但击杀数 / 战利品 / 事件口径与战棋结果一致。
	std::array<bool, TACTICAL_FIGHTER_CAPACITY> dead_target{};
	std::array<uint8_t, TACTICAL_FIGHTER_CAPACITY> candidates{};
	uint8_t candidate_count = 0;
	for (uint8_t index = 0; index < enemy_count; ++index) {
		if (hunt.enemy_killed[index]) {
			candidates[candidate_count] = index;
			++candidate_count;
		}
	}
	for (uint8_t killed = 0; killed < hunt.killed_species_count; ++killed) {
		const data::Species species = hunt.killed_species[killed];
		std::size_t chosen = TACTICAL_FIGHTER_CAPACITY;
		for (uint8_t slot = 0; slot < candidate_count; ++slot) {
			const uint8_t target_index = candidates[slot];
			if (dead_target[target_index]) {
				continue;
			}
			if (enemies[target_index]->species == species) {
				chosen = target_index;
				break;
			}
		}
		if (chosen >= TACTICAL_FIGHTER_CAPACITY) {
			// 物种序列与候选集不一致（不应发生）：按候选顺序兜底，保证击杀数守恒。
			for (uint8_t slot = 0; slot < candidate_count; ++slot) {
				const uint8_t target_index = candidates[slot];
				if (!dead_target[target_index]) {
					chosen = target_index;
					break;
				}
			}
		}
		if (chosen < TACTICAL_FIGHTER_CAPACITY) {
			dead_target[chosen] = true;
		}
	}
	for (uint8_t index = 0; index < enemy_count; ++index) {
		if (dead_target[index]) {
			write_beast_slain(sim, *enemies[index]);
		}
	}
	result.killed_species_count = static_cast<uint8_t>(
		std::min<std::size_t>(hunt.killed_species_count, result.killed_species.size())
	);
	for (uint8_t index = 0; index < result.killed_species_count; ++index) {
		result.killed_species[index] = hunt.killed_species[index];
	}
	result.enemy_killed = result.killed_species_count;

	// 8) 战利品：逐击杀物种 roll_loot → 折算兽材 → 聚落库存；首杀尤里卡。
	//    previous_kills = 本场战斗内该物种此前的击杀数（WorldSim 无物种击杀账本）。
	//    difficulty_loot_mul 借用 difficulty.yield_mul（DifficultyDef 无 loot 字段）。
	const uint16_t loot_mul = static_cast<uint16_t>(difficulty.yield_mul);
	core::Rng loot_rng = core::Rng::from_stream(battle_seed, core::RngStream::Loot);
	std::array<data::Species, HUNT_LOOT_TRACE_CAPACITY> loot_species{};
	uint32_t loot_total = 0;
	for (uint8_t index = 0; index < result.killed_species_count; ++index) {
		const data::Species species = result.killed_species[index];
		uint32_t previous_kills = 0;
		for (uint8_t earlier = 0; earlier < index; ++earlier) {
			if (loot_species[earlier] == species) {
				++previous_kills;
			}
		}
		loot_species[index] = species;
		const tribe::LootContext context{
			.species = species,
			.part_break_mask = hunt.part_break_mask,
			.previous_kills = previous_kills,
			.difficulty_loot_mul = loot_mul,
		};
		const tribe::LootRoll roll = tribe::roll_loot(context, loot_rng);
		uint32_t amount = 0;
		for (std::size_t slot = 0; slot < tribe::LOOT_ROLL_SLOTS; ++slot) {
			amount += static_cast<uint32_t>(roll.amounts[slot]);
		}
		loot_total += amount;
		if (g_last_loot_trace.count < HUNT_LOOT_TRACE_CAPACITY) {
			g_last_loot_trace.records[g_last_loot_trace.count] = HuntLootRecord{
				.species = species,
				.previous_kills = previous_kills,
				.part_break_mask = hunt.part_break_mask,
				.amount = amount,
			};
			++g_last_loot_trace.count;
		}
		// Q28：击杀尤里卡走绝对 culture 点数（species_eureka + apply_eureka）；
		// 科技点亮仍由既有的 step_research 逻辑处理（下一 tick 发 TechResearched）。
		const tribe::EurekaGain gain = tribe::species_eureka(species, previous_kills);
		if (gain.culture > 0) {
			tribe::Tribe* owner = detail::mutable_tribe(sim, settlement->owner);
			if (owner != nullptr && tribe::apply_eureka(*owner, gain)) {
				detail::emit_event(
					sim,
					EventKind::EurekaTriggered,
					EntityRef::settlement(settlement->id),
					settlement->center,
					settlement->owner,
					settlement->id,
					static_cast<int32_t>(gain.tech),
					static_cast<int32_t>(gain.culture)
				);
			}
		}
	}
	result.loot_amount = loot_total;
	if (loot_total > 0) {
		const int32_t loot_stock = static_cast<int32_t>(
			std::min<uint32_t>(loot_total, static_cast<uint32_t>(0x7FFFFFFF))
		);
		tribe::stock_add(settlement->stock, data::ResourceKind::BeastMaterial, loot_stock);
	}

	// 9) 聚合事件（任务口径：CombatResolved.value = 击杀数，HuntResolved.value = 战利品量）。
	detail::emit_event(
		sim,
		EventKind::CombatResolved,
		EntityRef::settlement(settlement->id),
		settlement->center,
		settlement->owner,
		settlement->id,
		static_cast<int32_t>(result.enemy_killed),
		result.player_won ? 1 : 0
	);
	detail::emit_event(
		sim,
		EventKind::HuntResolved,
		EntityRef::settlement(settlement->id),
		settlement->center,
		settlement->owner,
		settlement->id,
		static_cast<int32_t>(result.loot_amount),
		static_cast<int32_t>(result.enemy_killed)
	);
	return result;
}

} // namespace core::sim
