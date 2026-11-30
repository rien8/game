// 战棋对局门面实现 (P2.1 / P2.2 / P2.3)：回合、移动寻路、ZOC、普攻 / 战技 / 换装。
//
// 热路径约定（AGENT.md §1.3）：移动与可达范围使用预分配 vector 擦写，
// 不做字符串/日志；每次动作只发生 O(单位数) 的线性查找（战棋单位 ≤ 20）。

#include "tactics/battle_sim.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/hash.h"
#include "base/hex.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/skill_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_combat.h"
#include "tactics/battle_roles.h"
#include "tactics/battle_types.h"

namespace core::tactics {

namespace {

constexpr uint32_t MIN_BOARD_SIDE = 3;
constexpr uint32_t MAX_BOARD_SIDE = 64;
// move() 用无预算 Dijkstra，以便区分「不可达」与「AP 不足」两类错误。
constexpr uint32_t UNBOUNDED_MOVE_BUDGET = 1000000;

[[nodiscard]] constexpr uint32_t move_infinite() noexcept {
	return std::numeric_limits<uint32_t>::max();
}

[[nodiscard]] constexpr bool player_side(Team team) noexcept {
	return team == Team::Player || team == Team::Ally;
}

[[nodiscard]] constexpr bool same_side(Team lhs, Team rhs) noexcept {
	return player_side(lhs) == player_side(rhs);
}

[[nodiscard]] std::size_t offset_slot(HexPos pos, uint32_t width) noexcept {
	const int32_t col = core::hex_offset_col(pos);
	const int32_t row = core::hex_offset_row(pos);
	return static_cast<std::size_t>(row) * static_cast<std::size_t>(width)
		   + static_cast<std::size_t>(col);
}

// Dijkstra 节点。内部细节允许小聚合体，不作为公开返回值（AGENT.md R3 例外）。
struct MoveNode {
	uint32_t cost{};
	HexPos pos{};
};

struct MoveNodeGreater {
	[[nodiscard]] bool operator()(const MoveNode& lhs, const MoveNode& rhs) const noexcept {
		if (lhs.cost != rhs.cost) {
			return lhs.cost > rhs.cost; // std::priority_queue 是最大堆，这里做最小堆
		}
		const int32_t lhs_col = core::hex_offset_col(lhs.pos);
		const int32_t rhs_col = core::hex_offset_col(rhs.pos);
		if (lhs_col != rhs_col) {
			return lhs_col > rhs_col;
		}
		return core::hex_offset_row(lhs.pos) > core::hex_offset_row(rhs.pos);
	}
};

} // namespace

// --- 查询 -------------------------------------------------------------------

std::size_t BattleSim::index_of(BattleUnitId id) const noexcept {
	for (std::size_t index = 0; index < m_units.size(); ++index) {
		if (m_units[index].id == id) {
			return index;
		}
	}
	return m_units.size();
}

const BattleUnit* BattleSim::unit(BattleUnitId id) const noexcept {
	const std::size_t index = index_of(id);
	return index < m_units.size() ? &m_units[index] : nullptr;
}

BattleUnitId BattleSim::current() const noexcept {
	return m_timeline.next();
}

bool BattleSim::hostile(BattleUnitId lhs, BattleUnitId rhs) const noexcept {
	const std::size_t lhs_index = index_of(lhs);
	const std::size_t rhs_index = index_of(rhs);
	if (lhs_index >= m_units.size() || rhs_index >= m_units.size()) {
		return false;
	}
	return !same_side(m_units[lhs_index].team, m_units[rhs_index].team);
}

bool BattleSim::defending(BattleUnitId id) const noexcept {
	const std::size_t index = index_of(id);
	return index < m_runtime.size() && m_runtime[index].defending;
}

bool BattleSim::stunned(BattleUnitId id) const noexcept {
	const std::size_t index = index_of(id);
	return index < m_runtime.size() && m_runtime[index].stunned;
}

bool BattleSim::extracted(BattleUnitId id) const noexcept {
	const std::size_t index = index_of(id);
	return index < m_runtime.size() && m_runtime[index].extracted;
}

int32_t BattleSim::effective_range_min(const BattleUnit& unit_value) const noexcept {
	const std::size_t weapon_index = static_cast<std::size_t>(unit_value.main_hand);
	if (weapon_index >= core::data::WEAPON_COUNT) {
		return 1;
	}
	return static_cast<int32_t>(core::data::WEAPON_DEFS[weapon_index].range_min);
}

int32_t BattleSim::effective_range_max(const BattleUnit& unit_value) const noexcept {
	const std::size_t weapon_index = static_cast<std::size_t>(unit_value.main_hand);
	if (weapon_index >= core::data::WEAPON_COUNT) {
		return 1;
	}
	const core::data::WeaponDef& weapon = core::data::WEAPON_DEFS[weapon_index];
	const BattleTile* tile = m_board.tile_at(unit_value.pos);
	const uint8_t height = tile != nullptr ? tile->height : 0;
	return static_cast<int32_t>(weapon.range_max)
		   + role_range_bonus(role_of(unit_value), height);
}

bool BattleSim::occupied(HexPos pos, BattleUnitId ignore) const noexcept {
	for (std::size_t index = 0; index < m_units.size(); ++index) {
		const BattleUnit& other = m_units[index];
		if (other.id == ignore) {
			continue;
		}
		if (!other.alive || m_runtime[index].extracted) {
			continue;
		}
		if (other.pos == pos) {
			return true;
		}
	}
	return false;
}

std::size_t BattleSim::unit_slot_at(HexPos pos) const noexcept {
	for (std::size_t index = 0; index < m_units.size(); ++index) {
		const BattleUnit& other = m_units[index];
		if (!other.alive || m_runtime[index].extracted) {
			continue;
		}
		if (other.pos == pos) {
			return index;
		}
	}
	return m_units.size();
}

bool BattleSim::in_enemy_zoc(HexPos pos, Team mover_team) const noexcept {
	for (std::size_t index = 0; index < m_units.size(); ++index) {
		const BattleUnit& other = m_units[index];
		if (!other.alive || m_runtime[index].extracted) {
			continue;
		}
		if (same_side(other.team, mover_team)) {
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

bool BattleSim::on_extraction_tile(HexPos pos) const noexcept {
	const int32_t col = core::hex_offset_col(pos);
	const int32_t row = core::hex_offset_row(pos);
	if (col < 0 || row < 0) {
		return false;
	}
	const int32_t last_col = static_cast<int32_t>(m_board.width()) - 1;
	const int32_t last_row = static_cast<int32_t>(m_board.height()) - 1;
	return col == 0 || row == 0 || col == last_col || row == last_row;
}

// --- 回合与 CTB -------------------------------------------------------------

void BattleSim::start_turn(std::size_t index) noexcept {
	if (index >= m_units.size()) {
		return;
	}
	BattleUnit& unit_value = m_units[index];
	unit_value.ap = unit_value.ap_max;
	for (uint8_t& cooldown : unit_value.cooldowns) {
		if (cooldown > 0) {
			--cooldown;
		}
	}
	m_runtime[index].defending = false;
}

void BattleSim::begin_next_turn(bool advance_current) noexcept {
	if (m_timeline.size() == 0) {
		return;
	}
	if (advance_current) {
		m_timeline.advance();
	}
	// 眩晕单位自动跳过本回合；死亡/撤离单位移出时间轴。
	const std::size_t max_steps = m_units.size() + 2;
	for (std::size_t step = 0; step < max_steps; ++step) {
		const BattleUnitId next = m_timeline.next();
		if (!next.valid()) {
			return;
		}
		const std::size_t index = index_of(next);
		if (index >= m_units.size()) {
			(void)m_timeline.remove(next);
			continue;
		}
		UnitRuntime& runtime = m_runtime[index];
		if (!m_units[index].alive || runtime.extracted) {
			(void)m_timeline.remove(next);
			continue;
		}
		if (runtime.stunned) {
			// 架势击破：跳过下一次行动（时间轴正常推进，不消耗额外回合）。
			runtime.stunned = false;
			runtime.defending = false;
			m_timeline.advance();
			continue;
		}
		start_turn(index);
		return;
	}
}

void BattleSim::retire_unit(std::size_t index) noexcept {
	if (index >= m_units.size()) {
		return;
	}
	(void)m_timeline.remove(m_units[index].id);
}

void BattleSim::end_turn() noexcept {
	if (m_timeline.size() == 0) {
		return;
	}
	++m_turns;
	begin_next_turn(true);
}

// --- 移动与寻路 -------------------------------------------------------------

void BattleSim::fill_move_grid(
	const BattleUnit& mover,
	uint32_t budget,
	std::vector<uint32_t>& distance,
	std::vector<HexPos>& predecessor
) const {
	const std::size_t total =
		static_cast<std::size_t>(m_board.width()) * static_cast<std::size_t>(m_board.height());
	distance.assign(total, move_infinite());
	predecessor.assign(total, HexPos{});
	if (!m_board.in_bounds(mover.pos)) {
		return;
	}
	const std::size_t start_slot = offset_slot(mover.pos, m_board.width());
	distance[start_slot] = 0;

	std::priority_queue<MoveNode, std::vector<MoveNode>, MoveNodeGreater> frontier;
	frontier.push(MoveNode{.cost = 0, .pos = mover.pos});
	while (!frontier.empty()) {
		const MoveNode node = frontier.top();
		frontier.pop();
		const std::size_t node_slot = offset_slot(node.pos, m_board.width());
		if (node.cost > distance[node_slot]) {
			continue; // 过期节点
		}
		// ZOC 附加费：离开敌方 Tank 相邻格的每一步 +1 AP（plan §5.2 坦克控制区域）。
		const uint32_t surcharge = in_enemy_zoc(node.pos, mover.team) ? 1u : 0u;
		for (std::size_t direction = 0; direction < core::HEX_DIRECTION_COUNT; ++direction) {
			const HexPos next = core::hex_neighbor(node.pos, direction);
			const uint8_t step_cost = m_board.move_cost(next);
			if (step_cost == IMPASSABLE_MOVE_COST) {
				continue;
			}
			if (occupied(next, mover.id)) {
				continue;
			}
			const uint32_t candidate = node.cost + static_cast<uint32_t>(step_cost) + surcharge;
			if (candidate > budget) {
				continue;
			}
			const std::size_t next_slot = offset_slot(next, m_board.width());
			bool better = candidate < distance[next_slot];
			if (!better && candidate == distance[next_slot]) {
				// 等代价路径取 (x,y) 较小的前驱，保证路径逐位确定。
				const HexPos previous = predecessor[next_slot];
				const int32_t previous_col = core::hex_offset_col(previous);
				const int32_t node_col = core::hex_offset_col(node.pos);
				better = node_col < previous_col
						 || (node_col == previous_col
							 && core::hex_offset_row(node.pos) < core::hex_offset_row(previous));
			}
			if (!better) {
				continue;
			}
			distance[next_slot] = candidate;
			predecessor[next_slot] = node.pos;
			frontier.push(MoveNode{.cost = candidate, .pos = next});
		}
	}
}

std::vector<HexPos> BattleSim::reachable(BattleUnitId id) const {
	std::vector<HexPos> result;
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return result;
	}
	const BattleUnit& mover = m_units[index];
	if (!mover.alive || m_runtime[index].extracted) {
		return result;
	}
	std::vector<uint32_t> distance;
	std::vector<HexPos> predecessor;
	fill_move_grid(mover, mover.ap, distance, predecessor);
	for (uint32_t col = 0; col < m_board.width(); ++col) {
		for (uint32_t row = 0; row < m_board.height(); ++row) {
			const HexPos pos =
				core::hex_from_offset(static_cast<int32_t>(col), static_cast<int32_t>(row));
			if (distance[offset_slot(pos, m_board.width())] > mover.ap) {
				continue;
			}
			if (pos != mover.pos && occupied(pos, mover.id)) {
				continue;
			}
			result.push_back(pos);
		}
	}
	return result;
}

std::vector<HexPos> BattleSim::attack_range(BattleUnitId id) const {
	std::vector<HexPos> result;
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return result;
	}
	const BattleUnit& attacker = m_units[index];
	if (!attacker.alive || m_runtime[index].extracted) {
		return result;
	}
	const int32_t min_range = effective_range_min(attacker);
	const int32_t max_range = effective_range_max(attacker);
	for (uint32_t col = 0; col < m_board.width(); ++col) {
		for (uint32_t row = 0; row < m_board.height(); ++row) {
			const HexPos pos =
				core::hex_from_offset(static_cast<int32_t>(col), static_cast<int32_t>(row));
			const int32_t distance = core::hex_distance(attacker.pos, pos);
			if (distance >= min_range && distance <= max_range) {
				result.push_back(pos);
			}
		}
	}
	return result;
}

void BattleSim::run_opportunity_attacks(
	std::size_t mover_index,
	HexPos from,
	HexPos to
) noexcept {
	BattleUnit& mover = m_units[mover_index];
	for (std::size_t index = 0; index < m_units.size(); ++index) {
		if (index == mover_index) {
			continue;
		}
		BattleUnit& tank = m_units[index];
		if (!tank.alive || m_runtime[index].extracted) {
			continue;
		}
		if (!hostile(tank.id, mover.id)) {
			continue;
		}
		if (!role_has_zoc(role_of(tank))) {
			continue;
		}
		// 只有"离开"控制区域才触发：起点相邻、终点不再相邻。
		if (core::hex_distance(tank.pos, from) != 1) {
			continue;
		}
		if (core::hex_distance(tank.pos, to) <= 1) {
			continue;
		}
		CombatModifiers mods = compute_modifiers(m_board, tank, mover);
		if (m_runtime[mover_index].defending) {
			mods.defend_reduction_per_mille = DEFEND_REDUCTION_PER_MILLE;
		}
		const core::data::SkillDef& strike =
			core::data::skill_def(core::data::Skill::BasicStrike);
		// 借机攻击不消耗 Tank 的 AP（plan §2.4）。
		const CombatResult result = resolve_attack(m_board, tank, mover, strike, mods, m_rng);
		++m_opportunity_attacks;
		if (result.stance_broken) {
			m_runtime[mover_index].stunned = true;
		}
		if (result.killed) {
			retire_unit(mover_index);
			return;
		}
	}
}

std::expected<void, core::Error> BattleSim::move(BattleUnitId id, HexPos target) noexcept {
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return std::unexpected{core::Error::NotFound};
	}
	BattleUnit& mover = m_units[index];
	if (!mover.alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (m_runtime[index].extracted) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (id != m_timeline.next()) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (!m_board.in_bounds(target)) {
		return std::unexpected{core::Error::OutOfBounds};
	}
	if (target == mover.pos) {
		return {};
	}
	if (!m_board.passable(target)) {
		return std::unexpected{core::Error::PathBlocked};
	}
	if (occupied(target, mover.id)) {
		return std::unexpected{core::Error::PathBlocked};
	}

	std::vector<uint32_t> distance;
	std::vector<HexPos> predecessor;
	fill_move_grid(mover, UNBOUNDED_MOVE_BUDGET, distance, predecessor);
	const std::size_t target_slot = offset_slot(target, m_board.width());
	if (distance[target_slot] == move_infinite()) {
		return std::unexpected{core::Error::TargetUnreachable};
	}
	if (distance[target_slot] > static_cast<uint32_t>(mover.ap)) {
		return std::unexpected{core::Error::InsufficientResource};
	}

	// 反向重建路径（target -> start），再翻转为行进顺序。
	std::vector<HexPos> path;
	HexPos cursor = target;
	std::size_t guard = static_cast<std::size_t>(distance[target_slot]);
	while (cursor != mover.pos && guard > 0) {
		path.push_back(cursor);
		cursor = predecessor[offset_slot(cursor, m_board.width())];
		--guard;
	}
	if (cursor != mover.pos) {
		return std::unexpected{core::Error::TargetUnreachable};
	}
	std::reverse(path.begin(), path.end());

	const uint32_t total_cost = distance[target_slot];
	for (const HexPos step : path) {
		const HexPos from = mover.pos;
		run_opportunity_attacks(index, from, step);
		if (!mover.alive) {
			retire_unit(index);
			return {};
		}
		mover.pos = step;
		const std::size_t direction = core::hex_direction_towards(from, step);
		if (direction < core::HEX_DIRECTION_COUNT) {
			mover.facing = static_cast<uint8_t>(direction);
		}
	}
	mover.ap = mover.ap > total_cost
				   ? static_cast<uint8_t>(static_cast<uint32_t>(mover.ap) - total_cost)
				   : 0;
	if (m_runtime[index].stunned) {
		mover.ap = 0; // 借机攻击击破架势：本回合立即失去剩余行动力
	}
	return {};
}

// --- 动作 -------------------------------------------------------------------

std::expected<CombatResult, core::Error> BattleSim::attack(
	BattleUnitId id,
	BattleUnitId target_id
) noexcept {
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return std::unexpected{core::Error::NotFound};
	}
	BattleUnit& attacker = m_units[index];
	if (!attacker.alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (m_runtime[index].extracted) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (id != m_timeline.next()) {
		return std::unexpected{core::Error::InvalidState};
	}
	const std::size_t target_index = index_of(target_id);
	if (target_index >= m_units.size()) {
		return std::unexpected{core::Error::NotFound};
	}
	if (target_index == index) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	BattleUnit& target = m_units[target_index];
	if (!target.alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (m_runtime[target_index].extracted) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (!hostile(id, target_id)) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	const int32_t distance = core::hex_distance(attacker.pos, target.pos);
	if (distance < effective_range_min(attacker) || distance > effective_range_max(attacker)) {
		return std::unexpected{core::Error::TargetUnreachable};
	}
	const core::data::SkillDef& strike =
		core::data::skill_def(core::data::Skill::BasicStrike);
	if (attacker.ap < strike.ap_cost) {
		return std::unexpected{core::Error::InsufficientResource};
	}

	CombatModifiers mods = compute_modifiers(m_board, attacker, target);
	if (m_runtime[target_index].defending) {
		mods.defend_reduction_per_mille = DEFEND_REDUCTION_PER_MILLE;
	}
	const CombatResult result = resolve_attack(m_board, attacker, target, strike, mods, m_rng);
	attacker.ap = static_cast<uint8_t>(attacker.ap - strike.ap_cost);
	if (result.stance_broken) {
		m_runtime[target_index].stunned = true;
	}
	if (result.killed) {
		retire_unit(target_index);
	}
	return result;
}

std::expected<CombatResult, core::Error> BattleSim::use_skill(
	BattleUnitId id,
	core::data::Skill skill,
	HexPos target_pos
) noexcept {
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return std::unexpected{core::Error::NotFound};
	}
	BattleUnit& caster = m_units[index];
	if (!caster.alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (m_runtime[index].extracted) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (id != m_timeline.next()) {
		return std::unexpected{core::Error::InvalidState};
	}
	const std::size_t skill_index = static_cast<std::size_t>(skill);
	if (skill_index >= core::data::SKILL_COUNT) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (!skill_available(caster, skill)) {
		return std::unexpected{core::Error::Unsupported};
	}
	const core::data::SkillDef& def = core::data::SKILL_DEFS[skill_index];
	if (caster.cooldowns[skill_index] > 0) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (caster.ap < def.ap_cost) {
		return std::unexpected{core::Error::InsufficientResource};
	}
	if (!m_board.in_bounds(target_pos)) {
		return std::unexpected{core::Error::OutOfBounds};
	}
	// 技能射程：以技能表为准，上限被当前武器射程（含高地加成）截断。
	const int32_t min_range = static_cast<int32_t>(def.range_min);
	const int32_t max_range = std::min(
		static_cast<int32_t>(def.range_max),
		effective_range_max(caster)
	);
	const int32_t distance = core::hex_distance(caster.pos, target_pos);
	if (min_range > max_range || distance < min_range || distance > max_range) {
		return std::unexpected{core::Error::TargetUnreachable};
	}

	// 目标集合：以 target_pos 为圆心、半径 aoe_radius 内的敌对单位。
	std::vector<std::size_t> victims;
	for (std::size_t victim_index = 0; victim_index < m_units.size(); ++victim_index) {
		if (victim_index == index) {
			continue;
		}
		const BattleUnit& candidate = m_units[victim_index];
		if (!candidate.alive || m_runtime[victim_index].extracted) {
			continue;
		}
		if (!hostile(id, candidate.id)) {
			continue;
		}
		if (core::hex_distance(candidate.pos, target_pos)
			> static_cast<int32_t>(def.aoe_radius)) {
			continue;
		}
		victims.push_back(victim_index);
	}
	if (def.power > 0 && victims.empty() && def.aoe_radius == 0) {
		return std::unexpected{core::Error::NotFound};
	}

	caster.ap = static_cast<uint8_t>(caster.ap - def.ap_cost);
	caster.cooldowns[skill_index] = def.cooldown;

	CombatResult primary{};
	bool has_primary = false;
	CombatResult first_result{};
	bool has_first = false;
	// 威力为 0 的纯功能 / 地面技不结算伤害，只落地元素（治疗 / 增益留给 P2.5 扩展）。
	if (def.power > 0) {
		for (const std::size_t victim_index : victims) {
			BattleUnit& victim = m_units[victim_index];
			CombatModifiers mods = compute_modifiers(m_board, caster, victim);
			if (m_runtime[victim_index].defending) {
				mods.defend_reduction_per_mille = DEFEND_REDUCTION_PER_MILLE;
			}
			const CombatResult result = resolve_attack(m_board, caster, victim, def, mods, m_rng);
			if (!has_first) {
				first_result = result;
				has_first = true;
			}
			if (victim.pos == target_pos) {
				primary = result;
				has_primary = true;
			}
			if (result.stance_broken) {
				m_runtime[victim_index].stunned = true;
			}
			if (result.killed) {
				retire_unit(victim_index);
			}
		}
	}
	if (!has_primary && has_first) {
		primary = first_result;
	}

	// 元素落地：改写地块元素并结算连锁（水+雷感电 / 燃烧+木焚原 / 毒+火毒爆）。
	const core::data::Element influence =
		def.soaks_ground ? core::data::Element::Water
		: def.ignites_ground ? core::data::Element::Fire
		: def.poisons_ground ? core::data::Element::Poison
							 : def.element;
	const GroundChain chain =
		apply_ground_element(m_board, target_pos, def.aoe_radius, influence);
	if (chain.chain_triggered && def.power > 0) {
		const int32_t bonus = apply_per_mille_32(
			static_cast<int32_t>(def.power),
			chain.damage_mul_per_mille - PER_MILLE_ONE
		);
		if (bonus > 0) {
			const uint16_t splash = static_cast<uint16_t>(bonus > 65535 ? 65535 : bonus);
			const int32_t splash_radius = static_cast<int32_t>(def.aoe_radius) + 1;
			for (std::size_t victim_index = 0; victim_index < m_units.size(); ++victim_index) {
				BattleUnit& victim = m_units[victim_index];
				if (victim_index == index || !victim.alive
					|| m_runtime[victim_index].extracted) {
					continue;
				}
				if (!hostile(id, victim.id)) {
					continue;
				}
				if (core::hex_distance(victim.pos, target_pos) > splash_radius) {
					continue;
				}
				if (victim.hp <= splash) {
					victim.hp = 0;
					victim.alive = false;
					retire_unit(victim_index);
				} else {
					victim.hp = static_cast<uint16_t>(victim.hp - splash);
				}
			}
		}
	}
	return primary;
}

std::expected<void, core::Error> BattleSim::swap_weapon(BattleUnitId id) noexcept {
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return std::unexpected{core::Error::NotFound};
	}
	BattleUnit& unit_value = m_units[index];
	if (!unit_value.alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (m_runtime[index].extracted) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (id != m_timeline.next()) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (unit_value.ap < 1) {
		return std::unexpected{core::Error::InsufficientResource};
	}
	std::swap(unit_value.main_hand, unit_value.off_hand);
	unit_value.off_hand_used = false;
	unit_value.ap = static_cast<uint8_t>(unit_value.ap - 1);
	return {};
}

std::expected<void, core::Error> BattleSim::wait(BattleUnitId id) noexcept {
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return std::unexpected{core::Error::NotFound};
	}
	if (!m_units[index].alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (m_runtime[index].extracted) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (id != m_timeline.next()) {
		return std::unexpected{core::Error::InvalidState};
	}
	m_units[index].ap = 0;
	end_turn();
	return {};
}

std::expected<void, core::Error> BattleSim::defend(BattleUnitId id) noexcept {
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return std::unexpected{core::Error::NotFound};
	}
	if (!m_units[index].alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (m_runtime[index].extracted) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (id != m_timeline.next()) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (m_units[index].ap < 1) {
		return std::unexpected{core::Error::InsufficientResource};
	}
	m_units[index].ap = static_cast<uint8_t>(m_units[index].ap - 1);
	m_runtime[index].defending = true;
	return {};
}

std::expected<void, core::Error> BattleSim::retreat(BattleUnitId id) noexcept {
	const std::size_t index = index_of(id);
	if (index >= m_units.size()) {
		return std::unexpected{core::Error::NotFound};
	}
	if (!m_units[index].alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (m_runtime[index].extracted) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (id != m_timeline.next()) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (!on_extraction_tile(m_units[index].pos)) {
		return std::unexpected{core::Error::InvalidState};
	}
	m_runtime[index].extracted = true;
	m_units[index].ap = 0;
	(void)m_timeline.remove(id);
	++m_turns;
	begin_next_turn(false);
	return {};
}

// --- 哈希与胜负 -------------------------------------------------------------

uint64_t BattleSim::state_hash() const noexcept {
	core::StableHash hasher;
	hasher.u32(m_board.width());
	hasher.u32(m_board.height());
	for (const BattleTile& tile : m_board.tiles()) {
		hasher.u8(static_cast<uint8_t>(tile.terrain));
		hasher.u8(tile.height);
		hasher.u8(static_cast<uint8_t>(tile.element));
		hasher.u8(tile.blocks ? uint8_t{1} : uint8_t{0});
	}
	hasher.u32(static_cast<uint32_t>(m_units.size()));
	for (std::size_t index = 0; index < m_units.size(); ++index) {
		const BattleUnit& unit_value = m_units[index];
		const UnitRuntime& runtime = m_runtime[index];
		hasher.u32(unit_value.id.raw());
		hasher.u8(static_cast<uint8_t>(unit_value.team));
		hasher.i32(unit_value.pos.q);
		hasher.i32(unit_value.pos.r);
		hasher.u16(unit_value.hp);
		hasher.u16(unit_value.hp_max);
		hasher.u8(unit_value.ap);
		hasher.u8(unit_value.ap_max);
		hasher.u8(unit_value.speed);
		for (const int16_t attr : unit_value.attrs) {
			hasher.u16(static_cast<uint16_t>(attr));
		}
		hasher.u8(static_cast<uint8_t>(unit_value.main_hand));
		hasher.u8(static_cast<uint8_t>(unit_value.off_hand));
		hasher.u8(unit_value.off_hand_used ? uint8_t{1} : uint8_t{0});
		hasher.u8(unit_value.body_size);
		hasher.u8(unit_value.facing);
		hasher.u16(unit_value.stance);
		hasher.u16(unit_value.stance_max);
		for (const uint8_t cooldown : unit_value.cooldowns) {
			hasher.u8(cooldown);
		}
		hasher.u8(unit_value.alive ? uint8_t{1} : uint8_t{0});
		hasher.u8(runtime.defending ? uint8_t{1} : uint8_t{0});
		hasher.u8(runtime.stunned ? uint8_t{1} : uint8_t{0});
		hasher.u8(runtime.extracted ? uint8_t{1} : uint8_t{0});
	}
	const std::span<const TimelineEntry> entries = m_timeline.entries();
	hasher.u32(static_cast<uint32_t>(entries.size()));
	for (const TimelineEntry& entry : entries) {
		hasher.u32(entry.unit.raw());
		hasher.u32(entry.next_act);
	}
	hasher.u64(m_rng.raw_state());
	hasher.u64(m_rng.calls());
	hasher.u32(m_turns);
	hasher.u32(m_opportunity_attacks);
	return hasher.digest();
}

BattleOutcome BattleSim::outcome() const noexcept {
	BattleOutcome result{};
	bool player_active = false;
	bool enemy_active = false;
	for (std::size_t index = 0; index < m_units.size(); ++index) {
		const BattleUnit& unit_value = m_units[index];
		if (!unit_value.alive || m_runtime[index].extracted) {
			continue;
		}
		if (player_side(unit_value.team)) {
			player_active = true;
		} else {
			enemy_active = true;
		}
	}
	result.finished = !(player_active && enemy_active);
	// 玩家方全灭 / 全撤离 → Enemy 胜；任一战斗目标达成（敌方全灭）→ Player 胜。
	result.winner = player_active ? Team::Player : Team::Enemy;
	result.turns = m_turns;
	return result;
}

// --- 构造 -------------------------------------------------------------------

std::expected<BattleSim, core::Error> BattleSim::create(const BattleSetup& setup) noexcept {
	if (setup.width < MIN_BOARD_SIDE || setup.width > MAX_BOARD_SIDE
		|| setup.height < MIN_BOARD_SIDE || setup.height > MAX_BOARD_SIDE) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (setup.units.empty()) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	const std::size_t expected_tiles =
		static_cast<std::size_t>(setup.width) * static_cast<std::size_t>(setup.height);
	if (!setup.tiles.empty() && setup.tiles.size() != expected_tiles) {
		return std::unexpected{core::Error::InvalidArgument};
	}

	BattleSim sim;
	sim.m_seed = setup.seed;
	sim.m_rng = core::Rng::from_stream(setup.seed, core::RngStream::Tactics);
	sim.m_board.reset(setup.width, setup.height);
	if (!setup.tiles.empty()) {
		for (uint32_t row = 0; row < setup.height; ++row) {
			for (uint32_t col = 0; col < setup.width; ++col) {
				const std::size_t flat =
					static_cast<std::size_t>(row) * static_cast<std::size_t>(setup.width)
					+ static_cast<std::size_t>(col);
				BattleTile* tile = sim.m_board.tile_mut(core::hex_from_offset(
					static_cast<int32_t>(col),
					static_cast<int32_t>(row)
				));
				if (tile != nullptr) {
					*tile = setup.tiles[flat];
				}
			}
		}
	}

	// 显式 id 查重；无效 id 按单位次序补 1..N（同 setup 两次 create 结果一致）。
	std::vector<uint32_t> used_ids;
	used_ids.reserve(setup.units.size());
	for (const BattleUnit& unit_value : setup.units) {
		if (unit_value.id.valid()) {
			used_ids.push_back(unit_value.id.raw());
		}
	}
	std::sort(used_ids.begin(), used_ids.end());
	for (std::size_t index = 1; index < used_ids.size(); ++index) {
		if (used_ids[index] == used_ids[index - 1]) {
			return std::unexpected{core::Error::AlreadyExists};
		}
	}
	uint32_t next_auto_id = 1;
	auto allocate_id = [&used_ids, &next_auto_id]() -> BattleUnitId {
		for (;;) {
			bool taken = false;
			for (const uint32_t existing : used_ids) {
				if (existing == next_auto_id) {
					taken = true;
					break;
				}
			}
			if (!taken) {
				break;
			}
			++next_auto_id;
		}
		const BattleUnitId allocated = BattleUnitId::from(next_auto_id);
		used_ids.push_back(next_auto_id);
		++next_auto_id;
		return allocated;
	};

	sim.m_units.reserve(setup.units.size());
	sim.m_runtime.reserve(setup.units.size());
	std::vector<uint32_t> occupied_hexes;
	occupied_hexes.reserve(setup.units.size());
	for (const BattleUnit& source : setup.units) {
		BattleUnit unit_value = source;
		if (!unit_value.id.valid()) {
			unit_value.id = allocate_id();
		}
		if (unit_value.team >= Team::Count) {
			return std::unexpected{core::Error::InvalidArgument};
		}
		if (!sim.m_board.in_bounds(unit_value.pos)) {
			return std::unexpected{core::Error::OutOfBounds};
		}
		if (unit_value.hp_max == 0 || unit_value.ap_max == 0 || unit_value.speed == 0
			|| unit_value.stance_max == 0 || unit_value.body_size == 0) {
			return std::unexpected{core::Error::InvalidArgument};
		}
		if (unit_value.facing >= core::HEX_DIRECTION_COUNT) {
			return std::unexpected{core::Error::InvalidArgument};
		}
		if (unit_value.body_size != 1 && unit_value.body_size != 3 && unit_value.body_size != 4
			&& unit_value.body_size != 7) {
			return std::unexpected{core::Error::InvalidArgument};
		}
		if (static_cast<std::size_t>(unit_value.main_hand) >= core::data::WEAPON_COUNT
			|| static_cast<std::size_t>(unit_value.off_hand) >= core::data::WEAPON_COUNT) {
			return std::unexpected{core::Error::InvalidArgument};
		}
		if (unit_value.hp == 0) {
			unit_value.hp = unit_value.hp_max;
		} else if (unit_value.hp > unit_value.hp_max) {
			unit_value.hp = unit_value.hp_max;
		}
		// 满架势入场：调用方只填 stance_max 时 stance 视为满值（0 = 未初始化）。
		if (unit_value.stance == 0 || unit_value.stance > unit_value.stance_max) {
			unit_value.stance = unit_value.stance_max;
		}
		unit_value.ap = unit_value.ap_max;
		unit_value.alive = true;
		const uint32_t packed = core::hex_pack(unit_value.pos);
		for (const uint32_t existing : occupied_hexes) {
			if (existing == packed) {
				return std::unexpected{core::Error::AlreadyExists};
			}
		}
		occupied_hexes.push_back(packed);
		sim.m_units.push_back(unit_value);
		sim.m_runtime.push_back(UnitRuntime{});
	}

	for (const BattleUnit& unit_value : sim.m_units) {
		sim.m_timeline.push(unit_value.id, unit_value.speed);
	}
	sim.begin_next_turn(false);
	return sim;
}

} // namespace core::tactics
