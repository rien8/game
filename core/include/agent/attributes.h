#pragma once

// 人族六维与派生量（plan §2.3 / P1.3 agent 模块）。
//
// 六维刻度 0..100；装备加成可以把单项推过 100，因此 AttrBlock 不钳制上限，
// 关系正确性由调用方（Human 生成、装备系统）保证。
//
// 派生公式（P1.3 初始平衡值，P1.9 只调系数不改形状）——对每个输入属性单调非减：
//   max_hp         = 40 + 体*5 + 力*2                      （体魄是生命主来源）
//   power(战力)    = 力*4 + 体*2 + 敏*3 + 神*2 + 悟*2 + 血脉
//   carry_capacity = 8 + 力*2 + 体
//   dodge          = 敏*2 + 悟
//   accuracy       = 400 + 敏*2 + 悟                      （per-mille 基数 400 起）
//   blight_resist  = clamp(400 + 体*4 + 血脉*6, 0, 3000)   （1000 = 基准 1.0x 抗瘴）
//
// 全部整数运算：determinism gate G4 要求进入 state_hash / AI 分支的数值是整数
// 或 per-mille 定点，本模块不引入浮点。

#include "base/fixed_types.h"
#include "data/defs_common.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace core::agent {

using core::data::Attr;

inline constexpr std::size_t ATTR_COUNT = 6;

struct AttrBlock {
	std::array<int16_t, ATTR_COUNT> values{};

	[[nodiscard]] constexpr int16_t get(Attr attr) const noexcept {
		return values[static_cast<std::size_t>(attr)];
	}

	constexpr void set(Attr attr, int16_t value) noexcept {
		values[static_cast<std::size_t>(attr)] = value;
	}

	constexpr void add(Attr attr, int16_t delta) noexcept {
		const std::size_t index = static_cast<std::size_t>(attr);
		values[index] = static_cast<int16_t>(values[index] + delta);
	}
};

static_assert(ATTR_COUNT == static_cast<std::size_t>(Attr::Count), "六维与 Attr 枚举必须一一对应");

struct DerivedStats {
	int32_t max_hp{};
	int32_t power{};          // 战力（Phase 1 抽象结算与 AI 自我评估共用）
	int32_t carry_capacity{}; // 负重
	int32_t dodge{};
	int32_t accuracy{};
	PerMille blight_resist{1000};
};

[[nodiscard]] constexpr DerivedStats derive_stats(const AttrBlock& attrs) noexcept {
	const int32_t str = attrs.get(Attr::Str);
	const int32_t con = attrs.get(Attr::Con);
	const int32_t agi = attrs.get(Attr::Agi);
	const int32_t spi = attrs.get(Attr::Spi);
	const int32_t intel = attrs.get(Attr::Int);
	const int32_t bld = attrs.get(Attr::Bld);

	const int32_t blight_raw = 400 + con * 4 + bld * 6;
	const int32_t blight = blight_raw < 0 ? 0 : (blight_raw > 3000 ? 3000 : blight_raw);

	return DerivedStats{
		.max_hp = 40 + con * 5 + str * 2,
		.power = str * 4 + con * 2 + agi * 3 + spi * 2 + intel * 2 + bld,
		.carry_capacity = 8 + str * 2 + con,
		.dodge = agi * 2 + intel,
		.accuracy = 400 + agi * 2 + intel,
		.blight_resist = static_cast<PerMille>(blight),
	};
}

} // namespace core::agent
