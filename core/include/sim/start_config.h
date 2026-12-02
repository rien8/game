#pragma once

// 开局参数 (plan §0 Q8 / design doc 第三章):
// 域（可随机，+25 气运）、规模 4 档、档内人口滑块、难度、天命气运消费、seed.

#include "base/error.h"
#include "data/defs_common.h"
#include "data/difficulty_defs.h"
#include "data/domain_defs.h"
#include "data/scale_defs.h"
#include "sim/balance.h"

#include <array>
#include <cstdint>

namespace core::sim {

inline constexpr uint8_t MAX_FATE_SPENDS = 4;

struct FateSpend {
	core::data::FatePurchase category{core::data::FatePurchase::ChiefTrait};
	uint8_t option_index{0}; // FATE_OPTION_DEFS 下标
};

struct StartConfig {
	uint64_t seed{0};
	uint32_t width{192};
	uint32_t height{192};

	core::data::Domain domain{core::data::Domain::FertilePlains};
	bool random_domain{false}; // 随机域额外 +25 气运

	core::data::Scale scale{core::data::Scale::SmallClan};
	uint16_t population{12}; // 必须落在 scale 的 pop_min..pop_max 内

	core::data::Difficulty difficulty{core::data::Difficulty::Standard};

	// P1.9: CLI key=value 覆盖平衡参数（见 sim/balance.h）。
	BalanceTuning tuning{};
	// A7 基准专用：在出生人口之外再注入额外族人（0 = 关闭；上限 2500）。
	// 只用于性能基准，正常开局必须为 0。
	uint16_t extra_population{0};

	std::array<FateSpend, MAX_FATE_SPENDS> fate_spends{};
	uint8_t fate_spend_count{0};

	// P2.8：战棋核自动战斗开关（默认 false = P1.9 抽象结算快路径，A7 基准口径）。
	// true 时玩家聚落的围猎与兽袭改走 tactics::run_hunt（AI vs AI）并回写世界；
	// AI 邻族兽袭仍走抽象结算（性能）。
	bool tactical_battles{false};

	// 新手保底开局：仅保证首猎低阶异兽与首次近距聚灵，不含任何引导文案/教程逻辑。
	bool tutorial_safe_start{false};
};

struct StartConfigValidation {
	bool valid{false};
	core::Error error{core::Error::None};
	int16_t fate_granted{0};
	int16_t fate_spent{0};
	int16_t fate_remaining{0};
	core::data::Domain resolved_domain{core::data::Domain::FertilePlains};
};

// 校验并计算气运收支：默认 100 + 随机域 25 + 火种返还 40 - 规模花费 - 消费项。
[[nodiscard]] StartConfigValidation validate_start_config(const StartConfig& config) noexcept;

// 便捷构造：按规模档位给出合法默认人口。
[[nodiscard]] StartConfig make_start_config(
	core::data::Domain domain,
	core::data::Scale scale,
	uint64_t seed
) noexcept;

} // namespace core::sim
