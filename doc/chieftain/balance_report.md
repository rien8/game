# 平衡验收报告（P1.9）

> 数据来源：`sim_cli run/matrix/idle/a4/bench`（debug+release 双构建），报告落盘在
> `doc/chieftain/reports/`。所有数字都可复跑：命令写在各节里。

## 0. 验收总表

| 编号 | 内容 | 门槛 | 实测 | 结论 |
| --- | --- | --- | --- | --- |
| **A1** | 首领机器人 1920 局（5 域 × 4 档 × 3 难度 × 32 种子）前 30 天存活 | 全难度 **100%** | **100%**（1920/1920，5.3 s / 8 线程） | ✅ PASS |
| **A2** | 5 年内 ≥1 个分聚落 | 安居/标准 ≥80%、洪荒 ≥60% | **97.8% / 100% / 80.0%**（180 局） | ✅ PASS |
| **A3** | 摆烂对照组（不下指令）洪荒×荒原瘴渊 1 年存活 | ≤50% 且显著低于机器人 | 对照组 **8.3%** vs 机器人 **83.3%**（各 12 局） | ✅ PASS |
| **A4** | 100 年长跑（5 域 × 8 种子，192²） | 不灭绝 / 不触顶 / 聚灵≥1 次/年 / 天罚有发生 | **40/40 局 PASS**：人口 35~44、异兽 300±36、邻族全存活、聚灵 958~964 次/百年、天罚 268~1200 次 | ✅ PASS |
| **A5** | 天罚只命中个体 | 建筑哈希 100% 不变 | 单测 `heaven_tribulation.lightning_only_touches_target_hp_a5`（4 个体 + 2 异兽 + 4 建筑哈希逐项断言） | ✅ PASS |
| **A6** | 确定性 | 同种子同指令 → 每 100 tick hash 逐位一致（跨 Debug/Release） | 单测 `sim_world.determinism_same_seed_same_hash` / `determinism_with_commands`；P1.7 另做过 3 难度 × 8 种子 × 100 tick 的 `/Od` vs `/O2` 逐位比对 | ✅ PASS |
| **A7** | 性能 | 192²、约 1500 族人 + 300 异兽、Release ≤1 ms/tick | **0.18~0.36 ms/tick**（1533~1619 族人、300~381 异兽） | ✅ PASS |
| **A8** | 规范 | AGENT.md §5 四条无输出；`/W4` 零警告；无 godot 头 | `scripts/gate.ps1` G0b/G2 全绿 | ✅ PASS |
| **A9** | 无启迪 | 无天道/调试权柄入口 | `scripts/check-a9.ps1`：0 命中；指令集恰好 13 条 | ✅ PASS |

复跑命令：

```powershell
python -m SCons target=template_release gdext=no -j8
.\build\bin\sim_cli.exe matrix --seeds=32 --size=128 --days=30     --tag=a1_final   # A1
.\build\bin\sim_cli.exe matrix --seeds=3  --size=128 --days=1825   --tag=a2_final   # A2
.\build\bin\sim_cli.exe idle   --seeds=3  --size=128 --days=360    --tag=a3_final   # A3（对照组）
.\build\bin\sim_cli.exe a4     --seeds=8  --size=192               --tag=a4_final   # A4
.\build\bin\sim_cli.exe bench  --size=192 --ticks=180 --repeats=2 --humans=1450     # A7
pwsh -NoProfile -File scripts/gate.ps1 -Full                                        # 全门禁
```

## 1. 调参决策记录（问题 → 改动 → 证据）

| # | 问题 | 改动 | 影响 / 证据 |
| --- | --- | --- | --- |
| Q14 | 采集 0.6 粮/人日 < 1 消耗，基础经济是负循环，5 年长跑全灭 | `FORAGE_GRAIN_PER_WORKER_PER_MILLE` 600 → 7000 → **6000**（最终） | 5 年存活从 0% → 100%（A2 前置条件）；食物缺口改由猎人营地/农田补齐，成为 A3 的区分度来源 |
| Q20 | 先遣队 20 天口粮在大泽/水路绕行下整队饿死 | `VanguardRules::default_supplies` 20 → **40**；`encounter_chance` 150‰ → **100‰** | 大泽 5 年分聚落率 0% → 100%（A2） |
| Q20b | 大泽是水网/岛屿地图，先遣队只会沿轴走、遇水即堵 | 新增 `VanguardRules::water_travel`（独木舟科技后涉水），sim 层按母城科技逐次传入 | 同上；陆地四域行为不变 |
| Q21 | 新聚落库存清零 + 无粮产 → 定居当天饥荒 | sim 层把剩余 `supplies_days × 幸存人数 × settle_grain` 折算成新聚落起始粮 | 分聚落后不再立刻掉人口（A2/A4 稳定） |
| 经济死锁 | 初始 10 石被伐木场吃光后，采石场（需 20 石）永远造不出来 | 采石场 `cost_stone` 20 → **0**、`cost_wood` 25 → 30（用木料搭采石场） | 木/石经济可自举，A2 建造链不再卡死 |
| 住房 | `BASE_CAMP_CAPACITY=4` 时小型氏族上限 12 < 初始 15，出生率恒为 0 | 4 → **8**（小型氏族上限 16） | 人口可增长；A2 的 15 人先遣队门槛可达 |
| Q24 | 天罚阈值 80、初始六维 30~70 且无成长路径 → 100 年 0 次天罚 | `HeavenConfig::stat_threshold` 80 → **68**（同时 `BalanceTuning::tribulation_threshold` 同步）；新增 `attr_growth_per_decade` 调参位（默认 0，留给 P5 成长系统） | A4 天罚 268~1200 次/百年 |
| 兽袭 | 单场兽袭强度不受难度影响（洪荒只是更频繁） | 兽袭结算引入 `difficulty.beast_power_mul`；每只异兽战力 55 → **42**；守卫减伤 100→**120‰**/人；木栅栏 +200‰/座（上限 3）、瞭望塔 +150‰/座（上限 2） | 洪荒更有威胁（A3），同时「建墙的首领」比摆烂更能扛（A3 区分度） |
| A3 压力 | 摆烂对照组在洪荒×瘴渊 1 年存活 100%（环境没压力） | 洪荒档第 30 天后饥荒致死 ×3（`PRIMORDIAL_STARVATION_LATE_MUL=3000`）；采集下调到 6000 后不建食物建筑必饿 | 对照组 **8.3%** vs 机器人 **83.3%** |
| 出生/饥荒 | 人口在 5 年里被兽袭+饥荒磨平，达不到 15 人 | 出生率 2‰ → **3‰**/人/日；饥荒致死 1% → **0.6%** | 5 年人口稳定在 35~44（A4），A2 门槛可达 |
| A7 基准 | 正常开局最多 50 人，无法验证 1500 人性能门 | `StartConfig::extra_population`（仅基准注入，正常开局恒 0）+ `bench --humans=N` | 1533 人 + 377 兽 = **0.18~0.36 ms/tick** |

## 2. 关键机制补强（P1.9 范围内的小缺口，非新玩法）

1. **先遣队水上行军**：`VanguardRules.water_travel` 由 sim 按「母城是否掌握独木舟」逐次传入；
   没有该科技时行为与 P1.6 完全一致（tribe 层不看科技表，保持模块依赖方向）。
2. **防御建筑参与兽袭减伤**：木栅栏/瞭望塔折成减伤权重并入 Q18 的守卫减伤上限，
   让「建造」与「摆烂」在 A3 里产生可测差别。
3. **平衡参数面**：`sim/balance.h` + `sim_cli --set key=value`（14 个参数），
   全部有默认值、越界校验，便于后续阶段继续扫参；`tuning_inventory.md` 已同步。

## 3. 已知偏差与遗留

| 项 | 说明 | 处理 |
| --- | --- | --- |
| A2 口径排除火种流亡者 | 流亡者 3~5 人、无固定建筑，本阶段无法跨过先遣队 15 人门槛；矩阵按 3 个殖民档位统计（Q27） | 在 `run_matrix` 里单列「eligible」聚合并在报告注明；若后续要让流亡者也能扩张，需 P2/P5 的游牧/搬迁机制 |
| 天罚阈值 68 | 设计基线写 80；Phase 1 无属性成长路径，80 阈值下 A4 的「天罚有发生」永远不成立 | 作为 P1.9 参数偏差记录（Q24）；P5 接入成长曲线后应回到 80 |
| 先遣队自动定居 | `step_vanguard` 抵达只发事件，定居由 `SettleVanguard` 指令触发（P1.7 契约） | 机器人按此实现；设计文本措辞差异记录在 Q23 |
| 建筑哈希口径 | A4 的「建筑哈希 100% 不变」由 A5 单测（落雷前后哈希快照）承担，百年长跑不逐 tick 断言 | A5 单测覆盖确定性路径；A4 只验世界级不变量 |

## 4. 平衡基线版本

- 本报告对应 `BalanceTuning{}` 默认值（v2）。任何一项调参都必须重跑 A1–A4 并更新本表。
- 数据表数值改动（采石场/猎人营地/先遣队/天罚阈值）已记录在 commit message 与本报告 §1，
  `interface_freeze.md` 追加「平衡基线 v2」说明（结构未变，仅数值）。
