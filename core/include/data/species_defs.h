#pragma once

// 《山海经》24 异兽静态图鉴 (plan §2.5 / doc/code_artifact.md 第六章).
//
// 本表是 Phase 1 生态层与 Phase 2 战棋层共用的唯一数据源：
//   - 生态层：habitat_mask / max_population / aggression / lifespan_years
//   - 战棋层：body_size / base_str..base_spi / signature（部位表在 tactics 模块，
//     不放进本数据层）
//   - 天罚进化：evolve_threshold（语义随物种不同，见 evolve_note）+ evolve_note
//   - 掉落交接：primary_loot / loot_amount；完整权重表在 data/loot_defs.h
//
// habitat_mask 必须覆盖 data/domain_defs.h 各域 fauna 列表出现的所有域（跨表一致性由
// tests/unit/test_data_integrity.cpp 的 domain_fauna_species_actually_live_there 检查）；
// 两侧都以计划表 §2.5 的"栖息域"列为准，改 fauna 列表时需同步本表 habitat_mask。
//
// 数值是 P1.1 的初始平衡值（祥/凶/妖王/灾厄四档都收紧在分阶区间内），P1.9 调参
// 只改本表数值、不改结构；validate_species_defs() 守住枚举一一对应与区间合法。

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "data/defs_common.h"

namespace core::data {

// 异兽图鉴条目。字段顺序即指定初始化器顺序，禁止插队。
struct SpeciesDef {
	Species id{};
	BeastTier tier{};
	uint8_t body_size{};          // 战棋占格：祥/凶 = 1，妖王 = 3/4/7，灾厄 = 7
	uint8_t habitat_mask{};       // bit_of(index_of(Domain::X)) 的按位或，见 habitat_bit()
	uint8_t base_str{};           // 六维基础值 0..100（异兽只用 力/体/敏/神）
	uint8_t base_con{};
	uint8_t base_agi{};
	uint8_t base_spi{};
	uint16_t max_population{};    // 同域生态层同时存在上限
	uint16_t lifespan_years{};
	uint8_t aggression{};         // 0..100，主动攻击附近人类聚落/个体的倾向
	uint16_t evolve_threshold{};  // 天罚/进化阈值：累计击杀数或 evolve_note 约定的行为次数
	LootKind primary_loot{};      // 主掉落部位，完整权重表见 loot_defs.h
	uint8_t loot_amount{};        // 主掉落数量上限 1..5
	std::string_view name{};         // 中文名
	std::string_view habitat_text{}; // 栖息域描述（与 habitat_mask 对应）
	std::string_view signature{};    // 战棋/生态特性一句话
	std::string_view evolve_note{};  // 天罚进化条件与获得的新能力
	std::string_view loot_note{};    // 战斗夺能/掉落（血脉/器物/图腾）
};

// habitat_mask 由单域位拼成，故该辅助函数必须定义在表之前。
[[nodiscard]] constexpr uint8_t habitat_bit(Domain domain) noexcept {
	return domain < Domain::Count ? static_cast<uint8_t>(bit_of(index_of(domain))) : uint8_t{0};
}

inline constexpr std::array<SpeciesDef, static_cast<std::size_t>(Species::Count)> SPECIES_DEFS = {{
	// 1 鹿蜀 · 祥兽
	{
		.id = Species::LuShu,
		.tier = BeastTier::Auspicious,
		.body_size = 1,
		.habitat_mask = static_cast<uint8_t>(habitat_bit(Domain::FertilePlains) | habitat_bit(Domain::SpiritVein)),
		.base_str = 32,
		.base_con = 36,
		.base_agi = 44,
		.base_spi = 42,
		.max_population = 70,
		.lifespan_years = 120,
		.aggression = 3,
		.evolve_threshold = 60,
		.primary_loot = LootKind::Blood,
		.loot_amount = 2,
		.name = "鹿蜀",
		.habitat_text = "平原/灵脉",
		.signature = "逃窜，净化 2 格煞气",
		.evolve_note = "栖聚灵点 60 天 → 【谣音】群体回复",
		.loot_note = "血【鹿蜀行】移+1；赤尾鼓；可驯化",
	},
	// 2 羬羊 · 祥兽
	{
		.id = Species::QianYang,
		.tier = BeastTier::Auspicious,
		.body_size = 1,
		.habitat_mask = habitat_bit(Domain::VerdantForest),
		.base_str = 40,
		.base_con = 45,
		.base_agi = 33,
		.base_spi = 31,
		.max_population = 85,
		.lifespan_years = 90,
		.aggression = 6,
		.evolve_threshold = 8,
		.primary_loot = LootKind::Blood,
		.loot_amount = 2,
		.name = "羬羊",
		.habitat_text = "山林",
		.signature = "群体冲撞",
		.evolve_note = "群规模 ≥8 → 【领角】冲撞眩晕",
		.loot_note = "血【厚脂御寒】；羬羊脂膏；盘羊重锤",
	},
	// 3 麮 · 祥兽
	{
		.id = Species::Qu,
		.tier = BeastTier::Auspicious,
		.body_size = 1,
		.habitat_mask = static_cast<uint8_t>(habitat_bit(Domain::VerdantForest) | habitat_bit(Domain::BlightWaste)),
		.base_str = 34,
		.base_con = 38,
		.base_agi = 42,
		.base_spi = 40,
		.max_population = 55,
		.lifespan_years = 80,
		.aggression = 4,
		.evolve_threshold = 20,
		.primary_loot = LootKind::Horn,
		.loot_amount = 2,
		.name = "麮",
		.habitat_text = "山林/瘴缘",
		.signature = "免毒、驱瘴",
		.evolve_note = "食毒草累计 → 【辟毒灵角】光环",
		.loot_note = "血【百毒不侵】；四角避毒冠",
	},
	// 4 狡 · 祥兽
	{
		.id = Species::Jiao,
		.tier = BeastTier::Auspicious,
		.body_size = 1,
		.habitat_mask = static_cast<uint8_t>(habitat_bit(Domain::FertilePlains) | habitat_bit(Domain::VerdantForest)),
		.base_str = 31,
		.base_con = 33,
		.base_agi = 45,
		.base_spi = 39,
		.max_population = 75,
		.lifespan_years = 60,
		.aggression = 5,
		.evolve_threshold = 15,
		.primary_loot = LootKind::Sinew,
		.loot_amount = 2,
		.name = "狡",
		.habitat_text = "平原/林缘",
		.signature = "高闪避、无视 ZOC",
		.evolve_note = "收集灵矿 → 【瑞兆】丰收光环",
		.loot_note = "血【狡兔三窟】；豹文短靴",
	},
	// 5 旋龟 · 祥兽
	{
		.id = Species::XuanGui,
		.tier = BeastTier::Auspicious,
		.body_size = 1,
		.habitat_mask = habitat_bit(Domain::GreatMarsh),
		.base_str = 33,
		.base_con = 45,
		.base_agi = 30,
		.base_spi = 38,
		.max_population = 45,
		.lifespan_years = 300,
		.aggression = 2,
		.evolve_threshold = 300,
		.primary_loot = LootKind::Scale,
		.loot_amount = 2,
		.name = "旋龟",
		.habitat_text = "大泽",
		.signature = "缩壳减伤 80%",
		.evolve_note = "寿 300 年 → 【判木音】震慑",
		.loot_note = "血【玄甲肌】；旋龟圆盾",
	},
	// 6 夫诸 · 祥兽
	{
		.id = Species::FuZhu,
		.tier = BeastTier::Auspicious,
		.body_size = 1,
		.habitat_mask = static_cast<uint8_t>(habitat_bit(Domain::GreatMarsh) | habitat_bit(Domain::SpiritVein)),
		.base_str = 35,
		.base_con = 37,
		.base_agi = 41,
		.base_spi = 45,
		.max_population = 50,
		.lifespan_years = 200,
		.aggression = 2,
		.evolve_threshold = 30,
		.primary_loot = LootKind::Horn,
		.loot_amount = 2,
		.name = "夫诸",
		.habitat_text = "大泽/灵泉",
		.signature = "召雨制造积水",
		.evolve_note = "聚灵中渡劫 → 【大水】积水范围扩大",
		.loot_note = "血【水灵亲和】；四角唤雨杖",
	},
	// 7 狰 · 凶兽
	{
		.id = Species::Zheng,
		.tier = BeastTier::Fierce,
		.body_size = 1,
		.habitat_mask = static_cast<uint8_t>(habitat_bit(Domain::VerdantForest) | habitat_bit(Domain::BlightWaste)),
		.base_str = 58,
		.base_con = 52,
		.base_agi = 62,
		.base_spi = 50,
		.max_population = 18,
		.lifespan_years = 120,
		.aggression = 62,
		.evolve_threshold = 12,
		.primary_loot = LootKind::Bone,
		.loot_amount = 3,
		.name = "狰",
		.habitat_text = "山林/赤水",
		.signature = "林中隐身、五尾多段",
		.evolve_note = "击杀 ≥12 → 【五尾狂袭】",
		.loot_note = "血【五尾狂袭】；赤豹五尾鞭",
	},
	// 8 蛊雕 · 凶兽
	{
		.id = Species::GuDiao,
		.tier = BeastTier::Fierce,
		.body_size = 1,
		.habitat_mask = static_cast<uint8_t>(habitat_bit(Domain::VerdantForest) | habitat_bit(Domain::GreatMarsh)),
		.base_str = 55,
		.base_con = 48,
		.base_agi = 60,
		.base_spi = 56,
		.max_population = 20,
		.lifespan_years = 100,
		.aggression = 70,
		.evolve_threshold = 5,
		.primary_loot = LootKind::Feather,
		.loot_amount = 3,
		.name = "蛊雕",
		.habitat_text = "山林/毒泽",
		.signature = "飞行俯冲、拟音诱敌",
		.evolve_note = "食人 ≥5 → 【婴啼惑心】范围恐惧",
		.loot_note = "血【拟音猎手】；蛊雕骨弓",
	},
	// 9 驳 · 凶兽
	{
		.id = Species::Bo,
		.tier = BeastTier::Fierce,
		.body_size = 1,
		.habitat_mask = habitat_bit(Domain::FertilePlains),
		.base_str = 61,
		.base_con = 57,
		.base_agi = 59,
		.base_spi = 47,
		.max_population = 15,
		.lifespan_years = 140,
		.aggression = 58,
		.evolve_threshold = 6,
		.primary_loot = LootKind::Horn,
		.loot_amount = 3,
		.name = "驳",
		.habitat_text = "平原/丘陵",
		.signature = "冲锋距离越远伤害越高",
		.evolve_note = "猎杀凶兽 ≥6 → 【雷鼓吼】",
		.loot_note = "血【食虎霸体】；独角破阵矛",
	},
	// 10 狸力 · 凶兽
	{
		.id = Species::LiLi,
		.tier = BeastTier::Fierce,
		.body_size = 1,
		.habitat_mask = habitat_bit(Domain::VerdantForest),
		.base_str = 60,
		.base_con = 56,
		.base_agi = 50,
		.base_spi = 46,
		.max_population = 16,
		.lifespan_years = 90,
		.aggression = 48,
		.evolve_threshold = 10,
		.primary_loot = LootKind::Bone,
		.loot_amount = 2,
		.name = "狸力",
		.habitat_text = "山林/矿区",
		.signature = "遁地、破土击飞",
		.evolve_note = "掘穿矿脉 → 【地突】",
		.loot_note = "血【穿山神力】；狸力掘地爪",
	},
	// 11 毕方 · 凶兽
	{
		.id = Species::BiFang,
		.tier = BeastTier::Fierce,
		.body_size = 1,
		.habitat_mask = habitat_bit(Domain::BlightWaste),
		.base_str = 49,
		.base_con = 47,
		.base_agi = 62,
		.base_spi = 60,
		.max_population = 22,
		.lifespan_years = 160,
		.aggression = 65,
		.evolve_threshold = 3,
		.primary_loot = LootKind::Feather,
		.loot_amount = 3,
		.name = "毕方",
		.habitat_text = "荒原/火山",
		.signature = "飞行、点燃地面、畏水",
		.evolve_note = "引发野火 ≥3 → 【讹火】火海扩散",
		.loot_note = "血【御火真血】；毕方火羽扇",
	},
	// 12 胜遇 · 凶兽
	{
		.id = Species::ShengYu,
		.tier = BeastTier::Fierce,
		.body_size = 1,
		.habitat_mask = habitat_bit(Domain::GreatMarsh),
		.base_str = 52,
		.base_con = 50,
		.base_agi = 58,
		.base_spi = 54,
		.max_population = 24,
		.lifespan_years = 110,
		.aggression = 55,
		.evolve_threshold = 12,
		.primary_loot = LootKind::Feather,
		.loot_amount = 3,
		.name = "胜遇",
		.habitat_text = "大泽",
		.signature = "掀浪击退入水",
		.evolve_note = "雨季狩猎 → 【大水兆】",
		.loot_note = "血【掀涛之力】；赤翟长戟",
	},
	// 13 雍和 · 凶兽
	{
		.id = Species::YongHe,
		.tier = BeastTier::Fierce,
		.body_size = 1,
		.habitat_mask = habitat_bit(Domain::BlightWaste),
		.base_str = 62,
		.base_con = 60,
		.base_agi = 52,
		.base_spi = 48,
		.max_population = 14,
		.lifespan_years = 150,
		.aggression = 75,
		.evolve_threshold = 20,
		.primary_loot = LootKind::Bone,
		.loot_amount = 3,
		.name = "雍和",
		.habitat_text = "荒原裂谷",
		.signature = "恐惧咆哮降命中",
		.evolve_note = "屠聚落守卫 → 【大恐】全屏威压",
		.loot_note = "血【恐虐咆哮】；赤猿碎岩锤",
	},
	// 14 诸怀 · 凶兽
	{
		.id = Species::ZhuHuai,
		.tier = BeastTier::Fierce,
		.body_size = 1,
		.habitat_mask = habitat_bit(Domain::BlightWaste),
		.base_str = 62,
		.base_con = 62,
		.base_agi = 45,
		.base_spi = 45,
		.max_population = 12,
		.lifespan_years = 130,
		.aggression = 68,
		.evolve_threshold = 8,
		.primary_loot = LootKind::Horn,
		.loot_amount = 4,
		.name = "诸怀",
		.habitat_text = "荒原峡谷",
		.signature = "挑飞前排、高护甲",
		.evolve_note = "食人 ≥8 → 【雁鸣狂奔】",
		.loot_note = "血【蛮牛巨力】；诸怀四角重盾",
	},
	// 15 穷奇 · 妖王
	{
		.id = Species::QiongQi,
		.tier = BeastTier::YaoKing,
		.body_size = 3,
		.habitat_mask = static_cast<uint8_t>(habitat_bit(Domain::VerdantForest) | habitat_bit(Domain::BlightWaste)),
		.base_str = 80,
		.base_con = 74,
		.base_agi = 82,
		.base_spi = 70,
		.max_population = 2,
		.lifespan_years = 600,
		.aggression = 66,
		.evolve_threshold = 40,
		.primary_loot = LootKind::Core,
		.loot_amount = 4,
		.name = "穷奇",
		.habitat_text = "山林深处/高崖",
		.signature = "双翼/利爪/核心三部位；飞行切后排；二阶段狂风",
		.evolve_note = "任意凶兽高击杀+高龄进阶妖王 → 【狂风撕裂】",
		.loot_note = "圣血【穷奇弑神体】；裂风弑神戟；穷奇战旗",
	},
	// 16 九尾天狐 · 妖王
	{
		.id = Species::NineTailFox,
		.tier = BeastTier::YaoKing,
		.body_size = 3,
		.habitat_mask = habitat_bit(Domain::SpiritVein),
		.base_str = 70,
		.base_con = 68,
		.base_agi = 80,
		.base_spi = 82,
		.max_population = 1,
		.lifespan_years = 800,
		.aggression = 38,
		.evolve_threshold = 90,
		.primary_loot = LootKind::Core,
		.loot_amount = 4,
		.name = "九尾天狐",
		.habitat_text = "灵脉青丘",
		.signature = "狐火迷魂（魅惑反戈）",
		.evolve_note = "灵气吸纳达阈值 → 【九尾幻域】",
		.loot_note = "圣血【九尾天命脉】；九尾幻灵珠",
	},
	// 17 饕餮 · 妖王
	{
		.id = Species::TaoTie,
		.tier = BeastTier::YaoKing,
		.body_size = 7,
		.habitat_mask = habitat_bit(Domain::BlightWaste),
		.base_str = 82,
		.base_con = 82,
		.base_agi = 68,
		.base_spi = 76,
		.max_population = 1,
		.lifespan_years = 700,
		.aggression = 70,
		.evolve_threshold = 120,
		.primary_loot = LootKind::Core,
		.loot_amount = 5,
		.name = "饕餮",
		.habitat_text = "瘴渊深处",
		.signature = "吞噬领域转护盾，4 回合斩杀窗口",
		.evolve_note = "吞噬总量达阈值 → 【吞天】",
		.loot_note = "圣血【饕餮吞天胃】；饕餮巨口盾",
	},
	// 18 夔牛 · 妖王
	{
		.id = Species::KuiNiu,
		.tier = BeastTier::YaoKing,
		.body_size = 7,
		.habitat_mask = habitat_bit(Domain::GreatMarsh),
		.base_str = 78,
		.base_con = 80,
		.base_agi = 72,
		.base_spi = 78,
		.max_population = 1,
		.lifespan_years = 900,
		.aggression = 55,
		.evolve_threshold = 1,
		.primary_loot = LootKind::Core,
		.loot_amount = 5,
		.name = "夔牛",
		.habitat_text = "大泽核心",
		.signature = "雷暴领域、全图积水落雷",
		.evolve_note = "渡劫成功（自带雷属亲和）→ 【雷声如日月】",
		.loot_note = "圣血【雷神降世体】；夔牛雷鼓锤",
	},
	// 19 巴蛇 · 妖王
	{
		.id = Species::BaShe,
		.tier = BeastTier::YaoKing,
		.body_size = 4,
		.habitat_mask = static_cast<uint8_t>(habitat_bit(Domain::VerdantForest) | habitat_bit(Domain::GreatMarsh)),
		.base_str = 80,
		.base_con = 78,
		.base_agi = 70,
		.base_spi = 72,
		.max_population = 1,
		.lifespan_years = 900,
		.aggression = 60,
		.evolve_threshold = 30,
		.primary_loot = LootKind::Scale,
		.loot_amount = 5,
		.name = "巴蛇",
		.habitat_text = "深谷/巨沼",
		.signature = "死亡缠绕、高物抗",
		.evolve_note = "吞象级猎物 → 【三岁出骨】蜕皮",
		.loot_note = "圣血【不灭蛇蜕】；象骨镇魂弓",
	},
	// 20 祸斗 · 妖王
	{
		.id = Species::HuoDou,
		.tier = BeastTier::YaoKing,
		.body_size = 3,
		.habitat_mask = habitat_bit(Domain::BlightWaste),
		.base_str = 76,
		.base_con = 72,
		.base_agi = 78,
		.base_spi = 74,
		.max_population = 2,
		.lifespan_years = 500,
		.aggression = 64,
		.evolve_threshold = 80,
		.primary_loot = LootKind::Core,
		.loot_amount = 4,
		.name = "祸斗",
		.habitat_text = "火山焦土",
		.signature = "岩浆足迹、吞火强化",
		.evolve_note = "火焰地块累计 → 【厌火】",
		.loot_note = "圣血【焚世魔躯】；厌火熔岩剑",
	},
	// 21 相柳 · 灾厄（Phase 5+ 预留）
	{
		.id = Species::XiangLiu,
		.tier = BeastTier::Calamity,
		.body_size = 7,
		.habitat_mask = static_cast<uint8_t>(0x1F), // 量劫降临：五域皆可为战场
		.base_str = 92,
		.base_con = 90,
		.base_agi = 86,
		.base_spi = 88,
		.max_population = 1,
		.lifespan_years = 2500,
		.aggression = 95,
		.evolve_threshold = 1,
		.primary_loot = LootKind::Core,
		.loot_amount = 5,
		.name = "相柳",
		.habitat_text = "量劫 · 五域皆战场",
		.signature = "九首独立行动，同回合斩三首方止再生",
		.evolve_note = "量劫苏醒 → 九首齐动",
		.loot_note = "九首诛仙弩；九命不死身",
	},
	// 22 烛阴 · 灾厄（Phase 5+ 预留）
	{
		.id = Species::ZhuYin,
		.tier = BeastTier::Calamity,
		.body_size = 7,
		.habitat_mask = static_cast<uint8_t>(0x1F), // 量劫降临：五域皆可为战场
		.base_str = 88,
		.base_con = 90,
		.base_agi = 88,
		.base_spi = 95,
		.max_population = 1,
		.lifespan_years = 3000,
		.aggression = 88,
		.evolve_threshold = 1,
		.primary_loot = LootKind::Core,
		.loot_amount = 5,
		.name = "烛阴",
		.habitat_text = "量劫 · 五域皆战场",
		.signature = "昼夜切换，射程压制",
		.evolve_note = "量劫苏醒 → 昼夜轮转",
		.loot_note = "日月轮回镜",
	},
	// 23 计蒙 · 灾厄（Phase 5+ 预留）
	{
		.id = Species::JiMeng,
		.tier = BeastTier::Calamity,
		.body_size = 7,
		.habitat_mask = static_cast<uint8_t>(0x1F), // 量劫降临：五域皆可为战场
		.base_str = 90,
		.base_con = 92,
		.base_agi = 87,
		.base_spi = 93,
		.max_population = 1,
		.lifespan_years = 2600,
		.aggression = 92,
		.evolve_threshold = 1,
		.primary_loot = LootKind::Core,
		.loot_amount = 5,
		.name = "计蒙",
		.habitat_text = "量劫 · 五域皆战场",
		.signature = "水位上涨淹没",
		.evolve_note = "量劫苏醒 → 洪灾灭世",
		.loot_note = "龙首定海戟；四海龙神像",
	},
	// 24 蜚 · 灾厄（Phase 5+ 预留）
	{
		.id = Species::Fei,
		.tier = BeastTier::Calamity,
		.body_size = 7,
		.habitat_mask = static_cast<uint8_t>(0x1F), // 量劫降临：五域皆可为战场
		.base_str = 86,
		.base_con = 95,
		.base_agi = 85,
		.base_spi = 90,
		.max_population = 1,
		.lifespan_years = 1800,
		.aggression = 90,
		.evolve_threshold = 1,
		.primary_loot = LootKind::Core,
		.loot_amount = 5,
		.name = "蜚",
		.habitat_text = "量劫 · 五域皆战场",
		.signature = "大疫层数",
		.evolve_note = "量劫苏醒 → 大疫倾天",
		.loot_note = "神农百草鼎",
	},
}};

// 表长必须是 24，且与 Species 枚举档位数一一对应 (plan §2.5).
static_assert(SPECIES_DEFS.size() == static_cast<std::size_t>(Species::Count));
static_assert(SPECIES_DEFS.size() == 24u, "山海异兽图鉴必须正好 24 条 (plan §2.5)");

[[nodiscard]] constexpr const SpeciesDef& species_def(Species species) noexcept {
	return SPECIES_DEFS[index_of(species)];
}

[[nodiscard]] constexpr bool species_lives_in(Species species, Domain domain) noexcept {
	return (species_def(species).habitat_mask & habitat_bit(domain)) != 0;
}

[[nodiscard]] consteval bool validate_species_defs() noexcept {
	// 已知栖息域位全集：Domain 的 5 个域位。
	constexpr uint8_t known_domain_mask = static_cast<uint8_t>((uint32_t{1} << index_of(Domain::Count)) - 1u);

	for (std::size_t i = 0; i < SPECIES_DEFS.size(); ++i) {
		const SpeciesDef& def = SPECIES_DEFS[i];

		// 1) 下标 / id / 阶位分段必须与 defs_common.h 的 Species 枚举顺序一致：
		//    1-6 祥兽、7-14 凶兽、15-20 妖王、21-24 太古灾厄。
		if (def.id != static_cast<Species>(i)) {
			return false;
		}
		const bool auspicious_band = i < 6;
		const bool fierce_band = i >= 6 && i < 14;
		const bool yao_king_band = i >= 14 && i < 20;
		const bool calamity_band = i >= 20;
		if ((def.tier == BeastTier::Auspicious) != auspicious_band
			|| (def.tier == BeastTier::Fierce) != fierce_band
			|| (def.tier == BeastTier::YaoKing) != yao_king_band
			|| (def.tier == BeastTier::Calamity) != calamity_band) {
			return false;
		}

		// 2) 通用合法性：文本非空、数值上限、阈值/掉落量、栖息域位与主掉落枚举有效。
		if (def.name.empty() || def.habitat_text.empty() || def.signature.empty()
			|| def.evolve_note.empty() || def.loot_note.empty()) {
			return false;
		}
		if (def.base_str > 100 || def.base_con > 100 || def.base_agi > 100 || def.base_spi > 100
			|| def.aggression > 100 || def.evolve_threshold == 0
			|| def.loot_amount < 1 || def.loot_amount > 5) {
			return false;
		}
		if (def.habitat_mask == 0 || (def.habitat_mask | known_domain_mask) != known_domain_mask) {
			return false;
		}
		if (static_cast<uint8_t>(def.primary_loot) >= static_cast<uint8_t>(LootKind::Count)) {
			return false;
		}

		// 3) 分阶体型 / 六维 / 攻击性 / 种群上限 / 寿元区间（P1.1 初始平衡带）。
		switch (def.tier) {
			case BeastTier::Auspicious:
				if (def.body_size != 1
					|| def.base_str < 30 || def.base_str > 45
					|| def.base_con < 30 || def.base_con > 45
					|| def.base_agi < 30 || def.base_agi > 45
					|| def.base_spi < 30 || def.base_spi > 45
					|| def.aggression > 15
					|| def.max_population < 40 || def.max_population > 90
					|| def.lifespan_years < 40 || def.lifespan_years > 400) {
					return false;
				}
				break;
			case BeastTier::Fierce:
				if (def.body_size != 1
					|| def.base_str < 45 || def.base_str > 62
					|| def.base_con < 45 || def.base_con > 62
					|| def.base_agi < 45 || def.base_agi > 62
					|| def.base_spi < 45 || def.base_spi > 62
					|| def.aggression < 45 || def.aggression > 80
					|| def.max_population < 12 || def.max_population > 30
					|| def.lifespan_years < 60 || def.lifespan_years > 200) {
					return false;
				}
				break;
			case BeastTier::YaoKing:
				if ((def.body_size != 3 && def.body_size != 4 && def.body_size != 7)
					|| def.base_str < 68 || def.base_str > 82
					|| def.base_con < 68 || def.base_con > 82
					|| def.base_agi < 68 || def.base_agi > 82
					|| def.base_spi < 68 || def.base_spi > 82
					|| def.aggression < 35 || def.aggression > 70
					|| def.max_population < 1 || def.max_population > 3
					|| def.lifespan_years < 300 || def.lifespan_years > 900) {
					return false;
				}
				break;
			case BeastTier::Calamity:
				if (def.body_size != 7
					|| def.base_str < 85 || def.base_str > 95
					|| def.base_con < 85 || def.base_con > 95
					|| def.base_agi < 85 || def.base_agi > 95
					|| def.base_spi < 85 || def.base_spi > 95
					|| def.aggression < 85 || def.aggression > 100
					|| def.max_population != 1
					|| def.lifespan_years < 1000 || def.lifespan_years > 3000) {
					return false;
				}
				break;
			case BeastTier::Count:
				return false;
		}
	}
	return true;
}

static_assert(validate_species_defs());

} // namespace core::data
