// 个体天罚（雷劫）实现（plan §2.2 / doc/code_artifact.md §1.2.2 / P1.5）。
//
// 触发:
//   * 人族：六维任意一项 ≥ stat_threshold（默认 80）→ 三九（Minor3）；
//     六维任意一项 ≥ 95 或血脉纯度 ≥ 80 → 六九（Major6）。cause 恒为 StatBreakthrough
//     （BloodlineTier 是 Phase 5 血脉提纯的预留因，P1.5 不产生）。
//   * 异兽：kills ≥ species_def(species).evolve_threshold 且阶位为凶兽 / 妖王 →
//     凶兽 BeastEvolve + Minor3，妖王 BeastRankUp + Major6；祥兽 / 灾厄不参与（灾厄 Phase 5+）。
//
// 结算（逐 tick）:
//   * 预警期 warn_ticks 个 tick 只累计 elapsed，不造成任何伤害；
//   * 之后每个 tick 落 1 道雷，共 bolt_count(tier) 道（3 / 6）；
//   * 抗雷值：人族 = tribulation_resistance_per_mille（体魄 + response + 外部加成），
//     异兽 = difficulty_beast_power_mul / 2（异兽没有装备 / 图腾，只按难度折半）；
//   * 伤害 = compute_lightning_damage(bolt_power, resist, difficulty_mul)：
//       damage = bolt_power * 1000 * difficulty_mul / (max(300, resist) * 1000)，下限 1。
//   * 全部落雷结束：succeeded = 目标 hp > 0。人族的属性回报/惩罚
//     （heaven_law.h 的 TRIBULATION_SUCCESS_ATTR_BONUS / TRIBULATION_FAILURE_ATTR_MUL）
//     与洪荒陨落、雷击舍利掉落**不在本模块做**：本模块只置 LightningReport 的
//     resolved / succeeded / target_died，由 sim 层按难度分支应用。
//
// A5 硬约束（plan §2.2 / §5 A5）: 落雷只写 target 的 hp 一个字段，绝不触碰 Human / Beast
// 的其它字段，也拿不到建筑或地块句柄（参数只有个体 span）。hit_entities 永远只登记个体。
//
// 确定性（G4/A6）: 伤害是纯整数公式，不抽随机；同状态同结果，故 rng / tick 形参当前不参与
// （保留给后续雷劫变体）。state.tribulations 只在 resolved 后 erase-remove。

#include "heaven/heaven_law.h"

#include "heaven_internal.h"

#include "agent/attributes.h"
#include "agent/beast.h"
#include "agent/human.h"
#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/defs_common.h"
#include "data/species_defs.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace core::heaven {
namespace {

using core::agent::Beast;
using core::agent::Human;
using core::data::Attr;
using core::data::BeastTier;

// 一道雷的威力：Minor3 = base * 1.0x，Major6 = base * 1.5x（per-mille 定点）。
[[nodiscard]] int32_t bolt_power_for(int32_t base_power, TribulationTier tier) noexcept {
	int32_t safe_base = base_power;
	if (safe_base < 0) {
		safe_base = 0;
	} else if (safe_base > detail::MAX_BOLT_POWER) {
		safe_base = detail::MAX_BOLT_POWER;
	}
	const PerMille scale = tier == TribulationTier::Major6 ? detail::BOLT_POWER_MAJOR6_PER_MILLE
														  : detail::BOLT_POWER_MINOR3_PER_MILLE;
	return static_cast<int32_t>(static_cast<int64_t>(safe_base) * static_cast<int64_t>(scale) / PER_MILLE_ONE);
}

// 单道雷的结算结果（R3：命名聚合）。
struct StrikeOutcome {
	bool found{false};
	bool alive_after{false};
	bool died{false};
	int32_t damage{};
};

// 人族：按 EntityRef.index == HumanId.raw() 精确找个体，只写 hp。
[[nodiscard]] StrikeOutcome strike_human(
	std::span<Human> humans,
	const Tribulation& tribulation,
	PerMille external_bonus
) noexcept {
	StrikeOutcome outcome{};
	for (Human& human : humans) {
		if (human.id.raw() != tribulation.target.index) {
			continue;
		}
		outcome.found = true;
		if (!human.alive || human.hp <= 0) {
			// 目标已经倒下：不重复扣血，直接按失败结算（不写任何字段）。
			outcome.alive_after = false;
			outcome.died = true;
			return outcome;
		}
		const int32_t resist = tribulation_resistance_per_mille(human, tribulation.response, external_bonus);
		const int32_t damage = compute_lightning_damage(tribulation.bolt_power, resist, PER_MILLE_ONE);
		outcome.damage = damage;
		// A5：落雷只写 target 的 hp。
		human.hp = human.hp > damage ? human.hp - damage : 0;
		outcome.alive_after = human.hp > 0;
		outcome.died = human.hp <= 0;
		return outcome;
	}
	return outcome;
}

// 异兽：hp 是 uint32，扣血必须防下溢（归零而不是回绕成 42 亿）。
[[nodiscard]] StrikeOutcome strike_beast(
	std::span<Beast> beasts,
	const Tribulation& tribulation,
	const HeavenConfig& config
) noexcept {
	StrikeOutcome outcome{};
	for (Beast& beast : beasts) {
		if (beast.id.raw() != tribulation.target.index) {
			continue;
		}
		outcome.found = true;
		if (!beast.alive || beast.hp == 0u) {
			outcome.alive_after = false;
			outcome.died = true;
			return outcome;
		}
		// 异兽抗雷：难度倍率折半（HeavenConfig 没有独立的异兽抗雷字段，按契约用
		// difficulty_beast_power_mul / 2 代理：难度越高，异兽越扛不住雷劫）。
		const int32_t resist = config.difficulty_beast_power_mul / 2;
		const int32_t damage = compute_lightning_damage(tribulation.bolt_power, resist, PER_MILLE_ONE);
		outcome.damage = damage;
		const uint32_t damage_unsigned = damage < 0 ? 0u : static_cast<uint32_t>(damage);
		beast.hp = beast.hp > damage_unsigned ? beast.hp - damage_unsigned : 0u;
		outcome.alive_after = beast.hp > 0u;
		outcome.died = beast.hp == 0u;
		return outcome;
	}
	return outcome;
}

void record_hit(LightningReport& report, EntityRef target) noexcept {
	const std::size_t count = static_cast<std::size_t>(report.hit_count);
	if (count >= report.hit_entities.size()) {
		return; // 清单已满：事件播报可截断，但绝不写非个体结构
	}
	for (std::size_t i = 0; i < count; ++i) {
		if (report.hit_entities[i] == target) {
			return;
		}
	}
	report.hit_entities[count] = target;
	report.hit_count = static_cast<uint8_t>(count + 1u);
}

} // namespace

std::optional<TribulationCandidate> evaluate_human_tribulation(
	const core::agent::Human& human,
	const HeavenConfig& config
) noexcept {
	if (!human.alive) {
		return std::nullopt;
	}
	int16_t highest = human.attrs.values[0];
	for (std::size_t index = 1; index < core::agent::ATTR_COUNT; ++index) {
		if (human.attrs.values[index] > highest) {
			highest = human.attrs.values[index];
		}
	}
	const int32_t threshold = static_cast<int32_t>(config.stat_threshold);
	if (static_cast<int32_t>(highest) < threshold) {
		return std::nullopt;
	}
	const int16_t bloodline = human.attrs.get(Attr::Bld);
	const bool major = highest >= detail::MAJOR6_ATTR_THRESHOLD
		|| bloodline >= detail::BLOODLINE_MAJOR6_THRESHOLD;
	return TribulationCandidate{
		.target = EntityRef::human(human.id),
		.cause = TribulationCause::StatBreakthrough,
		.tier = major ? TribulationTier::Major6 : TribulationTier::Minor3,
	};
}

std::optional<TribulationCandidate> evaluate_beast_tribulation(
	const core::agent::Beast& beast,
	const HeavenConfig& config
) noexcept {
	// 异兽阈值来自图鉴 evolve_threshold，HeavenConfig 里没有异兽专属阈值字段。
	(void)config;
	if (!beast.alive) {
		return std::nullopt;
	}
	const core::data::SpeciesDef& def = core::data::species_def(beast.species);
	const bool tribulable_tier = def.tier == BeastTier::Fierce || def.tier == BeastTier::YaoKing;
	if (!tribulable_tier) {
		return std::nullopt;
	}
	if (static_cast<uint32_t>(beast.kills) < static_cast<uint32_t>(def.evolve_threshold)) {
		return std::nullopt;
	}
	// 凶兽 = 进化出新突变词条（三九）；妖王 = 阶位跃升（六九）。灾厄不参与 P1.5 触发，
	// 但若上游手工构造出灾厄候选，begin_tribulation 仍按 Major6 处理。
	const bool rank_up = def.tier == BeastTier::YaoKing;
	return TribulationCandidate{
		.target = EntityRef::beast(beast.id),
		.cause = rank_up ? TribulationCause::BeastRankUp : TribulationCause::BeastEvolve,
		.tier = rank_up ? TribulationTier::Major6 : TribulationTier::Minor3,
	};
}

std::expected<TribulationId, core::Error> begin_tribulation(
	HeavenState& state,
	const TribulationCandidate& candidate,
	Tick tick,
	const HeavenConfig& config
) noexcept {
	// Tribulation 没有「开始 tick」字段：预警窗口由 warn_ticks / elapsed 表达，
	// tick 仅保留在签名里对齐调度入口（契约缺口见最终汇报）。
	(void)tick;
	if (candidate.target.kind != EntityKind::Human && candidate.target.kind != EntityKind::Beast) {
		return std::unexpected(Error::InvalidArgument);
	}
	if (candidate.target.index == 0u) {
		return std::unexpected(Error::InvalidArgument);
	}
	if (static_cast<uint8_t>(candidate.tier) >= static_cast<uint8_t>(TribulationTier::Count)
		|| static_cast<uint8_t>(candidate.cause) >= static_cast<uint8_t>(TribulationCause::Count)) {
		return std::unexpected(Error::InvalidArgument);
	}
	if (state.next_tribulation_raw_id == 0u) {
		return std::unexpected(Error::CapacityExceeded);
	}

	const uint32_t raw_id = state.next_tribulation_raw_id;
	++state.next_tribulation_raw_id; // 回绕到 0 时由上面的检查拒绝

	Tribulation tribulation{};
	tribulation.id = TribulationId::from(raw_id);
	tribulation.target = candidate.target;
	tribulation.tier = candidate.tier;
	tribulation.cause = candidate.cause;
	tribulation.response = TribulationResponse::None;
	tribulation.warn_ticks = config.tribulation_warn_ticks;
	tribulation.elapsed = 0;
	tribulation.bolts_total = bolt_count(candidate.tier);
	tribulation.bolts_left = tribulation.bolts_total;
	tribulation.bolt_power = bolt_power_for(config.bolt_base_power, candidate.tier);
	tribulation.accumulated_damage = 0;
	tribulation.resolved = false;
	tribulation.succeeded = false;
	state.tribulations.push_back(tribulation);
	return TribulationId::from(raw_id);
}

std::expected<void, core::Error> apply_tribulation_response(
	HeavenState& state,
	TribulationId id,
	TribulationResponse response
) noexcept {
	if (!id.valid()) {
		return std::unexpected(Error::InvalidArgument);
	}
	if (static_cast<uint8_t>(response) >= static_cast<uint8_t>(TribulationResponse::Count)) {
		return std::unexpected(Error::InvalidArgument);
	}
	for (Tribulation& tribulation : state.tribulations) {
		if (tribulation.id != id) {
			continue;
		}
		if (tribulation.resolved) {
			return std::unexpected(Error::InvalidState);
		}
		// 准备动作只有一项：后设的覆盖先设的（换装 / 巫祝 / 图腾 / 渡劫台互斥）。
		tribulation.response = response;
		return {};
	}
	return std::unexpected(Error::NotFound);
}

int32_t tribulation_resistance_per_mille(
	const core::agent::Human& human,
	TribulationResponse response,
	PerMille external_bonus
) noexcept {
	const int32_t con = human.attrs.get(Attr::Con);
	const int32_t bloodline = human.attrs.get(Attr::Bld);
	int64_t total = static_cast<int64_t>(detail::RESIST_BASE_PER_MILLE)
		+ static_cast<int64_t>(con) * detail::RESIST_PER_CON
		+ static_cast<int64_t>(bloodline) * detail::RESIST_PER_BLD
		+ detail::response_resist_bonus(response)
		+ static_cast<int64_t>(external_bonus);
	if (total < 0) {
		total = 0;
	} else if (total > detail::RESIST_MAX_PER_MILLE) {
		total = detail::RESIST_MAX_PER_MILLE;
	}
	return static_cast<int32_t>(total);
}

int32_t compute_lightning_damage(
	int32_t bolt_power,
	int32_t target_resist_per_mille,
	PerMille difficulty_mul
) noexcept {
	const int32_t resist = target_resist_per_mille < detail::LIGHTNING_RESIST_FLOOR
		? detail::LIGHTNING_RESIST_FLOOR
		: target_resist_per_mille;
	int32_t safe_power = bolt_power;
	if (safe_power < 0) {
		safe_power = 0;
	} else if (safe_power > detail::MAX_BOLT_POWER) {
		safe_power = detail::MAX_BOLT_POWER;
	}
	int32_t safe_difficulty = difficulty_mul;
	if (safe_difficulty < 0) {
		safe_difficulty = 0;
	} else if (safe_difficulty > detail::MAX_LIGHTNING_DIFFICULTY_MUL) {
		safe_difficulty = detail::MAX_LIGHTNING_DIFFICULTY_MUL;
	}

	// 单次整数除法保留完整精度：resist 越高商越小，difficulty_mul 严格线性放大。
	const int64_t numerator = static_cast<int64_t>(safe_power) * static_cast<int64_t>(PER_MILLE_ONE)
		* static_cast<int64_t>(safe_difficulty);
	const int64_t denominator = static_cast<int64_t>(resist) * static_cast<int64_t>(PER_MILLE_ONE);
	int64_t damage = numerator / denominator;
	if (damage < 1) {
		damage = 1; // 契约下限：再高的抗雷也至少 1 点
	}
	return static_cast<int32_t>(damage);
}

LightningReport step_tribulation(
	HeavenState& state,
	const LightningContext& context,
	core::Rng& rng,
	Tick tick,
	const HeavenConfig& config
) noexcept {
	// 伤害是纯整数公式：不抽随机、不依赖绝对 tick（G4/A6 要求同状态同结果）。
	(void)rng;
	(void)tick;

	LightningReport report{};
	uint32_t resolved_count = 0;
	uint32_t succeeded_count = 0;
	bool any_target_died = false;

	// 人族的抗雷倍率聚合（HeavenContext 注释：1000 == 基准）折算成相对基准的加成，
	// 再交给 tribulation_resistance_per_mille 的 external_bonus（加算）。
	const PerMille external_bonus = context.tribulation_resist_mul - PER_MILLE_ONE;

	for (Tribulation& tribulation : state.tribulations) {
		if (tribulation.resolved) {
			continue;
		}

		// 预警期：只累计时间，不造成任何伤害（报告 resolved=false）。
		const bool in_warning = tribulation.elapsed < tribulation.warn_ticks;
		if (tribulation.elapsed < 0xFFFF) {
			++tribulation.elapsed; // uint16 封顶：超长劫不会回绕
		}
		if (in_warning) {
			continue;
		}

		bool resolved_this_tick = false;
		bool succeeded_this_tick = false;
		bool died_this_tick = false;

		if (tribulation.bolts_left == 0u) {
			// 防御分支：没有落雷次数（配置非法）时按当前状态直接失败结算。
			resolved_this_tick = true;
		} else {
			StrikeOutcome outcome{};
			if (tribulation.target.kind == EntityKind::Human) {
				outcome = strike_human(context.humans, tribulation, external_bonus);
			} else if (tribulation.target.kind == EntityKind::Beast) {
				outcome = strike_beast(context.beasts, tribulation, config);
			}

			if (!outcome.found) {
				// 目标已不在个体容器（被移除 / 已死亡）：直接结束，不写任何其它结构。
				tribulation.bolts_left = 0;
				resolved_this_tick = true;
			} else {
				tribulation.bolts_left = static_cast<uint8_t>(tribulation.bolts_left - 1);
				tribulation.accumulated_damage += outcome.damage;
				report.total_damage += outcome.damage;
				if (outcome.damage > 0) {
					record_hit(report, tribulation.target);
				}
				if (tribulation.bolts_left == 0u) {
					resolved_this_tick = true;
					succeeded_this_tick = outcome.alive_after;
					died_this_tick = outcome.died;
				}
			}
		}

		if (resolved_this_tick) {
			tribulation.resolved = true;
			tribulation.succeeded = succeeded_this_tick;
			++resolved_count;
			if (succeeded_this_tick) {
				++succeeded_count;
			}
			if (died_this_tick) {
				any_target_died = true;
			}
		}
	}

	// erase-remove：只移除已结算的天罚（保留未完成者的相对顺序）。
	std::erase_if(state.tribulations, [](const Tribulation& tribulation) { return tribulation.resolved; });

	report.resolved = resolved_count > 0u;
	// 同 tick 有多个天罚结算时：全部成功才算 succeeded（单条时即该条的成功标记）。
	report.succeeded = resolved_count > 0u && succeeded_count == resolved_count;
	report.target_died = any_target_died;
	return report;
}

} // namespace core::heaven
