// P3.2 BattleBridge 实现：DahuangBattle（把 P2 战棋核暴露给 GDScript）。
//
// 分层约定：
//   * 本文件是 core/src/bind/ 内唯一实现 battle_bridge.h 的编译单元，
//     只做「建场装配 / 类型换算 / 指令转发 / 事件摘要 / 预览」；
//     真正规则仍在 core::tactics（BattleSim / build_hunt_battle / decide_unit_action），
//     桥接层不复制任何战斗规则（预览也用核心 resolve_attack 求值，见 skill_preview）。
//   * 世界内战斗（P2.8 自动结算 + 回写）不经过本类；本类只建独立沙盒战斗（Q35）。
//
// 异常约定（AGENT.md R2 的 GDExtension 边界例外）：本编译单元以 /EHsc 编译，
// 导出方法全部走 guarded()，异常只在这里被吃掉，绝不穿回 Godot。
//
// 确定性：create() 只调用同 seed 确定的 build_hunt_battle / BattleSim::create；
// 指令与 ai_step 的随机全部来自 sim.rng()（与 P2.6/P2.8 同一条 Tactics 流）；
// skill_preview 在单位副本上用本地 RNG 试掷，不消耗 sim.rng()，不改 state_hash。

#include "battle_bridge.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/variant/variant.hpp>

#include "bind_common.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/hex.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/domain_defs.h"
#include "data/skill_defs.h"
#include "data/species_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_ai.h"
#include "tactics/battle_combat.h"
#include "tactics/battle_roles.h"
#include "tactics/battle_types.h"
#include "tactics/battlefield.h"
#include "tactics/hunt_flow.h"

namespace dahuang {

namespace {

namespace data = core::data;
namespace tactics = core::tactics;

using core::HexPos;
using tactics::BattleSim;
using tactics::BattleUnit;
using tactics::BattleUnitId;
using tactics::HexBoard;
using tactics::Team;

// --- 指令返回码（与 battle_bridge.h 文件头一致）------------------------------
constexpr int64_t CMD_OK = 0;
constexpr int64_t CMD_ERR_INVALID = -1;
constexpr int64_t CMD_ERR_NOT_CURRENT = -2;
constexpr int64_t CMD_ERR_UNREACHABLE = -3;
constexpr int64_t CMD_ERR_NO_TARGET = -4;
constexpr int64_t CMD_ERR_OTHER = -5;

// --- 默认阵容 / 循环上限 ------------------------------------------------------
// 玩家 4 人（P4.5 手动场景的默认小队）：碎骨短斧 / 弓混编。
// 武器表没有 tier1 弓（远程最低是 tier2 的筋角反曲弓），这里取它作「短弓」代理。
constexpr uint8_t DEFAULT_PLAYER_COUNT = 4;
constexpr uint8_t DEFAULT_ENEMY_COUNT = 3;
constexpr uint16_t HUMAN_HP_MAX = 150;
constexpr uint16_t BEAST_HP_BASE = 60; // 异兽 hp = 60 + 体 * 2（与 species 表同口径的近似）
constexpr uint16_t BEAST_HP_PER_CON = 2;
constexpr uint32_t DEFAULT_MAX_TURNS = 400; // 与 P2.6/P2.8 的围猎回合上限一致
constexpr int64_t AUTO_ACTION_LIMIT = 100000; // auto_battle 的硬上限，防 GDScript 误传超大值卡死
constexpr int32_t PREVIEW_ROLL_LIMIT = 4096;  // skill_preview 试掷上限（用于凑出暴击样本）
constexpr core::TilePos DEFAULT_WORLD_CENTER{.x = 24, .y = 24}; // 无大地图时的合成采样点（同单测口径）

// 人类默认六维：力/体/敏/神/悟/血脉。
constexpr std::array<uint16_t, 6> HUMAN_ATTRIBUTES = {45, 35, 45, 25, 20, 10};
constexpr std::array<data::Weapon, 2> HUMAN_WEAPONS = {
	data::Weapon::BoneSplittingAxe, // tier1 碎骨短斧
	data::Weapon::SinewHornRecurve, // 最低阶远程弓（表内无 tier1 弓）
};

// --- PackedArray 小工具（同 world_bridge.cpp 口径）---------------------------

template <typename PackedArray>
[[nodiscard]] bool prepare_packed(PackedArray &r_array, std::size_t p_count) {
	const int64_t result = r_array.resize(static_cast<int64_t>(p_count));
	return result == 0 && static_cast<std::size_t>(r_array.size()) == p_count;
}

[[nodiscard]] godot::PackedInt32Array pack_int32(const std::vector<int32_t> &p_values) {
	godot::PackedInt32Array packed;
	if (p_values.empty() || !prepare_packed(packed, p_values.size())) {
		return packed;
	}
	int32_t *data = packed.ptrw();
	for (std::size_t index = 0; index < p_values.size(); ++index) {
		data[index] = p_values[index];
	}
	return packed;
}

// HexPos 序列 → 交错 [x, y, ...]（odd-r offset，供 GDScript 直接画格）。
[[nodiscard]] godot::PackedInt32Array pack_hex_offsets(const std::vector<HexPos> &p_positions) {
	std::vector<int32_t> values;
	values.reserve(p_positions.size() * 2u);
	for (const HexPos pos : p_positions) {
		values.push_back(core::hex_offset_col(pos));
		values.push_back(core::hex_offset_row(pos));
	}
	return pack_int32(values);
}

[[nodiscard]] bool to_int32(int64_t p_value, int32_t &r_value) noexcept {
	if (p_value < -0x80000000ll || p_value > 0x7FFFFFFFll) {
		return false;
	}
	r_value = static_cast<int32_t>(p_value);
	return true;
}

[[nodiscard]] bool offset_to_hex(int64_t p_x, int64_t p_y, HexPos &r_pos) noexcept {
	int32_t x = 0;
	int32_t y = 0;
	if (!to_int32(p_x, x) || !to_int32(p_y, y)) {
		return false;
	}
	r_pos = core::hex_from_offset(x, y);
	return true;
}

[[nodiscard]] bool parse_unit_id(int64_t p_unit_id, BattleUnitId &r_id) noexcept {
	if (p_unit_id <= 0 || p_unit_id > 0xFFFFFFFFll) {
		return false;
	}
	r_id = BattleUnitId::from(static_cast<uint32_t>(p_unit_id));
	return true;
}

[[nodiscard]] constexpr bool player_side(Team p_team) noexcept {
	return p_team == Team::Player || p_team == Team::Ally;
}

[[nodiscard]] constexpr bool same_side_team(Team p_lhs, Team p_rhs) noexcept {
	return player_side(p_lhs) == player_side(p_rhs);
}

// core::Error → 桥接负码。
[[nodiscard]] int64_t translate_error(core::Error p_error) noexcept {
	switch (p_error) {
		case core::Error::InvalidArgument:
		case core::Error::OutOfBounds:
		case core::Error::AlreadyExists:
		case core::Error::CapacityExceeded:
			return CMD_ERR_INVALID;
		case core::Error::InvalidState:
		case core::Error::EntityDead:
			return CMD_ERR_NOT_CURRENT;
		case core::Error::InsufficientResource:
		case core::Error::PathBlocked:
		case core::Error::TargetUnreachable:
			return CMD_ERR_UNREACHABLE;
		case core::Error::NotFound:
			return CMD_ERR_NO_TARGET;
		default:
			return CMD_ERR_OTHER;
	}
}

// --- 建场素材 ---------------------------------------------------------------

[[nodiscard]] constexpr bool species_is_boss(data::Species p_species) noexcept {
	const data::BeastTier tier = data::species_def(p_species).tier;
	return tier == data::BeastTier::YaoKing || tier == data::BeastTier::Calamity;
}

// domain == -1 时的确定性随机域（只依赖 seed，不消耗任何 RNG 流）。
[[nodiscard]] data::Domain random_domain(uint64_t p_seed) noexcept {
	const uint64_t mixed = core::splitmix64_mix(p_seed ^ 0x7A3D9C1B5E2F4A61ull);
	return static_cast<data::Domain>(
		mixed % static_cast<uint64_t>(data::Domain::Count)
	);
}

[[nodiscard]] tactics::HuntFighter make_human_fighter(uint8_t p_squad, uint8_t p_slot) noexcept {
	tactics::HuntFighter fighter{};
	fighter.squad = p_squad;
	fighter.team = Team::Player;
	fighter.species = data::Species::Count; // 人类哨兵（HuntFighter 约定）
	fighter.body_size = 1;
	fighter.attrs = HUMAN_ATTRIBUTES;
	fighter.hp_max = HUMAN_HP_MAX;
	fighter.hp = HUMAN_HP_MAX;
	fighter.weapon = HUMAN_WEAPONS[static_cast<std::size_t>(p_slot) % HUMAN_WEAPONS.size()];
	return fighter;
}

[[nodiscard]] tactics::HuntFighter make_beast_fighter(
	data::Species p_species,
	uint8_t p_squad,
	Team p_team
) noexcept {
	const data::SpeciesDef &species = data::species_def(p_species);
	tactics::HuntFighter fighter{};
	fighter.squad = p_squad;
	fighter.team = p_team;
	fighter.species = p_species;
	fighter.body_size = species.body_size;
	fighter.attrs = {species.base_str, species.base_con, species.base_agi, species.base_spi, 0, 0};
	fighter.hp_max = static_cast<uint16_t>(
		BEAST_HP_BASE + static_cast<uint16_t>(species.base_con) * BEAST_HP_PER_CON
	);
	fighter.hp = fighter.hp_max;
	// 异兽没有武器 / 技能栏字段（与 P2.8 同口径）：碎骨短斧作天然爪牙代理。
	fighter.weapon = data::Weapon::BoneSplittingAxe;
	fighter.is_boss = species_is_boss(p_species);
	return fighter;
}

// 同域一阶异兽：domain fauna 表里 BeastTier <= Fierce（非妖王 / 灾厄）的物种，
// 按 seed 决定起点后轮转取 3 只（该域合格物种 < 3 时允许重复）。
struct EnemyLineup {
	std::array<data::Species, DEFAULT_ENEMY_COUNT> species{};
};

[[nodiscard]] EnemyLineup pick_domain_enemies(data::Domain p_domain, uint64_t p_seed) noexcept {
	EnemyLineup lineup{};
	const data::DomainDef &domain = data::domain_def(p_domain);
	std::array<data::Species, data::DOMAIN_FAUNA_SLOTS> eligible{};
	std::size_t eligible_count = 0;
	const std::size_t slot_count = std::min<std::size_t>(
		domain.fauna_count,
		domain.fauna.size()
	);
	for (std::size_t slot = 0; slot < slot_count; ++slot) {
		const data::Species species = domain.fauna[slot].species;
		if (species >= data::Species::Count) {
			continue;
		}
		if (data::species_def(species).tier > data::BeastTier::Fierce) {
			continue;
		}
		eligible[eligible_count] = species;
		++eligible_count;
	}
	if (eligible_count == 0) {
		// 数据表理论上不会走到这里（每个域都有祥兽 / 凶兽）；保底给三只沃野一阶。
		lineup.species = {data::Species::LuShu, data::Species::Jiao, data::Species::Bo};
		return lineup;
	}
	const uint64_t mixed = core::splitmix64_mix(p_seed ^ 0x2C8F6A1D4E5B7093ull);
	const std::size_t offset = static_cast<std::size_t>(mixed % eligible_count);
	for (std::size_t index = 0; index < lineup.species.size(); ++index) {
		lineup.species[index] = eligible[(offset + index) % eligible_count];
	}
	return lineup;
}

// --- BattleUnit 查询 / 事件摘要 ---------------------------------------------

[[nodiscard]] std::size_t find_unit_index(const BattleSim &p_sim, BattleUnitId p_id) noexcept {
	const std::span<const BattleUnit> units = p_sim.units();
	for (std::size_t index = 0; index < units.size(); ++index) {
		if (units[index].id == p_id) {
			return index;
		}
	}
	return units.size();
}

// 单位 HP / 存活快照：一次动作内的伤害与失能统计用（不做跨动作累计）。
struct HpSnapshot {
	std::vector<uint16_t> hp{};
	std::vector<uint8_t> active{};
};

[[nodiscard]] HpSnapshot capture_hp(const BattleSim &p_sim) {
	HpSnapshot snapshot;
	const std::span<const BattleUnit> units = p_sim.units();
	snapshot.hp.resize(units.size());
	snapshot.active.resize(units.size());
	for (std::size_t index = 0; index < units.size(); ++index) {
		snapshot.hp[index] = units[index].hp;
		snapshot.active[index] = units[index].alive ? uint8_t{1} : uint8_t{0};
	}
	return snapshot;
}

// events() 的一条记录（见 battle_bridge.h 的键说明）。
struct BattleEventDraft {
	const char *action{"move"};
	int64_t unit{0};
	int64_t target{-1};
	int64_t damage{0};
	bool killed{false};
	int32_t x{0};
	int32_t y{0};
};

// 用「动作前快照 + 当前局面」算该动作对行动者敌对阵营造成的 HP 损失 / 失能，
// 并把快照推进到当前局面（Flee 的 Move → Retreat 两段可各记一条事件）。
[[nodiscard]] BattleEventDraft build_event(
	HpSnapshot &r_before,
	const BattleSim &p_sim,
	Team p_actor_team,
	const char *p_action,
	int64_t p_unit,
	int64_t p_target,
	int32_t p_x,
	int32_t p_y
) {
	BattleEventDraft draft{};
	draft.action = p_action;
	draft.unit = p_unit;
	draft.target = p_target;
	draft.x = p_x;
	draft.y = p_y;
	const std::span<const BattleUnit> units = p_sim.units();
	const std::size_t count = std::min(units.size(), r_before.hp.size());
	for (std::size_t index = 0; index < count; ++index) {
		const BattleUnit &unit = units[index];
		if (same_side_team(unit.team, p_actor_team)) {
			continue;
		}
		if (r_before.hp[index] > unit.hp) {
			draft.damage += static_cast<int64_t>(r_before.hp[index] - unit.hp);
		}
		if (r_before.active[index] != 0 && !unit.alive) {
			draft.killed = true;
		}
	}
	r_before = capture_hp(p_sim);
	return draft;
}

void append_event(godot::Array &r_events, const BattleEventDraft &p_draft) {
	godot::Dictionary event;
	event["action"] = godot::String::utf8(p_draft.action);
	event["unit"] = p_draft.unit;
	event["target"] = p_draft.target;
	event["damage"] = p_draft.damage;
	event["killed"] = p_draft.killed;
	event["x"] = static_cast<int64_t>(p_draft.x);
	event["y"] = static_cast<int64_t>(p_draft.y);
	r_events.push_back(event);
}

// 指令前置检查结果：当前单位 / 存活 / 未撤离。
struct ActorLookup {
	const BattleUnit *unit{nullptr};
	int64_t code{CMD_ERR_INVALID};
	const char *reason{"invalid argument"};
};

[[nodiscard]] ActorLookup lookup_actor(const BattleSim &p_sim, int64_t p_unit_id) {
	ActorLookup lookup{};
	BattleUnitId id;
	if (!parse_unit_id(p_unit_id, id)) {
		lookup.reason = "unit id out of range";
		return lookup;
	}
	const BattleUnit *unit = p_sim.unit(id);
	if (unit == nullptr) {
		lookup.reason = "unit not found";
		return lookup;
	}
	if (!unit->alive || p_sim.extracted(id)) {
		lookup.code = CMD_ERR_NOT_CURRENT;
		lookup.reason = "unit is dead or extracted";
		return lookup;
	}
	if (p_sim.current() != id) {
		lookup.code = CMD_ERR_NOT_CURRENT;
		lookup.reason = "unit is not the current unit";
		return lookup;
	}
	lookup.unit = unit;
	lookup.code = CMD_OK;
	lookup.reason = "ok";
	return lookup;
}

// --- 预览辅助 ---------------------------------------------------------------

// 主手武器最小射程（BattleSim::effective_range_min 的同口径副本；核心函数是私有的）。
[[nodiscard]] int32_t weapon_range_min(const BattleUnit &p_unit) noexcept {
	const std::size_t index = static_cast<std::size_t>(p_unit.main_hand);
	if (index >= data::WEAPON_COUNT) {
		return 1;
	}
	return static_cast<int32_t>(data::WEAPON_DEFS[index].range_min);
}

// 主手武器最大射程（含 Ranged 高地 +1，同 BattleSim::effective_range_max）。
[[nodiscard]] int32_t weapon_range_max(const HexBoard &p_board, const BattleUnit &p_unit) noexcept {
	const std::size_t index = static_cast<std::size_t>(p_unit.main_hand);
	if (index >= data::WEAPON_COUNT) {
		return 1;
	}
	const data::WeaponDef &weapon = data::WEAPON_DEFS[index];
	const tactics::BattleTile *tile = p_board.tile_at(p_unit.pos);
	const uint8_t height = tile != nullptr ? tile->height : uint8_t{0};
	return static_cast<int32_t>(weapon.range_max)
		   + tactics::role_range_bonus(tactics::role_of(p_unit), height);
}

// 预览伤害：在单位副本上调用核心 resolve_attack 试掷（本地 RNG，不碰 sim.rng()），
// 取「命中不暴击」= damage_min、「命中暴击」= damage_max，保证与真实结算同一公式。
struct DamagePreview {
	int32_t hit_per_mille{0};
	int32_t damage_min{0};
	int32_t damage_max{0};
};

[[nodiscard]] DamagePreview preview_damage(
	const BattleSim &p_sim,
	const BattleUnit &p_attacker,
	const BattleUnit &p_target,
	const data::SkillDef &p_skill,
	const tactics::CombatModifiers &p_mods
) {
	DamagePreview result{};
	result.hit_per_mille =
		tactics::hit_chance_per_mille(p_sim.board(), p_attacker, p_target, p_skill, p_mods);
	const int32_t crit_chance = tactics::crit_chance_per_mille(p_attacker, p_target);
	int32_t damage_min = -1;
	int32_t damage_max = -1;
	const uint64_t preview_seed =
		p_sim.state_hash()
		^ (static_cast<uint64_t>(static_cast<uint32_t>(p_skill.id)) << 32)
		^ 0x9E3779B97F4A7C15ull;
	core::Rng rng{preview_seed};
	for (int32_t roll = 0; roll < PREVIEW_ROLL_LIMIT; ++roll) {
		if (damage_min >= 0 && (damage_max >= 0 || crit_chance == 0)) {
			break;
		}
		BattleUnit attacker_copy = p_attacker;
		BattleUnit target_copy = p_target;
		const tactics::CombatResult outcome = tactics::resolve_attack(
			p_sim.board(),
			attacker_copy,
			target_copy,
			p_skill,
			p_mods,
			rng
		);
		if (!outcome.hit) {
			continue;
		}
		if (!outcome.critical) {
			if (damage_min < 0) {
				damage_min = static_cast<int32_t>(outcome.damage);
			}
		} else if (damage_max < 0) {
			damage_max = static_cast<int32_t>(outcome.damage);
		}
	}
	result.damage_min = damage_min < 0 ? 0 : damage_min;
	if (damage_max < 0) {
		damage_max = result.damage_min;
	}
	result.damage_max = damage_max;
	return result;
}

// 目标格上的存活单位（含非敌对；供技能预览区分「空地 / 友军 / 敌人」）。
[[nodiscard]] const BattleUnit *unit_at(const BattleSim &p_sim, HexPos p_pos) noexcept {
	for (const BattleUnit &unit : p_sim.units()) {
		if (!unit.alive) {
			continue;
		}
		if (p_sim.extracted(unit.id)) {
			continue;
		}
		if (unit.pos == p_pos) {
			return &unit;
		}
	}
	return nullptr;
}

} // namespace

// ---------------------------------------------------------------------------
// 建场
// ---------------------------------------------------------------------------

bool DahuangBattle::create(int64_t p_seed, int64_t p_kind, int64_t p_size, int64_t p_domain) {
	clear_error();
	return guarded(false, [&]() -> bool {
		m_sim.reset();
		m_meta.clear();
		m_events.clear();

		if (p_kind < 0 || p_kind >= static_cast<int64_t>(tactics::BattleKind::Count)) {
			set_error(godot::String::utf8("create: kind must be 0 (Hunt) or 1 (Dungeon)"));
			return false;
		}
		if (p_size < 0 || p_size >= static_cast<int64_t>(tactics::FieldSize::Count)) {
			set_error(godot::String::utf8("create: size must be 0..2 (Small/Medium/Large)"));
			return false;
		}
		if (p_domain < -1 || p_domain >= static_cast<int64_t>(data::Domain::Count)) {
			set_error(godot::String::utf8("create: domain must be -1 (random) or 0..4"));
			return false;
		}

		const uint64_t seed = static_cast<uint64_t>(p_seed);
		const data::Domain domain =
			p_domain < 0 ? random_domain(seed) : static_cast<data::Domain>(p_domain);

		const uint8_t player_count = m_party_player_count > 0
										 ? static_cast<uint8_t>(m_party_player_count)
										 : DEFAULT_PLAYER_COUNT;
		if (player_count == 0 || player_count > tactics::HUNT_PLAYER_CAPACITY) {
			set_error(godot::String::utf8("create: player count out of range (1..12)"));
			return false;
		}

		tactics::HuntSetup setup{};
		setup.seed = seed;
		setup.kind = static_cast<tactics::BattleKind>(p_kind);
		setup.size = static_cast<tactics::FieldSize>(p_size);
		setup.world_center = DEFAULT_WORLD_CENTER;
		setup.map = nullptr;    // 无大地图：用域权重合成战场（P2.4 支持 nullptr）
		setup.layout = nullptr;
		setup.domain = domain;
		setup.max_turns = DEFAULT_MAX_TURNS;

		for (uint8_t index = 0; index < player_count; ++index) {
			const std::size_t slot = static_cast<std::size_t>(index);
			const bool beast_player =
				m_party_player_count > 0 && slot < m_party_species.size()
				&& m_party_species[slot] > 0;
			if (beast_player) {
				const data::Species species =
					static_cast<data::Species>(m_party_species[slot] - 1);
				setup.players[index] = make_beast_fighter(species, index, Team::Player);
			} else {
				setup.players[index] = make_human_fighter(index, index);
			}
		}
		setup.player_count = player_count;

		const EnemyLineup default_enemies = pick_domain_enemies(domain, seed);
		// P4.6：configure_enemies() 可覆盖敌方阵容（妖王围猎）；空配置走默认 3 只。
		std::vector<data::Species> enemy_species;
		if (!m_enemy_species.empty()) {
			enemy_species.reserve(m_enemy_species.size());
			for (const int32_t species_code : m_enemy_species) {
				enemy_species.push_back(static_cast<data::Species>(species_code));
			}
		} else {
			enemy_species.assign(default_enemies.species.begin(), default_enemies.species.end());
		}
		for (std::size_t index = 0; index < enemy_species.size(); ++index) {
			setup.enemies[index] = make_beast_fighter(enemy_species[index], 0, Team::Enemy);
		}
		setup.enemy_count = static_cast<uint8_t>(enemy_species.size());

		std::expected<tactics::HuntBattle, core::Error> assembled =
			tactics::build_hunt_battle(setup);
		if (!assembled.has_value()) {
			set_error(bind::error_text("create", assembled.error()));
			return false;
		}
		const tactics::HuntBattle &battle = *assembled;
		if (battle.unit_count == 0 || battle.field.board.width() < 3
			|| battle.field.board.height() < 3) {
			set_error(godot::String::utf8("create: assembled battle is empty"));
			return false;
		}

		tactics::BattleSetup battle_setup{};
		battle_setup.width = battle.field.board.width();
		battle_setup.height = battle.field.board.height();
		battle_setup.seed = seed;
		battle_setup.units.assign(
			battle.units.begin(),
			battle.units.begin() + static_cast<std::ptrdiff_t>(battle.unit_count)
		);
		const std::span<const tactics::BattleTile> tiles = battle.field.board.tiles();
		battle_setup.tiles.assign(tiles.begin(), tiles.end());

		std::expected<BattleSim, core::Error> created = BattleSim::create(battle_setup);
		if (!created.has_value()) {
			set_error(bind::error_text("create", created.error()));
			return false;
		}
		m_sim = std::make_unique<BattleSim>(std::move(*created));

		// 旁路元数据：BattleUnit 没有 species / is_boss 字段（HuntBattle 有），
		// 单位顺序固定 players → allies → enemies（与 HuntBattle 一致）。
		m_meta.reserve(static_cast<std::size_t>(battle.unit_count));
		for (uint8_t index = 0; index < battle.player_count; ++index) {
			UnitMeta meta{};
			const std::size_t slot = static_cast<std::size_t>(index);
			const bool beast_player =
				m_party_player_count > 0 && slot < m_party_species.size()
				&& m_party_species[slot] > 0;
			if (beast_player) {
				meta.species = m_party_species[slot] - 1;
				meta.human = false;
				meta.is_boss = species_is_boss(static_cast<data::Species>(meta.species));
			}
			m_meta.push_back(meta);
		}
		for (uint8_t index = 0; index < battle.enemy_count; ++index) {
			UnitMeta meta{};
			meta.species = static_cast<int32_t>(enemy_species[index]);
			meta.human = false;
			meta.is_boss = species_is_boss(enemy_species[index]);
			m_meta.push_back(meta);
		}
		if (m_meta.size() != static_cast<std::size_t>(battle.unit_count)) {
			set_error(godot::String::utf8("create: unit metadata size mismatch"));
			m_sim.reset();
			m_meta.clear();
			return false;
		}
		return true;
	});
}

bool DahuangBattle::configure_party(
	int64_t p_player_count,
	godot::PackedInt32Array p_species_or_zero
) {
	clear_error();
	return guarded(false, [&]() -> bool {
		if (p_player_count == 0) {
			// 0 = 恢复默认 4 人混编（其余参数忽略）。
			m_party_player_count = 0;
			m_party_species.clear();
			return true;
		}
		if (p_player_count < 0
			|| p_player_count > static_cast<int64_t>(tactics::HUNT_PLAYER_CAPACITY)) {
			set_error(godot::String::utf8("configure_party: player_count must be 0..12"));
			return false;
		}
		const int64_t species_count = p_species_or_zero.size();
		if (species_count != 0 && species_count != p_player_count) {
			set_error(godot::String::utf8(
				"configure_party: species array size must be 0 or player_count"
			));
			return false;
		}
		std::vector<int32_t> species;
		species.reserve(static_cast<std::size_t>(p_player_count));
		for (int64_t index = 0; index < p_player_count; ++index) {
			const int32_t code = species_count == 0 ? 0 : p_species_or_zero[index];
			// 0 = 人类；1..24 = Species 枚举值 + 1（GDScript 侧 0 已被人类占用）。
			if (code < 0 || code > static_cast<int32_t>(data::Species::Count)) {
				set_error(godot::String::utf8(
					"configure_party: species entry must be 0 (human) or 1..24"
				));
				return false;
			}
			species.push_back(code);
		}
		m_party_player_count = p_player_count;
		m_party_species = std::move(species);
		return true;
	});
}

bool DahuangBattle::configure_enemies(godot::PackedInt32Array p_species_ids) {
	clear_error();
	return guarded(false, [&]() -> bool {
		const int64_t count = p_species_ids.size();
		if (count == 0) {
			// 空数组 = 恢复默认 3 只同域一阶异兽（只影响下一次 create）。
			m_enemy_species.clear();
			return true;
		}
		if (count > static_cast<int64_t>(tactics::HUNT_ENEMY_CAPACITY)) {
			set_error(godot::String::utf8(
				"configure_enemies: species array size must be 0 (default) or 1..8"
			));
			return false;
		}
		std::vector<int32_t> species;
		species.reserve(static_cast<std::size_t>(count));
		for (int64_t index = 0; index < count; ++index) {
			// 每个元素 = Species 枚举值（0..23，见 data/species_defs.h）。
			const int32_t code = p_species_ids[index];
			if (code < 0 || code >= static_cast<int32_t>(data::Species::Count)) {
				set_error(godot::String::utf8("configure_enemies: species entry must be 0..23"));
				return false;
			}
			species.push_back(code);
		}
		m_enemy_species = std::move(species);
		return true;
	});
}

// ---------------------------------------------------------------------------
// 只读查询
// ---------------------------------------------------------------------------

int64_t DahuangBattle::width() const {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		return m_sim ? static_cast<int64_t>(m_sim->board().width()) : 0;
	});
}

int64_t DahuangBattle::height() const {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		return m_sim ? static_cast<int64_t>(m_sim->board().height()) : 0;
	});
}

int64_t DahuangBattle::unit_count() const {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		return m_sim ? static_cast<int64_t>(m_sim->units().size()) : 0;
	});
}

int64_t DahuangBattle::enemy_count() const {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		if (m_sim) {
			// 建场后以实际战场为准（默认阵容 / configure_enemies 的最终裁决值）。
			int64_t total = 0;
			for (const BattleUnit &unit : m_sim->units()) {
				if (unit.team == Team::Enemy) {
					++total;
				}
			}
			return total;
		}
		return m_enemy_species.empty()
				   ? static_cast<int64_t>(DEFAULT_ENEMY_COUNT)
				   : static_cast<int64_t>(m_enemy_species.size());
	});
}

godot::Dictionary DahuangBattle::unit_info(int64_t p_index) const {
	clear_error();
	return guarded(godot::Dictionary{}, [&]() -> godot::Dictionary {
		godot::Dictionary result{};
		if (!m_sim) {
			set_error(godot::String::utf8("unit_info: battle not created"));
			return result;
		}
		const std::span<const BattleUnit> units = m_sim->units();
		if (p_index < 0 || static_cast<std::size_t>(p_index) >= units.size()) {
			set_error(godot::String::utf8("unit_info: index out of range"));
			return result;
		}
		const std::size_t index = static_cast<std::size_t>(p_index);
		const BattleUnit &unit = units[index];
		const UnitMeta meta = index < m_meta.size() ? m_meta[index] : UnitMeta{};

		result["id"] = static_cast<int64_t>(unit.id.raw());
		result["team"] = player_side(unit.team) ? int64_t{0} : int64_t{1};
		result["x"] = static_cast<int64_t>(core::hex_offset_col(unit.pos));
		result["y"] = static_cast<int64_t>(core::hex_offset_row(unit.pos));
		result["hp"] = static_cast<int64_t>(unit.hp);
		result["hp_max"] = static_cast<int64_t>(unit.hp_max);
		result["weapon"] = static_cast<int64_t>(unit.main_hand);
		const tactics::BattleSkillBar bar = tactics::skill_bar(unit);
		std::vector<int32_t> skill_ids;
		skill_ids.reserve(bar.count);
		for (uint8_t slot = 0; slot < bar.count; ++slot) {
			skill_ids.push_back(static_cast<int32_t>(bar.skills[slot]));
		}
		result["skills"] = pack_int32(skill_ids);
		result["defending"] = m_sim->defending(unit.id);
		result["stunned"] = m_sim->stunned(unit.id);
		result["extracted"] = m_sim->extracted(unit.id);
		result["species"] = static_cast<int64_t>(meta.species);
		result["body_size"] = static_cast<int64_t>(unit.body_size);
		result["intelligence"] = static_cast<int64_t>(unit.intelligence);
		result["flying"] = unit.flying;
		result["is_boss"] = meta.is_boss;
		godot::String name;
		if (meta.human) {
			name = godot::String::utf8("猎人");
			name += godot::String::num_int64(p_index + 1);
		} else if (meta.species >= 0
				   && meta.species < static_cast<int32_t>(data::Species::Count)) {
			name = bind::to_godot_string(
				data::species_def(static_cast<data::Species>(meta.species)).name
			);
		} else {
			name = godot::String::utf8("单位");
		}
		result["name"] = name;
		return result;
	});
}

godot::Dictionary DahuangBattle::tile_info(int64_t p_x, int64_t p_y) const {
	clear_error();
	return guarded(godot::Dictionary{}, [&]() -> godot::Dictionary {
		godot::Dictionary result{};
		if (!m_sim) {
			set_error(godot::String::utf8("tile_info: battle not created"));
			return result;
		}
		HexPos pos{};
		if (!offset_to_hex(p_x, p_y, pos)) {
			set_error(godot::String::utf8("tile_info: coordinate out of int32 range"));
			return result;
		}
		const HexBoard &board = m_sim->board();
		const tactics::BattleTile *tile = board.tile_at(pos);
		if (tile == nullptr) {
			set_error(godot::String::utf8("tile_info: out of board bounds"));
			return result;
		}
		result["terrain"] = static_cast<int64_t>(tile->terrain);
		result["height"] = static_cast<int64_t>(tile->height);
		result["element"] = static_cast<int64_t>(tile->element);
		result["blocks"] = tile->blocks;
		result["move_cost"] = static_cast<int64_t>(board.move_cost(pos));
		return result;
	});
}

int64_t DahuangBattle::current_unit_id() const {
	clear_error();
	return guarded<int64_t>(-1, [&]() -> int64_t {
		if (!m_sim) {
			return -1;
		}
		const BattleUnitId current = m_sim->current();
		return current.valid() ? static_cast<int64_t>(current.raw()) : int64_t{-1};
	});
}

int64_t DahuangBattle::state_hash() const {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		return m_sim ? static_cast<int64_t>(m_sim->state_hash()) : int64_t{0};
	});
}

bool DahuangBattle::finished() const {
	clear_error();
	return guarded(false, [&]() -> bool {
		return m_sim ? m_sim->outcome().finished : false;
	});
}

int64_t DahuangBattle::winner() const {
	clear_error();
	return guarded<int64_t>(-1, [&]() -> int64_t {
		if (!m_sim) {
			return -1;
		}
		const tactics::BattleOutcome outcome = m_sim->outcome();
		if (!outcome.finished) {
			return -1;
		}
		return outcome.winner == Team::Enemy ? int64_t{1} : int64_t{0};
	});
}

int64_t DahuangBattle::turns() const {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		return m_sim ? static_cast<int64_t>(m_sim->outcome().turns) : int64_t{0};
	});
}

godot::PackedInt32Array DahuangBattle::timeline() const {
	clear_error();
	return guarded(godot::PackedInt32Array{}, [&]() -> godot::PackedInt32Array {
		if (!m_sim) {
			set_error(godot::String::utf8("timeline: battle not created"));
			return godot::PackedInt32Array{};
		}
		const std::span<const tactics::TimelineEntry> entries = m_sim->timeline().entries();
		std::vector<int32_t> values;
		values.reserve(entries.size() * 2u);
		for (const tactics::TimelineEntry &entry : entries) {
			values.push_back(static_cast<int32_t>(entry.unit.raw()));
			// next_act 是 CTB 累计值，正常局面远小于 INT32_MAX；越界时饱和，不 UB。
			const uint32_t next_act = entry.next_act;
			values.push_back(
				next_act > 0x7FFFFFFFu ? int32_t{0x7FFFFFFF} : static_cast<int32_t>(next_act)
			);
		}
		return pack_int32(values);
	});
}

godot::PackedInt32Array DahuangBattle::reachable(int64_t p_unit_id) const {
	clear_error();
	return guarded(godot::PackedInt32Array{}, [&]() -> godot::PackedInt32Array {
		if (!m_sim) {
			set_error(godot::String::utf8("reachable: battle not created"));
			return godot::PackedInt32Array{};
		}
		BattleUnitId id;
		if (!parse_unit_id(p_unit_id, id)) {
			set_error(godot::String::utf8("reachable: unit id out of range"));
			return godot::PackedInt32Array{};
		}
		if (m_sim->unit(id) == nullptr) {
			set_error(godot::String::utf8("reachable: unit not found"));
			return godot::PackedInt32Array{};
		}
		return pack_hex_offsets(m_sim->reachable(id));
	});
}

godot::PackedInt32Array DahuangBattle::attack_range(int64_t p_unit_id) const {
	clear_error();
	return guarded(godot::PackedInt32Array{}, [&]() -> godot::PackedInt32Array {
		if (!m_sim) {
			set_error(godot::String::utf8("attack_range: battle not created"));
			return godot::PackedInt32Array{};
		}
		BattleUnitId id;
		if (!parse_unit_id(p_unit_id, id)) {
			set_error(godot::String::utf8("attack_range: unit id out of range"));
			return godot::PackedInt32Array{};
		}
		if (m_sim->unit(id) == nullptr) {
			set_error(godot::String::utf8("attack_range: unit not found"));
			return godot::PackedInt32Array{};
		}
		return pack_hex_offsets(m_sim->attack_range(id));
	});
}

godot::Dictionary DahuangBattle::skill_preview(
	int64_t p_unit_id,
	int64_t p_skill_id,
	int64_t p_target_x,
	int64_t p_target_y
) const {
	clear_error();
	return guarded(godot::Dictionary{}, [&]() -> godot::Dictionary {
		godot::Dictionary result{};
		result["valid"] = false;
		result["hit_chance"] = int64_t{0};
		result["damage_min"] = int64_t{0};
		result["damage_max"] = int64_t{0};
		result["element"] = int64_t{0};
		result["reason"] = godot::String::utf8("invalid");

		auto reject = [&result, this](std::string_view p_reason) -> godot::Dictionary {
			result["reason"] = bind::to_godot_string(p_reason);
			set_error(bind::to_godot_string(p_reason));
			return result;
		};

		if (!m_sim) {
			return reject("not_created");
		}
		BattleUnitId unit_id;
		if (!parse_unit_id(p_unit_id, unit_id)) {
			return reject("invalid_unit_id");
		}
		const BattleUnit *actor = m_sim->unit(unit_id);
		if (actor == nullptr) {
			return reject("unit_not_found");
		}
		if (!actor->alive || m_sim->extracted(unit_id)) {
			return reject("unit_dead_or_extracted");
		}
		if (m_sim->current() != unit_id) {
			return reject("not_current_unit");
		}
		if (p_skill_id < 0 || p_skill_id >= static_cast<int64_t>(data::SKILL_COUNT)) {
			return reject("invalid_skill_id");
		}
		HexPos target_pos{};
		if (!offset_to_hex(p_target_x, p_target_y, target_pos)) {
			return reject("invalid_target_coordinate");
		}
		const HexBoard &board = m_sim->board();
		if (!board.in_bounds(target_pos)) {
			return reject("target_out_of_bounds");
		}
		const data::Skill skill = static_cast<data::Skill>(p_skill_id);
		const data::SkillDef &skill_data = data::skill_def(skill);
		const std::size_t skill_index = static_cast<std::size_t>(skill);
		const bool basic_attack = skill == data::Skill::BasicStrike;

		const BattleUnit *target = unit_at(*m_sim, target_pos);
		const bool hostile_target =
			target != nullptr && !same_side_team(target->team, actor->team);
		const int32_t distance = core::hex_distance(actor->pos, target_pos);

		if (basic_attack) {
			// 普攻：BattleSim::attack 的判定口径（武器射程 / AP / 敌对目标）。
			const int32_t min_range = weapon_range_min(*actor);
			const int32_t max_range = weapon_range_max(board, *actor);
			if (distance < min_range || distance > max_range) {
				return reject("out_of_range");
			}
			if (actor->ap < 1) {
				return reject("not_enough_ap");
			}
			if (!hostile_target) {
				return reject("no_target");
			}
		} else {
			// 战技：BattleSim::use_skill 的判定口径。
			if (!tactics::skill_available(*actor, skill)) {
				return reject("skill_not_available");
			}
			if (actor->cooldowns[skill_index] > 0) {
				return reject("skill_on_cooldown");
			}
			if (actor->ap < skill_data.ap_cost) {
				return reject("not_enough_ap");
			}
			const int32_t min_range = static_cast<int32_t>(skill_data.range_min);
			const int32_t max_range = std::min(
				static_cast<int32_t>(skill_data.range_max),
				weapon_range_max(board, *actor)
			);
			if (min_range > max_range || distance < min_range || distance > max_range) {
				return reject("out_of_range");
			}
			// 单体伤害技能必须有敌对目标；范围 / 功能技能允许对空地施放。
			if (skill_data.power > 0 && !hostile_target && skill_data.aoe_radius == 0) {
				return reject("no_target");
			}
		}

		result["valid"] = true;
		result["element"] = static_cast<int64_t>(tactics::attack_element(*actor, skill_data));
		result["reason"] = godot::String::utf8("ok");
		if (hostile_target) {
			tactics::CombatModifiers mods =
				tactics::compute_modifiers(board, *actor, *target);
			if (m_sim->defending(target->id)) {
				mods.defend_reduction_per_mille = tactics::DEFEND_REDUCTION_PER_MILLE;
			}
			const DamagePreview preview =
				preview_damage(*m_sim, *actor, *target, skill_data, mods);
			result["hit_chance"] = static_cast<int64_t>(preview.hit_per_mille);
			result["damage_min"] = static_cast<int64_t>(preview.damage_min);
			result["damage_max"] = static_cast<int64_t>(preview.damage_max);
		}
		return result;
	});
}

// ---------------------------------------------------------------------------
// 指令
// ---------------------------------------------------------------------------

int64_t DahuangBattle::move(int64_t p_unit_id, int64_t p_x, int64_t p_y) {
	clear_error();
	return guarded<int64_t>(CMD_ERR_OTHER, [&]() -> int64_t {
		m_events.clear();
		if (!m_sim) {
			set_error(godot::String::utf8("move: battle not created"));
			return CMD_ERR_INVALID;
		}
		const ActorLookup actor = lookup_actor(*m_sim, p_unit_id);
		if (actor.code != CMD_OK) {
			set_error(godot::String::utf8("move: ") + bind::to_godot_string(actor.reason));
			return actor.code;
		}
		HexPos target{};
		if (!offset_to_hex(p_x, p_y, target)) {
			set_error(godot::String::utf8("move: coordinate out of int32 range"));
			return CMD_ERR_INVALID;
		}
		if (!m_sim->board().in_bounds(target)) {
			set_error(godot::String::utf8("move: target out of board bounds"));
			return CMD_ERR_INVALID;
		}
		const Team actor_team = actor.unit->team;
		HpSnapshot before = capture_hp(*m_sim);
		const std::expected<void, core::Error> moved = m_sim->move(actor.unit->id, target);
		if (!moved.has_value()) {
			set_error(bind::error_text("move", moved.error()));
			return translate_error(moved.error());
		}
		const BattleUnit *self = m_sim->unit(actor.unit->id);
		const HexPos actual = self != nullptr ? self->pos : target;
		append_event(
			m_events,
			build_event(
				before,
				*m_sim,
				actor_team,
				"move",
				static_cast<int64_t>(actor.unit->id.raw()),
				-1,
				core::hex_offset_col(actual),
				core::hex_offset_row(actual)
			)
		);
		return CMD_OK;
	});
}

int64_t DahuangBattle::attack(int64_t p_unit_id, int64_t p_target_unit_id) {
	clear_error();
	return guarded<int64_t>(CMD_ERR_OTHER, [&]() -> int64_t {
		m_events.clear();
		if (!m_sim) {
			set_error(godot::String::utf8("attack: battle not created"));
			return CMD_ERR_INVALID;
		}
		const ActorLookup actor = lookup_actor(*m_sim, p_unit_id);
		if (actor.code != CMD_OK) {
			set_error(godot::String::utf8("attack: ") + bind::to_godot_string(actor.reason));
			return actor.code;
		}
		BattleUnitId target_id;
		if (!parse_unit_id(p_target_unit_id, target_id)) {
			set_error(godot::String::utf8("attack: target id out of range"));
			return CMD_ERR_NO_TARGET;
		}
		const BattleUnit *target = m_sim->unit(target_id);
		if (target == nullptr || !target->alive || m_sim->extracted(target_id)) {
			set_error(godot::String::utf8("attack: target missing or dead"));
			return CMD_ERR_NO_TARGET;
		}
		if (same_side_team(target->team, actor.unit->team)) {
			set_error(godot::String::utf8("attack: target is friendly"));
			return CMD_ERR_INVALID;
		}
		const Team actor_team = actor.unit->team;
		const HexPos target_pos = target->pos;
		HpSnapshot before = capture_hp(*m_sim);
		const std::expected<tactics::CombatResult, core::Error> attacked =
			m_sim->attack(actor.unit->id, target_id);
		if (!attacked.has_value()) {
			set_error(bind::error_text("attack", attacked.error()));
			return translate_error(attacked.error());
		}
		append_event(
			m_events,
			build_event(
				before,
				*m_sim,
				actor_team,
				"attack",
				static_cast<int64_t>(actor.unit->id.raw()),
				static_cast<int64_t>(target_id.raw()),
				core::hex_offset_col(target_pos),
				core::hex_offset_row(target_pos)
			)
		);
		return CMD_OK;
	});
}

int64_t DahuangBattle::use_skill(
	int64_t p_unit_id,
	int64_t p_skill_id,
	int64_t p_x,
	int64_t p_y
) {
	clear_error();
	return guarded<int64_t>(CMD_ERR_OTHER, [&]() -> int64_t {
		m_events.clear();
		if (!m_sim) {
			set_error(godot::String::utf8("use_skill: battle not created"));
			return CMD_ERR_INVALID;
		}
		const ActorLookup actor = lookup_actor(*m_sim, p_unit_id);
		if (actor.code != CMD_OK) {
			set_error(godot::String::utf8("use_skill: ") + bind::to_godot_string(actor.reason));
			return actor.code;
		}
		if (p_skill_id < 0 || p_skill_id >= static_cast<int64_t>(data::SKILL_COUNT)) {
			set_error(godot::String::utf8("use_skill: skill id out of range"));
			return CMD_ERR_INVALID;
		}
		HexPos target{};
		if (!offset_to_hex(p_x, p_y, target)) {
			set_error(godot::String::utf8("use_skill: coordinate out of int32 range"));
			return CMD_ERR_INVALID;
		}
		if (!m_sim->board().in_bounds(target)) {
			set_error(godot::String::utf8("use_skill: target out of board bounds"));
			return CMD_ERR_INVALID;
		}
		const data::Skill skill = static_cast<data::Skill>(p_skill_id);
		const Team actor_team = actor.unit->team;
		const BattleUnit *occupied = unit_at(*m_sim, target);
		const int64_t target_raw = occupied != nullptr
									   ? static_cast<int64_t>(occupied->id.raw())
									   : int64_t{-1};
		HpSnapshot before = capture_hp(*m_sim);
		const std::expected<tactics::CombatResult, core::Error> used =
			m_sim->use_skill(actor.unit->id, skill, target);
		if (!used.has_value()) {
			set_error(bind::error_text("use_skill", used.error()));
			return translate_error(used.error());
		}
		append_event(
			m_events,
			build_event(
				before,
				*m_sim,
				actor_team,
				"skill",
				static_cast<int64_t>(actor.unit->id.raw()),
				target_raw,
				core::hex_offset_col(target),
				core::hex_offset_row(target)
			)
		);
		return CMD_OK;
	});
}

int64_t DahuangBattle::wait_unit(int64_t p_unit_id) {
	clear_error();
	return guarded<int64_t>(CMD_ERR_OTHER, [&]() -> int64_t {
		m_events.clear();
		if (!m_sim) {
			set_error(godot::String::utf8("wait_unit: battle not created"));
			return CMD_ERR_INVALID;
		}
		const ActorLookup actor = lookup_actor(*m_sim, p_unit_id);
		if (actor.code != CMD_OK) {
			set_error(godot::String::utf8("wait_unit: ") + bind::to_godot_string(actor.reason));
			return actor.code;
		}
		const Team actor_team = actor.unit->team;
		const HexPos actor_pos = actor.unit->pos;
		HpSnapshot before = capture_hp(*m_sim);
		const std::expected<void, core::Error> waited = m_sim->wait(actor.unit->id);
		if (!waited.has_value()) {
			set_error(bind::error_text("wait_unit", waited.error()));
			return translate_error(waited.error());
		}
		append_event(
			m_events,
			build_event(
				before,
				*m_sim,
				actor_team,
				"wait",
				static_cast<int64_t>(actor.unit->id.raw()),
				-1,
				core::hex_offset_col(actor_pos),
				core::hex_offset_row(actor_pos)
			)
		);
		return CMD_OK;
	});
}

int64_t DahuangBattle::defend(int64_t p_unit_id) {
	clear_error();
	return guarded<int64_t>(CMD_ERR_OTHER, [&]() -> int64_t {
		m_events.clear();
		if (!m_sim) {
			set_error(godot::String::utf8("defend: battle not created"));
			return CMD_ERR_INVALID;
		}
		const ActorLookup actor = lookup_actor(*m_sim, p_unit_id);
		if (actor.code != CMD_OK) {
			set_error(godot::String::utf8("defend: ") + bind::to_godot_string(actor.reason));
			return actor.code;
		}
		const Team actor_team = actor.unit->team;
		const HexPos actor_pos = actor.unit->pos;
		HpSnapshot before = capture_hp(*m_sim);
		const std::expected<void, core::Error> defended = m_sim->defend(actor.unit->id);
		if (!defended.has_value()) {
			set_error(bind::error_text("defend", defended.error()));
			return translate_error(defended.error());
		}
		append_event(
			m_events,
			build_event(
				before,
				*m_sim,
				actor_team,
				"defend",
				static_cast<int64_t>(actor.unit->id.raw()),
				-1,
				core::hex_offset_col(actor_pos),
				core::hex_offset_row(actor_pos)
			)
		);
		return CMD_OK;
	});
}

int64_t DahuangBattle::swap_weapon(int64_t p_unit_id) {
	clear_error();
	return guarded<int64_t>(CMD_ERR_OTHER, [&]() -> int64_t {
		m_events.clear();
		if (!m_sim) {
			set_error(godot::String::utf8("swap_weapon: battle not created"));
			return CMD_ERR_INVALID;
		}
		const ActorLookup actor = lookup_actor(*m_sim, p_unit_id);
		if (actor.code != CMD_OK) {
			set_error(
				godot::String::utf8("swap_weapon: ") + bind::to_godot_string(actor.reason)
			);
			return actor.code;
		}
		const Team actor_team = actor.unit->team;
		const HexPos actor_pos = actor.unit->pos;
		HpSnapshot before = capture_hp(*m_sim);
		const std::expected<void, core::Error> swapped = m_sim->swap_weapon(actor.unit->id);
		if (!swapped.has_value()) {
			set_error(bind::error_text("swap_weapon", swapped.error()));
			return translate_error(swapped.error());
		}
		append_event(
			m_events,
			build_event(
				before,
				*m_sim,
				actor_team,
				"swap",
				static_cast<int64_t>(actor.unit->id.raw()),
				-1,
				core::hex_offset_col(actor_pos),
				core::hex_offset_row(actor_pos)
			)
		);
		return CMD_OK;
	});
}

int64_t DahuangBattle::retreat(int64_t p_unit_id) {
	clear_error();
	return guarded<int64_t>(CMD_ERR_OTHER, [&]() -> int64_t {
		m_events.clear();
		if (!m_sim) {
			set_error(godot::String::utf8("retreat: battle not created"));
			return CMD_ERR_INVALID;
		}
		const ActorLookup actor = lookup_actor(*m_sim, p_unit_id);
		if (actor.code != CMD_OK) {
			set_error(godot::String::utf8("retreat: ") + bind::to_godot_string(actor.reason));
			return actor.code;
		}
		const Team actor_team = actor.unit->team;
		const HexPos actor_pos = actor.unit->pos;
		HpSnapshot before = capture_hp(*m_sim);
		const std::expected<void, core::Error> retreated = m_sim->retreat(actor.unit->id);
		if (!retreated.has_value()) {
			set_error(bind::error_text("retreat", retreated.error()));
			return translate_error(retreated.error());
		}
		append_event(
			m_events,
			build_event(
				before,
				*m_sim,
				actor_team,
				"retreat",
				static_cast<int64_t>(actor.unit->id.raw()),
				-1,
				core::hex_offset_col(actor_pos),
				core::hex_offset_row(actor_pos)
			)
		);
		return CMD_OK;
	});
}

// ---------------------------------------------------------------------------
// AI
// ---------------------------------------------------------------------------

int64_t DahuangBattle::execute_ai_step(bool p_keep_events) {
	if (!m_sim) {
		set_error(godot::String::utf8("ai_step: battle not created"));
		return CMD_ERR_INVALID;
	}
	BattleSim &sim = *m_sim;
	if (!p_keep_events) {
		m_events.clear();
	}
	if (sim.outcome().finished) {
		set_error(godot::String::utf8("ai_step: battle already finished"));
		return CMD_ERR_NOT_CURRENT;
	}
	const BattleUnitId actor_id = sim.current();
	if (!actor_id.valid()) {
		set_error(godot::String::utf8("ai_step: no current unit"));
		return CMD_ERR_NOT_CURRENT;
	}
	const std::size_t actor_index = find_unit_index(sim, actor_id);
	if (actor_index >= sim.units().size()) {
		set_error(godot::String::utf8("ai_step: current unit missing from unit list"));
		return CMD_ERR_OTHER;
	}
	const Team actor_team = sim.units()[actor_index].team;

	// 与 P2.6 run_hunt_impl 完全同款：部位表传 nullptr（本阶段不做妖王部位回合），
	// 调优用 default_ai_tuning()，随机只消耗 sim.rng()。
	const tactics::AiDecision decision = tactics::decide_unit_action(
		sim.board(),
		sim.units(),
		actor_id.raw(),
		nullptr,
		tactics::default_ai_tuning(),
		sim.rng()
	);

	HpSnapshot before = capture_hp(sim);
	bool action_ok = false;
	bool advanced = false;
	switch (decision.action) {
		case tactics::AiAction::Move: {
			const std::expected<void, core::Error> moved = sim.move(actor_id, decision.move_to);
			action_ok = moved.has_value();
			if (action_ok) {
				const BattleUnit *self = sim.unit(actor_id);
				const HexPos actual = self != nullptr ? self->pos : decision.move_to;
				append_event(
					m_events,
					build_event(
						before,
						sim,
						actor_team,
						"move",
						static_cast<int64_t>(actor_id.raw()),
						-1,
						core::hex_offset_col(actual),
						core::hex_offset_row(actual)
					)
				);
			}
			break;
		}
		case tactics::AiAction::Attack: {
			const BattleUnitId target_id = BattleUnitId::from(decision.target_unit);
			const BattleUnit *target = sim.unit(target_id);
			const BattleUnit *self = sim.unit(actor_id);
			if (target != nullptr && self != nullptr && target->alive
				&& !sim.extracted(target_id)
				&& !same_side_team(target->team, self->team)) {
				const HexPos target_pos = target->pos;
				const std::expected<tactics::CombatResult, core::Error> attacked =
					sim.attack(actor_id, target_id);
				action_ok = attacked.has_value();
				if (action_ok) {
					append_event(
						m_events,
						build_event(
							before,
							sim,
							actor_team,
							"attack",
							static_cast<int64_t>(actor_id.raw()),
							static_cast<int64_t>(target_id.raw()),
							core::hex_offset_col(target_pos),
							core::hex_offset_row(target_pos)
						)
					);
				}
			}
			break;
		}
		case tactics::AiAction::Skill: {
			const BattleUnit *caster = sim.unit(actor_id);
			if (caster != nullptr) {
				const tactics::BattleSkillBar bar = tactics::skill_bar(*caster);
				if (decision.skill_index < bar.count) {
					const data::Skill skill = bar.skills[decision.skill_index];
					const BattleUnit *target =
						sim.unit(BattleUnitId::from(decision.target_unit));
					if (target != nullptr) {
						const HexPos target_pos = target->pos;
						const std::expected<tactics::CombatResult, core::Error> used =
							sim.use_skill(actor_id, skill, target_pos);
						action_ok = used.has_value();
						if (action_ok) {
							append_event(
								m_events,
								build_event(
									before,
									sim,
									actor_team,
									"skill",
									static_cast<int64_t>(actor_id.raw()),
									static_cast<int64_t>(target->id.raw()),
									core::hex_offset_col(target_pos),
									core::hex_offset_row(target_pos)
								)
							);
						}
					}
				}
			}
			break;
		}
		case tactics::AiAction::Defend: {
			action_ok = sim.defend(actor_id).has_value();
			if (action_ok) {
				const BattleUnit *self = sim.unit(actor_id);
				const HexPos pos = self != nullptr ? self->pos : HexPos{};
				append_event(
					m_events,
					build_event(
						before,
						sim,
						actor_team,
						"defend",
						static_cast<int64_t>(actor_id.raw()),
						-1,
						core::hex_offset_col(pos),
						core::hex_offset_row(pos)
					)
				);
			}
			break;
		}
		case tactics::AiAction::Flee: {
			const BattleUnit *self = sim.unit(actor_id);
			bool reached = self != nullptr;
			if (self != nullptr && !(decision.move_to == self->pos)) {
				const std::expected<void, core::Error> moved =
					sim.move(actor_id, decision.move_to);
				reached = moved.has_value();
				if (reached) {
					const BattleUnit *moved_self = sim.unit(actor_id);
					const HexPos actual =
						moved_self != nullptr ? moved_self->pos : decision.move_to;
					append_event(
						m_events,
						build_event(
							before,
							sim,
							actor_team,
							"move",
							static_cast<int64_t>(actor_id.raw()),
							-1,
							core::hex_offset_col(actual),
							core::hex_offset_row(actual)
						)
					);
				}
			}
			const BattleUnit *retreating = sim.unit(actor_id);
			if (reached && retreating != nullptr) {
				const HexPos retreat_pos = retreating->pos;
				const std::expected<void, core::Error> retreated = sim.retreat(actor_id);
				action_ok = retreated.has_value();
				advanced = action_ok; // retreat 内部已把行动权推进到下一单位
				if (action_ok) {
					append_event(
						m_events,
						build_event(
							before,
							sim,
							actor_team,
							"retreat",
							static_cast<int64_t>(actor_id.raw()),
							-1,
							core::hex_offset_col(retreat_pos),
							core::hex_offset_row(retreat_pos)
						)
					);
				}
			}
			break;
		}
		case tactics::AiAction::Count:
		default:
			break;
	}

	if (!action_ok) {
		// 任何执行错误都不崩溃：Defend → wait 兜底（wait 内部会推进时间轴）。
		const bool defended = sim.defend(actor_id).has_value();
		if (defended) {
			const BattleUnit *self = sim.unit(actor_id);
			const HexPos pos = self != nullptr ? self->pos : HexPos{};
			append_event(
				m_events,
				build_event(
					before,
					sim,
					actor_team,
					"defend",
					static_cast<int64_t>(actor_id.raw()),
					-1,
					core::hex_offset_col(pos),
					core::hex_offset_row(pos)
				)
			);
		}
		const BattleUnit *fallback_self = sim.unit(actor_id);
		if (!defended && fallback_self != nullptr) {
			const std::expected<void, core::Error> waited = sim.wait(actor_id);
			if (waited.has_value()) {
				advanced = true;
				append_event(
					m_events,
					build_event(
						before,
						sim,
						actor_team,
						"wait",
						static_cast<int64_t>(actor_id.raw()),
						-1,
						core::hex_offset_col(fallback_self->pos),
						core::hex_offset_row(fallback_self->pos)
					)
				);
			}
		}
	}
	if (!advanced) {
		const BattleUnit *actor_after = sim.unit(actor_id);
		// 只有行动者仍是当前单位时才 end_turn：借机攻击等导致行动者阵亡时，
		// 死亡单位已移出时间轴，时间轴已指到下一单位，再 end_turn 会跳过别人。
		if (sim.current() == actor_id && actor_after != nullptr && actor_after->alive) {
			sim.end_turn();
		}
	}
	return CMD_OK;
}

int64_t DahuangBattle::ai_step() {
	clear_error();
	return guarded<int64_t>(CMD_ERR_OTHER, [&]() -> int64_t {
		return execute_ai_step(false);
	});
}

int64_t DahuangBattle::auto_battle(int64_t p_max_actions) {
	clear_error();
	return guarded<int64_t>(-1, [&]() -> int64_t {
		if (!m_sim) {
			set_error(godot::String::utf8("auto_battle: battle not created"));
			return -1;
		}
		m_events.clear();
		const int64_t limit = p_max_actions <= 0
								  ? int64_t{0}
								  : (p_max_actions > AUTO_ACTION_LIMIT ? AUTO_ACTION_LIMIT
																	   : p_max_actions);
		int64_t actions = 0;
		while (actions < limit) {
			if (m_sim->outcome().finished) {
				break;
			}
			const int64_t step = execute_ai_step(true);
			if (step != CMD_OK) {
				return actions;
			}
			++actions;
		}
		return actions;
	});
}

godot::Array DahuangBattle::events() const {
	clear_error();
	return guarded(godot::Array{}, [&]() -> godot::Array {
		// 深拷贝：GDScript 侧可随意改 / 清空，不影响桥内部日志。
		return m_events.duplicate(true);
	});
}

godot::String DahuangBattle::last_error() const {
	return m_last_error;
}

// ---------------------------------------------------------------------------
// Godot 侧注册
// ---------------------------------------------------------------------------

void DahuangBattle::_bind_methods() {
	godot::ClassDB::bind_method(
		godot::D_METHOD("create", "seed", "kind", "size", "domain"),
		&DahuangBattle::create
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("configure_party", "player_count", "species_or_zero"),
		&DahuangBattle::configure_party
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("configure_enemies", "species_ids"),
		&DahuangBattle::configure_enemies
	);

	godot::ClassDB::bind_method(godot::D_METHOD("width"), &DahuangBattle::width);
	godot::ClassDB::bind_method(godot::D_METHOD("height"), &DahuangBattle::height);
	godot::ClassDB::bind_method(godot::D_METHOD("unit_count"), &DahuangBattle::unit_count);
	godot::ClassDB::bind_method(godot::D_METHOD("enemy_count"), &DahuangBattle::enemy_count);
	godot::ClassDB::bind_method(godot::D_METHOD("unit_info", "index"), &DahuangBattle::unit_info);
	godot::ClassDB::bind_method(
		godot::D_METHOD("tile_info", "x", "y"),
		&DahuangBattle::tile_info
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("current_unit_id"),
		&DahuangBattle::current_unit_id
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("state_hash"),
		&DahuangBattle::state_hash
	);
	godot::ClassDB::bind_method(godot::D_METHOD("finished"), &DahuangBattle::finished);
	godot::ClassDB::bind_method(godot::D_METHOD("winner"), &DahuangBattle::winner);
	godot::ClassDB::bind_method(godot::D_METHOD("turns"), &DahuangBattle::turns);
	godot::ClassDB::bind_method(godot::D_METHOD("timeline"), &DahuangBattle::timeline);
	godot::ClassDB::bind_method(
		godot::D_METHOD("reachable", "unit_id"),
		&DahuangBattle::reachable
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("attack_range", "unit_id"),
		&DahuangBattle::attack_range
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("skill_preview", "unit_id", "skill_id", "target_x", "target_y"),
		&DahuangBattle::skill_preview
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("move", "unit_id", "x", "y"),
		&DahuangBattle::move
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("attack", "unit_id", "target_unit_id"),
		&DahuangBattle::attack
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("use_skill", "unit_id", "skill_id", "x", "y"),
		&DahuangBattle::use_skill
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("wait_unit", "unit_id"),
		&DahuangBattle::wait_unit
	);
	godot::ClassDB::bind_method(godot::D_METHOD("defend", "unit_id"), &DahuangBattle::defend);
	godot::ClassDB::bind_method(
		godot::D_METHOD("swap_weapon", "unit_id"),
		&DahuangBattle::swap_weapon
	);
	godot::ClassDB::bind_method(godot::D_METHOD("retreat", "unit_id"), &DahuangBattle::retreat);
	godot::ClassDB::bind_method(godot::D_METHOD("ai_step"), &DahuangBattle::ai_step);
	godot::ClassDB::bind_method(
		godot::D_METHOD("auto_battle", "max_actions"),
		&DahuangBattle::auto_battle
	);
	godot::ClassDB::bind_method(godot::D_METHOD("events"), &DahuangBattle::events);
	godot::ClassDB::bind_method(godot::D_METHOD("last_error"), &DahuangBattle::last_error);
}

} // namespace dahuang
