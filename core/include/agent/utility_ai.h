#pragma once

// 个体 Utility AI 打分器（plan §0 Q7 / §4.4 / P1.3）。
//
// 决策流程（每次 decide 一步）：
//   1. 时钟推进：begin_tick / decide 传入的 tick 取最大值，清理过期预约与黑名单；
//   2. **临时黑名单熔断**优先：被熔断的个体只返回 Idle 安全动作，并在分数里计入
//      blacklist_penalty（不产生非法 intent）；
//   3. **承诺期（防抖）**：intent.committed_until > tick 时直接沿用当前意图与目标；
//   4. 否则生成候选动作 → 打分 → 取总分最高（严格大于，平手保持候选顺序）→
//      登记该目标格的**预约**（reservation_ticks 有效期）并写入 commit_ticks 承诺期。
//
// 打分公式（全部整数，便于确定性单测；注释即规范）：
//   total = need + safety + proximity + wait_penalty
//     need         个体需求强度，>= 0；包含 AI_INERTIA_BONUS 的「继续当前意图」惯性加成
//     safety       风险项：凶兽压力 / 目标格瘴气 / 瘴渊域给负分；逃跑给大幅正分
//     proximity    路程项 = -20 * Chebyshev 距离（封底 -2000，与 8 邻域移动一致）
//     wait_penalty 协同项 <= 0：目标格已被其他个体预约时 -AI_RESERVATION_PENALTY；
//                  黑名单个体固定给 -blacklist_penalty
//
// 预约语义：一格只登记一个租赁者（先到先得），有效期 reservation_ticks；
// 同一 tick 内后到的个体在候选打分里吃 wait_penalty，因此倾向别的格子。
// 预约是"租赁"不是所有权：个体改目标后旧租赁自然到期失效，不做主动撤销。
//
// 确定性：decide 不抛异常、不使用随机数、不读全局、不做浮点比较；同一入参 +
// 同一内部状态必然得到同一输出（同输入同输出，可重放 gate G4）。

#include "agent/beast.h"
#include "agent/human.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "world/region_types.h"
#include "world/world_map.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace core::agent {

using core::world::DomainLayout;
using core::world::WorldMap;

// 可调参数（P1.3 初始平衡值，P1.9 允许调数值不改结构）。
struct AiTuning {
	Ticks commit_ticks = 6;            // 承诺期：决定后至少坚持 N tick（防抖）
	Ticks reservation_ticks = 4;       // 预约有效期（防占坑）
	uint8_t max_timeouts = 3;          // 连续超时次数上限 → 熔断
	// 单次行动超时：由调用方执行；同时作为"连续超时"计数衰减窗口的基准
	// （超过 2 倍窗口没有再失败，就视为连续中断，计数清零）。
	Ticks action_timeout_ticks = 12;
	Ticks blacklist_ticks = 30;        // 临时黑名单时长
	int32_t blacklist_penalty = 4000;  // 打分惩罚（黑名单个体的总分）
};

// 打分器只持有的只读视图；不拥有 map/layout/实体，也不长期保存 span。
// nearby_beasts / nearby_humans 由调用方预填（可留空 span）：打分器不自己做
// 全图空间查询，避免在热路径上分配或做 O(N) 扫描。
struct AiWorldView {
	const WorldMap* map = nullptr;
	const DomainLayout* layout = nullptr;
	Ticks tick = 0;
	TilePos home{};
	PerMille difficulty_beast_power{1000};
	std::span<const Beast> nearby_beasts{};
	std::span<const Human> nearby_humans{};
};

struct AiScoreBreakdown {
	int32_t need{};
	int32_t safety{};
	int32_t proximity{};
	int32_t wait_penalty{};
	int32_t total{};
};

struct AiDecision {
	IntentState intent{};
	AiScoreBreakdown scores{};
};

// 预约冲突惩罚（每格每次）。固定设计常量，避免把 AiTuning 扩成"万物调节面板"。
inline constexpr int32_t AI_RESERVATION_PENALTY = 1500;
// 继续当前意图的惯性加成（承诺期到期后进一步降低目标切换频率）。
inline constexpr int32_t AI_INERTIA_BONUS = 120;
// 预约哈希表容量：按 1500 族人 × 1 张有效租赁设计（load factor < 0.75）。
inline constexpr std::size_t AI_RESERVATION_CAPACITY = 2048;
// 黑名单 / 超时计数表容量：只记录发生过失败动作的个体；超时计数会按
// action_timeout_ticks 的 2 倍窗口自然过期（见 ActorState），条目可被回收。
inline constexpr std::size_t AI_ACTOR_CAPACITY = 512;

class UtilityAi {
public:
	explicit UtilityAi(AiTuning tuning = {}) noexcept;

	[[nodiscard]] const AiTuning& tuning() const noexcept { return m_tuning; }

	// tick 推进：清理过期预约 / 黑名单。tick 必须单调不减（掉头会被忽略）。
	void begin_tick(Ticks tick) noexcept;

	// 一次个体决策。承诺期内不换目标；黑名单个体只返回 Idle。
	[[nodiscard]] AiDecision decide(const Human& human, const AiWorldView& view) noexcept;

	// 上报一次动作结果：失败累加连续超时，达到 max_timeouts 后进临时黑名单；
	// 成功清零连续超时（不提前解除黑名单，黑名单只靠过期解除）。
	void report_action_result(HumanId id, bool succeeded, Ticks tick) noexcept;

	// 预约查询：调用方生成候选动作 / 路径规划时用来避让别人占住的格子。
	[[nodiscard]] bool is_reserved(TilePos pos) const noexcept;
	[[nodiscard]] uint32_t reserved_count() const noexcept;
	[[nodiscard]] bool is_blacklisted(HumanId id) const noexcept;

private:
	// 一格一份租约（16 字节，无 padding）：expires_at == 0 表示空槽。
	// 空槽哨兵不能用 pos_key（TilePos{0,0} 是合法格子），因此用非零的到期 tick。
	struct ReservationSlot {
		uint64_t pos_key = 0;
		HumanId owner{};
		Ticks expires_at = 0; // 租约在 tick < expires_at 时有效；0 = 空槽
	};

	struct ActorState {
		HumanId id{};
		uint8_t timeouts = 0;
		Ticks blacklisted_until = 0;
		// 最后一次上报失败的 tick：超过 2 倍行动超时窗口没再失败，就视为
		// "连续超时"中断（计数清零，条目可回收），防止长跑中表被旧记录占满。
		Ticks last_report_tick = 0;
	};

	void advance_clock(Ticks tick) noexcept;
	void purge_reservations() noexcept;
	void purge_actors() noexcept;
	void register_reservation(TilePos pos, HumanId owner, Ticks tick) noexcept;
	[[nodiscard]] int32_t reservation_penalty_for(TilePos pos, HumanId self) const noexcept;
	[[nodiscard]] ActorState* find_actor(HumanId id) noexcept;
	[[nodiscard]] const ActorState* find_actor(HumanId id) const noexcept;
	[[nodiscard]] ActorState* add_actor(HumanId id) noexcept;
	[[nodiscard]] uint8_t actor_timeout_count(HumanId id) const noexcept;

	AiTuning m_tuning{};
	Ticks m_tick = 0;
	std::array<ReservationSlot, AI_RESERVATION_CAPACITY> m_reservations{};
	std::array<ActorState, AI_ACTOR_CAPACITY> m_actors{};
	uint32_t m_actor_count = 0;
};

} // namespace core::agent
