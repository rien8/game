#pragma once

// Phase 2 战棋战技表（无职业 + 武器决定定位）。
//
// 设计依据：doc/code_artifact.md 第五章「无职业战棋战斗系统」、§5.2 四大定位与
// 元素地形连锁；doc/chieftain/chieftain_plan.md §2.3「无职业 + 武器决定定位」。
//
// 分组约定（与 CombatRole 对应，武器决定角色能拿到哪些战技）：
//   * 御盾卫 Tank        —— 举盾 / 嘲讽 / 盾击 / 架势反击 / 援护；
//   * 破阵卒 Melee       —— 长柄穿刺 / 横扫 / 双持背刺 / 破甲 / 重兵大招；
//   * 穿云矢 Ranged      —— 精准射击 / 齐射 / 箭雨 / 穿透弩矢 / 投矛；
//   * 祝融巫·玄冥祭 Mage —— 火 / 水 / 雷 / 木 / 土术 + 治疗 / 增益 / 减益 / 地面状态；
//   * 神兵绝技           —— 武器专属或小范围共享的兽魂战技。
//
// 元素地形连锁（design doc §5.2）：
//   水（唤雨术 / 甘霖术 → soaks_ground）+ 雷（落雷咒）= 感电麻痹；
//   火（燎原火鸦 / 熔岩喷涌 → ignites_ground）      = 烈焰焚原；
//   毒（瘴毒术 → poisons_ground）                    = 持续毒雾。
//
// 本头文件只含 constexpr 数据与编译期校验，不含任何运行时逻辑。

#include "data/defs_common.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core::data {

// 战技编号。数值从 0 连续编号，Count 必须写在最后；WEAPON_DEFS 通过它引用战技。
enum class Skill : uint8_t {
	// --- 通用 ---
	BasicStrike = 0, // 普攻（所有武器共用）

	// --- 御盾卫 Tank 代表战技（盾击 / 嘲讽 / 架势反击 / 援护）---
	ShieldWall = 1,     // 举盾壁垒
	Taunt = 2,          // 嘲讽战吼
	ShieldBash = 3,     // 盾击震荡
	ShellRebound = 4,   // 缩壳反震
	CoverAlly = 5,      // 援护
	CounterStance = 6,  // 架势反击

	// --- 破阵卒 Melee 代表战技（长柄穿刺 / 横扫 / 双持背刺 / 破甲）---
	GaleThrust = 7,     // 裂风突刺
	SweepingCleave = 8, // 横扫千军
	MountainCleave = 9, // 断岳斩
	Backstab = 10,      // 背刺暴击
	ArmorBreak = 11,    // 破甲一击
	ThunderCharge = 12, // 雷鼓冲锋
	FiveTailFrenzy = 13, // 五尾狂袭
	BoneSplit = 14,     // 碎骨劈

	// --- 穿云矢 Ranged 代表战技（精准射击 / 齐射 / 箭雨 / 穿透弩矢 / 投矛）---
	PreciseShot = 15,  // 精准射击
	Volley = 16,       // 齐射
	ArrowRain = 17,    // 箭雨覆盖
	PiercingBolt = 18, // 穿透弩矢
	HawkeyeSnipe = 19, // 鹰眼狙杀
	PoisonJavelin = 20, // 淬毒投矛
	SoulPierce = 21,   // 镇魂贯日
	RepeaterBolt = 22, // 连珠疾射

	// --- 祝融巫·玄冥祭 Mage & Support 代表战技 ---
	RainCall = 23,      // 唤雨术（造积水）
	ThunderFell = 24,   // 落雷咒（积水连锁感电）
	FireCrow = 25,      // 燎原火鸦（焚原）
	SkyFire = 26,       // 天火术
	SpringGrowth = 27,  // 春生术（木系群体增益）
	StoneArmor = 28,    // 岩甲术（土系减伤增益）
	WeaknessCurve = 29, // 弱化诅咒（减益）
	SweetRain = 30,     // 甘霖术（造积水 + 治疗）

	// --- 神兵绝技（武器专属或小范围共享）---
	TidalSweep = 31,   // 怒涛横扫
	GaleRend = 32,     // 狂风裂空
	RamQuake = 33,     // 盘羊震地
	TerrorRoar = 34,   // 碎岩恐吼
	ThunderDrum = 35,  // 雷鼓天罚
	LavaSurge = 36,    // 熔岩喷涌
	DevourShield = 37, // 吞灵护盾
	EarthBurst = 38,   // 地突
	FangFlurry = 39,   // 獠牙连刺
	PoisonFeather = 40, // 毒羽破甲
	NineHeadBite = 41, // 九首噬魂
	PoisonMist = 42,   // 瘴毒术（毒雾）
	BannerDrum = 43,   // 赤尾鼓舞
	FoxFireCharm = 44, // 狐火迷魂
	SunMoonCycle = 45, // 日月轮回
	SoulCalm = 46,     // 清心咒
	FrostSpike = 47,   // 寒冰锥

	Count = 48,
};

inline constexpr std::size_t SKILL_COUNT = static_cast<std::size_t>(Skill::Count);

struct SkillDef {
	Skill id{};
	uint8_t ap_cost{};        // 行动力消耗 1..4
	uint8_t cooldown{};       // 冷却回合数 0..5（按自身回合计）
	uint8_t range_min{};      // 最小射程 1..7
	uint8_t range_max{};      // 最大射程，>= range_min 且 <= 12
	uint16_t power{};         // 基础威力 0..300（0 = 纯功能型）
	Element element{};
	uint8_t aoe_radius{};     // 0 = 单体，1..3 格半径
	uint16_t stance_damage{}; // 对架势条的伤害 0..120
	bool ignites_ground{};    // 点燃地面（草/油 + 火 = 烈焰焚原）
	bool soaks_ground{};      // 制造积水（水 + 雷 = 感电麻痹）
	bool poisons_ground{};    // 留下毒雾
	std::string_view name{};        // 中文战技名
	std::string_view description{}; // 一句话效果说明
};

inline constexpr std::array<SkillDef, SKILL_COUNT> SKILL_DEFS = {{
	{
		.id = Skill::BasicStrike, .ap_cost = 1, .cooldown = 0, .range_min = 1, .range_max = 1,
		.power = 40, .element = Element::None, .aoe_radius = 0, .stance_damage = 15,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "普攻", .description = "通用近身攻击，无冷却，任何武器都可使用。",
	},
	{
		.id = Skill::ShieldWall, .ap_cost = 2, .cooldown = 1, .range_min = 1, .range_max = 1,
		.power = 0, .element = Element::None, .aoe_radius = 0, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "举盾壁垒", .description = "进入防御姿态：正面物理减伤60%，并为身后1格友军分担远程箭矢与范围吐息伤害。",
	},
	{
		.id = Skill::Taunt, .ap_cost = 1, .cooldown = 2, .range_min = 1, .range_max = 2,
		.power = 0, .element = Element::None, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "嘲讽战吼", .description = "强制吸引半径2格内低智凶兽的仇恨，使其下回合优先攻击自己。",
	},
	{
		.id = Skill::ShieldBash, .ap_cost = 2, .cooldown = 1, .range_min = 1, .range_max = 1,
		.power = 50, .element = Element::None, .aoe_radius = 0, .stance_damage = 80,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "盾击震荡", .description = "用重盾猛击目标，大量削减架势条；击破架势则直接眩晕并打断蓄力。",
	},
	{
		.id = Skill::ShellRebound, .ap_cost = 1, .cooldown = 2, .range_min = 1, .range_max = 1,
		.power = 30, .element = Element::None, .aoe_radius = 0, .stance_damage = 20,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "缩壳反震", .description = "缩入龟壳物理减伤80%，并把部分近战伤害反弹给攻击者。",
	},
	{
		.id = Skill::CoverAlly, .ap_cost = 2, .cooldown = 1, .range_min = 1, .range_max = 2,
		.power = 0, .element = Element::None, .aoe_radius = 0, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "援护", .description = "替相邻友军承担一次攻击，其间自身获得额外减伤。",
	},
	{
		.id = Skill::CounterStance, .ap_cost = 1, .cooldown = 2, .range_min = 1, .range_max = 1,
		.power = 60, .element = Element::None, .aoe_radius = 0, .stance_damage = 40,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "架势反击", .description = "举盾迎击，受击后立即以盾牌回敬一次反击。",
	},
	{
		.id = Skill::GaleThrust, .ap_cost = 1, .cooldown = 1, .range_min = 2, .range_max = 3,
		.power = 75, .element = Element::None, .aoe_radius = 0, .stance_damage = 20,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "裂风突刺", .description = "穿透直线2格上的敌人，无视目标30%护甲。",
	},
	{
		.id = Skill::SweepingCleave, .ap_cost = 2, .cooldown = 1, .range_min = 1, .range_max = 1,
		.power = 90, .element = Element::None, .aoe_radius = 1, .stance_damage = 40,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "横扫千军", .description = "对身前扇形区域造成一次横扫伤害。",
	},
	{
		.id = Skill::MountainCleave, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 1,
		.power = 160, .element = Element::None, .aoe_radius = 0, .stance_damage = 60,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "断岳斩", .description = "蓄力猛劈，对大型妖兽的躯体部位造成巨额破坏伤害。",
	},
	{
		.id = Skill::Backstab, .ap_cost = 1, .cooldown = 2, .range_min = 1, .range_max = 1,
		.power = 100, .element = Element::None, .aoe_radius = 0, .stance_damage = 20,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "背刺暴击", .description = "绕至目标背后发动，伤害提升至2倍并附加流血。",
	},
	{
		.id = Skill::ArmorBreak, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 2,
		.power = 80, .element = Element::None, .aoe_radius = 0, .stance_damage = 30,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "破甲一击", .description = "击碎目标护甲，使其防御降低2回合。",
	},
	{
		.id = Skill::ThunderCharge, .ap_cost = 2, .cooldown = 3, .range_min = 2, .range_max = 4,
		.power = 90, .element = Element::Thunder, .aoe_radius = 0, .stance_damage = 30,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "雷鼓冲锋", .description = "沿直线突进4格，击晕路径上首名敌人。",
	},
	{
		.id = Skill::FiveTailFrenzy, .ap_cost = 3, .cooldown = 3, .range_min = 1, .range_max = 1,
		.power = 180, .element = Element::None, .aoe_radius = 0, .stance_damage = 50,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "五尾狂袭", .description = "五尾连续撕裂五段，每段独立叠加流血层数。",
	},
	{
		.id = Skill::BoneSplit, .ap_cost = 1, .cooldown = 1, .range_min = 1, .range_max = 1,
		.power = 70, .element = Element::None, .aoe_radius = 0, .stance_damage = 70,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "碎骨劈", .description = "钝器重砸，对目标架势条造成额外伤害。",
	},
	{
		.id = Skill::PreciseShot, .ap_cost = 1, .cooldown = 1, .range_min = 3, .range_max = 7,
		.power = 80, .element = Element::None, .aoe_radius = 0, .stance_damage = 15,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "精准射击", .description = "瞄准要害的一箭，命中率显著提升。",
	},
	{
		.id = Skill::Volley, .ap_cost = 2, .cooldown = 2, .range_min = 3, .range_max = 7,
		.power = 95, .element = Element::None, .aoe_radius = 1, .stance_damage = 20,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "齐射", .description = "向半径1格区域倾泻一轮齐射。",
	},
	{
		.id = Skill::ArrowRain, .ap_cost = 2, .cooldown = 1, .range_min = 4, .range_max = 8,
		.power = 70, .element = Element::None, .aoe_radius = 2, .stance_damage = 20,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "箭雨覆盖", .description = "对半径2格区域倾泻箭雨，清理成群的低血量兽潮杂兵。",
	},
	{
		.id = Skill::PiercingBolt, .ap_cost = 1, .cooldown = 1, .range_min = 2, .range_max = 5,
		.power = 85, .element = Element::None, .aoe_radius = 0, .stance_damage = 25,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "穿透弩矢", .description = "弩矢贯穿直线上首个目标，并无视其部分护甲。",
	},
	{
		.id = Skill::HawkeyeSnipe, .ap_cost = 2, .cooldown = 2, .range_min = 6, .range_max = 8,
		.power = 140, .element = Element::None, .aoe_radius = 0, .stance_damage = 25,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "鹰眼狙杀", .description = "超远距离精准点射，必中且优先命中妖兽弱点部位。",
	},
	{
		.id = Skill::PoisonJavelin, .ap_cost = 1, .cooldown = 1, .range_min = 2, .range_max = 5,
		.power = 60, .element = Element::Poison, .aoe_radius = 0, .stance_damage = 15,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "淬毒投矛", .description = "投出淬毒矛，附加剧毒并抑制目标治疗效果。",
	},
	{
		.id = Skill::SoulPierce, .ap_cost = 3, .cooldown = 3, .range_min = 4, .range_max = 8,
		.power = 220, .element = Element::None, .aoe_radius = 0, .stance_damage = 40,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "镇魂贯日", .description = "超重型强弓一箭贯穿整条直线上的敌人。",
	},
	{
		.id = Skill::RepeaterBolt, .ap_cost = 1, .cooldown = 1, .range_min = 2, .range_max = 4,
		.power = 60, .element = Element::None, .aoe_radius = 0, .stance_damage = 10,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "连珠疾射", .description = "机关连弩三连速射，冷却极短。",
	},
	{
		.id = Skill::RainCall, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 7,
		.power = 0, .element = Element::Water, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = true, .poisons_ground = false,
		.name = "唤雨术", .description = "唤来暴雨，在大范围内制造积水地形。",
	},
	{
		.id = Skill::ThunderFell, .ap_cost = 2, .cooldown = 1, .range_min = 1, .range_max = 7,
		.power = 120, .element = Element::Thunder, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "落雷咒", .description = "召落天雷；命中积水地形时向周围连锁感电并麻痹1回合。",
	},
	{
		.id = Skill::FireCrow, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 7,
		.power = 110, .element = Element::Fire, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = true, .soaks_ground = false, .poisons_ground = false,
		.name = "燎原火鸦", .description = "放出三只火鸦追踪敌人并点燃地块，形成持续燃烧的火墙。",
	},
	{
		.id = Skill::SkyFire, .ap_cost = 3, .cooldown = 3, .range_min = 1, .range_max = 7,
		.power = 190, .element = Element::Fire, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "天火术", .description = "引天火焚烧大范围区域，火海持续2回合。",
	},
	{
		.id = Skill::SpringGrowth, .ap_cost = 1, .cooldown = 2, .range_min = 1, .range_max = 6,
		.power = 0, .element = Element::Wood, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "春生术", .description = "木灵滋长，为范围内友军回复生命并提升攻击。",
	},
	{
		.id = Skill::StoneArmor, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 5,
		.power = 0, .element = Element::Earth, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "岩甲术", .description = "以岩甲护住友军，提升其物理防御与架势上限。",
	},
	{
		.id = Skill::WeaknessCurve, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 6,
		.power = 40, .element = Element::Poison, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "弱化诅咒", .description = "削弱范围内敌人的攻击与命中，持续2回合。",
	},
	{
		.id = Skill::SweetRain, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 7,
		.power = 0, .element = Element::Water, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = true, .poisons_ground = false,
		.name = "甘霖术", .description = "召落甘霖，制造积水地形并微幅回复友军生命。",
	},
	{
		.id = Skill::TidalSweep, .ap_cost = 2, .cooldown = 3, .range_min = 1, .range_max = 1,
		.power = 110, .element = Element::Water, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "怒涛横扫", .description = "掀起怒涛横扫四周，把敌人击退至水域。",
	},
	{
		.id = Skill::GaleRend, .ap_cost = 3, .cooldown = 3, .range_min = 1, .range_max = 2,
		.power = 230, .element = Element::None, .aoe_radius = 0, .stance_damage = 40,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "狂风裂空", .description = "风刃穿透直线上的敌人，并可瞬移突袭后排。",
	},
	{
		.id = Skill::RamQuake, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 1,
		.power = 140, .element = Element::Earth, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "盘羊震地", .description = "以巨锤砸地，高概率击退周围敌人。",
	},
	{
		.id = Skill::TerrorRoar, .ap_cost = 2, .cooldown = 3, .range_min = 1, .range_max = 3,
		.power = 120, .element = Element::None, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "碎岩恐吼", .description = "咆哮震碎护甲并施加恐慌，降低敌方命中。",
	},
	{
		.id = Skill::ThunderDrum, .ap_cost = 3, .cooldown = 3, .range_min = 1, .range_max = 2,
		.power = 240, .element = Element::Thunder, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "雷鼓天罚", .description = "每次挥击引动一道天雷，劈击目标周围2格。",
	},
	{
		.id = Skill::LavaSurge, .ap_cost = 3, .cooldown = 3, .range_min = 1, .range_max = 2,
		.power = 230, .element = Element::Fire, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = true, .soaks_ground = false, .poisons_ground = false,
		.name = "熔岩喷涌", .description = "挥砍时喷射扇形岩浆浪潮，点燃所过地块。",
	},
	{
		.id = Skill::DevourShield, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 1,
		.power = 0, .element = Element::None, .aoe_radius = 0, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "吞灵护盾", .description = "吞噬袭来的远程法术，转化为自身护盾。",
	},
	{
		.id = Skill::EarthBurst, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 3,
		.power = 100, .element = Element::Earth, .aoe_radius = 0, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "地突", .description = "遁地瞬移至3格内敌人背后，破土击飞目标。",
	},
	{
		.id = Skill::FangFlurry, .ap_cost = 2, .cooldown = 1, .range_min = 1, .range_max = 1,
		.power = 90, .element = Element::None, .aoe_radius = 0, .stance_damage = 30,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "獠牙连刺", .description = "双持獠牙连续突刺三次，每次附加流血。",
	},
	{
		.id = Skill::PoisonFeather, .ap_cost = 2, .cooldown = 2, .range_min = 3, .range_max = 7,
		.power = 120, .element = Element::Poison, .aoe_radius = 0, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "毒羽破甲", .description = "射出的箭矢附带破甲与剧毒双重效果。",
	},
	{
		.id = Skill::NineHeadBite, .ap_cost = 3, .cooldown = 3, .range_min = 2, .range_max = 6,
		.power = 200, .element = Element::Poison, .aoe_radius = 1, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "九首噬魂", .description = "九首齐噬，对范围内敌人附加剧毒并吞噬其气血。",
	},
	{
		.id = Skill::PoisonMist, .ap_cost = 2, .cooldown = 2, .range_min = 1, .range_max = 6,
		.power = 50, .element = Element::Poison, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = true,
		.name = "瘴毒术", .description = "散布瘴毒，在地面留下持续数回合的毒雾。",
	},
	{
		.id = Skill::BannerDrum, .ap_cost = 1, .cooldown = 2, .range_min = 1, .range_max = 4,
		.power = 0, .element = Element::None, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "赤尾鼓舞", .description = "击鼓为周围友军回复生命与士气。",
	},
	{
		.id = Skill::FoxFireCharm, .ap_cost = 3, .cooldown = 3, .range_min = 1, .range_max = 6,
		.power = 0, .element = Element::Fire, .aoe_radius = 0, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "狐火迷魂", .description = "以狐火魅惑一名敌方精英，使其为我方作战2回合。",
	},
	{
		.id = Skill::SunMoonCycle, .ap_cost = 3, .cooldown = 3, .range_min = 1, .range_max = 6,
		.power = 0, .element = Element::None, .aoe_radius = 0, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "日月轮回", .description = "重置一名友军的全部行动点与技能冷却。",
	},
	{
		.id = Skill::SoulCalm, .ap_cost = 2, .cooldown = 3, .range_min = 1, .range_max = 6,
		.power = 0, .element = Element::None, .aoe_radius = 2, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "清心咒", .description = "驱散精神控制、中毒与浊煞等负面状态。",
	},
	{
		.id = Skill::FrostSpike, .ap_cost = 1, .cooldown = 1, .range_min = 1, .range_max = 6,
		.power = 90, .element = Element::Water, .aoe_radius = 0, .stance_damage = 0,
		.ignites_ground = false, .soaks_ground = false, .poisons_ground = false,
		.name = "寒冰锥", .description = "凝出冰锥穿刺目标，并降低其移动力。",
	},
}};

// Skill 必须是合法枚举值（< Skill::Count），表内顺序已由 validate_skill_defs() 锁定。
[[nodiscard]] constexpr const SkillDef& skill_def(Skill skill) noexcept {
	return SKILL_DEFS[static_cast<std::size_t>(skill)];
}

[[nodiscard]] consteval bool validate_skill_defs() noexcept {
	if (SKILL_DEFS.size() != SKILL_COUNT) {
		return false;
	}
	bool has_soak = false;
	bool has_ignite = false;
	bool has_poison_ground = false;
	bool has_wood = false;
	bool has_thunder = false;
	for (std::size_t i = 0; i < SKILL_DEFS.size(); ++i) {
		const SkillDef& def = SKILL_DEFS[i];
		if (static_cast<std::size_t>(def.id) != i) {
			return false;
		}
		if (def.ap_cost < 1 || def.ap_cost > 4) {
			return false;
		}
		if (def.cooldown > 5) {
			return false;
		}
		if (def.range_min < 1 || def.range_min > 7) {
			return false;
		}
		if (def.range_max < def.range_min || def.range_max > 12) {
			return false;
		}
		if (def.power > 300) {
			return false;
		}
		if (static_cast<std::size_t>(def.element) >= static_cast<std::size_t>(Element::Count)) {
			return false;
		}
		if (def.aoe_radius > 3) {
			return false;
		}
		if (def.stance_damage > 120) {
			return false;
		}
		if (def.name.empty() || def.description.empty()) {
			return false;
		}
		has_soak = has_soak || def.soaks_ground;
		has_ignite = has_ignite || def.ignites_ground;
		has_poison_ground = has_poison_ground || def.poisons_ground;
		has_wood = has_wood || def.element == Element::Wood;
		has_thunder = has_thunder || def.element == Element::Thunder;
	}
	// 普攻是最廉价的通用招式：1 AP、无冷却、威力 40。
	const SkillDef& basic = skill_def(Skill::BasicStrike);
	if (basic.ap_cost != 1 || basic.cooldown != 0 || basic.power != 40) {
		return false;
	}
	// 元素连锁（design doc §5.2）必须有水 / 火 / 毒三种地面状态，以及木系增益与雷系术法。
	return has_soak && has_ignite && has_poison_ground && has_wood && has_thunder;
}

static_assert(validate_skill_defs());

} // namespace core::data
