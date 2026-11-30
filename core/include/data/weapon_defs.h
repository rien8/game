#pragma once

// Phase 2 战棋武器表（无职业：换武器即换定位与技能栏）。
//
// 设计依据：doc/code_artifact.md 第五章「全武器库设计」与第六章「斩兽夺魄」掉落映射；
// doc/chieftain/chieftain_plan.md §2.3「无职业 + 武器决定定位」、§2.5 异兽掉落武器名。
//
// 覆盖 WeaponCategory 11 类，每类 2~4 件，tier 1（石 / 骨）→ tier 4（陨铁 / 妖王内丹）。
// 定位推导见 role_from_categories()：副手是盾 → Tank；否则按主手类别分近战 / 远程 / 法系。
//
// 夺能来源约定（重要）：
//   Species 只有 24 个合法值，没有「人类工艺」哨兵值。因此用 beast_origin 显式区分：
//     * beast_origin = true  —— 异兽骨器 / 角 / 爪牙 / 内丹所制，origin 记录夺能来源异兽；
//     * beast_origin = false —— 人类百工坊工艺武器（石 / 青铜 / 陨铁），origin 的值被忽略，
//                               统一填 Species::LuShu 作占位，武器说明由 note 给出。
//   validate_weapon_defs() 强制上述两条约定（工艺武器 origin 必须是 LuShu 占位）。
//
// 本头文件只含 constexpr 数据与编译期校验，不含任何运行时逻辑。

#include "data/defs_common.h"
#include "data/skill_defs.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core::data {

// 六维系数：1000 == 1.0x，允许 -500..1500（负系数表示该属性反而拖累武器）。
struct AttrScale {
	Attr attr{};
	int16_t per_mille{};
};

// 装备门槛：min_value == 0 表示无需求。
struct AttrReq {
	Attr attr{};
	uint8_t min_value{};
};

// 武器编号。数值从 0 连续编号，按 WeaponCategory 顺序分组，Count 必须写在最后。
enum class Weapon : uint8_t {
	// --- 盾（副手，Tank 核心）---
	XuanGuiRoundShield = 0,   // 旋龟圆盾
	RhinoHideBulwark = 1,     // 犀皮大盾
	ZhuHuaiQuadHornShield = 2, // 诸怀四角重盾
	TaoTieMawShield = 3,      // 饕餮巨口盾

	// --- 单手短兵 ---
	BoneSplittingAxe = 4,     // 碎骨短斧
	SoulSteadyCudgel = 5,     // 镇魂短棍
	XiangLiuVenomFang = 6,    // 相柳毒牙匕

	// --- 长柄 ---
	WindRendingBoneSpear = 7, // 裂风骨矛
	OneHornBreakerSpear = 8,  // 独角破阵矛
	GaleSlayingHalberd = 9,   // 裂风弑神戟
	DragonHeadSeaHalter = 10, // 龙首定海戟

	// --- 双手重兵 ---
	RamHornGreatHammer = 11,       // 盘羊重锤
	CrimsonApeRockCrusher = 12,    // 赤猿碎岩锤
	KuiNiuThunderDrumHammer = 13,  // 夔牛雷鼓锤
	YanHuoLavaSword = 14,          // 厌火熔岩剑

	// --- 双持 ---
	TuskTwinDaggers = 15,          // 獠牙双匕
	CrimsonLeopardFiveTailWhip = 16, // 赤豹五尾鞭

	// --- 拳套 ---
	LiLiEarthBurrowClaw = 17,      // 掘地爪
	LeopardClawBlades = 18,        // 猎豹爪刃

	// --- 弓 ---
	SinewHornRecurve = 19,         // 筋角反曲弓
	SunShootingLongbow = 20,       // 射日长弓
	GuDiaoBoneBow = 21,            // 蛊雕骨弓
	ElephantBoneSoulBow = 22,      // 象骨镇魂弓

	// --- 弩 ---
	MechanismRepeater = 23,        // 机关连弩
	MeteorEssenceBallista = 24,    // 陨锋芒弩
	NineHeadImmortalCrossbow = 25, // 九首诛仙弩

	// --- 投矛 ---
	VenomQuenchedJavelin = 26,     // 淬毒投矛
	WaveRidingJavelin = 27,        // 破浪投矛

	// --- 元素法杖 ---
	QuadHornRainStaff = 28,        // 四角唤雨杖
	QingQiuSpiritWoodStaff = 29,   // 青丘灵木杖
	BiFangFireFan = 30,            // 毕方火羽扇
	DragonChantThunderStaff = 31,  // 龙吟唤雷杖

	// --- 祭司法器 ---
	CrimsonTailDrum = 32,          // 赤尾鼓
	GuDiaoVenomSacCauldron = 33,   // 蛊雕毒囊鼎
	NineTailPhantomOrb = 34,       // 九尾幻灵珠
	SunMoonReincarnationMirror = 35, // 日月轮回镜

	Count = 36,
};

inline constexpr std::size_t WEAPON_COUNT = static_cast<std::size_t>(Weapon::Count);

struct WeaponDef {
	Weapon id{};
	WeaponCategory category{};
	uint8_t tier{};       // 1..4：石骨 → 骨器 → 青铜 → 陨铁/妖王内丹
	uint8_t range_min{};  // 1..4
	uint8_t range_max{};  // >= range_min 且 <= 12
	bool two_handed{};
	std::array<AttrScale, 2> scaling{};      // 主 / 副属性系数，主系数 > 副系数
	std::array<Skill, 3> skills{};           // 武器专属技能栏（3 个，必须在 SKILL_DEFS 内）
	std::array<AttrReq, 2> requirements{};   // 属性需求，无需求填 {.attr = Attr::Str, .min_value = 0}
	Element element{};
	// 夺能来源标记：true = 异兽器官所制，origin 有效；
	//              false = 人类工艺武器，origin 的值被忽略（统一填 Species::LuShu 占位）。
	bool beast_origin{};
	Species origin{};
	std::string_view name{};
	std::string_view note{};
};

inline constexpr std::array<WeaponDef, WEAPON_COUNT> WEAPON_DEFS = {{
	{
		.id = Weapon::XuanGuiRoundShield, .category = WeaponCategory::Shield, .tier = 1,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Con, .per_mille = 1100}, AttrScale{.attr = Attr::Str, .per_mille = 300}}},
		.skills = {{Skill::ShellRebound, Skill::ShieldWall, Skill::ShieldBash}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 0}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::Water, .beast_origin = true, .origin = Species::XuanGui,
		.name = "旋龟圆盾", .note = "旋龟甲壳镶木而成，缩壳时物理减伤极高，前期最可靠的坦盾。",
	},
	{
		.id = Weapon::RhinoHideBulwark, .category = WeaponCategory::Shield, .tier = 2,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Con, .per_mille = 1150}, AttrScale{.attr = Attr::Str, .per_mille = 350}}},
		.skills = {{Skill::ShieldWall, Skill::CoverAlly, Skill::Taunt}},
		.requirements = {{AttrReq{.attr = Attr::Con, .min_value = 25}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::None, .beast_origin = false, .origin = Species::LuShu,
		.name = "犀皮大盾", .note = "犀皮包铁大盾，百工坊制式装备，可掩护身后友军。",
	},
	{
		.id = Weapon::ZhuHuaiQuadHornShield, .category = WeaponCategory::Shield, .tier = 3,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Con, .per_mille = 1250}, AttrScale{.attr = Attr::Str, .per_mille = 450}}},
		.skills = {{Skill::ShieldBash, Skill::CounterStance, Skill::CoverAlly}},
		.requirements = {{AttrReq{.attr = Attr::Con, .min_value = 45}, AttrReq{.attr = Attr::Str, .min_value = 30}}},
		.element = Element::Earth, .beast_origin = true, .origin = Species::ZhuHuai,
		.name = "诸怀四角重盾", .note = "诸怀四角作支架的塔盾，反伤比例高达35%并免疫强制位移。",
	},
	{
		.id = Weapon::TaoTieMawShield, .category = WeaponCategory::Shield, .tier = 4,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Con, .per_mille = 1300}, AttrScale{.attr = Attr::Str, .per_mille = 500}}},
		.skills = {{Skill::DevourShield, Skill::ShieldBash, Skill::Taunt}},
		.requirements = {{AttrReq{.attr = Attr::Con, .min_value = 60}, AttrReq{.attr = Attr::Bld, .min_value = 40}}},
		.element = Element::None, .beast_origin = true, .origin = Species::TaoTie,
		.name = "饕餮巨口盾", .note = "以饕餮吞天胃炼成的传说重盾，可吞噬远程法术转化为自身护盾。",
	},
	{
		.id = Weapon::BoneSplittingAxe, .category = WeaponCategory::ShortArm, .tier = 1,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1000}, AttrScale{.attr = Attr::Con, .per_mille = 250}}},
		.skills = {{Skill::BoneSplit, Skill::ArmorBreak, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 0}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::None, .beast_origin = false, .origin = Species::LuShu,
		.name = "碎骨短斧", .note = "燧石短斧，部落猎户最早的破甲利器。",
	},
	{
		.id = Weapon::SoulSteadyCudgel, .category = WeaponCategory::ShortArm, .tier = 2,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 950}, AttrScale{.attr = Attr::Con, .per_mille = 350}}},
		.skills = {{Skill::BoneSplit, Skill::ArmorBreak, Skill::MountainCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 20}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::None, .beast_origin = false, .origin = Species::LuShu,
		.name = "镇魂短棍", .note = "青铜镇魂棍，专打妖兽关节与架势。",
	},
	{
		.id = Weapon::XiangLiuVenomFang, .category = WeaponCategory::ShortArm, .tier = 4,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1000}, AttrScale{.attr = Attr::Str, .per_mille = 400}}},
		.skills = {{Skill::NineHeadBite, Skill::Backstab, Skill::ArmorBreak}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 55}, AttrReq{.attr = Attr::Str, .min_value = 40}}},
		.element = Element::Poison, .beast_origin = true, .origin = Species::XiangLiu,
		.name = "相柳毒牙匕", .note = "灾厄相柳的毒牙磨制，刃上带九头毒煞，见血封喉。",
	},
	{
		.id = Weapon::WindRendingBoneSpear, .category = WeaponCategory::Polearm, .tier = 2,
		.range_min = 1, .range_max = 2, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1150}, AttrScale{.attr = Attr::Agi, .per_mille = 350}}},
		.skills = {{Skill::GaleThrust, Skill::ArmorBreak, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 30}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::None, .beast_origin = true, .origin = Species::GuDiao,
		.name = "裂风骨矛", .note = "蛊雕翼骨削制，轻捷透风，可隔己方坦克直刺敌阵。",
	},
	{
		.id = Weapon::OneHornBreakerSpear, .category = WeaponCategory::Polearm, .tier = 2,
		.range_min = 1, .range_max = 2, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1200}, AttrScale{.attr = Attr::Con, .per_mille = 300}}},
		.skills = {{Skill::ThunderCharge, Skill::ArmorBreak, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 35}, AttrReq{.attr = Attr::Con, .min_value = 20}}},
		.element = Element::Thunder, .beast_origin = true, .origin = Species::Bo,
		.name = "独角破阵矛", .note = "驳之独角为矛，冲锋时声如雷鼓，专破重甲兽群。",
	},
	{
		.id = Weapon::GaleSlayingHalberd, .category = WeaponCategory::Polearm, .tier = 4,
		.range_min = 1, .range_max = 2, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1250}, AttrScale{.attr = Attr::Agi, .per_mille = 450}}},
		.skills = {{Skill::GaleRend, Skill::MountainCleave, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 60}, AttrReq{.attr = Attr::Agi, .min_value = 40}}},
		.element = Element::None, .beast_origin = true, .origin = Species::QiongQi,
		.name = "裂风弑神戟", .note = "穷奇双翼骨炼成，挥动时风刃裂空，专斩妖王翼爪。",
	},
	{
		.id = Weapon::DragonHeadSeaHalter, .category = WeaponCategory::Polearm, .tier = 4,
		.range_min = 1, .range_max = 2, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1200}, AttrScale{.attr = Attr::Spi, .per_mille = 400}}},
		.skills = {{Skill::TidalSweep, Skill::GaleThrust, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 55}, AttrReq{.attr = Attr::Spi, .min_value = 45}}},
		.element = Element::Water, .beast_origin = true, .origin = Species::JiMeng,
		.name = "龙首定海戟", .note = "计蒙龙首铸戟，一舞可定四海洪涛，将敌人扫入水域。",
	},
	{
		.id = Weapon::RamHornGreatHammer, .category = WeaponCategory::GreatWeapon, .tier = 1,
		.range_min = 2, .range_max = 2, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1050}, AttrScale{.attr = Attr::Con, .per_mille = 300}}},
		.skills = {{Skill::RamQuake, Skill::BoneSplit, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 0}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::Earth, .beast_origin = true, .origin = Species::QianYang,
		.name = "盘羊重锤", .note = "羬羊盘角为锤，钝击沉重，高概率击退敌人。",
	},
	{
		.id = Weapon::CrimsonApeRockCrusher, .category = WeaponCategory::GreatWeapon, .tier = 3,
		.range_min = 2, .range_max = 2, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1250}, AttrScale{.attr = Attr::Con, .per_mille = 400}}},
		.skills = {{Skill::TerrorRoar, Skill::MountainCleave, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 50}, AttrReq{.attr = Attr::Con, .min_value = 30}}},
		.element = Element::Earth, .beast_origin = true, .origin = Species::YongHe,
		.name = "赤猿碎岩锤", .note = "雍和赤猿臂骨与碎岩铸成，暴击必定击碎目标护甲。",
	},
	{
		.id = Weapon::KuiNiuThunderDrumHammer, .category = WeaponCategory::GreatWeapon, .tier = 4,
		.range_min = 2, .range_max = 2, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1300}, AttrScale{.attr = Attr::Spi, .per_mille = 450}}},
		.skills = {{Skill::ThunderDrum, Skill::MountainCleave, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 65}, AttrReq{.attr = Attr::Spi, .min_value = 40}}},
		.element = Element::Thunder, .beast_origin = true, .origin = Species::KuiNiu,
		.name = "夔牛雷鼓锤", .note = "夔牛独足雷鼓炼作锤头，每次挥击引动一道天雷。",
	},
	{
		.id = Weapon::YanHuoLavaSword, .category = WeaponCategory::GreatWeapon, .tier = 4,
		.range_min = 2, .range_max = 2, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1250}, AttrScale{.attr = Attr::Con, .per_mille = 450}}},
		.skills = {{Skill::LavaSurge, Skill::MountainCleave, Skill::SweepingCleave}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 60}, AttrReq{.attr = Attr::Con, .min_value = 45}}},
		.element = Element::Fire, .beast_origin = true, .origin = Species::HuoDou,
		.name = "厌火熔岩剑", .note = "祸斗焚世魔躯凝成的巨剑，挥砍时喷涌扇形岩浆。",
	},
	{
		.id = Weapon::TuskTwinDaggers, .category = WeaponCategory::DualBlade, .tier = 1,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1050}, AttrScale{.attr = Attr::Str, .per_mille = 300}}},
		.skills = {{Skill::FangFlurry, Skill::Backstab, Skill::ArmorBreak}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 0}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::None, .beast_origin = true, .origin = Species::ZhuHuai,
		.name = "獠牙双匕", .note = "诸怀獠牙磨制的双匕，贴身连刺撕裂伤口。",
	},
	{
		.id = Weapon::CrimsonLeopardFiveTailWhip, .category = WeaponCategory::DualBlade, .tier = 2,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1150}, AttrScale{.attr = Attr::Str, .per_mille = 350}}},
		.skills = {{Skill::FiveTailFrenzy, Skill::SweepingCleave, Skill::Backstab}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 30}, AttrReq{.attr = Attr::Str, .min_value = 20}}},
		.element = Element::None, .beast_origin = true, .origin = Species::Zheng,
		.name = "赤豹五尾鞭", .note = "狰之五尾绞成软鞭，普攻可同时扫中正面扇形3格敌人。",
	},
	{
		.id = Weapon::LiLiEarthBurrowClaw, .category = WeaponCategory::Fist, .tier = 2,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1000}, AttrScale{.attr = Attr::Str, .per_mille = 400}}},
		.skills = {{Skill::EarthBurst, Skill::Backstab, Skill::ArmorBreak}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 25}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::Earth, .beast_origin = true, .origin = Species::LiLi,
		.name = "掘地爪", .note = "狸力掘地爪，可遁地突至敌后破土击飞。",
	},
	{
		.id = Weapon::LeopardClawBlades, .category = WeaponCategory::Fist, .tier = 3,
		.range_min = 1, .range_max = 1, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1250}, AttrScale{.attr = Attr::Str, .per_mille = 350}}},
		.skills = {{Skill::FiveTailFrenzy, Skill::Backstab, Skill::ArmorBreak}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 45}, AttrReq{.attr = Attr::Str, .min_value = 25}}},
		.element = Element::None, .beast_origin = true, .origin = Species::Zheng,
		.name = "猎豹爪刃", .note = "猎豹爪刃，高敏连击，绕背时撕裂血流不止。",
	},
	{
		.id = Weapon::SinewHornRecurve, .category = WeaponCategory::Bow, .tier = 2,
		.range_min = 4, .range_max = 8, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1100}, AttrScale{.attr = Attr::Str, .per_mille = 350}}},
		.skills = {{Skill::ArrowRain, Skill::PreciseShot, Skill::Volley}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 30}, AttrReq{.attr = Attr::Str, .min_value = 25}}},
		.element = Element::None, .beast_origin = false, .origin = Species::LuShu,
		.name = "筋角反曲弓", .note = "筋角复合反曲弓，百工坊制式远程武器。",
	},
	{
		.id = Weapon::SunShootingLongbow, .category = WeaponCategory::Bow, .tier = 3,
		.range_min = 4, .range_max = 8, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1200}, AttrScale{.attr = Attr::Str, .per_mille = 400}}},
		.skills = {{Skill::HawkeyeSnipe, Skill::PreciseShot, Skill::Volley}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 40}, AttrReq{.attr = Attr::Str, .min_value = 35}}},
		.element = Element::None, .beast_origin = false, .origin = Species::LuShu,
		.name = "射日长弓", .note = "百工坊精制长弓，占据高地时射程与暴击俱增。",
	},
	{
		.id = Weapon::GuDiaoBoneBow, .category = WeaponCategory::Bow, .tier = 3,
		.range_min = 4, .range_max = 8, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1150}, AttrScale{.attr = Attr::Str, .per_mille = 350}}},
		.skills = {{Skill::PoisonFeather, Skill::ArrowRain, Skill::PreciseShot}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 40}, AttrReq{.attr = Attr::Bld, .min_value = 20}}},
		.element = Element::Poison, .beast_origin = true, .origin = Species::GuDiao,
		.name = "蛊雕骨弓", .note = "蛊雕骨与筋为弓，射出的箭矢附带破甲与剧毒。",
	},
	{
		.id = Weapon::ElephantBoneSoulBow, .category = WeaponCategory::Bow, .tier = 4,
		.range_min = 4, .range_max = 8, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1300}, AttrScale{.attr = Attr::Agi, .per_mille = 450}}},
		.skills = {{Skill::SoulPierce, Skill::PreciseShot, Skill::Volley}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 50}, AttrReq{.attr = Attr::Con, .min_value = 40}}},
		.element = Element::None, .beast_origin = true, .origin = Species::BaShe,
		.name = "象骨镇魂弓", .note = "巴蛇吞象之骨为弓，需力量50方可拉动，一箭贯穿直线。",
	},
	{
		.id = Weapon::MechanismRepeater, .category = WeaponCategory::Crossbow, .tier = 2,
		.range_min = 3, .range_max = 6, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1100}, AttrScale{.attr = Attr::Int, .per_mille = 300}}},
		.skills = {{Skill::RepeaterBolt, Skill::PreciseShot, Skill::Volley}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 30}, AttrReq{.attr = Attr::Int, .min_value = 0}}},
		.element = Element::Metal, .beast_origin = false, .origin = Species::LuShu,
		.name = "机关连弩", .note = "百工坊机关连弩，三连速射，装填繁琐但火力密集。",
	},
	{
		.id = Weapon::MeteorEssenceBallista, .category = WeaponCategory::Crossbow, .tier = 3,
		.range_min = 3, .range_max = 6, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1200}, AttrScale{.attr = Attr::Str, .per_mille = 400}}},
		.skills = {{Skill::PiercingBolt, Skill::Volley, Skill::PreciseShot}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 45}, AttrReq{.attr = Attr::Str, .min_value = 30}}},
		.element = Element::Metal, .beast_origin = false, .origin = Species::LuShu,
		.name = "陨锋芒弩", .note = "陨铁锻造的重弩，弩矢可贯穿护甲。",
	},
	{
		.id = Weapon::NineHeadImmortalCrossbow, .category = WeaponCategory::Crossbow, .tier = 4,
		.range_min = 3, .range_max = 6, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Agi, .per_mille = 1300}, AttrScale{.attr = Attr::Int, .per_mille = 450}}},
		.skills = {{Skill::NineHeadBite, Skill::PiercingBolt, Skill::Volley}},
		.requirements = {{AttrReq{.attr = Attr::Agi, .min_value = 60}, AttrReq{.attr = Attr::Int, .min_value = 45}}},
		.element = Element::Poison, .beast_origin = true, .origin = Species::XiangLiu,
		.name = "九首诛仙弩", .note = "相柳九首之骨与筋绞成弩，一弩九矢，专诛仙神。",
	},
	{
		.id = Weapon::VenomQuenchedJavelin, .category = WeaponCategory::Javelin, .tier = 2,
		.range_min = 2, .range_max = 5, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1000}, AttrScale{.attr = Attr::Agi, .per_mille = 350}}},
		.skills = {{Skill::PoisonJavelin, Skill::Volley, Skill::PreciseShot}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 25}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::Poison, .beast_origin = false, .origin = Species::LuShu,
		.name = "淬毒投矛", .note = "矛尖淬毒，命中后持续掉血，专克高血妖兽。",
	},
	{
		.id = Weapon::WaveRidingJavelin, .category = WeaponCategory::Javelin, .tier = 3,
		.range_min = 2, .range_max = 5, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Str, .per_mille = 1100}, AttrScale{.attr = Attr::Agi, .per_mille = 400}}},
		.skills = {{Skill::TidalSweep, Skill::Volley, Skill::PreciseShot}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 35}, AttrReq{.attr = Attr::Agi, .min_value = 25}}},
		.element = Element::Water, .beast_origin = true, .origin = Species::ShengYu,
		.name = "破浪投矛", .note = "胜遇掀涛之力附于矛上，掷出可击退敌人入水。",
	},
	{
		.id = Weapon::QuadHornRainStaff, .category = WeaponCategory::ElementStaff, .tier = 1,
		.range_min = 1, .range_max = 7, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Spi, .per_mille = 1100}, AttrScale{.attr = Attr::Int, .per_mille = 300}}},
		.skills = {{Skill::SweetRain, Skill::RainCall, Skill::FrostSpike}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 0}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::Water, .beast_origin = true, .origin = Species::FuZhu,
		.name = "四角唤雨杖", .note = "夫诸四角为杖，法师入门神兵，可召甘霖造水。",
	},
	{
		.id = Weapon::QingQiuSpiritWoodStaff, .category = WeaponCategory::ElementStaff, .tier = 2,
		.range_min = 1, .range_max = 7, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Spi, .per_mille = 1150}, AttrScale{.attr = Attr::Int, .per_mille = 400}}},
		.skills = {{Skill::SpringGrowth, Skill::RainCall, Skill::StoneArmor}},
		.requirements = {{AttrReq{.attr = Attr::Spi, .min_value = 30}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::Wood, .beast_origin = true, .origin = Species::NineTailFox,
		.name = "青丘灵木杖", .note = "青丘灵木削成，木灵滋长、春生不息。",
	},
	{
		.id = Weapon::BiFangFireFan, .category = WeaponCategory::ElementStaff, .tier = 3,
		.range_min = 1, .range_max = 7, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Spi, .per_mille = 1200}, AttrScale{.attr = Attr::Int, .per_mille = 400}}},
		.skills = {{Skill::FireCrow, Skill::SkyFire, Skill::WeaknessCurve}},
		.requirements = {{AttrReq{.attr = Attr::Spi, .min_value = 45}, AttrReq{.attr = Attr::Int, .min_value = 30}}},
		.element = Element::Fire, .beast_origin = true, .origin = Species::BiFang,
		.name = "毕方火羽扇", .note = "毕方火羽所制法扇，煽动即起燎原烈火。",
	},
	{
		.id = Weapon::DragonChantThunderStaff, .category = WeaponCategory::ElementStaff, .tier = 4,
		.range_min = 1, .range_max = 7, .two_handed = true,
		.scaling = {{AttrScale{.attr = Attr::Spi, .per_mille = 1300}, AttrScale{.attr = Attr::Int, .per_mille = 450}}},
		.skills = {{Skill::ThunderFell, Skill::RainCall, Skill::FrostSpike}},
		.requirements = {{AttrReq{.attr = Attr::Spi, .min_value = 60}, AttrReq{.attr = Attr::Int, .min_value = 45}}},
		.element = Element::Thunder, .beast_origin = true, .origin = Species::JiMeng,
		.name = "龙吟唤雷杖", .note = "计蒙龙吟铸入杖首，暴雨与落雷随之而至。",
	},
	{
		.id = Weapon::CrimsonTailDrum, .category = WeaponCategory::RitualFocus, .tier = 1,
		.range_min = 1, .range_max = 6, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Spi, .per_mille = 1050}, AttrScale{.attr = Attr::Con, .per_mille = 300}}},
		.skills = {{Skill::BannerDrum, Skill::SoulCalm, Skill::SpringGrowth}},
		.requirements = {{AttrReq{.attr = Attr::Str, .min_value = 0}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::None, .beast_origin = true, .origin = Species::LuShu,
		.name = "赤尾鼓", .note = "鹿蜀赤尾蒙鼓，鼓声可回春士气、安抚心神。",
	},
	{
		.id = Weapon::GuDiaoVenomSacCauldron, .category = WeaponCategory::RitualFocus, .tier = 2,
		.range_min = 1, .range_max = 6, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Spi, .per_mille = 1100}, AttrScale{.attr = Attr::Int, .per_mille = 350}}},
		.skills = {{Skill::PoisonMist, Skill::WeaknessCurve, Skill::SoulCalm}},
		.requirements = {{AttrReq{.attr = Attr::Spi, .min_value = 25}, AttrReq{.attr = Attr::Str, .min_value = 0}}},
		.element = Element::Poison, .beast_origin = true, .origin = Species::GuDiao,
		.name = "蛊雕毒囊鼎", .note = "蛊雕毒囊炼作小鼎，散瘴毒并削弱敌群。",
	},
	{
		.id = Weapon::NineTailPhantomOrb, .category = WeaponCategory::RitualFocus, .tier = 4,
		.range_min = 1, .range_max = 6, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Spi, .per_mille = 1300}, AttrScale{.attr = Attr::Int, .per_mille = 500}}},
		.skills = {{Skill::FoxFireCharm, Skill::SoulCalm, Skill::WeaknessCurve}},
		.requirements = {{AttrReq{.attr = Attr::Spi, .min_value = 65}, AttrReq{.attr = Attr::Int, .min_value = 50}}},
		.element = Element::None, .beast_origin = true, .origin = Species::NineTailFox,
		.name = "九尾幻灵珠", .note = "九尾妖丹所化灵珠，可魅惑敌方精英为我方作战2回合。",
	},
	{
		.id = Weapon::SunMoonReincarnationMirror, .category = WeaponCategory::RitualFocus, .tier = 4,
		.range_min = 1, .range_max = 6, .two_handed = false,
		.scaling = {{AttrScale{.attr = Attr::Spi, .per_mille = 1300}, AttrScale{.attr = Attr::Int, .per_mille = 500}}},
		.skills = {{Skill::SunMoonCycle, Skill::SoulCalm, Skill::SkyFire}},
		.requirements = {{AttrReq{.attr = Attr::Spi, .min_value = 60}, AttrReq{.attr = Attr::Int, .min_value = 55}}},
		.element = Element::Fire, .beast_origin = true, .origin = Species::ZhuYin,
		.name = "日月轮回镜", .note = "烛阴一瞑一视炼成的神镜，可在战棋中重置友军行动点与冷却。",
	},
}};

// Weapon 必须是合法枚举值（< Weapon::Count），表内顺序已由 validate_weapon_defs() 锁定。
[[nodiscard]] constexpr const WeaponDef& weapon_def(Weapon weapon) noexcept {
	return WEAPON_DEFS[static_cast<std::size_t>(weapon)];
}

[[nodiscard]] constexpr bool is_melee_category(WeaponCategory category) noexcept {
	switch (category) {
		case WeaponCategory::Shield:
		case WeaponCategory::ShortArm:
		case WeaponCategory::Polearm:
		case WeaponCategory::GreatWeapon:
		case WeaponCategory::DualBlade:
		case WeaponCategory::Fist:
			return true;
		default:
			return false;
	}
}

[[nodiscard]] constexpr bool is_ranged_category(WeaponCategory category) noexcept {
	switch (category) {
		case WeaponCategory::Bow:
		case WeaponCategory::Crossbow:
		case WeaponCategory::Javelin:
			return true;
		default:
			return false;
	}
}

[[nodiscard]] constexpr bool is_caster_category(WeaponCategory category) noexcept {
	switch (category) {
		case WeaponCategory::ElementStaff:
		case WeaponCategory::RitualFocus:
			return true;
		default:
			return false;
	}
}

// 定位推导（plan §2.3）：副手是盾 → Tank；否则看主手类别。
[[nodiscard]] constexpr CombatRole role_from_categories(WeaponCategory main_hand, WeaponCategory off_hand) noexcept {
	if (off_hand == WeaponCategory::Shield) {
		return CombatRole::Tank;
	}
	if (is_melee_category(main_hand)) {
		return CombatRole::Melee;
	}
	if (is_ranged_category(main_hand)) {
		return CombatRole::Ranged;
	}
	if (is_caster_category(main_hand)) {
		return CombatRole::Mage;
	}
	return CombatRole::Melee;
}

[[nodiscard]] consteval bool validate_weapon_defs() noexcept {
	if (WEAPON_DEFS.size() != WEAPON_COUNT) {
		return false;
	}
	std::array<std::size_t, static_cast<std::size_t>(WeaponCategory::Count)> per_category{};
	for (std::size_t i = 0; i < WEAPON_DEFS.size(); ++i) {
		const WeaponDef& def = WEAPON_DEFS[i];
		if (static_cast<std::size_t>(def.id) != i) {
			return false;
		}
		const std::size_t category = static_cast<std::size_t>(def.category);
		if (category >= per_category.size()) {
			return false;
		}
		++per_category[category];
		if (def.tier < 1 || def.tier > 4) {
			return false;
		}
		if (def.range_min < 1 || def.range_min > 4) {
			return false;
		}
		if (def.range_max < def.range_min || def.range_max > 12) {
			return false;
		}
		// 主系数必须严格大于副系数，且都落在设计区间内。
		if (def.scaling[0].per_mille < 900 || def.scaling[0].per_mille > 1300) {
			return false;
		}
		if (def.scaling[1].per_mille < 200 || def.scaling[1].per_mille > 500) {
			return false;
		}
		if (def.scaling[0].per_mille <= def.scaling[1].per_mille) {
			return false;
		}
		for (const AttrScale& scale : def.scaling) {
			if (static_cast<std::size_t>(scale.attr) >= static_cast<std::size_t>(Attr::Count)) {
				return false;
			}
		}
		for (const AttrReq& req : def.requirements) {
			if (static_cast<std::size_t>(req.attr) >= static_cast<std::size_t>(Attr::Count)) {
				return false;
			}
			if (req.min_value > 100) {
				return false;
			}
		}
		// T1 武器是开局保底装备，不能有属性门槛。
		if (def.tier == 1 && (def.requirements[0].min_value != 0 || def.requirements[1].min_value != 0)) {
			return false;
		}
		for (const Skill skill : def.skills) {
			if (static_cast<std::size_t>(skill) >= SKILL_COUNT) {
				return false;
			}
		}
		if (static_cast<std::size_t>(def.element) >= static_cast<std::size_t>(Element::Count)) {
			return false;
		}
		// 夺能来源约定：异兽器必须有合法 Species，工艺武器必须用 LuShu 占位且标记为 false。
		if (def.beast_origin) {
			if (static_cast<std::size_t>(def.origin) >= static_cast<std::size_t>(Species::Count)) {
				return false;
			}
		} else if (def.origin != Species::LuShu) {
			return false;
		}
		if (def.name.empty() || def.note.empty()) {
			return false;
		}
	}
	// 每个武器类别至少 2 件，保证换装换定位始终有选择。
	for (const std::size_t count : per_category) {
		if (count < 2) {
			return false;
		}
	}
	return true;
}

static_assert(validate_weapon_defs());

} // namespace core::data
