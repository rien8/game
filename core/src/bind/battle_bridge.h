#pragma once

// DahuangBattle —— 《大荒天道》战斗桥（P3.2）：把 P2 战棋核暴露给 GDScript，
// 供 P4.5 战棋场景做「手动指挥一场完整战斗」。
//
// 设计依据：doc/chieftain/execution_phases.md P3.2；P3.1 的 battle_bridge.h 占位只
// 冻结了文件名与入口位置，本文件为 P3.2 的正式声明（Godot 类名固定 DahuangBattle）。
//
// 边界（Q35，必须和 P2.8 的自动结算区分开）：
//   * 本类只建「独立沙盒战斗」：HuntSetup(players/enemies) → build_hunt_battle()
//     → BattleSim，完全不触碰 WorldSim，也不做任何战果回写；
//   * 世界内围猎 / 兽袭仍由 P2.8 自动结算并回写（sim::resolve_tactical_battle），
//     P4.5 手动场景只读本类，战斗结束后由调用方自行决定是否回写（本阶段不回写）。
//   即「世界内自动结算 vs 手动场景」是两条平行路径，共享同一 build_hunt_battle /
//   BattleSim / battle_ai 实现，因此同 seed 的战斗过程逐位同源。
//
// 坐标口径（重要）：Godot 侧一律用 odd-r offset 的 (x, y) = (列, 行)：
//   * move(unit, x, y) / tile_info(x, y) / skill_preview(..., x, y) 的 x,y 是 offset；
//   * unit_info / reachable / attack_range 返回的 x,y 也是 offset；
//   * 核心 HexPos 是 axial (q, r)，桥内用 core::hex_from_offset / hex_offset_col /
//     hex_offset_row 双向换算，GDScript 不需要知道 q/r。
//
// 确定性（同 seed 同指令序列 → state_hash 逐位一致）：
//   * create() 只做 build_hunt_battle + BattleSim::create，两者都是同 seed 确定；
//   * 全部指令直接转调 core::tactics::BattleSim；ai_step() 的随机只消耗 sim.rng()，
//     与 P2.6/P2.8 的 AI 执行口径一致；
//   * skill_preview 用核心 resolve_attack 在单位副本上试掷（本地 RNG，不碰 sim.rng()），
//     因此预览值与真实结算共用同一份公式，且不改变 state_hash。
//
// 返回码（指令类方法）：0 = OK；负 = 错误码，与 P3.1 DahuangWorld::submit_command 的
// 「CmdError 取负」风格一致：
//   -1 = 非法参数 / 越界 / 阵营不符；-2 = 非当前单位 / 单位已死亡或撤离；
//   -3 = 不可达 / 超出 AP / 射程外；-4 = 无目标（目标不存在 / 已死亡 / 该格无敌方）；
//   -5 = 其它（技能未解锁 / 冷却 / 阵型等）。
//
// 异常约定（AGENT.md R2 的 GDExtension 边界例外）：全部导出方法内部走 guarded()，
// 任何异常都在这里被吃掉并写入 last_error()，绝不穿回 Godot。
//
// 本类继承 godot::RefCounted（不是 Node）：ClassDB.instantiate("DahuangBattle")
// 或 DahuangBattle.new() 持有即可，不需要挂进场景树。

#include <cstdint>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include "tactics/battle_sim.h"

namespace dahuang {

class DahuangBattle : public godot::RefCounted {
	GDCLASS(DahuangBattle, godot::RefCounted)

public:
	DahuangBattle() = default;
	~DahuangBattle() override = default;

	// --- 建场 ---------------------------------------------------------------
	// 建一场独立战斗（沙盒 / P4.5 场景用；不触碰世界状态、不回写战果，Q35）。
	//   seed   : 任意 int64，按位转 uint64（含 0 / 负数）；
	//   kind   : 0 = Hunt, 1 = Dungeon（副本只取第 0 层，不做逐层推进）；
	//   size   : 0 = Small(13x11), 1 = Medium(17x13), 2 = Large(21x17)；
	//   domain : 0..4，-1 = 按 seed 确定性随机。
	// 默认阵容：玩家 4 人（碎骨短斧 / 筋角反曲弓混编；武器表没有 tier1 弓，
	// 取最低阶远程弓「筋角反曲弓」作短弓代理）+ 敌 3 只同域一阶异兽
	// （该域 fauna 表中 BeastTier <= Fierce 的物种，按 seed 轮转，允许重复）。
	// 失败返回 false，原因见 last_error()。
	bool create(int64_t p_seed, int64_t p_kind, int64_t p_size, int64_t p_domain);

	// 自定义玩家阵容（在 create 之前调用；只影响下一次 create）：
	//   player_count: 1..12；传 0 = 恢复默认 4 人混编（其余参数忽略）；
	//   species_or_zero: 长度必须为 0（全人类默认武器）或 player_count；
	//     0 = 人类（默认武器，按位次在短斧/弓之间轮换）；
	//     1..24 = 异兽：Species 枚举值 + 1（GDScript 侧 0 已被人类占用，
	//             1 == Species::LuShu，24 == Species::Fei），用该物种六维作战。
	// 失败返回 false + last_error()；成功后写回 m_party 配置，可反复调整。
	bool configure_party(int64_t p_player_count, godot::PackedInt32Array p_species_or_zero);

	// P4.6：自定义敌方阵容（在 create 之前调用；只影响下一次 create）。
	//   species_ids: 每个元素 = data::Species 枚举值（0..23，越界拒绝）；
	//                长度 1..HUNT_ENEMY_CAPACITY(8)；空数组 = 保持默认
	//                「该域 fauna 表中 BeastTier <= Fierce 的 3 只一阶异兽」。
	// 用途：妖王围猎验收（configure_enemies([Species::QiongQi]) → create(Large)），
	// 让沙盒战斗能指定妖王 / 灾厄（is_boss 由物种 tier 推导，仍由核心裁决）。
	// 失败返回 false + last_error()；成功后写回 m_enemy_species，可反复调整。
	bool configure_enemies(godot::PackedInt32Array p_species_ids);

	// --- 只读查询 -----------------------------------------------------------
	[[nodiscard]] int64_t width() const;
	[[nodiscard]] int64_t height() const;
	[[nodiscard]] int64_t unit_count() const;
	// 当前生效的敌方数量：建场后 = 实际 BattleSim 里 Team::Enemy 的单位数
	// （configure_enemies 覆盖 / 默认阵容的最终裁决值）；未建场 =
	// configure_enemies() 的配置数，未配置 = 默认 3。只读，不建场也可调用。
	[[nodiscard]] int64_t enemy_count() const;

	// 单位快照（index = 单位在 BattleSim::units() 中的下标，0 起）。
	// keys: id(int) / team(int, 0=Player 方, 1=Enemy 方) / x(int, offset) / y(int, offset) /
	//       hp(int) / hp_max(int) / weapon(int, data::Weapon) /
	//       skills(PackedInt32Array, 当前武器推导的技能栏，见 battle_roles::skill_bar) /
	//       defending(bool) / stunned(bool) / extracted(bool) /
	//       species(int, -1 = 人类；否则 data::Species) / body_size(int) /
	//       intelligence(int, 0..3) / flying(bool) / is_boss(bool) / name(String)
	// index 非法返回空 Dictionary。
	[[nodiscard]] godot::Dictionary unit_info(int64_t p_index) const;

	// 地块快照（x,y 为 odd-r offset；越界返回空 Dictionary）。
	// keys: terrain(int, battle_types::Terrain) / height(int, 0..3) /
	//       element(int, battle_types::GroundElement) / blocks(bool) /
	//       move_cost(int, 进入该格的 AP 消耗；IMPASSABLE_MOVE_COST = 255 = 不可通行)
	[[nodiscard]] godot::Dictionary tile_info(int64_t p_x, int64_t p_y) const;

	// CTB 当前单位 id；无当前单位（战斗结束 / 空轴）返回 -1。
	[[nodiscard]] int64_t current_unit_id() const;
	[[nodiscard]] int64_t state_hash() const;
	[[nodiscard]] bool finished() const;
	// 0 = Player 方胜，1 = Enemy 方胜；未结束 / 未建场返回 -1。
	[[nodiscard]] int64_t winner() const;
	[[nodiscard]] int64_t turns() const;

	// 时间轴，交错 [unit_id, next_act]，按 next_act、unit_id 升序（CtbTimeline 口径）。
	[[nodiscard]] godot::PackedInt32Array timeline() const;
	// 当前 AP 内可达格（含起点），交错 [x, y, ...]，按 offset (x, y) 升序。
	[[nodiscard]] godot::PackedInt32Array reachable(int64_t p_unit_id) const;
	// 当前武器射程内可攻击格（不含最小射程内），交错 [x, y, ...]。
	[[nodiscard]] godot::PackedInt32Array attack_range(int64_t p_unit_id) const;

	// 技能 / 普攻预览（unit_id 必须是当前单位，与 BattleSim 的可执行性判定一致）。
	// keys: valid(bool) / hit_chance(int, 千分比) / damage_min(int) / damage_max(int) /
	//       element(int, data::Element) / reason(String, 合法时 "ok")。
	// 口径：
	//   * skill_id = 0（BasicStrike）预览「普攻」：按主手武器射程 + resolve_attack 公式；
	//   * 其它 skill_id 按 use_skill 全部前置检查（技能栏 / 冷却 / AP / 射程 / 目标）；
	//   * damage_min = 命中且不暴击的伤害，damage_max = 命中且暴击的伤害
	//     （暴击率为 0 时两者相等；均由核心 resolve_attack 在副本上实测得出，
	//     不看随机伤害，因为没有随机伤害浮动）；
	//   * 只有目标格上是敌对单位时才给伤害/命中；空地为 0（范围 / 功能技能仍 valid）。
	[[nodiscard]] godot::Dictionary skill_preview(
		int64_t p_unit_id,
		int64_t p_skill_id,
		int64_t p_target_x,
		int64_t p_target_y
	) const;

	// --- 指令（返回 0 = OK，负 = 错误码，见文件头）--------------------------
	int64_t move(int64_t p_unit_id, int64_t p_x, int64_t p_y);
	int64_t attack(int64_t p_unit_id, int64_t p_target_unit_id);
	int64_t use_skill(int64_t p_unit_id, int64_t p_skill_id, int64_t p_x, int64_t p_y);
	int64_t wait_unit(int64_t p_unit_id); // 结束该单位回合（wait 内部推进时间轴）
	int64_t defend(int64_t p_unit_id);
	int64_t swap_weapon(int64_t p_unit_id);
	int64_t retreat(int64_t p_unit_id);

	// AI：让当前单位按 battle_ai 决策执行一步（P2.6 同款执行逻辑：
	// Move / Attack / Skill / Defend / Flee → 失败兜底 Defend → wait → end_turn）。
	// 返回 0 = 已执行一步；-1 = 未建场；-2 = 无当前单位（战斗已结束）；
	// -5 = 连兜底都无法执行（核心不变量被破坏）。
	int64_t ai_step();

	// 连续自动战斗直到结束或达到 max_actions（内部循环，单次调用）。
	// 返回实际执行的动作数；未建场返回 -1。max_actions <= 0 时返回 0。
	int64_t auto_battle(int64_t p_max_actions);

	// 最近一次动作 / 自动战斗中产生的战斗结果摘要（每次 ai_step 前清空；
	// auto_battle 累积整场）。Array[Dictionary]，keys：
	//   action(String: "move"/"attack"/"skill"/"defend"/"flee"/"retreat"/"wait")、
	//   unit(int, 行动者 id)、target(int, 目标 id，无则 -1)、
	//   damage(int, 该动作对行动者敌对阵营造成的 HP 损失合计，含借机攻击 / 溅射)、
	//   killed(bool, 该动作是否使敌对阵营有单位失去战斗能力 hp==0)、
	//   x(int) / y(int)（move = 目的地；attack/skill = 目标格；其余 = 行动者位置，offset）。
	[[nodiscard]] godot::Array events() const;

	[[nodiscard]] godot::String last_error() const;

protected:
	static void _bind_methods();

private:
	// 异常隔离壳：bind 层任何 std::exception / 未知异常都在这里被吃掉，
	// 写入 last_error 后返回 p_failure，绝不让异常穿回 Godot。
	template <typename Result, typename Callable>
	[[nodiscard]] Result guarded(Result p_failure, Callable &&p_callable) const {
		try {
			return p_callable();
		} catch (const std::exception &p_exception) {
			m_last_error = godot::String::utf8(p_exception.what());
			return p_failure;
		} catch (...) {
			m_last_error = godot::String::utf8("unknown exception escaped the bridge");
			return p_failure;
		}
	}

	void clear_error() const { m_last_error = godot::String(); }
	void set_error(godot::String p_message) const { m_last_error = std::move(p_message); }

	// 单位元数据（BattleUnit 没有 species / is_boss 字段，建场时旁路记录）。
	struct UnitMeta {
		int32_t species{-1}; // -1 = 人类；否则 data::Species
		bool is_boss{false};
		bool human{true};
	};

	// 执行一步 AI（p_keep_events = true 时不清空 events，供 auto_battle 累积日志）。
	// 返回码同 ai_step()。调用方负责 guarded / clear_error。
	int64_t execute_ai_step(bool p_keep_events);

	// 唯一持有的战棋核实例（create() 时构造一次）。
	std::unique_ptr<core::tactics::BattleSim> m_sim{};
	// 与 m_sim->units() 同序的元数据。
	std::vector<UnitMeta> m_meta{};
	// 本步 / 本场战斗结果摘要（godot::Array[Dictionary]）。
	godot::Array m_events{};
	// 自定义阵容：player_count == 0 表示未配置（用默认 4 人混编）；
	// party_species 与 player_count 同长，0 = 人类，正数 = Species 枚举值 + 1。
	int64_t m_party_player_count{0};
	std::vector<int32_t> m_party_species{};
	// 自定义敌方阵容：空 = 未配置（默认 3 只同域一阶异兽）；
	// 非空时元素即 data::Species 枚举值（0..23），长度 1..HUNT_ENEMY_CAPACITY。
	std::vector<int32_t> m_enemy_species{};
	mutable godot::String m_last_error{};
};

} // namespace dahuang
