#pragma once

// Shared catalog enums for every constexpr data table in core/include/data/.
//
// Rationale: tables reference each other by these enums (DomainDef -> Species,
// ScaleDef -> Building, ...). Keeping the enums here breaks include cycles while
// each table still owns its own Def struct + constexpr array.

#include <cstdint>
#include <cstddef>

namespace core::data {

// Bump whenever a frozen data header changes semantics (not when merely adding
// rows). Snapshots and saved games record this to detect stale data.
inline constexpr uint32_t DATA_VERSION = 1;

// --- Geographic / meta ------------------------------------------------------

// 五大出生域 (plan §2.1).
enum class Domain : uint8_t {
	FertilePlains = 0, // 沃野平原 · 有莘之野
	VerdantForest = 1, // 苍莽山林 · 青丘/苍梧
	GreatMarsh = 2,    // 天堑大泽 · 云梦/雷泽
	SpiritVein = 3,    // 先天灵脉 · 昆仑之墟
	BlightWaste = 4,   // 荒原瘴渊 · 黑山/归墟边缘
	Count = 5,
};

// 开局规模 4 档 (plan §0 Q8 / design doc §3.1).
enum class Scale : uint8_t {
	EmberExiles = 0,    // 火种流亡者 3-5 人
	SmallClan = 1,      // 小型氏族 12-15 人
	MediumTribe = 2,    // 中型部族 30-35 人
	GreatMigration = 3, // 迁徙大部 50 人
	Count = 4,
};

// 难度 3 档 (plan §0 Q13).
enum class Difficulty : uint8_t {
	Comfort = 0,    // 安居：战棋倒地=重伤，渡劫失败=道基受损
	Standard = 1,   // 标准
	Primordial = 2, // 洪荒：战棋与渡劫均可永久死亡
	Count = 3,
};

// 先天环境血脉 (design doc §2.1).
enum class Bloodline : uint8_t {
	None = 0,
	ShenNongHerbBody = 1,  // 神农百草体
	MountainApeStep = 2,   // 山魈灵猿步
	FloodDragonVein = 3,   // 蛟人御水脉
	InnateDaoFetus = 4,    // 先天道胎
	SavageBlightBody = 5,  // 荒古煞体
	Count = 6,
};

// 科技四主干 (design doc §4.1).
enum class TechBranch : uint8_t {
	Artificer = 0,     // 百工冶炼：武器定位与装备上限
	ShenNong = 1,      // 神农百草：人口上限与后勤补给
	ShamanTotem = 2,   // 巫祝图腾：法术体系、血脉提纯与渡劫抗性
	Fortification = 3, // 城防开拓：领土扩张与防御工事
	Count = 4,
};

// 四时代 (design doc §4.1).
enum class Era : uint8_t {
	Savage = 0,      // 蒙昧纪
	Kindling = 1,    // 薪火纪
	BeastSlaying = 2, // 戮妖纪
	Mythic = 3,      // 神话纪
	Count = 4,
};

// 发展倾向，取代"启迪"入口 (plan §2.6).
enum class DevFocus : uint8_t {
	Farming = 0,  // 农耕
	Crafting = 1, // 工匠
	Martial = 2,  // 战技
	Shaman = 3,   // 巫祝
	Frontier = 4, // 拓荒
	Count = 5,
};

// 邻族关系三态 (plan §0 Q6).
enum class Relation : uint8_t {
	Neutral = 0,
	Friendly = 1,
	Hostile = 2,
	Count = 3,
};

// --- Creature / combat ------------------------------------------------------

// 《山海经》异兽 24 种，顺序与 design doc 第六章 及 plan §2.5 一致。
// 1-14 = 祥兽/凶兽（Phase 1 生态 + Phase 2 战棋），15-20 = 妖王（生态层 Phase 1），
// 21-24 = 太古灾厄（Phase 5+ 预留）。
enum class Species : uint8_t {
	LuShu = 0,       // 1 鹿蜀 · 祥
	QianYang = 1,    // 2 羬羊 · 祥
	Qu = 2,          // 3 麮 · 祥
	Jiao = 3,        // 4 狡 · 祥
	XuanGui = 4,     // 5 旋龟 · 祥
	FuZhu = 5,       // 6 夫诸 · 祥
	Zheng = 6,       // 7 狰 · 凶
	GuDiao = 7,      // 8 蛊雕 · 凶
	Bo = 8,          // 9 驳 · 凶
	LiLi = 9,        // 10 狸力 · 凶
	BiFang = 10,     // 11 毕方 · 凶
	ShengYu = 11,    // 12 胜遇 · 凶
	YongHe = 12,     // 13 雍和 · 凶
	ZhuHuai = 13,    // 14 诸怀 · 凶
	QiongQi = 14,    // 15 穷奇 · 妖王
	NineTailFox = 15, // 16 九尾天狐 · 妖王
	TaoTie = 16,     // 17 饕餮 · 妖王
	KuiNiu = 17,     // 18 夔牛 · 妖王
	BaShe = 18,      // 19 巴蛇 · 妖王
	HuoDou = 19,     // 20 祸斗 · 妖王
	XiangLiu = 20,   // 21 相柳 · 灾厄（预留）
	ZhuYin = 21,     // 22 烛阴 · 灾厄（预留）
	JiMeng = 22,     // 23 计蒙 · 灾厄（预留）
	Fei = 23,        // 24 蜚 · 灾厄（预留）
	Count = 24,
};

// 异兽四阶 (plan §2.5 表头).
enum class BeastTier : uint8_t {
	Auspicious = 0, // 祥兽
	Fierce = 1,     // 凶兽
	YaoKing = 2,    // 妖王
	Calamity = 3,   // 太古灾厄
	Count = 4,
};

// 人族六维 (plan §2.3).
enum class Attr : uint8_t {
	Str = 0, // 力
	Con = 1, // 体
	Agi = 2, // 敏
	Spi = 3, // 神
	Int = 4, // 悟
	Bld = 5, // 血脉纯度
	Count = 6,
};

// 元素（战棋地形连锁与武器附着）.
enum class Element : uint8_t {
	None = 0,
	Metal = 1,
	Wood = 2,
	Water = 3,
	Fire = 4,
	Earth = 5,
	Thunder = 6,
	Poison = 7,
	Count = 8,
};

// 四大战斗定位，由武器推导（plan §2.3）。
enum class CombatRole : uint8_t {
	Tank = 0,
	Melee = 1,
	Ranged = 2,
	Mage = 3,
	Count = 4,
};

// 武器类别（11 类）。
enum class WeaponCategory : uint8_t {
	Shield = 0,      // 副手盾
	ShortArm = 1,    // 单手短兵
	Polearm = 2,     // 长柄
	GreatWeapon = 3, // 双手重兵
	DualBlade = 4,   // 双持
	Fist = 5,        // 拳套
	Bow = 6,         // 弓
	Crossbow = 7,    // 弩
	Javelin = 8,     // 投矛
	ElementStaff = 9, // 元素法杖
	RitualFocus = 10, // 祭祀法器
	Count = 11,
};

// --- Economy ----------------------------------------------------------------

// 聚落库存六类战略资源 (plan §2.6 Stockpile).
enum class ResourceKind : uint8_t {
	Grain = 0,        // 粮
	Wood = 1,         // 木
	Stone = 2,        // 石
	Ore = 3,          // 矿
	SpiritStone = 4,  // 灵石
	BeastMaterial = 5, // 兽材
	Count = 6,
};

// 夺能掉落的七类兽材部位 (plan §2.5 夺能闭环).
enum class LootKind : uint8_t {
	Bone = 0,    // 骨
	Horn = 1,    // 角
	Scale = 2,   // 鳞
	Feather = 3, // 羽
	Sinew = 4,   // 筋
	Blood = 5,   // 血
	Core = 6,    // 核/内丹
	Count = 7,
};

// 天命气运点的三类定制项 (design doc §3.2).
enum class FatePurchase : uint8_t {
	ChiefTrait = 0,   // 首领天命词条 20~35 点
	AncestralRelic = 1, // 祖传遗物 15~30 点
	CompanionBeast = 2, // 驯化伴生灵兽 30 点
	Count = 3,
};

// --- helpers ----------------------------------------------------------------

[[nodiscard]] constexpr std::size_t index_of(Domain value) noexcept {
	return static_cast<std::size_t>(value);
}
[[nodiscard]] constexpr std::size_t index_of(Species value) noexcept {
	return static_cast<std::size_t>(value);
}
[[nodiscard]] constexpr std::size_t index_of(Attr value) noexcept {
	return static_cast<std::size_t>(value);
}
[[nodiscard]] constexpr std::size_t index_of(ResourceKind value) noexcept {
	return static_cast<std::size_t>(value);
}

// Bit helpers for enum masks (habitat masks, tech prerequisite masks, ...).
[[nodiscard]] constexpr uint32_t bit_of(std::size_t index) noexcept {
	return index < 32u ? (uint32_t{1} << index) : 0u;
}

} // namespace core::data
