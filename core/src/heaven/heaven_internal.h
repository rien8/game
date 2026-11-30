#pragma once

// heaven 模块私有头（P1.5）：公开头 heaven_types.h / heaven_law.h 已冻结，
// 实现侧的整数工具与 P1.5 初始平衡常量集中在这里，方便 P1.9 扫参时一眼看全口径。
//
// 数值设计（P1.5 初始平衡值，P1.9 只调系数不改结构）:
//   * 聚灵候选打分（integer per-mille，全整数分支，无浮点不确定性）:
//       满灵气 100.0 == QI_MILLI_FULL(100000) 千分位定点；
//       灵气项 = center_qi_pm * neigh_qi_pm / 1000                [0, 1000]
//       熵项   = (blight_avg_pm + qi_stddev_pm) / 2               [0, 1000]
//       weight = 灵气项 - 熵项；
//     qi_stddev 由半径内 qi 的整数方差开整数平方根得到。
//   * 抗雷值（per-mille，1000 ≈ 无减伤）:
//       base = 300 + 体魄*8 + 血脉*2
//            + response 加成（换装/巫祝 +150、避雷图腾 +200、渡劫台 +100）
//            + external_bonus（调用方汇总的外部加成，加算；见 heaven_law.h 注释）
//     抗雷上限 3000；下限由 compute_lightning_damage 的 300 地板兜底。
//   * 落雷伤害:
//       damage = bolt_power * 1000 * difficulty_mul / (max(300, resist) * 1000)
//     整数除法向下取整，下限 1（resist 越高伤害越低，difficulty_mul 线性放大）。
//   * 落雷威力: Minor3 = bolt_base_power * 1.0，Major6 = bolt_base_power * 1.5。

#include "base/fixed_types.h"
#include "heaven/heaven_types.h"

#include <cstdint>

namespace core::heaven::detail {

// --- 定点与整数工具 ---------------------------------------------------------

// 四舍五入整数除法（半数远离零），负数也确定；分母为 0 时返回 0（调用方先判）。
[[nodiscard]] constexpr int64_t divide_round(int64_t numerator, int64_t denominator) noexcept {
	if (denominator == 0) {
		return 0;
	}
	const int64_t half = denominator / 2;
	return numerator >= 0 ? (numerator + half) / denominator : -((-numerator + half) / denominator);
}

// 整数平方根（Newton 迭代）。用于把 qi 方差折成标准差，避免浮点参与权重分支。
[[nodiscard]] constexpr uint64_t isqrt_u64(uint64_t value) noexcept {
	if (value < 2u) {
		return value;
	}
	uint64_t root = value;
	uint64_t next = value / 2u + 1u;
	while (next < root) {
		root = next;
		next = (root + value / root) / 2u;
	}
	return root;
}

// 聚灵打分：满灵气（100.0）的千分位定点刻度。
inline constexpr int32_t QI_MILLI_FULL = 100000;
inline constexpr int32_t PER_MILLE_SCALE = 1000;

// 浮点 qi / blight（地图既有地形字段）折算成 [0, 100000] 的千分位整数；进入权重前
// 就必须是整数，分支不得依赖浮点比较（G4）。
[[nodiscard]] inline int32_t qi_milli(float value) noexcept {
	const float clamped = value < 0.0f ? 0.0f : (value > 100.0f ? 100.0f : value);
	return static_cast<int32_t>(clamped * static_cast<float>(PER_MILLE_SCALE) + 0.5f);
}

// --- 聚灵 -------------------------------------------------------------------

// 调度：每次采样 16 个候选格（plan §2.2「按全图灵气总量 + 熵加权随机」）。
inline constexpr uint32_t SURGE_CANDIDATE_SAMPLES = 16;
// 每个聚灵点产出的天材地宝 2~4 件（TreasureKind 随机）。
inline constexpr uint8_t TREASURE_PICK_MIN = 2;
inline constexpr uint8_t TREASURE_PICK_MAX = 4;
// 灵气上限与 Active 期间每 tick 的轻度抬升量（doc/code_artifact.md §1.2.1）。
inline constexpr float QI_CAP = 100.0f;
inline constexpr float SURGE_ACTIVE_QI_GAIN = 0.5f;
// 防御性半径上限：避免异常配置把邻域采样变成 O(r^2) 灾难。
inline constexpr int32_t MAX_SURGE_RADIUS_TILES = 16;
// 防御性调度周期上限（天），避免配置溢出把 tick 推到不可达区间。
inline constexpr int64_t MAX_SURGE_PERIOD_TICKS = 1'000'000;

// --- 天罚 -------------------------------------------------------------------

// 抗雷基线：体魄为主、血脉纯度为辅（1000 ≈ 无减伤）。
inline constexpr int32_t RESIST_BASE_PER_MILLE = 300;
inline constexpr int32_t RESIST_PER_CON = 8;
inline constexpr int32_t RESIST_PER_BLD = 2;
inline constexpr int32_t RESIST_MAX_PER_MILLE = 3000;
// compute_lightning_damage 的抗雷地板（契约：max(300, resist)）。
inline constexpr int32_t LIGHTNING_RESIST_FLOOR = 300;

// 人族的六九（Major6）判定：任一六维 ≥ 95，或血脉纯度 ≥ 80。
inline constexpr int16_t MAJOR6_ATTR_THRESHOLD = 95;
inline constexpr int16_t BLOODLINE_MAJOR6_THRESHOLD = 80;

// 落雷威力：Minor3 = base * 1000 per-mille，Major6 = base * 1500 per-mille。
inline constexpr PerMille BOLT_POWER_MINOR3_PER_MILLE = 1000;
inline constexpr PerMille BOLT_POWER_MAJOR6_PER_MILLE = 1500;
// 防御性上限：契约里没有上限字段，但公式会做 int64 乘法，先夹住异常的配置值。
inline constexpr int32_t MAX_BOLT_POWER = 1'000'000;
inline constexpr PerMille MAX_LIGHTNING_DIFFICULTY_MUL = 10'000;

// response 的抗雷加成（per-mille，加算；一次渡劫只取当前 response 一项）。
[[nodiscard]] constexpr int32_t response_resist_bonus(TribulationResponse response) noexcept {
	switch (response) {
		case TribulationResponse::None:
			return 0;
		case TribulationResponse::GearSwapped:
			return 150; // 换装：雷抗装备
		case TribulationResponse::ShamanBuff:
			return 150; // 巫祝增益
		case TribulationResponse::LightningWard:
			return 200; // 竖避雷图腾
		case TribulationResponse::MovedToPlatform:
			return 100; // 迁到渡劫台
		case TribulationResponse::Count:
			return 0;
	}
	return 0;
}

} // namespace core::heaven::detail
