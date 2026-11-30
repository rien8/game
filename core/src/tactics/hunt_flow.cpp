// P2.6 围猎与副本流程实现：战场装配 + 双方 AI 自动战斗 + 结算 + 副本逐层推进。
//
// 确定性口径（gate G4 / A6）：
//   * 建场布局只来自 generate_battlefield()（P2.4 保证同 seed 同参数逐位一致）；
//   * 战斗内所有随机只消耗 BattleSim::rng()（AI 平局抽取 + 命中 / 暴击）；
//   * 单位顺序固定 players → allies → enemies，id 依次为 1..N；
//   * 每战术回合只执行一个动作，遍历 / 目标选择 / 部位选择都不使用容器地址序。
//
// Q29 workaround 与契约缺口见 hunt_flow.h 头注释；本文件对应位置另有注释。

#include "tactics/hunt_flow.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "base/error.h"
#include "base/hex.h"
#include "data/defs_common.h"
#include "data/species_defs.h"
#include "tactics/battle_ai.h"
#include "tactics/battle_roles.h"
#include "tactics/battle_sim.h"
#include "tactics/battle_types.h"
#include "tactics/boss_part.h"

namespace core::tactics {

namespace {

// 部位破坏阈值：妖王一次动作受到的伤害 >= 目标部位当前 hp 的 250‰ 时触发（Q29 简化）。
inline constexpr int32_t BOSS_PART_BREAK_DAMAGE_PER_MILLE = 250;
// 妖王部位时间轴每回合推进量（Q29 workaround：占用本回合行动，tick_advance 取 1）。
inline constexpr uint16_t BOSS_PART_TICK_ADVANCE = 1;

[[nodiscard]] constexpr bool player_side(Team team) noexcept {
	return team == Team::Player || team == Team::Ally;
}

[[nodiscard]] constexpr bool same_side_team(Team lhs, Team rhs) noexcept {
	return player_side(lhs) == player_side(rhs);
}

[[nodiscard]] constexpr bool valid_body_size(uint8_t body_size) noexcept {
	return body_size == 1 || body_size == 3 || body_size == 4 || body_size == 7;
}

// odd-r offset 行主序平面下标（部署格 / 补位格都在界内，越界返回 >= 容量的哨兵）。
[[nodiscard]] std::size_t flat_index_of(HexPos pos, uint32_t width) noexcept {
	const int32_t column = core::hex_offset_col(pos);
	const int32_t row = core::hex_offset_row(pos);
	if (column < 0 || row < 0) {
		return FIELD_MAX_TILES;
	}
	return static_cast<std::size_t>(row) * static_cast<std::size_t>(width)
		   + static_cast<std::size_t>(column);
}

// --- 装配校验 ---------------------------------------------------------------

[[nodiscard]] std::expected<void, core::Error> validate_fighter(
	const HuntFighter& fighter,
	bool enemy_side
) noexcept {
	if (fighter.squad >= HUNT_SQUAD_CAPACITY) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (fighter.hp_max == 0 || !valid_body_size(fighter.body_size)) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (static_cast<std::size_t>(fighter.weapon) >= core::data::WEAPON_COUNT) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (static_cast<std::size_t>(fighter.skill_count) > fighter.skills.size()) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	for (std::size_t index = 0; index < static_cast<std::size_t>(fighter.skill_count); ++index) {
		const core::data::Skill skill = fighter.skills[index];
		if (static_cast<std::size_t>(skill) >= core::data::SKILL_COUNT) {
			return std::unexpected{core::Error::InvalidArgument};
		}
	}
	// 人类用 Species::Count 作哨兵（合法），其余必须 < Count。
	if (static_cast<std::size_t>(fighter.species)
		> static_cast<std::size_t>(core::data::Species::Count)) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	// 妖王部位表需要 SpeciesDef；人类（Count）没有部位数据。
	if (enemy_side && fighter.is_boss && fighter.species == core::data::Species::Count) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	return {};
}

[[nodiscard]] std::expected<void, core::Error> validate_setup(const HuntSetup& setup) noexcept {
	if (setup.player_count == 0 || setup.enemy_count == 0) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (setup.player_count > HUNT_PLAYER_CAPACITY || setup.enemy_count > HUNT_ENEMY_CAPACITY
		|| setup.ally_count > HUNT_ALLY_CAPACITY) {
		return std::unexpected{core::Error::CapacityExceeded};
	}
	if (setup.kind >= BattleKind::Count || setup.size >= FieldSize::Count
		|| setup.domain >= core::data::Domain::Count) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	for (uint8_t index = 0; index < setup.player_count; ++index) {
		std::expected<void, core::Error> checked = validate_fighter(setup.players[index], false);
		if (!checked.has_value()) {
			return std::unexpected{checked.error()};
		}
	}
	for (uint8_t index = 0; index < setup.ally_count; ++index) {
		std::expected<void, core::Error> checked = validate_fighter(setup.allies[index], false);
		if (!checked.has_value()) {
			return std::unexpected{checked.error()};
		}
	}
	for (uint8_t index = 0; index < setup.enemy_count; ++index) {
		std::expected<void, core::Error> checked = validate_fighter(setup.enemies[index], true);
		if (!checked.has_value()) {
			return std::unexpected{checked.error()};
		}
	}
	return {};
}

// --- 单位装配 ---------------------------------------------------------------

// HuntFighter → BattleUnit 映射口径（见头注释）：
//   hp/hp_max、weapon（主副手同武器：HuntFighter 只有一把）、body_size、attrs；
//   speed = clamp(敏捷, 1, 255)（CTB 口径 1000/speed）；
//   intelligence = species_intelligence(species)（人类 1）；aggression = SpeciesDef（人类 50）；
//   flying = fighter.flying || species_is_flying(species)。
[[nodiscard]] BattleUnit make_battle_unit(
	const HuntFighter& fighter,
	uint32_t raw_id,
	Team team,
	HexPos pos
) noexcept {
	BattleUnit unit{};
	unit.id = BattleUnitId::from(raw_id);
	unit.team = team;
	unit.pos = pos;
	unit.hp_max = fighter.hp_max;
	unit.hp = fighter.hp == 0
				  ? fighter.hp_max
				  : (fighter.hp > fighter.hp_max ? fighter.hp_max : fighter.hp);
	unit.ap = 4;
	unit.ap_max = 4;
	const uint32_t agility =
		static_cast<uint32_t>(fighter.attrs[static_cast<std::size_t>(core::data::Attr::Agi)]);
	unit.speed = static_cast<uint8_t>(agility == 0 ? 1u : (agility > 255u ? 255u : agility));
	for (std::size_t index = 0; index < unit.attrs.size(); ++index) {
		const uint32_t value = fighter.attrs[index];
		unit.attrs[index] = static_cast<int16_t>(value > 32767u ? 32767u : value);
	}
	unit.main_hand = fighter.weapon;
	// HuntFighter 只有一把武器：主副手同武器（定位 / 技能栏仍由武器推导）。
	unit.off_hand = fighter.weapon;
	unit.off_hand_used = false;
	unit.body_size = fighter.body_size;
	unit.facing = 0;
	unit.stance = 100;
	unit.stance_max = 100;
	unit.alive = true;

	const std::size_t species_index = static_cast<std::size_t>(fighter.species);
	const bool species_valid = species_index < static_cast<std::size_t>(core::data::Species::Count);
	const bool human = !species_valid || fighter.species == core::data::Species::Count;
	unit.intelligence = human ? uint8_t{1} : species_intelligence(fighter.species);
	unit.aggression = human ? uint8_t{50} : core::data::species_def(fighter.species).aggression;
	unit.taunt = 0;
	unit.threat = 0;
	unit.part_owner = BOSS_PART_NONE;
	unit.flying = fighter.flying || (!human && species_is_flying(fighter.species));
	unit.flight_disabled = false;
	return unit;
}

// --- 建场 -------------------------------------------------------------------

[[nodiscard]] std::expected<HuntBattle, core::Error> assemble_hunt_battle(
	const HuntSetup& setup,
	uint8_t dungeon_layer,
	uint8_t dungeon_layers
) noexcept {
	std::expected<void, core::Error> validated = validate_setup(setup);
	if (!validated.has_value()) {
		return std::unexpected{validated.error()};
	}

	std::expected<Battlefield, core::Error> generated = generate_battlefield(FieldRequest{
		.seed = setup.seed,
		.kind = setup.kind,
		.size = setup.size,
		.world_center = setup.world_center,
		.map = setup.map,
		.layout = setup.layout,
		.domain = setup.domain,
		.dungeon_layer = dungeon_layer,
		.dungeon_layers = dungeon_layers,
	});
	if (!generated.has_value()) {
		return std::unexpected{generated.error()};
	}

	HuntBattle battle{};
	battle.field = std::move(*generated);
	battle.player_count = setup.player_count;
	battle.ally_count = setup.ally_count;
	battle.enemy_count = setup.enemy_count;

	const HexBoard& board = battle.field.board;
	const uint32_t width = board.width();
	const std::size_t total = board.tiles().size();
	if (total == 0 || total > FIELD_MAX_TILES || width == 0) {
		return std::unexpected{core::Error::GenerationFailed};
	}

	std::array<bool, FIELD_MAX_TILES> occupied{};
	const auto reserve_cell = [&occupied, width](HexPos pos) noexcept {
		const std::size_t flat = flat_index_of(pos, width);
		if (flat < occupied.size()) {
			occupied[flat] = true;
		}
	};
	// 敌方部署格先占位：玩家方超出部署格容量时按行主序补格，不得占走对侧部署区。
	for (uint8_t index = 0; index < battle.field.enemy_deploy_count
							 && static_cast<std::size_t>(index)
									< battle.field.enemy_deploy.size();
		 ++index) {
		reserve_cell(battle.field.enemy_deploy[index]);
	}
	const auto next_free_cell = [&board, &occupied, width]() noexcept -> std::optional<HexPos> {
		for (uint32_t row = 0; row < board.height(); ++row) {
			for (uint32_t column = 0; column < board.width(); ++column) {
				const HexPos pos = core::hex_from_offset(
					static_cast<int32_t>(column),
					static_cast<int32_t>(row)
				);
				const std::size_t flat = flat_index_of(pos, width);
				if (flat >= occupied.size() || occupied[flat]) {
					continue;
				}
				if (board.move_cost(pos) == IMPASSABLE_MOVE_COST) {
					continue;
				}
				occupied[flat] = true;
				return pos;
			}
		}
		return std::nullopt;
	};

	uint8_t unit_count = 0;
	uint32_t raw_id = 1;
	// 玩家：先按 player_deploy 次序落位，不够时按行主序补可走格。
	for (uint8_t index = 0; index < setup.player_count; ++index) {
		HexPos pos{};
		if (index < battle.field.player_deploy_count) {
			pos = battle.field.player_deploy[index];
			reserve_cell(pos);
		} else {
			const std::optional<HexPos> free_cell = next_free_cell();
			if (!free_cell.has_value()) {
				return std::unexpected{core::Error::GenerationFailed};
			}
			pos = *free_cell;
		}
		battle.units[unit_count] = make_battle_unit(setup.players[index], raw_id, Team::Player, pos);
		++unit_count;
		++raw_id;
	}
	// 友军：接着玩家继续占用 player_deploy，超出容量后同样按行主序补格。
	for (uint8_t index = 0; index < setup.ally_count; ++index) {
		const uint8_t deploy_slot = static_cast<uint8_t>(setup.player_count + index);
		HexPos pos{};
		if (deploy_slot < battle.field.player_deploy_count) {
			pos = battle.field.player_deploy[deploy_slot];
			reserve_cell(pos);
		} else {
			const std::optional<HexPos> free_cell = next_free_cell();
			if (!free_cell.has_value()) {
				return std::unexpected{core::Error::GenerationFailed};
			}
			pos = *free_cell;
		}
		battle.units[unit_count] = make_battle_unit(setup.allies[index], raw_id, Team::Player, pos);
		++unit_count;
		++raw_id;
	}
	// 异兽：按 enemy_deploy 次序落位（部署格容量恒 >= 8，兜底仍保留补格路径）。
	for (uint8_t index = 0; index < setup.enemy_count; ++index) {
		HexPos pos{};
		if (index < battle.field.enemy_deploy_count) {
			pos = battle.field.enemy_deploy[index];
			reserve_cell(pos);
		} else {
			const std::optional<HexPos> free_cell = next_free_cell();
			if (!free_cell.has_value()) {
				return std::unexpected{core::Error::GenerationFailed};
			}
			pos = *free_cell;
		}
		battle.units[unit_count] = make_battle_unit(setup.enemies[index], raw_id, Team::Enemy, pos);
		++unit_count;
		++raw_id;
	}
	battle.unit_count = unit_count;
	return battle;
}

// --- 妖王部位（Q29 workaround） ---------------------------------------------

struct BossRuntime {
	bool active{false};
	uint8_t unit_index{0};
	BattleUnitId unit_id{};
	// make_boss_parts() 需要可写 BattleUnit&（断翼回写 flying）；BattleSim 只暴露 const
	// 单位视图，这里用局部快照做 owner：部位技能 / 破坏统计可用，断翼禁飞无法回写 sim。
	BattleUnit owner{};
	BossPartSetup parts{};
	uint32_t break_mask{0};
};

struct BossTracker {
	std::array<BossRuntime, HUNT_ENEMY_CAPACITY> entries{};
	uint8_t count{0};

	[[nodiscard]] BossRuntime* find(BattleUnitId id) noexcept {
		for (uint8_t index = 0; index < count; ++index) {
			if (entries[index].unit_id == id) {
				return &entries[index];
			}
		}
		return nullptr;
	}
};

[[nodiscard]] std::expected<void, core::Error> build_boss_tracker(
	const HuntSetup& setup,
	const HuntBattle& battle,
	const BattleSim& sim,
	BossTracker& tracker
) noexcept {
	for (uint8_t enemy_index = 0; enemy_index < setup.enemy_count; ++enemy_index) {
		const HuntFighter& fighter = setup.enemies[enemy_index];
		if (!fighter.is_boss || fighter.body_size < 3) {
			continue;
		}
		const std::size_t species_index = static_cast<std::size_t>(fighter.species);
		if (species_index >= static_cast<std::size_t>(core::data::Species::Count)) {
			continue; // validate_setup 已拒绝；双保险
		}
		const uint8_t unit_index =
			static_cast<uint8_t>(battle.player_count + battle.ally_count + enemy_index);
		if (unit_index >= battle.unit_count) {
			continue;
		}
		BossRuntime& boss = tracker.entries[tracker.count];
		boss.unit_index = unit_index;
		boss.unit_id = battle.units[unit_index].id;
		const BattleUnit* sim_unit = sim.unit(boss.unit_id);
		boss.owner = sim_unit != nullptr ? *sim_unit : battle.units[unit_index];
		std::expected<BossPartSetup, core::Error> made = make_boss_parts(
			core::data::species_def(fighter.species),
			boss.owner,
			setup.seed ^ static_cast<uint64_t>(unit_index)
		);
		if (!made.has_value()) {
			return std::unexpected{made.error()};
		}
		boss.parts = std::move(*made);
		boss.parts.owner = &boss.owner;
		boss.active = boss.parts.part_count > 0;
		++tracker.count;
	}
	return {};
}

// 部位破坏（简化确定口径）：单次动作对妖王的 HP 损失 >= 目标部位当前 hp 的 250‰ 时，
// 对标号 (攻击者小队 + 当前回合数) % part_count 的部位调用 damage_boss_part()。
void apply_boss_part_damage(
	BossRuntime& boss,
	uint8_t squad,
	uint32_t turns,
	uint32_t damage
) noexcept {
	if (!boss.active || damage == 0 || boss.parts.part_count == 0) {
		return;
	}
	const uint32_t part_count = static_cast<uint32_t>(boss.parts.part_count);
	const uint8_t part_index =
		static_cast<uint8_t>((static_cast<uint32_t>(squad) + turns) % part_count);
	if (part_index >= boss.parts.part_count) {
		return;
	}
	BossPart& part = boss.parts.parts[part_index];
	if (part.destroyed) {
		return;
	}
	const int32_t part_hp = part.hp > 0 ? part.hp : 1;
	const int32_t threshold = std::max<int32_t>(
		1,
		part_hp * BOSS_PART_BREAK_DAMAGE_PER_MILLE / 1000
	);
	if (damage < static_cast<uint32_t>(threshold)) {
		return;
	}
	if (damage_boss_part(boss.parts, part_index, static_cast<int32_t>(damage))) {
		boss.break_mask |= (uint32_t{1} << part_index);
	}
}

// 妖王回合：部位到期 → 用该部位技能打最近的玩家单位。
// 返回 true = 本回合行动已被部位技能消耗（调用方 end_turn 后继续）。
// Q29：battle_sim::use_skill 只接受武器技能栏内的战技；部位技能多数不在栏内时
// 返回 false，退回普通 AI 决策（部位 next_act 已在 step 时推进，契约缺口见汇报）。
[[nodiscard]] bool try_boss_part_skill(
	BattleSim& sim,
	BossRuntime& boss,
	BattleUnitId actor_id,
	uint8_t part_index
) noexcept {
	const BattleUnit* actor = sim.unit(actor_id);
	if (actor == nullptr || !actor->alive) {
		return false;
	}
	if (!boss_part_index_valid(boss.parts, part_index)) {
		return false;
	}
	// 最近玩家单位（并列取 id 小者，确定性）。
	const BattleUnit* target = nullptr;
	int32_t best_distance = -1;
	for (const BattleUnit& candidate : sim.units()) {
		if (!candidate.alive || sim.extracted(candidate.id)) {
			continue;
		}
		if (same_side_team(candidate.team, actor->team)) {
			continue;
		}
		const int32_t distance = core::hex_distance(actor->pos, candidate.pos);
		if (target == nullptr || distance < best_distance
			|| (distance == best_distance && candidate.id.raw() < target->id.raw())) {
			best_distance = distance;
			target = &candidate;
		}
	}
	if (target == nullptr) {
		return false;
	}
	const BossPart& part = boss.parts.parts[part_index];
	for (uint8_t slot = 0; slot < part.skill_count && slot < 4; ++slot) {
		const uint32_t skill_id = part.skill_ids[slot];
		if (skill_id >= core::data::SKILL_COUNT) {
			continue;
		}
		if (!boss_part_skill_available(boss.parts, part_index, skill_id)) {
			continue;
		}
		const core::data::Skill skill = static_cast<core::data::Skill>(skill_id);
		if (!skill_available(*actor, skill)) {
			continue; // Q29 契约缺口：部位技能不在武器技能栏内 → 无法经 use_skill 执行
		}
		if (sim.use_skill(actor_id, skill, target->pos).has_value()) {
			return true;
		}
	}
	return false;
}

// --- 贡献度记账 -------------------------------------------------------------

struct ActionSnapshot {
	std::array<uint16_t, HUNT_FIGHTER_CAPACITY> hp{};
	std::array<bool, HUNT_FIGHTER_CAPACITY> active{};

	[[nodiscard]] static ActionSnapshot capture(
		const BattleSim& sim,
		std::span<const BattleUnit> units
	) noexcept {
		ActionSnapshot snapshot{};
		for (std::size_t index = 0; index < units.size() && index < HUNT_FIGHTER_CAPACITY;
			 ++index) {
			snapshot.hp[index] = units[index].hp;
			snapshot.active[index] = units[index].alive && !sim.extracted(units[index].id);
		}
		return snapshot;
	}
};

struct ContributionLedger {
	std::array<uint32_t, HUNT_SQUAD_CAPACITY> damage{};
	std::array<uint32_t, HUNT_SQUAD_CAPACITY> kills{};

	void add(uint8_t squad, uint32_t damage_amount, uint32_t kill_count) noexcept {
		if (squad >= HUNT_SQUAD_CAPACITY) {
			return;
		}
		damage[squad] += damage_amount;
		kills[squad] += kill_count;
	}
};

[[nodiscard]] bool unit_is_player_side(const HuntSetup& setup, uint8_t unit_index) noexcept {
	const uint8_t player_total =
		static_cast<uint8_t>(setup.player_count + setup.ally_count);
	return unit_index < player_total;
}

[[nodiscard]] uint8_t squad_of_unit(const HuntSetup& setup, uint8_t unit_index) noexcept {
	if (unit_index < setup.player_count) {
		return setup.players[unit_index].squad;
	}
	const uint8_t player_total =
		static_cast<uint8_t>(setup.player_count + setup.ally_count);
	if (unit_index < player_total) {
		return setup.allies[unit_index - setup.player_count].squad;
	}
	return 0;
}

[[nodiscard]] std::size_t locate_unit_index(
	std::span<const BattleUnit> units,
	BattleUnitId id
) noexcept {
	const uint32_t raw = id.raw();
	if (raw != BattleUnitId::INVALID) {
		const std::size_t index = static_cast<std::size_t>(raw - 1u);
		if (index < units.size() && units[index].id == id) {
			return index;
		}
	}
	for (std::size_t index = 0; index < units.size(); ++index) {
		if (units[index].id == id) {
			return index;
		}
	}
	return units.size();
}

// 把一次动作对敌方的实际 HP 损失 / 失去战斗能力次数记到攻击者小队；
// 同时对妖王结算部位破坏（Q29 单次伤害近似口径）。
void credit_action(
	const HuntSetup& setup,
	std::span<const BattleUnit> units,
	std::size_t actor_unit_index,
	uint32_t turns,
	const ActionSnapshot& before,
	ContributionLedger& ledger,
	BossTracker& bosses
) noexcept {
	if (actor_unit_index >= HUNT_FIGHTER_CAPACITY) {
		return;
	}
	const uint8_t actor_index = static_cast<uint8_t>(actor_unit_index);
	if (!unit_is_player_side(setup, actor_index)) {
		return;
	}
	const uint8_t squad = squad_of_unit(setup, actor_index);
	for (std::size_t index = 0; index < units.size() && index < HUNT_FIGHTER_CAPACITY; ++index) {
		const uint8_t unit_index = static_cast<uint8_t>(index);
		if (unit_is_player_side(setup, unit_index)) {
			continue;
		}
		const BattleUnit& enemy = units[index];
		const uint32_t damage = before.hp[index] > enemy.hp
									? static_cast<uint32_t>(before.hp[index] - enemy.hp)
									: 0u;
		// 敌方撤离只发生在其自身回合，不会出现在本动作的 HP 差里。
		const bool active_now = enemy.alive;
		if (damage > 0) {
			ledger.add(squad, damage, 0);
			BossRuntime* boss = bosses.find(enemy.id);
			if (boss != nullptr) {
				apply_boss_part_damage(*boss, squad, turns, damage);
			}
		}
		if (before.active[index] && !active_now) {
			ledger.add(squad, 0, 1);
		}
	}
}

// --- 单场流程 ---------------------------------------------------------------

[[nodiscard]] std::expected<HuntResult, core::Error> run_hunt_impl(
	const HuntSetup& setup,
	uint8_t dungeon_layer,
	uint8_t dungeon_layers
) noexcept {
	std::expected<HuntBattle, core::Error> assembled =
		assemble_hunt_battle(setup, dungeon_layer, dungeon_layers);
	if (!assembled.has_value()) {
		return std::unexpected{assembled.error()};
	}
	const HuntBattle& battle = *assembled;

	BattleSetup battle_setup{};
	battle_setup.width = battle.field.board.width();
	battle_setup.height = battle.field.board.height();
	battle_setup.seed = setup.seed;
	battle_setup.units.assign(
		battle.units.begin(),
		battle.units.begin() + static_cast<std::ptrdiff_t>(battle.unit_count)
	);
	const std::span<const BattleTile> tiles = battle.field.board.tiles();
	battle_setup.tiles.assign(tiles.begin(), tiles.end());

	std::expected<BattleSim, core::Error> created = BattleSim::create(battle_setup);
	if (!created.has_value()) {
		return std::unexpected{created.error()};
	}
	BattleSim& sim = *created;
	const std::span<const BattleUnit> units = sim.units();
	if (units.size() != battle.unit_count) {
		return std::unexpected{core::Error::InvalidState};
	}

	BossTracker bosses{};
	std::expected<void, core::Error> boss_status = build_boss_tracker(setup, battle, sim, bosses);
	if (!boss_status.has_value()) {
		return std::unexpected{boss_status.error()};
	}

	const AiTuning& tuning = default_ai_tuning();
	ContributionLedger ledger{};
	Team winner = Team::Enemy;
	bool finished = false;
	uint32_t final_turns = 0;

	while (!finished) {
		const BattleOutcome outcome = sim.outcome();
		final_turns = outcome.turns;
		if (outcome.finished) {
			finished = true;
			winner = outcome.winner;
			break;
		}
		if (final_turns >= setup.max_turns) {
			// 超时 = 未能达成击杀 / 驱逐目标 → 判 Player 未胜（Enemy 胜）。
			finished = true;
			winner = Team::Enemy;
			break;
		}
		const BattleUnitId actor_id = sim.current();
		if (!actor_id.valid()) {
			finished = true;
			winner = Team::Enemy;
			break;
		}
		const std::size_t actor_unit_index = locate_unit_index(units, actor_id);
		if (actor_unit_index >= units.size()) {
			sim.end_turn();
			continue;
		}
		if (!units[actor_unit_index].alive) {
			sim.end_turn();
			continue;
		}

		// 妖王回合：先推部位时间轴；到期部位尝试消耗本回合行动。
		BossRuntime* acting_boss = bosses.find(actor_id);
		if (acting_boss != nullptr && acting_boss->active) {
			const uint8_t part_index =
				step_boss_part_timeline(acting_boss->parts, BOSS_PART_TICK_ADVANCE);
			if (part_index != BOSS_PART_NONE
				&& try_boss_part_skill(sim, *acting_boss, actor_id, part_index)) {
				sim.end_turn();
				continue;
			}
		}

		const ActionSnapshot before = ActionSnapshot::capture(sim, units);
		const AiDecision decision = decide_unit_action(
			sim.board(),
			units,
			actor_id.raw(),
			nullptr, // 部位技能由上面的时间轴入口执行（Q29），普通决策只用武器技能栏
			tuning,
			sim.rng()
		);

		bool action_ok = false;
		bool advanced = false;
		switch (decision.action) {
			case AiAction::Move: {
				action_ok = sim.move(actor_id, decision.move_to).has_value();
				break;
			}
			case AiAction::Attack: {
				const BattleUnitId target_id = BattleUnitId::from(decision.target_unit);
				const BattleUnit* target = sim.unit(target_id);
				if (target != nullptr && target->alive
					&& !same_side_team(target->team, units[actor_unit_index].team)) {
					action_ok = sim.attack(actor_id, target_id).has_value();
				}
				break;
			}
			case AiAction::Skill: {
				const BattleUnit* caster = sim.unit(actor_id);
				if (caster != nullptr) {
					const BattleSkillBar bar = skill_bar(*caster);
					if (decision.skill_index < bar.count) {
						const core::data::Skill skill = bar.skills[decision.skill_index];
						const BattleUnit* target =
							sim.unit(BattleUnitId::from(decision.target_unit));
						if (target != nullptr) {
							action_ok =
								sim.use_skill(actor_id, skill, target->pos).has_value();
						}
					}
				}
				break;
			}
			case AiAction::Defend: {
				action_ok = sim.defend(actor_id).has_value();
				break;
			}
			case AiAction::Flee: {
				const BattleUnit* self = sim.unit(actor_id);
				bool reached = self != nullptr;
				if (self != nullptr && !(decision.move_to == self->pos)) {
					reached = sim.move(actor_id, decision.move_to).has_value();
				}
				if (reached) {
					action_ok = sim.retreat(actor_id).has_value();
					advanced = action_ok; // retreat 内部已把行动权推进到下一单位
				}
				break;
			}
			case AiAction::Count:
			default:
				break;
		}

		credit_action(setup, units, actor_unit_index, final_turns, before, ledger, bosses);

		if (!action_ok) {
			// 任何执行错误都不崩溃：Defend → wait 兜底（wait 内部会推进时间轴）。
			const bool defended = sim.defend(actor_id).has_value();
			if (!defended && sim.wait(actor_id).has_value()) {
				advanced = true;
			}
		}
		if (!advanced) {
			const BattleUnit* actor_after = sim.unit(actor_id);
			// 只有行动者仍是当前单位时才 end_turn：借机攻击等导致行动者阵亡时，
			// 死亡单位已移出时间轴，时间轴已指到下一单位，再 end_turn 会跳过别人。
			if (sim.current() == actor_id && actor_after != nullptr && actor_after->alive) {
				sim.end_turn();
			}
		}
	}

	HuntResult result{};
	result.finished = true;
	result.winner = winner;
	result.turns = final_turns;
	// HuntResult::battle_hash 是契约给定的 uint32（BattleSim::state_hash() 为 uint64）：
	// 取低 32 位，确定性只要求同 setup 两次调用逐位一致。
	result.battle_hash = static_cast<uint32_t>(sim.state_hash());
	for (uint8_t index = 0; index < setup.player_count; ++index) {
		const BattleUnitId id = battle.units[index].id;
		const BattleUnit* unit = sim.unit(id);
		if (unit == nullptr) {
			continue;
		}
		result.player_hp[index] = unit->hp;
		result.player_survived[index] = unit->alive;
		result.player_extracted[index] = sim.extracted(id);
	}
	for (uint8_t index = 0; index < setup.enemy_count; ++index) {
		const uint8_t unit_index =
			static_cast<uint8_t>(battle.player_count + battle.ally_count + index);
		const BattleUnitId id = battle.units[unit_index].id;
		const BattleUnit* unit = sim.unit(id);
		result.enemy_killed[index] = unit == nullptr || !unit->alive || sim.extracted(id);
		// killed_species 只记「击杀」（死亡）；被驱逐（撤离）的异兽不产战利品。
		const core::data::Species species = setup.enemies[index].species;
		if (unit != nullptr && !unit->alive
			&& static_cast<std::size_t>(species)
				   < static_cast<std::size_t>(core::data::Species::Count)
			&& result.killed_species_count < HUNT_ENEMY_CAPACITY) {
			result.killed_species[result.killed_species_count] = species;
			++result.killed_species_count;
		}
	}
	for (uint8_t index = 0; index < bosses.count; ++index) {
		result.part_break_mask |= bosses.entries[index].break_mask;
	}

	// 贡献度：参战玩家方小队（squad 升序），含友军；敌方不参与。
	std::array<bool, HUNT_SQUAD_CAPACITY> squads_present{};
	for (uint8_t index = 0; index < battle.unit_count; ++index) {
		if (!unit_is_player_side(setup, index)) {
			continue;
		}
		squads_present[squad_of_unit(setup, index)] = true;
	}
	for (uint8_t squad = 0; squad < HUNT_SQUAD_CAPACITY; ++squad) {
		if (!squads_present[squad]) {
			continue;
		}
		const uint32_t damage = ledger.damage[squad];
		const uint32_t kills = ledger.kills[squad];
		result.contributions[result.contribution_count] = HuntContribution{
			.squad = squad,
			.damage = damage,
			.kills = kills,
			.score = damage + kills * HUNT_KILL_SCORE,
		};
		++result.contribution_count;
	}
	return result;
}

} // namespace

// --- 公开 API ---------------------------------------------------------------

std::expected<HuntBattle, core::Error> build_hunt_battle(const HuntSetup& setup) noexcept {
	const uint8_t layers = setup.kind == BattleKind::Dungeon ? uint8_t{2} : uint8_t{1};
	const uint8_t layer = 0;
	return assemble_hunt_battle(setup, layer, layers);
}

std::expected<HuntResult, core::Error> run_hunt(const HuntSetup& setup) noexcept {
	// 单层副本没有层号入参（HuntSetup 缺口）：按 layer 0 / 2 层生成。
	const uint8_t layers = setup.kind == BattleKind::Dungeon ? uint8_t{2} : uint8_t{1};
	const uint8_t layer = 0;
	return run_hunt_impl(setup, layer, layers);
}

std::expected<DungeonRunResult, core::Error> run_dungeon(
	const DungeonRunSetup& setup
) noexcept {
	if (setup.floor_count == 0) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (setup.floor_count > HUNT_FLOOR_CAPACITY) {
		return std::unexpected{core::Error::CapacityExceeded};
	}
	const uint8_t party_count = setup.floors[0].player_count;
	if (party_count == 0) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (party_count > HUNT_PLAYER_CAPACITY) {
		return std::unexpected{core::Error::CapacityExceeded};
	}
	// 同一支队伍逐层推进：各层 player_count 必须一致；每层单独做完整校验。
	for (uint8_t floor = 0; floor < setup.floor_count; ++floor) {
		std::expected<void, core::Error> validated = validate_setup(setup.floors[floor]);
		if (!validated.has_value()) {
			return std::unexpected{validated.error()};
		}
		if (setup.floors[floor].player_count != party_count) {
			return std::unexpected{core::Error::InvalidArgument};
		}
	}

	std::array<uint16_t, HUNT_PLAYER_CAPACITY> carried_hp{};
	std::array<bool, HUNT_PLAYER_CAPACITY> carried_alive{};
	for (uint8_t index = 0; index < party_count; ++index) {
		const HuntFighter& fighter = setup.floors[0].players[index];
		carried_hp[index] = fighter.hp == 0
								? fighter.hp_max
								: (fighter.hp > fighter.hp_max ? fighter.hp_max : fighter.hp);
		carried_alive[index] = true;
	}

	DungeonRunResult result{};
	bool cleared = true;
	for (uint8_t floor = 0; floor < setup.floor_count; ++floor) {
		HuntSetup effective = setup.floors[floor];
		effective.kind = BattleKind::Dungeon; // 副本层固定按模板战场生成

		// 倒地（hp==0 / 未存活）者不加入本层，也不复活。
		std::array<HuntFighter, HUNT_PLAYER_CAPACITY> filtered_players{};
		std::array<uint8_t, HUNT_PLAYER_CAPACITY> source_index{};
		uint8_t filtered_count = 0;
		for (uint8_t index = 0; index < party_count; ++index) {
			if (!carried_alive[index]) {
				continue;
			}
			HuntFighter fighter = effective.players[index];
			fighter.hp = carried_hp[index] > fighter.hp_max ? fighter.hp_max : carried_hp[index];
			filtered_players[filtered_count] = fighter;
			source_index[filtered_count] = index;
			++filtered_count;
		}
		if (filtered_count == 0) {
			cleared = false;
			break;
		}
		effective.players = filtered_players;
		effective.player_count = filtered_count;

		std::expected<HuntResult, core::Error> floor_run =
			run_hunt_impl(effective, floor, setup.floor_count);
		if (!floor_run.has_value()) {
			return std::unexpected{floor_run.error()};
		}

		// 结果数组按「原始队伍下标」映射回去：未参战的倒地者保持 0 / false。
		HuntResult mapped = *floor_run;
		for (uint8_t index = 0; index < HUNT_PLAYER_CAPACITY; ++index) {
			mapped.player_hp[index] = 0;
			mapped.player_survived[index] = false;
			mapped.player_extracted[index] = false;
		}
		for (uint8_t slot = 0; slot < filtered_count; ++slot) {
			const uint8_t source = source_index[slot];
			mapped.player_hp[source] = floor_run->player_hp[slot];
			mapped.player_survived[source] = floor_run->player_survived[slot];
			mapped.player_extracted[source] = floor_run->player_extracted[slot];
		}
		result.floors[floor] = mapped;
		++result.floor_count;
		for (uint8_t contribution = 0; contribution < mapped.contribution_count;
			 ++contribution) {
			result.total_damage += mapped.contributions[contribution].damage;
			result.total_kills += mapped.contributions[contribution].kills;
		}

		std::array<bool, HUNT_PLAYER_CAPACITY> now_alive{};
		for (uint8_t slot = 0; slot < filtered_count; ++slot) {
			const uint8_t source = source_index[slot];
			carried_hp[source] = mapped.player_hp[source];
			const bool alive = mapped.player_survived[source] && mapped.player_hp[source] > 0;
			carried_alive[source] = alive;
			now_alive[source] = alive;
		}
		if (mapped.winner != Team::Player) {
			cleared = false;
			break;
		}
		bool any_alive = false;
		for (uint8_t index = 0; index < party_count; ++index) {
			if (now_alive[index]) {
				any_alive = true;
				break;
			}
		}
		if (!any_alive) {
			cleared = false;
			break;
		}
		// 层间不完全回血：存活者 hp += hp_max * heal_per_mille / 1000（封顶 hp_max）；
		// 倒地者 carried_alive 已是 false，不再参与后续层。
		if (floor + 1 < setup.floor_count) {
			const HuntSetup& next_floor = setup.floors[floor + 1];
			for (uint8_t index = 0; index < party_count; ++index) {
				if (!now_alive[index]) {
					continue;
				}
				const uint16_t next_hp_max = next_floor.players[index].hp_max;
				const uint32_t heal = static_cast<uint32_t>(next_hp_max)
									  * static_cast<uint32_t>(setup.heal_per_mille) / 1000u;
				uint32_t healed = static_cast<uint32_t>(carried_hp[index]) + heal;
				if (healed > static_cast<uint32_t>(next_hp_max)) {
					healed = next_hp_max;
				}
				carried_hp[index] = static_cast<uint16_t>(healed);
			}
		}
	}
	result.cleared = cleared && result.floor_count == setup.floor_count;
	return result;
}

} // namespace core::tactics
