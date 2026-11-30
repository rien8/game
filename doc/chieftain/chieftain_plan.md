# 《大荒天道》部落首领与战棋扩张版 — 总体规划 v1

> [!NOTE]
> 本方案基于仓库实际状况与 grill-me 对齐结果编写。设计细节以 [code_artifact.md](file:///e:/work/sandbox-sim/doc/code_artifact.md) 为基准，本次指令的硬性规则覆盖冲突项。

## 0. 环境核对与决策记录

| 项 | 实际情况 / 决策 |
| --- | --- |
| 操作系统 | Windows（pwsh） |
| 引擎 / 绑定 | Godot **4.7.2**；godot-cpp **4.5**（预编译静态库） |
| 工具链 | MSVC `/std:c++latest /Zc:__cplusplus /permissive- /utf-8`，`_HAS_EXCEPTIONS=0`；**SCons**（不引入 CMake） |
| 规范 | [AGENT.md](file:///e:/work/sandbox-sim/AGENT.md)：C++23、零异常、禁 pair/tuple 返回、`core/include|src/<module>` 物理隔离 |
| Q1 设计基准 | code_artifact.md 全案为基准；**血脉三槽育种 / 40 年量劫 / 四阶太古灾厄**列为 Phase 5+，不进 Phase 1-2 验收（数据结构预留字段） |
| Q2 目录 | 沿用 `core/include|src/<module>`，桥接仍在 `core/src/bind`（不新建顶层 `gdextension/`） |
| Q3 网格 | 大地图**方格**（默认 192×192，可选 128×128）；战棋**六边形**（轴坐标，从大地图局部采样生成） |
| Q4 时间 | 大地图 1 tick = 1 天，实时可暂停变速；进入战棋时**世界冻结**，结算后回写 |
| Q5 战斗触发 | 日常小接触→抽象结算；玩家相关战斗→弹窗选"亲自指挥 / 自动战斗（同一战棋核 AI vs AI）"；妖王 / 副本 Boss→强制战棋 |
| Q6 邻族 | 2~3 个 AI 邻族，关系三态（中立/友好/敌对）；Phase 1-2 只做资源竞争与联军围猎 |
| Q7 控制粒度 | 族人是独立 Utility AI 个体；首领下**聚落级政令**（劳力配比、建造、改良、科技、先遣队、点名精英编队） |
| Q8 开局规模 | 文档 **4 档**（3~5 / 12~15 / 30~35 / 50）+ **天命气运点**（默认 100） |
| Q9 五域布局 | 一张世界同时含五大域（宏观生态区→区内地形），玩家选域出生，AI 邻族分居他域 |
| Q10 配置 | C++ `constexpr` 配置表 + `static_assert` 引用完整性校验；CLI `key=value` 覆盖平衡参数；CSV 热调后置 |
| Q11 存量 | 新分支 `feat/chieftain`，**删除旧 `sandbox` 重写**；`map` 的 PCG/演化/噪声迁入新 `world` 模块改造（地块格式兼容水墨 Shader 与素材）；`game/` 脚本 Phase 4 重写 |
| Q12 行动顺序 | 个体先攻时间轴 CTB，每次轮到给固定 AP；妖王部位可有独立时间轴条目 |
| Q13/14 难度 | **安居 / 标准 / 洪荒**。前两档：战棋倒地=重伤休养，渡劫失败=道基受损（不死）；**仅洪荒**战棋与渡劫可永久死亡并掉"雷击舍利"。难度同时缩放异兽强度与资源产出。（衰老、饥荒等自然死亡各档均存在，否则无代际） |
| Q15 验收 | 首领机器人矩阵测试，**所有难度前 30 天存活率 100%**（详见 §5） |

---

## 1. 工程目录与模块划分

```text
sandbox-sim/                       (分支 feat/chieftain)
├── AGENT.md / SConstruct / scripts/          # 构建脚本沿用，SConstruct 改为按模块列表编译
├── doc/ docs/                                # 设计文档；新增 doc/chieftain/ 存本方案与平衡报告
├── assert/                                   # 原始美术素材（保留，Phase 4 由 scripts/*.py 导入 game/assets）
├── core/
│   ├── include/                              # 只放公开 .h
│   │   ├── base/      ids.h  rng.h  hex.h  grid.h  fixed_types.h  error.h
│   │   ├── data/      domain_defs.h  scale_defs.h  difficulty_defs.h  species_defs.h
│   │   │              weapon_defs.h  skill_defs.h  item_defs.h  tech_defs.h  building_defs.h  loot_defs.h
│   │   ├── world/     world_map.h  map_types.h  region_types.h  spawn_guarantee.h
│   │   ├── tribe/     tribe_types.h  settlement.h  policy.h  vanguard.h
│   │   ├── agent/     human.h  beast.h  attributes.h  equipment.h  intent.h
│   │   ├── heaven/    heaven_types.h  heaven_law.h        # 聚灵 + 天罚
│   │   ├── tactics/   battle_types.h  battle_sim.h  battle_setup.h  battle_ai.h   (Phase 2)
│   │   ├── sim/       world_sim.h  commands.h  events.h  snapshot.h               # 对外门面
│   │   └── bind/      bind.h                                                       (Phase 3)
│   └── src/
│       ├── base/ data/ world/ tribe/ agent/ heaven/ tactics/ sim/   # 各模块私有 .h + 全部 .cpp
│       └── bind/   register_types.cpp  world_bridge.cpp  battle_bridge.cpp       (Phase 3)
├── tests/
│   ├── unit/      test_main.cpp + test_*.cpp      # 自带极简断言框架（无第三方）
│   └── sim_cli/   main.cpp  leader_bot.cpp  idle_bot.cpp  report.cpp  # run / matrix / bench / battle
└── game/                                      (Phase 4 重写)
    ├── assets/{map,sprites,ui,portraits,tactics}/
    ├── scenes/   main_menu.tscn  world.tscn  tactics.tscn  ui/*.tscn
    ├── scripts/  world/  tactics/  ui/  bridge/
    └── shaders/  map_ground_ink / entity_multimesh / hex_grid / fog_of_war
```

**模块依赖（单向）**：`base ← data ← world/agent ← tribe/heaven ← tactics ← sim ← bind`。除 `bind` 外任何模块不得 include godot 头；`tactics` 只依赖 `base/data/agent`，可以完全脱离世界单独做单测。

**存量资产处理**：
- `core/src/map/*` → 拆成 `world/map_pcg.cpp`、`world/map_evolution.cpp`、`world/map_noise.h`，保留 `MapTile` 的 Biome/SurfaceFlag/prop 字段语义，保证 `map_ground_ink.gdshader` 与 `props_atlas` 可以直接复用。
- `rng.h / spatial_grid.h / names_table.h` 迁入 `base/`；旧 `sim_human.cpp` 里的防抖动、预约（防占坑）、超时熔断、临时黑名单逻辑**照思路重写**进 `agent/`。
- `game/assets`、`assert/`、`scripts/prepare_*.py` 全部保留。

---

## 2. 核心数据结构与系统设计（C++23 草案）

### 2.1 五大出生域 / 先天血脉 / 规模 / 难度

```cpp
namespace core::data {
enum class Domain : uint8_t { FertilePlains, VerdantForest, GreatMarsh, SpiritVein, BlightWaste };

struct DomainDef {
	Domain id;
	std::string_view name;              // "沃野平原"
	uint8_t stars;                      // 难度星级 1..5
	float base_qi, base_blight;         // 50/5, 65/?, 60/25, 90/?, 15/55
	BloodlineId innate_bloodline;       // 神农百草体 / 山魈灵猿步 / 蛟人御水脉 / 先天道胎 / 荒古煞体
	SpawnTemplateId spawn_template;     // 保底地形模板
	std::array<SpeciesWeight, 8> fauna; // 本域异兽生成权重
};

struct ScaleDef {                       // 4 档 + 气运点
	std::string_view name;              // 火种流亡者 / 小型氏族 / 中型部族 / 迁徙大部
	uint8_t pop_min, pop_max;           // 3-5 / 12-15 / 30-35 / 50
	int16_t fate_cost;                  // 0(返 +40) / 40 / 80 / 100
	StarterKitId kit;                   // 建筑 + 口粮 + 已解锁科技
	float threat_attraction;            // "盛世招妖"系数
	std::optional<uint16_t> forced_yao_probe_day; // 迁徙大部：15 天内妖王试探
};

struct DifficultyDef {
	std::string_view name;              // 安居 / 标准 / 洪荒
	bool permadeath_tactics, permadeath_tribulation;
	float beast_power_mul, yield_mul, raid_freq_mul;
};
}
```

- **开局参数**（`StartConfig`）：`domain | random(+25 气运)`、`scale`、`population`（档内滑块）、`difficulty`、`fate_spend[]`（首领词条 / 祖传遗物 / 伴生灵兽）、`seed`。
- **防落地成盒 = Spawn Guarantee Validator**（`world/spawn_guarantee.h`）：生成时在玩家所选域内挑候选点，按域模板逐条校验，失败就在局部"雕刻"地形补齐，最多 N 次后换候选点：

| 域 | 硬校验条件（全部满足才放置） |
| --- | --- |
| 沃野平原 | 3 格内淡水河；≥4 格肥沃黑土；半径 8 格内无妖王 |
| 苍莽山林 | 三面环山谷地，出口 1~2 格宽；谷内山泉 + 露天石/铜矿 |
| 天堑大泽 | 湖心岛/沙洲，四周环水；浅水鱼群与芦苇 ≥ N 格 |
| 先天灵脉 | 半径 2 格上古结界（大型妖兽不主动进入），结界内每日刷 1~2 株低阶灵草 |
| 荒原瘴渊 | 5 格内 3 处古战场遗骸（可挖出残破武器 + 肉干）+ 1 处地热温泉眼 |

  另加**全局开局保护**：前 10 天出生点半径 R 内不刷掠食兽潮；首次兽袭的规模按 `人口 × 难度系数` 封顶。

### 2.2 AI 天道：随机聚灵 + 个体天罚

```cpp
namespace core::heaven {
struct QiSurge {
	SurgeId id; TilePos center; uint8_t radius;  // 3..5
	uint16_t warn_ticks;                          // 3 天预警（五色祥云）
	uint16_t active_ticks;                        // 持续期
	std::array<TreasureId, 4> treasures;          // 朱果 / 九叶灵芝 / 万年石乳...
	uint8_t phase;                                // Warning / Active / Fading
};

enum class TribulationTier : uint8_t { Minor3, Major6 };   // 三九 / 六九
struct Tribulation {
	TribId id; EntityRef target;                  // 精确到个体：Human 或 Beast
	TribulationTier tier; uint16_t warn_ticks;    // 7 天劫云
	uint8_t bolts_left; float bolt_power;
	TribulationCause cause;                       // StatBreakthrough / BloodlineTier / BeastEvolve / BeastRankUp
};
}
```

- **聚灵调度**：每节气轮回 30~45 天按"全图灵气总量 + 熵"做加权随机，候选点**不偏向任何势力**；预警期把事件广播给 15 格内的 Utility AI（邻族与异兽都会被吸引过来争夺）。
- **天罚触发**（每日检查，事件驱动）：
  - 人族：任一六维属性 ≥ 80、血脉到达三阶门槛、或其他配置阈值；
  - 异兽：`Beast::evolve()` 产生新突变词条或阶位跃升（凶兽→妖王）。
- **结算**：7 天预警期内，玩家可以给目标换装、做巫祝增益、竖避雷图腾，或者把人迁到渡劫台；之后逐道落雷。抗雷值 = f(体魄, 雷抗装备, 图腾, 血脉)。
  - 成功：全属性 +30%，获得【雷淬真身】，部落威望大增。
  - 失败：按难度分支，安居/标准为"道基受损"（−属性、长期虚弱），洪荒为陨落并掉落雷击舍利。
  - 异兽失败：重伤濒死，并生成可讨伐目标事件（"捡漏"）。
- **硬约束（不变量）**：落雷伤害函数**只接受 `EntityRef`**，接口层面拿不到建筑或地块破坏句柄；结算前后对聚落建筑做哈希比对，单测与矩阵测试中逐次断言建筑哈希不变。周边平民只受无伤害的视觉气浪影响。

### 2.3 无职业 + 武器决定定位

```cpp
enum class Attr : uint8_t { STR, CON, AGI, SPI, INT, BLD };    // 力 体 敏 神 悟 血脉纯度
enum class WeaponCategory : uint8_t {
	Shield, ShortArm,                 // 副手盾 / 单手短兵
	Polearm, GreatWeapon, DualBlade, Fist,   // 近战
	Bow, Crossbow, Javelin,           // 远程
	ElementStaff, RitualFocus,        // 法术 / 祭祀
};
enum class CombatRole : uint8_t { Tank, Melee, Ranged, Mage };

struct WeaponDef {
	WeaponId id; WeaponCategory cat; uint8_t tier;
	uint8_t range_min, range_max; bool two_handed;
	std::array<AttrScale, 2> scaling;     // 例：重斧 STR 1.2 / CON 0.3
	std::array<SkillId, 3> skills;        // 武器专属战技（换武器即换技能栏）
	std::array<AttrReq, 2> requirements;  // 象骨镇魂弓：STR ≥ 50
	Element element; BeastOrigin origin;  // 夺能来源（如蛊雕骨弓）
};

[[nodiscard]] constexpr CombatRole derive_role(const Loadout& l) noexcept;
```

- **定位推导规则**：副手是盾 → Tank；否则看主手类别：近战 → Melee，远程 → Ranged，法杖/祭器 → Mage。
- `Human` **没有任何职业枚举**。持久状态只包括：六维、血脉槽（Phase 1 只启用第 1 槽先天血脉，2/3 槽预留）、各武器类别熟练度、背包与装备。
- **换装时机**：战前整备可以随意换；战斗中花 1 AP 在主手和备用武器之间切换。
- 四定位的标配机制：Tank 有 ZOC、借机攻击和嘲讽；Melee 有长柄 2 格、重兵横扫和双持背刺；Ranged 有高地射程 +2 和弹药切换；Mage 有元素地形连锁（水+雷 = 感电，草+火 = 焚原）。

### 2.4 战棋回合制（Phase 2）

| 规则 | 设计 |
| --- | --- |
| 棋盘 | Hex 轴坐标（q,r），常规 13×11 到 21×17；地块含 高度(0-3)/地形/元素状态(积水/燃烧/毒雾/岩浆)/阻挡 |
| 生成 | 围猎：从大地图交战点周围采样 biome/河流/聚落墙体→映射 hex；副本：预设模板 + 随机房间，2~3 层嵌套 |
| 时间轴 | CTB：`next_act += 1000 / speed(AGI)`；轮到行动者获得 4 AP；技能有冷却（按自身回合计） |
| 动作 | 移动(地形耗 AP)、攻击、技能、换武器(1AP)、物品、待机/防御、撤离（站上撤离格） |
| 命中/伤害 | 确定性 RNG（战斗独立种子）；高低差 ±命中/射程，背击/侧击倍率，护甲穿透，架势条→击破眩晕 |
| 仇恨 | 异兽 AI 威胁表：伤害 + 嘲讽 + 距离 + 弱点权重；低智异兽受嘲讽，高智异兽（九尾）优先打脆皮 |
| 大型单位 | 体型 1/3/4/7 格；`BossPart[]` 独立血条/技能/时间轴条目，部位破坏会禁用对应技能（断翼→禁飞） |
| 多人围猎 | 多支小队 + 可选友族 AI 单位同场；战后按贡献度分配战利品 |
| 副本 | 4~6 人精英队，背包格有限（干粮/灵膏/备用武器），层间不完全回血 |
| 胜负 | 击杀/驱逐目标、全员撤离或倒地；按难度应用 §0 的伤亡规则后回写大地图个体 |
| 自动战斗 | 同一 `BattleSim`，双方都由 `battle_ai` 驱动，无渲染快速跑完，结果逐位确定 |

### 2.5 《山海经》异兽清单（24 种，Phase 1 实现 1-14 + 15-20 的生态层；21-24 预留）

| # | 异兽 | 阶 | 体型 | 栖息域 | 战棋特性 | 天罚进化条件 → 新能力 | 战斗夺能 / 掉落 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 鹿蜀 | 祥 | 1 | 平原/灵脉 | 逃窜、净化 2 格煞气 | 栖聚灵点 60 天 → 【谣音】群体回复 | 血【鹿蜀行】移+1；赤尾鼓；可驯化 |
| 2 | 羬羊 | 祥 | 1 | 山林 | 群体冲撞 | 群规模 ≥8 → 【领角】冲撞眩晕 | 血【厚脂御寒】；羬羊脂膏；盘羊重锤 |
| 3 | 麮 | 祥 | 1 | 山林/瘴缘 | 免毒、驱瘴 | 食毒草累计 → 【辟毒灵角】光环 | 血【百毒不侵】；四角避毒冠 |
| 4 | 狡 | 祥 | 1 | 平原/林缘 | 高闪避、无视 ZOC | 收集灵矿 → 【瑞兆】丰收光环 | 血【狡兔三窟】；豹文短靴 |
| 5 | 旋龟 | 祥 | 1 | 大泽 | 缩壳减伤 80% | 寿 300 年 → 【判木音】震慑 | 血【玄甲肌】；旋龟圆盾 |
| 6 | 夫诸 | 祥 | 1 | 大泽/灵泉 | 召雨制造积水 | 聚灵中渡劫 → 【大水】积水范围扩大 | 血【水灵亲和】；四角唤雨杖 |
| 7 | 狰 | 凶 | 1 | 山林/赤水 | 林中隐身、五尾多段 | 击杀 ≥12 → 【五尾狂袭】 | 血【五尾狂袭】；赤豹五尾鞭 |
| 8 | 蛊雕 | 凶 | 1 | 山林/毒泽 | 飞行俯冲、拟音诱敌 | 食人 ≥5 → 【婴啼惑心】范围恐惧 | 血【拟音猎手】；蛊雕骨弓 |
| 9 | 驳 | 凶 | 1 | 平原/丘陵 | 冲锋距离越远伤害越高 | 猎杀凶兽 ≥6 → 【雷鼓吼】 | 血【食虎霸体】；独角破阵矛 |
| 10 | 狸力 | 凶 | 1 | 山林/矿区 | 遁地、破土击飞 | 掘穿矿脉 → 【地突】 | 血【穿山神力】；掘地爪 |
| 11 | 毕方 | 凶 | 1 | 荒原/火山 | 飞行、点燃地面、畏水 | 引发野火 ≥3 → 【讹火】火海扩散 | 血【御火真血】；毕方火羽扇 |
| 12 | 胜遇 | 凶 | 1 | 大泽 | 掀浪击退入水 | 雨季狩猎 → 【大水兆】 | 血【掀涛之力】；赤翟长戟 |
| 13 | 雍和 | 凶 | 1 | 荒原裂谷 | 恐惧咆哮降命中 | 屠聚落守卫 → 【大恐】全屏威压 | 血【恐虐咆哮】；赤猿碎岩锤 |
| 14 | 诸怀 | 凶 | 1 | 荒原峡谷 | 挑飞前排、高护甲 | 食人 ≥8 → 【雁鸣狂奔】 | 血【蛮牛巨力】；诸怀四角重盾 |
| 15 | 穷奇 | 妖王 | 3 | 山林深处/高崖 | 部位：双翼/利爪/核心；飞行切后排；二阶段狂风 | 凶兽进阶妖王时（任意凶兽高击杀+高龄）→ 【狂风撕裂】 | 圣血【穷奇弑神体】；裂风弑神戟；穷奇战旗 |
| 16 | 九尾天狐 | 妖王 | 3 | 灵脉青丘 | 狐火迷魂（魅惑反戈） | 灵气吸纳阈值 → 【九尾幻域】 | 圣血【九尾天命脉】；九尾幻灵珠 |
| 17 | 饕餮 | 妖王 | 7 | 瘴渊深处 | 吞噬领域转护盾，4 回合斩杀窗口 | 吞噬总量阈值 → 【吞天】 | 圣血【饕餮吞天胃】；饕餮巨口盾 |
| 18 | 夔牛 | 妖王 | 7 | 大泽核心 | 雷暴领域、全图积水落雷 | 渡劫成功（自带雷属亲和）→ 【雷声如日月】 | 圣血【雷神降世体】；夔牛雷鼓锤 |
| 19 | 巴蛇 | 妖王 | 4 | 深谷/巨沼 | 死亡缠绕、高物抗 | 吞象级猎物 → 【三岁出骨】蜕皮 | 圣血【不灭蛇蜕】；象骨镇魂弓 |
| 20 | 祸斗 | 妖王 | 3 | 火山焦土 | 岩浆足迹、吞火强化 | 火焰地块累计 → 【厌火】 | 圣血【焚世魔躯】；厌火熔岩剑 |
| 21 | 相柳 | 灾厄 | 7+ | 量劫 | 九首独立行动，同回合斩三首 | 量劫苏醒 | 九首诛仙弩；九命不死身 |
| 22 | 烛阴 | 灾厄 | 7+ | 量劫 | 昼夜切换，射程压制 | 量劫苏醒 | 日月轮回镜 |
| 23 | 计蒙 | 灾厄 | 7+ | 量劫 | 水位上涨淹没 | 量劫苏醒 | 龙首定海戟；四海龙神像 |
| 24 | 蜚 | 灾厄 | 7+ | 量劫 | 大疫层数 | 量劫苏醒 | 神农百草鼎 |

**夺能闭环**：击杀后按 `LootTable` 掉落（骨/角/鳞/羽/筋/血/核，数量受部位破坏与击杀方式影响），然后有三条用途：
1. 百工坊锻造对应武器/防具（需要科技等级）；
2. 浴血/服核铭刻血脉（Phase 1-2 先做"兽纹"临时增益，正式血脉槽放 Phase 5）；
3. 炼丹或立图腾。

另外，首次击杀新物种会触发对应科技的尤里卡（研究进度 +50%）。

### 2.6 部落、聚落与扩张

```cpp
struct Tribe {                 // 势力
	TribeId id; bool is_player; Relation relation_to_player;  // 中立/友好/敌对
	uint64_t tech_mask; TechId researching; float research_progress;
	DevFocus focus;            // 农耕 / 工匠 / 战技 / 巫祝 / 拓荒 —— 取代"启迪"
	float prestige; int16_t fate_points;
	std::vector<SettlementId> settlements;
};
struct Settlement {            // 主城 / 分部
	SettlementId id; TribeId owner; TilePos center; uint8_t territory_radius; // 1..4
	Stockpile stock;           // 粮/木/石/矿/灵石/兽材
	LaborPolicy labor;         // 采集/生产/科研/守卫/狩猎 权重
	std::vector<BuildOrder> build_queue; std::vector<TileImprovement> improvements;
	GovernorMode mode;         // 直辖 / 委任总督（宏观指令）
	float crowd_blight;        // 聚居煞气：人口 > 80 飙升
};
struct Vanguard {              // 先遣开拓队（大地图独立单位）
	VanguardId id; SettlementId origin; std::array<HumanId, 5> members;
	TilePos pos, target; Path path; Supplies carried;
};
```

- 科技：四主干 × 四时代共 16 项起步，数据驱动。`DevFocus` 会影响研究权重和 Utility AI 的任务偏好，**整个系统里没有任何"启迪"入口**。
- **组建先遣队**：主城人口 ≥15，已解锁木轮推车或独木舟，消耗 200 粮、100 木、50 石。行军时可能遭遇伏击（按 Q5 规则处理），到达后执行 `Settle` 建立新聚落。
- **首领指令**统一走 `sim/commands.h` 的 `std::variant<SetLaborPolicy, QueueBuild, Improve, Research, SetFocus, FormVanguard, MoveVanguard, Settle, FormSquad, StartHunt, EnterDungeon, PrepareTribulation, ...>`，返回 `std::expected<CommandAck, CmdError>`。机器人和 Godot 用同一个入口，这样 CLI 跑出来的平衡结论在游戏里同样成立。
- **Phase 1 的战斗**：Phase 1 还没有战棋核，玩家相关战斗先用 `abstract_resolver` 按战力公式结算；Phase 2 换成战棋 AI vs AI，并重新跑一次验收。

---

## 3. 分阶段路线图

| Phase | 范围 | 关键产出 | 验收要点 |
| --- | --- | --- | --- |
| **1** | 纯 C++23 模拟核 | world/tribe/agent/heaven/sim 模块；五域 + 保底校验；聚灵 + 个体天罚；先遣队与多聚落；AI 邻族；抽象战斗；sim_cli（run/matrix/bench）+ 首领机器人 | §5 全部指标 |
| **2** | 纯 C++23 战棋 | tactics 模块；武器定位与 30+ 武器/战技；1-20 号异兽战棋 AI 与部位；围猎 / 副本流程；掉落与锻造；自动战斗替换抽象结算 | 战棋单测（移动/ZOC/高低差/元素连锁/部位破坏/CTB）；每种异兽有标准队伍 vs 该兽的胜率区间；自动战斗确定性；矩阵测试在新战斗下仍然达标 |
| **3** | GDExtension 桥接 | `WorldBridge`（开局参数、step、指令、渲染缓冲 PackedArray、事件、快照）+ `BattleBridge`（棋盘、时间轴、可达范围、技能预览、指令） | headless Godot 冒烟：开局→推进 365 天→触发围猎→自动/手动各打一场→回写；无异常/泄漏 |
| **4** | Godot 4 表现 | 开局选域/规模/气运 UI；大地图 MultiMesh + 水墨 Shader + 迷雾 + 领土；首领政令坞、科技树、炼器坊、异兽志、先遣队；天罚劫云/聚灵特效；Hex 战棋场景与 HUD | 完整一局可玩：五域各开一局到第一分聚落 + 一次妖王围猎 + 一次副本 |
| 5+ | 扩展 | 血脉三槽与联姻育种、40 年量劫与太古灾厄、人族间战争外交、CSV 热调 | 另行规划 |

---

## 4. Phase 1 具体执行步骤

1. **分支与骨架**：建 `feat/chieftain` 分支，删掉 `core/*/sandbox`，迁移 map 代码；`SConstruct` 改为按模块编译 `core_lib`（静态）+ `sim_cli` + `unit_tests`，暂时关闭 gdext 目标；补一个极简单测框架。
2. **base + data**：确定性 RNG（每个子系统独立种子流）、方格/Hex 工具；把五域、规模、难度、气运项、物种生态、科技、建筑、掉落都写成 constexpr 表，用 `static_assert` 校验 ID 引用和区间合法性。
3. **world**：宏观生态区划分（五域 Voronoi + 噪声边界）→ 区内 PCG（复用 map 算法）→ 灵/煞场 → **Spawn Guarantee Validator**（含局部雕刻），并给 AI 邻族选点。
4. **agent**：`Human`（六维、先天血脉、装备、伤病状态）、`Beast`（物种、阶位、突变词条、领地）；Utility AI 打分器，带防抖承诺期、预约防占坑、超时熔断、黑名单；兽群和兽袭按难度与"盛世招妖"缩放。
5. **tribe**：库存与消耗、劳力政令→任务权重、建筑与地块改良、领土扩张、科技研究与发展方向、聚居煞气、总督 AI。
6. **heaven**：聚灵调度（预警→爆发→消退）与 AI 争夺；天罚判定、预警期、渡劫准备指令、落雷结算按难度分支；建筑哈希不变量。
7. **扩张**：先遣队组建、行军、遭遇、定居；分聚落协同（资源调拨）；AI 邻族走同一套指令接口。
8. **sim 门面**：`WorldSim::create(StartConfig)`、`step(n)`、`submit(Command)`、`events()`、`snapshot()`、`state_hash()`。
9. **sim_cli**：
   - `run`：单局，带逐年摘要；
   - `matrix`：5 域 × 4 规模 × 3 难度 × 32 种子，多线程跑；
   - `bench`：性能；
   - `idle`：摆烂首领对照组；
   - 结果输出 CSV/Markdown 报告到 `build/reports/`。
10. **首领机器人**：每个域实现一套保底解脚本（比如沃野是"先点农耕 + 木栅、开河畔田、民兵清食草兽、先遣扩张"），只通过公开指令接口操作。
11. **平衡迭代**：反复跑矩阵、调参，直到 §5 全绿，然后提交平衡报告。

## 5. Phase 1 验收标准

| # | 指标 | 阈值 |
| --- | --- | --- |
| A1 | 首领机器人，5 域 × 4 规模 × 3 难度 × 32 种子（1920 局），**前 30 天部落存活率** | **所有难度 100%** |
| A2 | 5 年内至少建立 1 个分聚落的比例 | 安居/标准 ≥ 80%，洪荒 ≥ 60% |
| A3 | 摆烂首领对照组（不下指令）在洪荒 × 荒原瘴渊的 1 年存活率 | 显著低于机器人（≤ 50%），证明环境确有压力 |
| A4 | 100 年长跑（每域 8 种子） | 玩家与 AI 邻族不全部灭绝；人口/异兽不触顶失控；聚灵 ≥ 1 次/年；天罚有发生且**建筑哈希 100% 不变** |
| A5 | 天罚只命中个体 | 单测：渡劫目标站在祭坛上，落雷后所有建筑与非目标单位状态不变 |
| A6 | 确定性 | 同种子、同指令序列 → 每 100 tick 的 `state_hash` 逐位一致（跨 Debug/Release） |
| A7 | 性能 | 192×192、约 1500 族人 + 300 异兽，Release ≤ 1 ms/tick |
| A8 | 规范 | AGENT.md §5 自检四条无输出；`/W4` 零警告；不 include godot 头 |
| A9 | 无启迪 | 代码与指令集中不存在任何启迪/天道权柄入口（grep 校验） |

> [!IMPORTANT]
> A1 要求所有难度 100% 存活，所以洪荒档开局保护（§2.1）必须足够硬。调参时如果发现 A1 和 A3 互相冲突，我会优先保证 A1，再通过加大 30 天之后的压力来满足 A3。
