#pragma once

// 科技树配置表（design doc §4.1，plan §2.6）.
//
// 四主干 × 四时代共 18 项：百工冶炼 5、神农百草 4、巫祝图腾 4、城防开拓 5。
// 多出的两项是交通支线（木轮推车 / 独木舟），按 design doc §4.3 作为先遣开拓队前置，
// 时代挂在各自支线的 T2（薪火纪），所以枚举顺序是「主干分组 + 主干内按时代推进」，
// 而不是全局严格按时代排序。
//
// 数值为 P1.1 初始平衡值，统一在 P1.9 用 CLI key=value 覆盖扫参（open_questions Q03）。
//
// 前置约定：prereq_mask 的每一位是 bit_of(index_of(Tech::X))；T1 恒为 0，
// 非 T1 必挂本主干上一时代，另可加 1 个跨主干前置（见各条 effect 注释）。

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "data/defs_common.h"

namespace core::data {

// 18 项科技，下标即 TECH_DEFS 下标。
enum class Tech : uint8_t {
	// Artificer 百工冶炼
	FlintKnapping = 0,      // 燧石打制
	BoneCarving = 1,        // 兽骨剥制
	Wheelbarrow = 2,        // 木轮推车（§4.3 先遣队前置，交通支线）
	BronzeCasting = 3,      // 青铜冶铸
	MeteoricSoulforge = 4,  // 陨铁融魂
	// ShenNong 神农百草
	HerbIdentification = 5, // 采集辨毒
	SlashAndBurn = 6,       // 刀耕火种
	SpiritCultivation = 7,  // 灵植培育
	BeastDomestication = 8, // 异兽驯化
	// ShamanTotem 巫祝图腾
	CampfireRitual = 9,     // 篝火祭祀
	BeastBloodTattoo = 10,  // 兽血纹身
	BoneSoulRitual = 11,    // 祭骨炼魄
	BloodlineFusion = 12,   // 血脉融魂阵
	// Fortification 城防开拓
	Palisade = 13,          // 简易木栅
	DugoutCanoe = 14,       // 独木舟（§4.3 先遣队前置，交通支线）
	Watchtower = 15,        // 瞭望哨塔
	PostRoads = 16,         // 驿道商路
	MegalithFortress = 17,  // 巨石要塞与护族大阵
	Count = 18,
};

[[nodiscard]] constexpr std::size_t index_of(Tech value) noexcept {
	return static_cast<std::size_t>(value);
}

// 前置掩码中的一位：prereq_bit(Tech::X) == bit_of(index_of(Tech::X))。
[[nodiscard]] constexpr uint32_t prereq_bit(Tech tech) noexcept {
	return bit_of(index_of(tech));
}
// 双前置（本主干上一级 + 跨主干 1 个）。
[[nodiscard]] constexpr uint32_t prereq_bits(Tech first, Tech second) noexcept {
	return prereq_bit(first) | prereq_bit(second);
}

struct TechDef {
	Tech id{};
	TechBranch branch{};
	Era era{};
	uint32_t cost{};        // 文明点数
	uint32_t prereq_mask{}; // bit_of(index_of(Tech::X)) 的按位或；0 表示无前置
	std::string_view name{};
	std::string_view effect{}; // 一句话效果，照抄 design doc
};

inline constexpr std::array<TechDef, static_cast<std::size_t>(Tech::Count)> TECH_DEFS = {{
	// --- 百工冶炼 Artificer：决定武器定位与装备上限 ---------------------------
	TechDef{
		.id = Tech::FlintKnapping,
		.branch = TechBranch::Artificer,
		.era = Era::Savage,
		.cost = 40,
		.prereq_mask = 0,
		.name = "燧石打制",
		.effect = "解锁燧石刃与石斧，武器与采集工具进入石制阶段。",
	},
	TechDef{
		.id = Tech::BoneCarving,
		.branch = TechBranch::Artificer,
		.era = Era::Kindling,
		.cost = 130,
		.prereq_mask = prereq_bit(Tech::FlintKnapping),
		.name = "兽骨剥制",
		.effect = "解锁全套骨质武器：骨盾、骨矛、骨弓、骨杖。",
	},
	TechDef{
		.id = Tech::Wheelbarrow,
		.branch = TechBranch::Artificer,
		.era = Era::Kindling,
		.cost = 140,
		.prereq_mask = prereq_bit(Tech::FlintKnapping),
		.name = "木轮推车",
		.effect = "交通支线：解锁木轮推车，可组建先遣开拓队（§4.3 前置之一）。",
	},
	TechDef{
		.id = Tech::BronzeCasting,
		.branch = TechBranch::Artificer,
		.era = Era::BeastSlaying,
		.cost = 340,
		.prereq_mask = prereq_bit(Tech::BoneCarving),
		.name = "青铜冶铸",
		.effect = "解锁重甲与制式军阵武器。",
	},
	TechDef{
		.id = Tech::MeteoricSoulforge,
		.branch = TechBranch::Artificer,
		.era = Era::Mythic,
		.cost = 760,
		.prereq_mask = prereq_bits(Tech::BronzeCasting, Tech::BoneSoulRitual),
		.name = "陨铁融魂",
		.effect = "将妖王内丹融入神兵，赋予武器主动神通；前置含祭骨炼魄（巫祝 T3）。",
	},

	// --- 神农百草 ShenNong：决定人口上限与后勤补给 ---------------------------
	TechDef{
		.id = Tech::HerbIdentification,
		.branch = TechBranch::ShenNong,
		.era = Era::Savage,
		.cost = 45,
		.prereq_mask = 0,
		.name = "采集辨毒",
		.effect = "可辨认可食野植与毒草，采集不再中毒，解锁基础草药。",
	},
	TechDef{
		.id = Tech::SlashAndBurn,
		.branch = TechBranch::ShenNong,
		.era = Era::Kindling,
		.cost = 150,
		.prereq_mask = prereq_bit(Tech::HerbIdentification),
		.name = "刀耕火种",
		.effect = "解锁农田与粮仓。",
	},
	TechDef{
		.id = Tech::SpiritCultivation,
		.branch = TechBranch::ShenNong,
		.era = Era::BeastSlaying,
		.cost = 360,
		.prereq_mask = prereq_bit(Tech::SlashAndBurn),
		.name = "灵植培育",
		.effect = "可在高灵气格种植朱果、回气草，批量生产战斗药剂。",
	},
	TechDef{
		.id = Tech::BeastDomestication,
		.branch = TechBranch::ShenNong,
		.era = Era::Mythic,
		.cost = 800,
		.prereq_mask = prereq_bits(Tech::SpiritCultivation, Tech::BeastBloodTattoo),
		.name = "异兽驯化",
		.effect = "建立兽栏，驯养鹿蜀、羬羊提供永久资源或作为战棋坐骑；前置含兽血纹身（巫祝 T2）。",
	},

	// --- 巫祝图腾 ShamanTotem：决定法术体系、血脉提纯与渡劫抗性 ---------------
	TechDef{
		.id = Tech::CampfireRitual,
		.branch = TechBranch::ShamanTotem,
		.era = Era::Savage,
		.cost = 50,
		.prereq_mask = 0,
		.name = "篝火祭祀",
		.effect = "开启文明点数与部落威望产出，聚落获得最初的精神中枢。",
	},
	TechDef{
		.id = Tech::BeastBloodTattoo,
		.branch = TechBranch::ShamanTotem,
		.era = Era::Kindling,
		.cost = 160,
		.prereq_mask = prereq_bit(Tech::CampfireRitual),
		.name = "兽血纹身",
		.effect = "解锁一阶临阵浴血槽位。",
	},
	TechDef{
		.id = Tech::BoneSoulRitual,
		.branch = TechBranch::ShamanTotem,
		.era = Era::BeastSlaying,
		.cost = 380,
		.prereq_mask = prereq_bit(Tech::BeastBloodTattoo),
		.name = "祭骨炼魄",
		.effect = "解锁图腾战旗，战斗中提供全队光环。",
	},
	TechDef{
		.id = Tech::BloodlineFusion,
		.branch = TechBranch::ShamanTotem,
		.era = Era::Mythic,
		.cost = 840,
		.prereq_mask = prereq_bits(Tech::BoneSoulRitual, Tech::SpiritCultivation),
		.name = "血脉融魂阵",
		.effect = "大幅降低跨血脉通婚与吞噬异兽内丹的畸变致死率，解锁避雷图腾辅助渡劫；前置含灵植培育（神农 T3）。",
	},

	// --- 城防开拓 Fortification：决定领土扩张与防御工事 -----------------------
	TechDef{
		.id = Tech::Palisade,
		.branch = TechBranch::Fortification,
		.era = Era::Savage,
		.cost = 55,
		.prereq_mask = 0,
		.name = "简易木栅",
		.effect = "解锁简易木栅栏，聚落获得基础防御与领土扩张前置。",
	},
	TechDef{
		.id = Tech::DugoutCanoe,
		.branch = TechBranch::Fortification,
		.era = Era::Kindling,
		.cost = 170,
		.prereq_mask = prereq_bit(Tech::Palisade),
		.name = "独木舟",
		.effect = "交通支线：解锁独木舟，可沿水路组建先遣开拓队（§4.3 前置之一）。",
	},
	TechDef{
		.id = Tech::Watchtower,
		.branch = TechBranch::Fortification,
		.era = Era::Kindling,
		.cost = 180,
		.prereq_mask = prereq_bit(Tech::Palisade),
		.name = "瞭望哨塔",
		.effect = "扩大全图战争迷雾视野，提前 5 天预警兽潮动向。",
	},
	TechDef{
		.id = Tech::PostRoads,
		.branch = TechBranch::Fortification,
		.era = Era::BeastSlaying,
		.cost = 400,
		.prereq_mask = prereq_bit(Tech::Watchtower),
		.name = "驿道商路",
		.effect = "连接主城与分部，实现粮草、武器与人口的跨城自动调配。",
	},
	TechDef{
		.id = Tech::MegalithFortress,
		.branch = TechBranch::Fortification,
		.era = Era::Mythic,
		.cost = 880,
		.prereq_mask = prereq_bits(Tech::PostRoads, Tech::BronzeCasting),
		.name = "巨石要塞与护族大阵",
		.effect = "抵御大荒量劫的核心防线；前置含青铜冶铸（百工 T3）。",
	},
}};

// 表长必须等于枚举档位数（P1.1 数据门）。
static_assert(TECH_DEFS.size() == static_cast<std::size_t>(Tech::Count));

// 下标即 Tech 的数值；非法枚举值夹取到首项，保持无异常且行为确定。
[[nodiscard]] constexpr const TechDef& tech_def(Tech tech) noexcept {
	const std::size_t index = index_of(tech);
	return TECH_DEFS[index < TECH_DEFS.size() ? index : 0u];
}

// 解锁掩码是否已满足某科技的全部前置（T1 无前置，恒为 true）。
[[nodiscard]] constexpr bool has_prereq(uint32_t mask, Tech tech) noexcept {
	const std::size_t index = index_of(tech);
	if (index >= static_cast<std::size_t>(Tech::Count)) {
		return false;
	}
	const uint32_t required = TECH_DEFS[index].prereq_mask;
	return (mask & required) == required;
}

// 解锁掩码里是否已点亮某科技（前置判定用 has_prereq，两者语义不同）。
[[nodiscard]] constexpr bool is_unlocked(uint32_t mask, Tech tech) noexcept {
	const std::size_t index = index_of(tech);
	return index < static_cast<std::size_t>(Tech::Count) && (mask & bit_of(index)) != 0u;
}

// 表的编译期校验门（P1.1 出口：ID 引用完整、区间合法、档位数与枚举一致）。
//
// 无环检测用前置掩码的传递闭包：本表按主干分组，跨主干前置会指向更靠后的下标，
// 所以不采用「前置下标必须小于自身下标」的保守规则，改用闭包判定。
[[nodiscard]] consteval bool validate_tech_defs() noexcept {
	constexpr std::size_t count = static_cast<std::size_t>(Tech::Count);

	// 各科技应处的时代：主干内 T1→T2→T3→T4，交通支线（木轮推车 / 独木舟）算 T2。
	constexpr std::array<Era, count> expected_era = {
		Era::Savage, Era::Kindling, Era::Kindling, Era::BeastSlaying, Era::Mythic, // 百工冶炼
		Era::Savage, Era::Kindling, Era::BeastSlaying, Era::Mythic,                // 神农百草
		Era::Savage, Era::Kindling, Era::BeastSlaying, Era::Mythic,                // 巫祝图腾
		Era::Savage, Era::Kindling, Era::Kindling, Era::BeastSlaying, Era::Mythic, // 城防开拓
	};

	// 每个时代的花费区间（P1.1 初始平衡值）。
	constexpr std::array<uint32_t, static_cast<std::size_t>(Era::Count)> cost_lo = {40u, 120u, 320u, 700u};
	constexpr std::array<uint32_t, static_cast<std::size_t>(Era::Count)> cost_hi = {60u, 180u, 420u, 900u};

	// 各主干条目数：百工 5 / 神农 4 / 巫祝 4 / 城防 5。
	constexpr std::array<std::size_t, static_cast<std::size_t>(TechBranch::Count)> expected_branch_count = {
		5u, 4u, 4u, 5u,
	};

	std::array<std::size_t, static_cast<std::size_t>(TechBranch::Count)> branch_count = {};

	for (std::size_t i = 0; i < count; ++i) {
		const TechDef& def = TECH_DEFS[i];
		if (index_of(def.id) != i) {
			return false; // id 必须等于下标
		}
		if (def.name.empty() || def.effect.empty()) {
			return false;
		}

		const std::size_t era = static_cast<std::size_t>(def.era);
		if (era >= cost_lo.size() || def.era != expected_era[i]) {
			return false; // 时代与分支内层级不匹配
		}
		if (def.cost < cost_lo[era] || def.cost > cost_hi[era]) {
			return false;
		}

		const std::size_t branch = static_cast<std::size_t>(def.branch);
		if (branch >= branch_count.size()) {
			return false;
		}
		++branch_count[branch];

		std::size_t cross_count = 0;
		bool has_prev_tier = false;
		for (std::size_t bit = 0; bit < 32u; ++bit) {
			if ((def.prereq_mask & bit_of(bit)) == 0u) {
				continue;
			}
			if (bit >= count) {
				return false; // 悬空的前置位
			}
			if (bit == i) {
				return false; // 不能依赖自身
			}
			const TechDef& prereq = TECH_DEFS[bit];
			if (prereq.branch != def.branch) {
				++cross_count;
				continue;
			}
			// 同主干前置必须恰好是上一时代。
			const int prereq_era = static_cast<int>(prereq.era);
			const int own_era = static_cast<int>(def.era);
			if (prereq_era + 1 == own_era) {
				has_prev_tier = true;
			}
		}
		if (def.era == Era::Savage) {
			if (def.prereq_mask != 0u) {
				return false; // T1 无前置
			}
		} else if (!has_prev_tier || cross_count > 1u) {
			return false; // 非 T1 必须挂本主干上一级，跨主干最多 1 个
		}
	}

	if (branch_count != expected_branch_count) {
		return false;
	}

	// 同代内花费随表序单调递增（表序即解锁顺序）。
	for (std::size_t i = 1; i < count; ++i) {
		if (TECH_DEFS[i].era != TECH_DEFS[i - 1].era) {
			continue;
		}
		if (TECH_DEFS[i].cost < TECH_DEFS[i - 1].cost) {
			return false;
		}
	}

	// 无环：前置掩码求传递闭包，任何一项可达自身即存在环。
	std::array<uint32_t, count> reach = {};
	for (std::size_t i = 0; i < count; ++i) {
		reach[i] = TECH_DEFS[i].prereq_mask;
	}
	for (std::size_t round = 0; round < count; ++round) {
		for (std::size_t i = 0; i < count; ++i) {
			uint32_t closure = reach[i];
			for (std::size_t bit = 0; bit < count; ++bit) {
				if ((closure & bit_of(bit)) != 0u) {
					closure |= reach[bit];
				}
			}
			reach[i] = closure;
		}
	}
	for (std::size_t i = 0; i < count; ++i) {
		if ((reach[i] & bit_of(i)) != 0u) {
			return false;
		}
	}

	return true;
}

static_assert(validate_tech_defs());

} // namespace core::data
