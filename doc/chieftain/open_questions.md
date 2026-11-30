# 设计与实现空白登记（open questions）

> 规则（execution_phases.md §14.1）：执行中遇到设计基线没写清的细节记在这里，**不自行发明**。
> 每条给：问题 / 当前采用的保守方案 / 影响的子阶段 / 何时必须回填。

| ID | 问题 | 当前保守方案 | 影响 | 回填时机 |
| --- | --- | --- | --- | --- |
| Q01 | 五大域的 `base_blight` 只有沃野 5、大泽 25、瘴渊 55 三个值；苍莽山林与先天灵脉在基线里写作 `?`（plan §2.1） | **已固化**：山林 12、灵脉 2（低煞，与"高灵气/高危险"叙事一致），写在 `domain_defs.h` 并由 `validate_domain_defs()` 约束；单点可调 | ✅ 已解决 | P1.2 出口 |
| Q02 | 科技基线说"四主干 × 四时代共 16 项起步"，但先遣队前置需要【木轮推车】或【独木舟】（code_artifact §4.3），这两项不在 16 项之内 | 作为**交通支线**各 +1 项（木轮推车归百工冶炼、独木舟归城防开拓），共 18 项；两者均视为 T2 时代 | P1.4 科技、P1.6 先遣队 | P1.4 出口前回填基线 |
| Q03 | 异兽六维、max_population、lifespan、进化阈值，以及武器/战技威力、建筑产出，设计文档均只给定性描述，没有具体数字 | 全部写成**初始平衡值**，标注在 `data/*_defs.h` 注释；统一在 P1.9 用 CLI `key=value` 覆盖扫参 | P1.3/P1.9、P2.5 | 持续；P1.9 出平衡报告时定稿 |
| Q04 | 建筑清单：文档点名了约 20 座（茅草屋/粮窖/图腾柱/木栅栏/石砌大祭坛/木石民居/初级工坊/青铜祖庙/农田/灵田/伐木场/采石场/陨铁矿场/猎人营地/瞭望哨塔/聚灵阵眼/粮仓/兽栏/熔炉百工坊/渡劫台/避雷图腾），但没有完整表 | 按点名清单建表（约 20 座），缺的（如"兽栏"细节）按语义补 `note` | P1.4 | P1.4 出口前回填 |
| Q05 | 天命气运选项只有示例（3 条词条 / 3 件遗物 / 2 头灵兽），没有完整选项池与定价 | P1.1 只建 3 个类目 + 文档中出现的示例条目；完整选项池留到 P4.1 开局 UI | P1.7 StartConfig、P4.1 | P4.1 前 |
| Q06 | 血脉第 2/3 槽何时启用、跨域联姻的畸变判定规则（Phase 5+） | 只预留 `Human::bloodline_slots[3]` 字段与 `BloodlineFusion` 科技位，不实现逻辑 | P5+ | Phase 5 规划时 |
| Q07 | 战棋棋盘尺寸（13×11~21×17）与大地图交战点采样之间的映射口径未定义（一格大地图对应多少 hex） | P2.4 定为：以交战点为中心取大地图 9×9 邻域，按固定倍率映射到 13×11 起、按参战规模放大到 21×17 | P2.4 | P2.4 开工前 |
| Q08 | "部落威望（prestige）"如何量化、如何转化成领土扩张（design doc §4.2 只说积累后扩张） | P1.4 暂定：威望为浮点累计值，每 100 点扩张 1 格，上限半径 4；图腾/祖庙每日产 prestige | P1.4 | P1.4 出口前 |
| Q09 | 战棋"伤害只接受 EntityRef"（A5 不变量）在 Phase 2 需要扩展到 BossPart 目标，"部位"不是 EntityKind | P2.5 定为：BossPart 用 `EntityRef{kind=Beast, index}` + `part_index` 字段的组合结构，仍不进建筑/地块句柄 | P2.5 | P2.5 开工前 |
| Q10 | `assert/` 与 `doc/google-driver/` 被 `.gitignore` 忽略，但 `scripts/prepare_*_assets.py` 的源路径指向 `doc/google-driver/images/`，且脚本内文件名与现存目录不一致（如 `tile_ground_huangmo.jpeg` vs `tile_ground_wasteland.png`） | P4.0 先修脚本与源文件名映射，并加"源缺失 → 占位图 + WARN"降级；干净克隆必须可跑 | P4.0 | P4.0 开工前 |
| Q11 | 火种流亡者的「可移动篝火推车」可打包迁徙，而 `BuildingDef` 无 mobility 字段，故未进建筑表 | `StarterKit.mobile_firepit = true` 单独标记；若 P1.4 需要真实移动建筑，再加 `is_mobile` 字段 | P1.4 | P1.4 开工前 |
| Q12 | `tech_defs.h` 的 `has_prereq(mask, tech)` 语义为「解锁掩码是否已满足 tech 的全部前置」，另有 `is_unlocked(mask, tech)` 表示「是否已点亮」 | P1.4 消费时按需选：研究队列用 `is_unlocked`，可研究性判定用 `has_prereq`；不得混用 | P1.4 | P1.4 出口前 |
| Q13 | 灾厄 21–24 的 `habitat_mask = 0x1F`（五域皆战场），但它们**不在任何域的 fauna 生成表**里，只能由量劫事件刷出 | 生态层生成器必须显式跳过 `BeastTier::Calamity`；`data_check` 已断言"非灾厄物种必在某域出现" | P1.3 | P1.3 出口前 |
| Q14 | **经济平衡硬伤**：按 P1.4 初值，采集 0.6 粮/人日 < 消耗 1 粮/人日，小型氏族开约 8~9 天必进永久饥荒（P1.4 测试靠预置农田才跑通） | 常量集中在 `core/src/tribe/tribe_internal.h`；P1.9 把 `FORAGE_GRAIN_PER_WORKER_PER_MILLE` 提到 6000~8000，或加每聚落基础食物产出 | P1.9 平衡 | P1.9 首个矩阵前 |
| Q15 | `grant_eureka` 只有一个研究进度槽：`Tribe` 没有 per-tech 尤里卡存储，非当前在研科技的尤里卡会被丢弃 | 现为"空闲则以该科技起研并给 50%"；建议 P1.9 前给 `research.h` 加 `eureka_progress[Tech::Count]` | P2.7 掉落/尤里卡 | P2.7 前 |
| Q16 | tactics 缺"异兽元素亲和"数据：元素克制暂用目标主手武器元素代理 | P2.5 需在 `species_defs.h` 增补 `element` 字段（增字段，冻结①允许） | P2.5 | P2.5 开工前 |
| Q17 | A5 建筑哈希比对口径：跨整 tick 会因 prestige/stock 变化而变 | 明确为**只在落雷结算函数前后比对**（不跨 tick），P1.5 测试按此写，P1.9 全量复跑同口径 | P1.5/P1.9 | P1.5 出口 |
| Q18 | "守卫降低兽袭损失"归属未定：tribe 只统计守卫人数，兽袭在 agent/heaven 侧 | 归 P1.7 sim 层统一结算：兽袭损失 ×（1000−守卫权重×k） | P1.7 | P1.7 出口前 |
| Q19 | `SettlementContext` 无 Tribe 参数 → DevFocus 的采集/生产/狩猎通道加成无法在 tribe 内生效 | P1.7 sim 层把 focus 加成折进 `SettlementContext.yield_mul`（近似）；精确 per-channel 需 amend `settlement.h` | P1.7 | P1.7 出口前 |
| Q20 | 先遣队默认口粮 20 天 → 最多 19 个移动日，大地图上会硬限制 A2（5 年分聚落比例）；且行军"路径不通"没有错误通道，只会原地等待到饿死 | P1.9 调 `VanguardRules.default_supplies` 与地图尺度对齐（或加中途补给事件）；Form 指令由 sim 层做可达性预检 | P1.9（A2） | P1.9 首轮矩阵前 |
| Q21 | `settle_vanguard` 新聚落库存清零 + 初始建筑包无粮产 → 3 人新聚落当天即经济死锁；`PostRoads` 是 T3 科技早期无法调拨 | 二选一：保留 SmallClanBrief 的 90 粮，或把剩余 `supplies_days × member_count` 折算成起始粮；P1.7 sim 层先按后者（按剩余口粮折粮），P1.9 再定 | P1.7/P1.9 | P1.7 出口前 |
| Q22 | `form_vanguard` 没有 `VanguardRules` 参数，P1.9 CLI 无法覆盖组建门槛/造价 | P1.9 前给 `vanguard.h` 增加带 rules 的重载（只增不改） | P1.9 | P1.9 开工前 |
| Q23 | `settle_vanguard(Tribe const&)` 无法回写 `tribe.settlements` | 由 P1.7 sim 层拿返回 id 后 append（已按此分工实现） | P1.7 | 已定 |
| Q24 | A4 的「100 年内天罚有发生」在 Phase 1 缺少触发源：人类初始六维 30~70 且无成长路径（阈值 80），异兽 kills 只在洪荒抽象战致死时回写 | P1.9 用 CLI 覆盖 `HeavenConfig.stat_threshold`（65~70）并给人类加少量属性成长，或让兽袭/渡劫成功提供成长 | P1.9（A4） | P1.9 首轮矩阵前 |
| Q25 | 兽袭致死 + 出生率（2‰/人/日）失衡：长跑人口 53→4（标准）→ 第 2 年 0（洪荒），A2/A4 无法达成 | P1.9 调 raid 强度/人口死亡比、提高出生率与住房上限、或给守卫减伤加权重（Q18 已定点） | P1.9（A2/A4） | P1.9 首轮矩阵后 |
| Q26 | `snapshot.h` 只读、无重建 API，P1.7 出口门的"快照往返一致"用「字段长度 + consistent() + state_hash 扰动完备性」替代验证 | 保持现状；若 P3 桥接需要快照回放，再补 `restore()` | P3 | P3.1 前 |
| Q27 | A2 的分聚落率若按 4 个规模档位统计，上限只有 75%（火种流亡者 3~5 人、无固定建筑，Phase 1 无法达到先遣队 15 人门槛），与 80% 门禁结构性冲突 | 已定：A2 只在三个殖民档位（小型氏族/中型部族/迁徙大部）上统计，矩阵报告单列「eligible」聚合；流亡者的扩张机制留待 P2/P5（搬迁/游牧） | P1.9 | 已定 |
| Q28 | `research.h::grant_eureka` 是「+50% 成本进度」百分比口径，P2.7 `species_eureka` 是绝对 culture 点数口径，两者语义冲突 | P2.8 统一：击杀尤里卡走绝对点数（`apply_eureka`），`grant_eureka` 仅保留给建造/发现类事件；二选一前不要同时调用 | P2.8 | P2.8 开工前 |
| Q29 | `BossPart` 独立时间轴缺 BattleSim 执行入口（`use_skill` 只接受武器技能栏），且体型 3/4/7 多格占位无 API | P2.6 先用「部位到期时占用妖王本回合行动」执行部位技能；多格占位/独立 AP 留 P2.8 扩展 `battle_sim` | P2.6/P2.8 | P2.6 开工前 |
| Q30 | `Tribe`/`Settlement` 无 Item 库存（只有 6 类 ResourceKind 库存），锻造/掉落物品无处存放 | P2.8 前加 `sim` 层物品账本（`WorldSim::m_items` + 快照字段）或给 Settlement 增 Item 库存（改冻结头，需登记） | P2.8 | P2.8 开工前 |
| Q31 | `BattleSim::state_hash()` 未覆盖 P2.5 新增单位字段与 `BossPartSetup` | P2.8 确定性快照时补哈希（改 `battle_sim.cpp`，只增不改） | P2.8 | P2.8 |
| Q32 | `GroundElement` 无「岩浆/灵气」，`world::Biome` 无「沼泽/焦土」，P2.4 用 `Terrain::Lava/Swamp` 代理 | 若后续要真元素格，需扩展 `battle_types.h` 枚举（加值不改语义）并同步 `battlefield` 映射 | P2.8/P3 | 不阻塞 |
| Q33 | 战棋核的 hero-scale 数值直接用于兽袭会打崩洪荒人口：不加限制时 A2 洪荒 settle 仅 36.7%（<60% FAIL） | P2.8 折中：兽袭走战棋过程，但**永久死亡人数按抽象结算的伤亡预算截断**（`HuntBridgeOptions::permadeath_cap`），超出部分视为「抢回的重伤员」；围猎/副本路径仍全量回写。P3.2/P4.5 若做手动指挥，需要在 UI 层说明该口径 | P2.8 | 已定，需备案 |
| Q34 | `core/src/bind/` 是唯一允许 Godot 头 + try/catch 的边界层（AGENT.md R2 例外） | `scripts/check-style.ps1` 已把该目录从「无异常」扫描中豁免，其余规则仍生效；核心库 `_HAS_EXCEPTIONS=0` 不变 | P3.1 | 已定 |
| Q36 | `DahuangWorld.create()` 不接受 population 与 fate_spends：菜单滑块/气运消费项只写进 RunConfig，不影响世界（核心 StartConfig 已有字段） | P3.3 给 bind 层加**新增可选参数重载**（`create(seed, domain, scale, difficulty, population=-1, fate_spends：PackedInt32Array)`）；核心不改 | P3.3 | P3.3 开工时 |
| Q37 | `events()` 只返回最后一 tick（WorldSim 每 tick 清日志），30 天推进的事件日志只剩第 30 天 | UI 已按「最近 5 条」呈现；若要完整历史需 sim 侧加环形日志（改冻结头，P4.6 前评估） | P4.3 | 不阻塞 |
| Q38 | 核心没有锻造指令（P2.7 `tribe::forge_item` 只是 tribe 层函数，`submit_command` 无对应 kind） | P4.3 炼器坊做成「12 配方条件预览 + 能否锻造判定」，按钮禁用并提示；P4.6 评估是否新增 kind 13 ForgeItem（需改 sim 冻结头，加新命令） | P4.3 | P4.6 前评估 |
| Q39 | 沙盒战棋 AI 在「敌我距离超出接战线」时会长期互相 defend（穷奇 3 例 30000 动作仍不结束）；世界内围猎走回合上限判负不受影响 | P4.6 按「未胜利」如实记录；后续若要修，需在 battle_ai 的移动决策加「绕障/追击重规划」（core/tactics 改动，非本阶段范围） | P4.6 | 后续阶段 |
