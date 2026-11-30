// 异兽战棋 AI 实现 (P2.5)：威胁表 / 目标选择 / 技能选择 / AP 最短路移动 / 防御撤离。
//
// 热路径约定（AGENT.md §1.3）：单次决策的临时容器只在栈上或一次 reserve；
// 全程整数运算（无浮点分支），遍历顺序固定，平局随机只从传入 core::Rng 取。

#include "tactics/battle_ai.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "base/fixed_types.h"
#include "base/hex.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/skill_defs.h"
#include "data/species_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_combat.h"
#include "tactics/battle_roles.h"
#include "tactics/battle_types.h"
#include "tactics/boss_part.h"

namespace core::tactics {

namespace {

// 不可达哨兵（与 BattleSim 内部 move_infinite() 同语义）。
constexpr uint32_t NO_MOVE_COST = std::numeric_limits<uint32_t>::max();
// 无可用武器攻击/技能时的期望伤害分值。
constexpr int32_t NO_DAMAGE_SCORE = -1;

[[nodiscard]] constexpr bool player_side(Team team) noexcept {
	return team == Team::Player || team == Team::Ally;
}

[[nodiscard]] constexpr bool same_side(Team lhs, Team rhs) noexcept {
	return player_side(lhs) == player_side(rhs);
}

[[nodiscard]] constexpr bool hostile_side(Team lhs, Team rhs) noexcept {
	return !same_side(lhs, rhs);
}

[[nodiscard]] constexpr int32_t clamp_i32(int32_t value, int32_t lo, int32_t hi) noexcept {
	return value < lo ? lo : (value > hi ? hi : value);
}

[[nodiscard]] std::size_t find_unit_index(
	std::span<const BattleUnit> units,
	uint32_t raw_id
) noexcept {
	for (std::size_t index = 0; index < units.size(); ++index) {
		if (units[index].id.raw() == raw_id) {
			return index;
		}
	}
	return units.size();
}

[[nodiscard]] constexpr bool flying_of(const BattleUnit& unit) noexcept {
	return unit.flying && !unit.flight_disabled;
}

// 与 battle_combat.cpp 的 attack_attribute_bonus 同公式（该函数是文件内部实现）。
[[nodiscard]] int32_t attack_attribute_bonus(const BattleUnit& attacker) noexcept {
	const std::size_t weapon_index = static_cast<std::size_t>(attacker.main_hand);
	if (weapon_index >= core::data::WEAPON_COUNT) {
		return 0;
	}
	const core::data::WeaponDef& weapon = core::data::WEAPON_DEFS[weapon_index];
	int32_t bonus = 0;
	for (const core::data::AttrScale& scale : weapon.scaling) {
		const std::size_t attr_index = static_cast<std::size_t>(scale.attr);
		if (attr_index >= attacker.attrs.size()) {
			continue;
		}
		const int16_t raw = attacker.attrs[attr_index];
		const int32_t value = raw > 0 ? static_cast<int32_t>(raw) : 0;
		bonus += value * static_cast<int32_t>(scale.per_mille) / 100;
	}
	return bonus;
}

// 期望伤害（确定性估计，用于威胁表与技能比较）：
//   威力 × (1000 + 属性加成) / 1000 − 护甲 → 元素克制；不含命中/暴击/朝向随机。
[[nodiscard]] int32_t estimated_skill_damage(
	const BattleUnit& attacker,
	const BattleUnit& target,
	const core::data::SkillDef& skill
) noexcept {
	int32_t damage = core::apply_per_mille_32(
		static_cast<int32_t>(skill.power),
		core::PER_MILLE_ONE + attack_attribute_bonus(attacker)
	);
	damage -= unit_armor(target);
	if (damage < 0) {
		damage = 0;
	}
	damage = core::apply_per_mille_32(
		damage,
		element_advantage_mul_per_mille(
			attack_element(attacker, skill),
			attack_element(target, skill)
		)
	);
	return damage < 1 ? 1 : damage;
}

[[nodiscard]] int32_t weapon_range_min(const BattleUnit& unit) noexcept {
	const std::size_t weapon_index = static_cast<std::size_t>(unit.main_hand);
	if (weapon_index >= core::data::WEAPON_COUNT) {
		return 1;
	}
	return static_cast<int32_t>(core::data::WEAPON_DEFS[weapon_index].range_min);
}

[[nodiscard]] int32_t weapon_range_max(
	const HexBoard& board,
	const BattleUnit& unit
) noexcept {
	const std::size_t weapon_index = static_cast<std::size_t>(unit.main_hand);
	if (weapon_index >= core::data::WEAPON_COUNT) {
		return 1;
	}
	const core::data::WeaponDef& weapon = core::data::WEAPON_DEFS[weapon_index];
	const BattleTile* tile = board.tile_at(unit.pos);
	const uint8_t height = tile != nullptr ? tile->height : 0;
	return static_cast<int32_t>(weapon.range_max)
		   + role_range_bonus(role_of(unit), height);
}

[[nodiscard]] bool in_weapon_range(
	const HexBoard& board,
	const BattleUnit& attacker,
	HexPos target_pos
) noexcept {
	const int32_t distance = core::hex_distance(attacker.pos, target_pos);
	return distance >= weapon_range_min(attacker)
		   && distance <= weapon_range_max(board, attacker);
}

// 技能射程：min 取技能表；max 被当前武器有效射程截断（与 battle_sim.cpp 同口径）。
[[nodiscard]] bool skill_in_range(
	const HexBoard& board,
	const BattleUnit& caster,
	const core::data::SkillDef& def,
	HexPos target_pos
) noexcept {
	const int32_t min_range = static_cast<int32_t>(def.range_min);
	const int32_t max_range = def.range_max < weapon_range_max(board, caster)
								  ? static_cast<int32_t>(def.range_max)
								  : weapon_range_max(board, caster);
	if (min_range > max_range) {
		return false;
	}
	const int32_t distance = core::hex_distance(caster.pos, target_pos);
	return distance >= min_range && distance <= max_range;
}

// 部位技能是妖兽自身肢体/吐息，不受手持武器射程限制，只用技能表射程。
[[nodiscard]] bool part_skill_in_range(
	const BattleUnit& caster,
	const core::data::SkillDef& def,
	HexPos target_pos
) noexcept {
	const int32_t distance = core::hex_distance(caster.pos, target_pos);
	return distance >= static_cast<int32_t>(def.range_min)
		   && distance <= static_cast<int32_t>(def.range_max);
}

[[nodiscard]] bool occupied_by_other(
	std::span<const BattleUnit> units,
	HexPos pos,
	uint32_t ignore_id
) noexcept {
	for (const BattleUnit& unit : units) {
		if (unit.id.raw() == ignore_id) {
			continue;
		}
		if (!unit.alive) {
			continue;
		}
		if (unit.pos == pos) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool in_enemy_zoc(
	const HexBoard& board,
	std::span<const BattleUnit> units,
	HexPos pos,
	Team mover_team
) noexcept {
	(void)board;
	for (const BattleUnit& other : units) {
		if (!other.alive || same_side(other.team, mover_team)) {
			continue;
		}
		if (!role_has_zoc(role_of(other))) {
			continue;
		}
		if (core::hex_distance(other.pos, pos) == 1) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool on_board_edge(const HexBoard& board, HexPos pos) noexcept {
	const int32_t col = core::hex_offset_col(pos);
	const int32_t row = core::hex_offset_row(pos);
	if (col < 0 || row < 0) {
		return false;
	}
	const int32_t width = static_cast<int32_t>(board.width());
	const int32_t height = static_cast<int32_t>(board.height());
	if (col >= width || row >= height) {
		return false;
	}
	return col == 0 || row == 0 || col == width - 1 || row == height - 1;
}

// exact odd-r offset 顺序（(col,row) 升序）的扁平下标；调用前必须 in_bounds。
[[nodiscard]] std::size_t flat_slot(HexPos pos, uint32_t width) noexcept {
	const int32_t col = core::hex_offset_col(pos);
	const int32_t row = core::hex_offset_row(pos);
	return static_cast<std::size_t>(row) * static_cast<std::size_t>(width)
		   + static_cast<std::size_t>(col);
}

// 优先级队列节点（内部小聚合体，不作为公开返回值，AGENT.md R3 允许）。
struct MoveCell {
	uint32_t cost{};
	HexPos pos{};
};

// 与 BattleSim::fill_move_grid 同口径的 AP 最短路：
//   地形耗 + 离开敌方 Tank 相邻格每步 +1（ZOC 附加费）；阻挡格与占用格不可进入。
// 只算距离（AI 不需要路径），确定性映射回可达格集合。
void fill_move_costs(
	const HexBoard& board,
	std::span<const BattleUnit> units,
	const BattleUnit& mover,
	uint32_t budget,
	std::vector<uint32_t>& distance
) noexcept {
	const std::size_t total =
		static_cast<std::size_t>(board.width()) * static_cast<std::size_t>(board.height());
	distance.assign(total, NO_MOVE_COST);
	if (total == 0 || !board.in_bounds(mover.pos)) {
		return;
	}
	const uint32_t width = board.width();
	const bool flying = flying_of(mover);
	const std::size_t start_slot = flat_slot(mover.pos, width);
	distance[start_slot] = 0;

	std::vector<MoveCell> pending;
	pending.reserve(64);
	pending.push_back(MoveCell{.cost = 0, .pos = mover.pos});
	while (!pending.empty()) {
		// 线性取最小 cost（预算 <= AP <= 255，候选集很小）；并列按 (col,row) 升序。
		std::size_t best_index = 0;
		for (std::size_t index = 1; index < pending.size(); ++index) {
			const MoveCell& candidate = pending[index];
			const MoveCell& current = pending[best_index];
			bool better = candidate.cost < current.cost;
			if (!better && candidate.cost == current.cost) {
				const int32_t candidate_col = core::hex_offset_col(candidate.pos);
				const int32_t current_col = core::hex_offset_col(current.pos);
				better = candidate_col < current_col
						 || (candidate_col == current_col
							 && core::hex_offset_row(candidate.pos)
									< core::hex_offset_row(current.pos));
			}
			if (better) {
				best_index = index;
			}
		}
		const MoveCell node = pending[best_index];
		pending[best_index] = pending.back();
		pending.pop_back();
		const std::size_t node_slot = flat_slot(node.pos, width);
		if (node.cost > distance[node_slot]) {
			continue; // 过期节点
		}
		const uint32_t surcharge =
			in_enemy_zoc(board, units, node.pos, mover.team) ? 1u : 0u;
		for (std::size_t direction = 0; direction < core::HEX_DIRECTION_COUNT; ++direction) {
			const HexPos next = core::hex_neighbor(node.pos, direction);
			const uint8_t step_cost = board.move_cost(next, flying);
			if (step_cost == IMPASSABLE_MOVE_COST) {
				continue;
			}
			if (occupied_by_other(units, next, mover.id.raw())) {
				continue;
			}
			const uint32_t candidate =
				node.cost + static_cast<uint32_t>(step_cost) + surcharge;
			if (candidate > budget) {
				continue;
			}
			const std::size_t next_slot = flat_slot(next, width);
			if (candidate >= distance[next_slot]) {
				continue;
			}
			distance[next_slot] = candidate;
			pending.push_back(MoveCell{.cost = candidate, .pos = next});
		}
	}
}

struct MoveChoice {
	bool found{false};
	HexPos pos{};
};

// 选一个「可达且与目标六角距离严格更小」的格子；并列按 odd-r offset 顺序取先者。
[[nodiscard]] MoveChoice choose_step_toward(
	const HexBoard& board,
	std::span<const BattleUnit> units,
	const BattleUnit& mover,
	HexPos target_pos
) noexcept {
	MoveChoice choice{};
	if (mover.ap == 0 || !board.in_bounds(mover.pos)) {
		return choice;
	}
	std::vector<uint32_t> distance;
	fill_move_costs(board, units, mover, static_cast<uint32_t>(mover.ap), distance);
	const uint32_t width = board.width();
	int32_t best_distance = core::hex_distance(mover.pos, target_pos);
	for (uint32_t row = 0; row < board.height(); ++row) {
		for (uint32_t col = 0; col < board.width(); ++col) {
			const HexPos pos = core::hex_from_offset(
				static_cast<int32_t>(col),
				static_cast<int32_t>(row)
			);
			const std::size_t slot =
				static_cast<std::size_t>(row) * static_cast<std::size_t>(width)
				+ static_cast<std::size_t>(col);
			if (distance[slot] > static_cast<uint32_t>(mover.ap)) {
				continue;
			}
			if (pos != mover.pos && occupied_by_other(units, pos, mover.id.raw())) {
				continue;
			}
			const int32_t candidate_distance = core::hex_distance(pos, target_pos);
			if (candidate_distance < best_distance) {
				best_distance = candidate_distance;
				choice.pos = pos;
				choice.found = true;
			}
		}
	}
	return choice;
}

// 撤离格：棋盘边缘（与 BattleSim::on_extraction_tile 同口径）；取 AP 内代价最小的边缘格。
[[nodiscard]] MoveChoice choose_flee_cell(
	const HexBoard& board,
	std::span<const BattleUnit> units,
	const BattleUnit& mover
) noexcept {
	MoveChoice choice{};
	if (!board.in_bounds(mover.pos)) {
		return choice;
	}
	if (on_board_edge(board, mover.pos)) {
		choice.found = true;
		choice.pos = mover.pos;
		return choice;
	}
	if (mover.ap == 0) {
		return choice;
	}
	std::vector<uint32_t> distance;
	fill_move_costs(board, units, mover, static_cast<uint32_t>(mover.ap), distance);
	const uint32_t width = board.width();
	uint32_t best_cost = NO_MOVE_COST;
	for (uint32_t row = 0; row < board.height(); ++row) {
		for (uint32_t col = 0; col < board.width(); ++col) {
			const HexPos pos = core::hex_from_offset(
				static_cast<int32_t>(col),
				static_cast<int32_t>(row)
			);
			if (!on_board_edge(board, pos)) {
				continue;
			}
			const std::size_t slot =
				static_cast<std::size_t>(row) * static_cast<std::size_t>(width)
				+ static_cast<std::size_t>(col);
			if (distance[slot] > static_cast<uint32_t>(mover.ap)) {
				continue;
			}
			if (pos != mover.pos && occupied_by_other(units, pos, mover.id.raw())) {
				continue;
			}
			if (distance[slot] < best_cost) {
				best_cost = distance[slot];
				choice.found = true;
				choice.pos = pos;
			}
		}
	}
	return choice;
}

struct TargetChoice {
	uint32_t unit_id{AI_NO_TARGET};
	bool found{false};
};

// 目标选择：威胁分最高者；并列时用 rng 抽取（同 seed 逐位一致）。
// require_in_weapon_range = true 时只在「当前武器射程内」的敌对单位里选。
[[nodiscard]] TargetChoice choose_target(
	const HexBoard& board,
	std::span<const BattleUnit> units,
	const BattleUnit& actor,
	const AiTuning& tuning,
	core::Rng& rng,
	bool require_in_weapon_range
) noexcept {
	int32_t best_score = std::numeric_limits<int32_t>::lowest();
	uint32_t tie_count = 0;
	for (const BattleUnit& candidate : units) {
		if (candidate.id == actor.id || !candidate.alive) {
			continue;
		}
		if (!hostile_side(candidate.team, actor.team)) {
			continue;
		}
		if (!board.in_bounds(candidate.pos)) {
			continue;
		}
		if (require_in_weapon_range && !in_weapon_range(board, actor, candidate.pos)) {
			continue;
		}
		const int32_t score = threat_score(actor, candidate, board, tuning);
		if (score > best_score) {
			best_score = score;
			tie_count = 1;
		} else if (score == best_score) {
			++tie_count;
		}
	}
	if (tie_count == 0) {
		return TargetChoice{};
	}
	uint32_t pick = 0;
	if (tie_count > 1) {
		pick = rng.below(tie_count);
	}
	uint32_t seen = 0;
	for (const BattleUnit& candidate : units) {
		if (candidate.id == actor.id || !candidate.alive) {
			continue;
		}
		if (!hostile_side(candidate.team, actor.team)) {
			continue;
		}
		if (!board.in_bounds(candidate.pos)) {
			continue;
		}
		if (require_in_weapon_range && !in_weapon_range(board, actor, candidate.pos)) {
			continue;
		}
		if (threat_score(actor, candidate, board, tuning) != best_score) {
			continue;
		}
		if (seen == pick) {
			return TargetChoice{.unit_id = candidate.id.raw(), .found = true};
		}
		++seen;
	}
	return TargetChoice{};
}

struct SkillChoice {
	bool found{false};
	uint8_t part_index{AI_NO_PART};
	uint8_t skill_index{0};
	int32_t score{NO_DAMAGE_SCORE};
};

// 挑「能命中（射程内）+ 冷却/AP 允许 + 期望伤害最高」的技能：
//   * 普通技能栏来自 battle_roles::skill_bar(actor)（武器决定技能）；
//   * 部位技能来自 BossPartSetup，额外乘 boss_part_priority_per_mille；
//   * 纯功能技（power == 0）不在本阶段选择范围（治疗/增益留给 P2.6 行为原语）。
[[nodiscard]] SkillChoice choose_skill(
	const HexBoard& board,
	const BattleUnit& actor,
	const BattleUnit& target,
	const BossPartSetup* boss_parts,
	const AiTuning& tuning
) noexcept {
	SkillChoice choice{};

	// 1) 武器技能栏。
	const BattleSkillBar bar = skill_bar(actor);
	for (uint8_t slot = 0; slot < bar.count; ++slot) {
		const core::data::Skill skill = bar.skills[slot];
		const std::size_t skill_index = static_cast<std::size_t>(skill);
		if (skill_index >= core::data::SKILL_COUNT) {
			continue;
		}
		const core::data::SkillDef& def = core::data::SKILL_DEFS[skill_index];
		if (def.power == 0) {
			continue; // 本阶段 AI 只选伤害技
		}
		if (actor.cooldowns[skill_index] > 0) {
			continue; // 冷却中不可用
		}
		if (actor.ap < def.ap_cost) {
			continue; // AP 不足
		}
		if (!skill_in_range(board, actor, def, target.pos)) {
			continue;
		}
		const int32_t score = estimated_skill_damage(actor, target, def);
		if (!choice.found || score > choice.score) {
			choice.found = true;
			choice.part_index = AI_NO_PART;
			choice.skill_index = slot;
			choice.score = score;
		}
	}

	// 2) 部位技能：仅当 boss_parts 由当前行动者驱动（部位单位或妖王本体）。
	if (boss_parts != nullptr && boss_parts->part_count > 0) {
		bool drive_all_parts = false;
		uint8_t drive_part = AI_NO_PART;
		if (actor.part_owner != AI_NO_PART) {
			drive_part = actor.part_owner;
		} else if (boss_parts->owner != nullptr && boss_parts->owner->id == actor.id) {
			drive_all_parts = true;
		}
		if (drive_all_parts || drive_part != AI_NO_PART) {
			for (uint8_t index = 0; index < boss_parts->part_count; ++index) {
				if (!drive_all_parts && index != drive_part) {
					continue;
				}
				const BossPart& part = boss_parts->parts[index];
				if (part.destroyed) {
					continue; // 部位破坏 → 其技能禁用
				}
				for (uint8_t slot = 0; slot < part.skill_count && slot < 4; ++slot) {
					const uint32_t skill_id = part.skill_ids[slot];
					if (skill_id >= core::data::SKILL_COUNT) {
						continue;
					}
					const core::data::SkillDef& def =
						core::data::SKILL_DEFS[skill_id];
					if (def.power == 0) {
						continue;
					}
					if (actor.cooldowns[skill_id] > 0) {
						continue;
					}
					if (actor.ap < def.ap_cost) {
						continue;
					}
					if (!part_skill_in_range(actor, def, target.pos)) {
						continue;
					}
					const int32_t damage = estimated_skill_damage(actor, target, def);
					const int32_t score = static_cast<int32_t>(
						static_cast<int64_t>(damage)
						* static_cast<int64_t>(tuning.boss_part_priority_per_mille)
						/ core::PER_MILLE_ONE
					);
					if (!choice.found || score > choice.score) {
						choice.found = true;
						choice.part_index = index;
						choice.skill_index = slot;
						choice.score = score;
					}
				}
			}
		}
	}
	return choice;
}

[[nodiscard]] AiDecision make_hold_decision(
	const HexBoard& board,
	const BattleUnit& actor,
	AiAction action
) noexcept {
	return AiDecision{
		.action = action,
		.target_unit = AI_NO_TARGET,
		.skill_index = 0,
		.move_to = board.in_bounds(actor.pos) ? actor.pos : HexPos{},
		.part_index = AI_NO_PART,
	};
}

[[nodiscard]] bool is_low_hp(const BattleUnit& actor, const AiTuning& tuning) noexcept {
	if (actor.hp_max == 0) {
		return false;
	}
	const uint32_t ratio =
		static_cast<uint32_t>(actor.hp) * 1000u / static_cast<uint32_t>(actor.hp_max);
	return ratio < static_cast<uint32_t>(tuning.retreat_hp_per_mille);
}

} // namespace

const AiTuning& default_ai_tuning() noexcept {
	static constexpr AiTuning TUNING{};
	return TUNING;
}

uint8_t species_intelligence(core::data::Species species) noexcept {
	const std::size_t index = static_cast<std::size_t>(species);
	if (index >= core::data::SPECIES_DEFS.size()) {
		return 1;
	}
	const core::data::SpeciesDef& def = core::data::SPECIES_DEFS[index];
	switch (def.tier) {
		case core::data::BeastTier::Auspicious:
			return 0;
		case core::data::BeastTier::Fierce:
			return 1;
		case core::data::BeastTier::YaoKing:
			// 九尾天狐：狐火迷魂（魅惑反戈）→ 最高智档。
			return species == core::data::Species::NineTailFox ? uint8_t{3}
															   : uint8_t{2};
		case core::data::BeastTier::Calamity:
			return 3;
		case core::data::BeastTier::Count:
			break;
	}
	return 1;
}

int32_t threat_score(
	const BattleUnit& actor,
	const BattleUnit& target,
	const HexBoard& board,
	const AiTuning& tuning
) noexcept {
	(void)board; // 预留：高低差/掩体修正；当前威胁公式只依赖单位与距离
	const int32_t distance = core::hex_distance(actor.pos, target.pos);
	const int32_t taunt =
		static_cast<int32_t>(role_taunt_bonus(role_of(target)))
		+ static_cast<int32_t>(target.taunt);
	const int32_t taunt_term = tuning.taunt_weight * taunt / core::PER_MILLE_ONE;
	const int32_t distance_term = tuning.distance_weight * distance;
	int32_t score = taunt_term - distance_term;

	if (actor.intelligence < AI_HIGH_INTELLIGENCE_THRESHOLD) {
		// 低智：只受嘲讽 / 最近目标影响（伤害与弱点不参与）。
		return score;
	}

	const core::data::SkillDef& strike =
		core::data::skill_def(core::data::Skill::BasicStrike);
	const int32_t damage = estimated_skill_damage(actor, target, strike);
	const int32_t hp_ratio = target.hp_max > 0
								 ? clamp_i32(
									   static_cast<int32_t>(target.hp) * 1000
										   / static_cast<int32_t>(target.hp_max),
									   0,
									   1000
								   )
								 : 1000;
	int32_t weakness = 1000 - hp_ratio; // 残血 = 弱点
	const int32_t element_mul = element_advantage_mul_per_mille(
		attack_element(actor, strike),
		attack_element(target, strike)
	);
	if (element_mul > core::PER_MILLE_ONE) {
		weakness += 250; // 元素克制
	} else if (element_mul < core::PER_MILLE_ONE) {
		weakness -= 250; // 被目标元素克制
	}
	weakness = clamp_i32(weakness, 0, 1000);

	score += tuning.damage_weight * damage / AI_DAMAGE_ESTIMATE_SCALE;
	score += tuning.weakness_weight * weakness / core::PER_MILLE_ONE;
	score += AI_HIGH_INTELLIGENCE_PER_MILLE_BONUS * (1000 - hp_ratio)
			 / core::PER_MILLE_ONE;
	return score;
}

AiDecision decide_unit_action(
	const HexBoard& board,
	std::span<const BattleUnit> units,
	uint32_t actor_unit_id,
	const BossPartSetup* boss_parts,
	const AiTuning& tuning,
	core::Rng& rng
) noexcept {
	const std::size_t actor_index = find_unit_index(units, actor_unit_id);
	if (actor_index >= units.size()) {
		return AiDecision{}; // 找不到行动者 → 默认 Defend（target = AI_NO_TARGET）
	}
	const BattleUnit& actor = units[actor_index];
	if (!actor.alive || !board.in_bounds(actor.pos)) {
		return make_hold_decision(board, actor, AiAction::Defend);
	}

	// 1) 低血：能撤则撤（站上边缘格或 AP 内可到边缘格），否则防御（plan §4.4 规则 4）。
	if (is_low_hp(actor, tuning)) {
		const MoveChoice flee = choose_flee_cell(board, units, actor);
		if (flee.found) {
			return AiDecision{
				.action = AiAction::Flee,
				.target_unit = AI_NO_TARGET,
				.skill_index = 0,
				.move_to = flee.pos,
				.part_index = AI_NO_PART,
			};
		}
		return make_hold_decision(board, actor, AiAction::Defend);
	}

	// 2) 威胁表选目标：先全局最强，再挑「当前武器射程内」的最强目标用于攻击。
	const TargetChoice overall = choose_target(board, units, actor, tuning, rng, false);
	if (!overall.found) {
		return make_hold_decision(board, actor, AiAction::Defend);
	}
	const TargetChoice in_range = choose_target(board, units, actor, tuning, rng, true);

	if (in_range.found) {
		const std::size_t target_index =
			find_unit_index(units, in_range.unit_id);
		if (target_index < units.size()) {
			const BattleUnit& target = units[target_index];
			const core::data::SkillDef& strike =
				core::data::skill_def(core::data::Skill::BasicStrike);
			int32_t weapon_score = NO_DAMAGE_SCORE;
			if (actor.ap >= strike.ap_cost
				&& in_weapon_range(board, actor, target.pos)) {
				weapon_score = estimated_skill_damage(actor, target, strike);
			}
			const SkillChoice skill =
				choose_skill(board, actor, target, boss_parts, tuning);
			if (skill.found
				&& (weapon_score == NO_DAMAGE_SCORE || skill.score > weapon_score)) {
				return AiDecision{
					.action = AiAction::Skill,
					.target_unit = target.id.raw(),
					.skill_index = skill.skill_index,
					.move_to = actor.pos,
					.part_index = skill.part_index,
				};
			}
			if (weapon_score != NO_DAMAGE_SCORE) {
				return AiDecision{
					.action = AiAction::Attack,
					.target_unit = target.id.raw(),
					.skill_index = 0,
					.move_to = actor.pos,
					.part_index = AI_NO_PART,
				};
			}
		}
	}

	// 3) 目标不在射程内（或 AP 不足）：向最强目标移动一步。
	const std::size_t overall_index = find_unit_index(units, overall.unit_id);
	if (overall_index < units.size()) {
		const MoveChoice move =
			choose_step_toward(board, units, actor, units[overall_index].pos);
		if (move.found) {
			return AiDecision{
				.action = AiAction::Move,
				.target_unit = overall.unit_id,
				.skill_index = 0,
				.move_to = move.pos,
				.part_index = AI_NO_PART,
			};
		}
	}
	return make_hold_decision(board, actor, AiAction::Defend);
}

} // namespace core::tactics
