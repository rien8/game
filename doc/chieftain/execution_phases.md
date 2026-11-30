# 《大荒天道》阶段型执行计划 v1

> **定位**：本文件是 [chieftain_plan.md](chieftain_plan.md)（下称"设计基线"）的**可执行拆分**，只回答"按什么顺序做、每步做完怎么判合格、谁和谁能并行"。
> **不新增设计**。设计细节仍以 `chieftain_plan.md` + [code_artifact.md](../code_artifact.md) 为准；拆分时发现的设计空白记入 `doc/chieftain/open_questions.md`，不自行发明。
> **基线修订**：若设计基线更新，只需增删本文件的子阶段，不推翻整体节奏。
> **注意**：仓库根目录的 `plan.md` 是**旧的 MVP 设计**，与本文件的"设计基线"不是同一份，不要混用。

| 项 | 值 |
| --- | --- |
| 适用分支 | `feat/chieftain`（从 `main@v0-mvp` 拉出） |
| 拆分粒度 | 31 个子阶段（P0 × 4、Phase 1 × 9、Phase 2 × 8、Phase 3 × 3、Phase 4 × 7 含 P4.0） |
| 单阶段时长 | 0.5～5 人日（超 5 人日必须再拆） |
| 硬约束 | 任何子阶段结束时仓库必须"编译绿 + 单测绿"，不允许半成品跨阶段 |

---

## 1. 拆分原则与阶段门

### 1.1 六条拆分原则

| # | 原则 | 落地含义 |
| --- | --- | --- |
| E1 | **始终可运行** | 每个子阶段结束 `scripts/build-all.bat` 双 target 通过。`WorldSim::step()` 从 P1.2 起就必须存在最小实现，后续模块逐步接入，**不允许把集成留到最后**。 |
| E2 | **门禁可脚本化** | 每个子阶段的出口门写成可执行检查（单测 / CLI 子命令 / 退出码），禁止"看着差不多"。 |
| E3 | **垂直优先** | 先把 `world → agent → tribe → sim → sim_cli run` 的最短链路打通并跑起来，再回头横向加深每个系统。 |
| E4 | **接口冻结** | 三个冻结点（§14.2）之后，公开头只允许**增字段/增函数**，不允许改语义。冻结是并行开发的前提。 |
| E5 | **写域隔离** | 每个子阶段声明 write scope（§11）。并行流之间不得共写同一文件；`sim/commands.h` 与 `data/*` 是强串行点。 |
| E6 | **不新增设计** | 拆分只暴露设计，不发明设计。遇到歧义 → `open_questions.md` → 回填基线。 |

### 1.2 六类阶段门

每个子阶段结束按序过门，全绿才算完成：

| 门 | 名称 | 判据 | 生效范围 |
| --- | --- | --- | --- |
| **G0a** | 编译门 | `scripts/build-all.bat` 双 target（template_debug / template_release）退出码 0 | 全部 |
| **G0b** | 警告门 | `/W4` **零新增警告**（基线在 P0.2 记录，P1.9 前必须清零） | 全部 |
| **G1** | 测试门 | `scripts/test-native.bat` 退出码 0；本子阶段新增的公共函数至少一条断言 | 全部 |
| **G2** | 规范门 | `AGENT.md §5` 四条自检无输出；`core/include/` 下无 godot 头（`bind/` 除外） | 全部 |
| **G3** | 数据门 | 新增配置表 `static_assert` 通过 + `sim_cli data_check` 通过 | P1.1 起 |
| **G4** | 确定性门 | 同种子 + 同指令序列 → `state_hash` 逐位一致（debug 与 release 各跑一遍） | P1.7 起 |
| **G5** | 性能门 | `sim_cli bench` 台账记录，相对上一子阶段劣化 > 10% 必须说明 | P1.8 起 |

### 1.3 子阶段标准形态（Runbook）

```
1. 领取：team_task 认领 → 读本文件对应小节 + 设计基线相关章节
2. 实现：只写声明的 write scope；跨模块改动先改接口再改实现
3. 自检：本地过 G0a/G0b/G1/G2（+ G3~G5 如适用）      ← 不过门不许提交
4. 提交：1 个子阶段 = 1 个 commit（或 1 个 PR）
5. 打标：git tag p<阶段>-gate（如 p1.2-gate）
6. 回填：§15 状态表 + 若发现设计空白 → open_questions.md
```

### 1.4 阶段之间的三条铁律

1. **不许跳门**：上一个子阶段的 gate tag 未打，下一个子阶段不开工（并行流只允许在"已冻结的接口"上提前开工）。
2. **不许攒大改**：单个 commit 超过约 800 行改动就该拆。
3. **不许静默改基线**：改设计必须同步改 `chieftain_plan.md` 并在 §15 记一行变更。

---

## 2. 阶段总览

> 规模：S ≈ 0.5–1 人日，M ≈ 2–3 人日，L ≈ 4–5 人日。"流"见 §9 并行编排。

| ID | 范围 | 主要产出 | 出口门（摘要） | 依赖 | 规模 | 流 |
| --- | --- | --- | --- | --- | --- | --- |
| **P0.1** | 基线与环境 | `v0-mvp` tag、`feat/chieftain`、`scripts/check-env.ps1` | tag 存在 + 环境自检全绿 | — | S | 主 |
| **P0.2** | 构建骨架 | `core_lib` 静态库 + `unit_tests` + `sim_cli` 三目标；gdext 默认关；删 `sandbox` | 双 target 绿，单测 exe 可跑 | P0.1 | M | 主 |
| **P0.3** | 极简单测框架 | `tests/unit/test_main.cpp` + 断言宏 + `--filter` | 自检用例通过且退出码正确 | P0.2 | S | 主 |
| **P0.4** | `map` → `world` 迁移 | `core/{include,src}/world/`；瓦片 golden 对照 | 8 种子瓦片 hash 逐位复现 | P0.2/P0.3 | L | 主 |
| **P1.1** | base + data | `ids/rng/hex/grid/fixed_types/error` + 9 张 `constexpr` 配置表 | G0–G3 + RNG/Hex 性质单测 | P0.4 | M | 主 |
| **P1.2** | world 世界地图 | 五域 Voronoi + 区内 PCG + 灵煞场 + **保底校验器/局部雕刻** | 5 域 × 32 种子保底 100%、连通性、生成 ≤200 ms | P1.1 | L | A |
| **P1.3** | agent 个体 + Utility AI | `Human/Beast/装备/意图` + 打分器（防抖/预约/熔断/黑名单） | 打分确定性、反抖动指标、AI 决策 ≤0.4 ms/tick | P1.1 | L | B |
| **P1.4** | tribe 聚落经营 | 库存/劳力政令/建造/改良/领土/科技/煞气/总督 | 10 年经济不失控、政令可观测、建筑哈希基线 | P1.1/P1.3 | L | B |
| **P1.5** | heaven 聚灵 + 天罚 | 聚灵调度 + 天罚判定/预警/渡劫/落雷/难度分支 | **A5 单测**（建筑哈希 100% 不变）、聚灵 ≥1/年 | P1.2/P1.3 | M | B |
| **P1.6** | 扩张与多聚落 | 先遣队组建/行军/遭遇/定居；分聚落调拨；邻族同指令接口 | 5 年分聚落比例首测、指令错误路径 | P1.4 | M | A |
| **P1.7** | sim 门面 + 指令总线 | `WorldSim::create/step/submit/events/snapshot/state_hash` + `abstract_resolver` | **A6 确定性**（debug/release × 32 种子） | P1.2–P1.6 | M | A |
| **P1.8** | sim_cli + 首领机器人 | `run/matrix/bench/idle` + 5 域机器人 + CSV/MD 报告 | 1920 局跑通、A7 首测、首轮 A1 数据 | P1.7 | M | A |
| **P1.9** | 平衡迭代 + 验收 | 调参 + `balance_report.md` + A1–A9 全量 | **A1 100% / A2 / A3 / A4 / A7 ≤1 ms / A8 / A9** | P1.8 | L | A |
| **P2.1** | tactics 内核骨架 | Hex 棋盘/地形/高度/元素、单位、CTB 时间轴、AP、移动寻路 | CTB 与寻路单测（小棋盘穷举对照） | P1.1/P1.3 | M | C |
| **P2.2** | 结算核心 | 命中（高低差/背侧/射程）、伤害/穿透、架势→击破、ZOC/借机/嘲讽 | 公式表驱动单测 + 确定性 | P2.1 | M | C |
| **P2.3** | 武器/定位/战技/元素 | 30+ 武器表、`derive_role`、四定位机制、元素地形连锁 | 数据 `static_assert`、全组合定位测试、连锁单测 | P2.2 | L | C |
| **P2.4** | 战场生成 | 大地图交战点采样 → hex；13×11～21×17；副本 2～3 层 | 32 种子 × 5 域连通性/无卡死/耗时 | P1.2/P2.3 | M | C |
| **P2.5** | 异兽战棋 AI + 部位 | 威胁表、1–20 号兽 AI、体型 1/3/4/7、`BossPart` 独立时间轴 | 每种兽胜率落设计区间、部位破坏禁技能单测 | P2.4 | L | C |
| **P2.6** | 围猎与副本流程 | 多小队 + 友族同场、贡献度分配、4–6 人副本、层间恢复 | 端到端流程测试、难度分支回写 | P2.5 | M | C |
| **P2.7** | 掉落/锻造/尤里卡 | `LootTable`、部位破坏影响、百工坊、兽纹、首次击杀 +50% | 掉落分布卡方、前置科技校验、尤里卡唯一 | P2.6 | S | C |
| **P2.8** | 自动战斗 + 世界回写 | `battle_ai` AI vs AI、替换 `abstract_resolver`、战果回写 | 自动战斗逐位确定、**A1–A9 战棋核下复跑全绿** | P1.9/P2.7 | M | 合流 |
| **P3.1** | `WorldBridge` | 开局参数/step/指令/渲染缓冲 PackedArray/事件/快照 | headless 365 天推进不异常 | P2.8 | M | D |
| **P3.2** | `BattleBridge` | 棋盘/时间轴/可达范围/技能预览/指令 | 手动指挥一场完整战斗不异常 | P3.1 | M | D |
| **P3.3** | headless 冒烟 + 泄漏检查 | `game/scripts/headless_smoke.gd` 重写；gdext 重新启用 | `scripts/test-headless.bat` 全绿、无 ERR/泄漏 | P3.2 | S | D |
| **P4.0** | 素材管线 | `scripts/prepare_*.py` 更新、asset manifest、缺素材降级 | 全新工作区可从 `assert/` 重建 `game/assets` | P3.3 | M | D |
| **P4.1** | 主菜单 + 开局 UI | 选域/规模/人口滑块/难度/气运消费 | 5 域 × 4 规模均可开局进大地图 | P4.0 | M | D |
| **P4.2** | 大地图渲染 | MultiMesh 实体 + 水墨 ground + 迷雾 + 领土 + 相机 | 192×192 帧率达标、Shader 复用旧素材 | P4.0/P4.1 | L | D |
| **P4.3** | 首领政令坞等 UI | 政令坞/科技树/炼器坊/异兽志/先遣队面板 | 每面板可下达真实指令并回显结果 | P4.2 | L | D |
| **P4.4** | 天罚/聚灵表现 | 劫云、聚灵祥云特效、编年史/事件播报 | 劫云可预警可见、A5 视觉不误伤 | P4.3 | M | D |
| **P4.5** | 战棋场景 + HUD | Hex 场景、时间轴条、技能预览、操作输入 | 手动打完一场围猎无阻塞 | P4.3 | L | D |
| **P4.6** | 五域通关验收 | 端到端可玩性验收报告 | 五域各一局到首分聚落 + 一次妖王围猎 + 一次副本 | P4.1–P4.5 | M | 合流 |

---

## 3. Phase 0 · 基座（4 个子阶段）

> 目标：把仓库从"旧 MVP"切到"能持续开发新模拟核"的状态。**Phase 0 结束时旧 `sandbox` 已消失，`map` 已迁入 `world`，测试与门禁脚本就位。**

### P0.1 基线与环境固化

- **动作**
  1. `git tag v0-mvp main`（回退锚点），`git checkout -b feat/chieftain`。
  2. 把当前 `build/bin/sim_cli.exe` 归档到 `build/archive/v0-mvp/`（后续 golden 对照用，不入库）。
  3. 新增 `scripts/check-env.ps1`：校验 Python ≥3.10 + `python -m SCons` 可用、MSVC VS18/v143、`godot/Godot_v4.7.2*`、`godot-cpp/bin/libgodot-cpp.windows.*.lib`、磁盘余量；逐项打印 PASS/FAIL 并返回退出码。
  4. 新增 `scripts/test-native.bat`（跑 `build/bin/unit_tests.exe`，Phase 0 阶段先只跑框架自检）。
- **出口门**：`v0-mvp` tag 存在；`check-env.ps1` 退出码 0；两个新脚本入库。
- **规模** S。

### P0.2 构建骨架改造

- **动作**
  1. `SConstruct` 引入模块列表常量：`CORE_MODULES = ["base","data","world","tribe","agent","heaven","tactics","sim"]`，按列表编译出 **`core_lib` 静态库**（`build/lib/core_lib.{lib,a}`）。
  2. 新增三个 target：`core_lib`、`sim_cli`、`unit_tests`。CLI 输出改名：release → `build/bin/sim_cli.exe`，debug → `build/bin/sim_cli_dbg.exe`（A6 跨 debug/release 确定性需要两份二进制）。
  3. `gdext` 默认改为 `no`（`scripts/build-all.bat` 显式传 `gdext=no`），Phase 3 再打开。
  4. 删除 `core/include/sandbox/`、`core/src/sandbox/`；`tests/sim_cli/main.cpp` 换成最小 stub（只保留 `dump-tiles` / `version` 子命令）。
  5. `map` 作为**过渡模块**保留在列表中（P0.4 后删除）；`bind` 目录保留但不编译。
  6. 记录 `/W4` 警告基线数量到 `doc/chieftain/warning_baseline.md`。
  7. `scripts/test-headless.bat` 暂时去掉 Godot 两段（改为注释说明"P3.3 恢复"）。
- **出口门**：`build-all.bat` 双 target 绿；`build/bin/unit_tests.exe` 与两个 CLI 二进制产出；`AGENT.md §5` 四检无输出；旧 `sandbox` 目录不存在。
- **规模** M。**风险**：SCons 静态库在 MSVC 下 debug/release 符号串味 → obj 目录必须按 `{target}` 分档（现有 `build/obj/<module>_<tag>/` 结构保留即可）。

### P0.3 极简单测框架

- **动作**
  1. `tests/unit/test_main.cpp`：用例注册表（`REGISTER_TEST(name, fn)`）+ `--filter=<substr>` + 失败汇总；失败退出码 1。
  2. 断言宏：`ASSERT_TRUE/ASSERT_FALSE/ASSERT_EQ/ASSERT_NEAR/ASSERT_OK/ASSERT_ERR/ASSERT_NO_THROW_POLICY`（无第三方）。
  3. 首个用例 `test_harness_selfcheck.cpp`：断言框架自身行为正确（含一条故意失败的 `--filter` 演练，只在文档中记录）。
- **出口门**：G1；`unit_tests.exe --filter=harness` 通过；故意破坏一条断言时退出码为 1。
- **规模** S。

### P0.4 `map` → `world` 迁移 + 瓦片 golden

- **动作**
  1. **先冻结基线**：给旧 `sim_cli` 加 `dump-tiles --seeds=8 --size=128`，把 8 个种子的瓦片数组哈希写入 `tests/golden/tiles_seed<seed>_128.hash`（提交入库）。
  2. 物理迁移：`core/include/map/{map_types,map_config,map_world}.h` → `core/include/world/{map_types,map_config,world_map}.h`；`core/src/map/*` → `core/src/world/{map_pcg,map_evolution,world_map}.cpp` + 私有 `map_noise.h` / `map_internal.h`。
  3. **保留 `MapTile` 的 Biome / SurfaceFlag / prop 字段语义**（`map_ground_ink.gdshader` 与 `props_atlas` 直接复用）。
  4. 把 `rng.h` / `spatial_grid.h` / `names_table.h` 迁到 `core/src/base/`（公开部分 P1.1 收口到 `core/include/base/`）。
  5. 删除 `core/{include,src}/map/`，从 `CORE_MODULES` 移除。
- **出口门**：8 种子瓦片 hash **逐位**复现（`sim_cli dump-tiles` 与 golden 比对自动断言）；目录迁移完成；G0–G2。
- **规模** L。**风险**：迁移中浮点累加顺序或 RNG 调用次数变化导致 hash 漂移 → 迁移时保持遍历顺序与 RNG 调用序列**完全不变**，并用 RNG 计数器断言（`rng.calls()` 在 8 种子下与旧值一致）。

---

## 4. Phase 1 · 纯 C++23 模拟核（P1.1–P1.9）

> 对应设计基线 §4。**Exit = 设计基线 §5 的 A1–A9 全绿**，打 tag `p1-accepted`。

### P1.1 base + data（接口冻结点①）

- **交付物**
  - `core/include/base/`：`ids.h`（`StrongId<Tag>` 强类型 ID、`EntityRef`）、`rng.h`（SplitMix64/PCG + **子系统独立种子流** `rng::stream(Sys)`）、`hex.h`（轴向 q/r，distance/neighbors/ring/line）、`grid.h`（方格 TilePos、方向、Bresenham 直线）、`fixed_types.h`（tile 定点、百分比、毫秒）、`error.h`（`enum class Error` + `to_string`）。
  - `core/include/data/`：`domain_defs.h` `scale_defs.h` `difficulty_defs.h` `species_defs.h` `weapon_defs.h` `skill_defs.h` `item_defs.h` `tech_defs.h` `building_defs.h` `loot_defs.h`，全部 `constexpr` 表 + `static_assert`（ID 引用完整、区间合法、权重非零、档位数与枚举一致）。
  - `sim_cli data_check` 子命令：遍历所有表输出引用图与非法项。
- **出口门**：RNG（同种子同序列、跨流独立、`calls()` 计数稳定）；Hex（distance 三角不等式、`line` 首尾正确、邻居对称）；Grid 邻接对称；`data_check` 退出码 0；**故意破坏一处 `static_assert` 能编译失败**（实验记录入库）；G0–G3。
- **规模** M。**冻结①**：`base/` + `data/` 公开头冻结。

### P1.2 world 世界地图 + 保底校验（流 A）

- **交付物**
  1. `core/include/world/world_map.h`：`WorldMap`（瓦片 SoA 数组、Biome/SurfaceFlag/prop/灵煞场/水域）。
  2. 五域宏观划分：Voronoi + 噪声边界（域面积占比与相邻关系可配）。
  3. 区内 PCG：复用 `map_pcg`（P0.4 迁移版），叠加域模板（地形组合偏置）。
  4. 灵气/煞气场：浮点网格 + 平滑扩散 + 域初值（`base_qi/base_blight`）。
  5. **`spawn_guarantee.h` + 校验器 + 局部雕刻**：按设计基线 §2.1 五条硬校验逐条实现；失败在局部"雕刻"（引水/铺黑土/开谷/架结界/埋遗骸），最多 N 次后换候选点；全局开局保护参数（前 10 天半径 R 不刷潮）。
  6. AI 邻族选点：同一校验器、放宽条件、每族一个域。
  7. `sim_cli world-dump`：ASCII 概览 + 统计（域占比、连通性、资源点数量）+ 可选 PGM 输出便于目视。
- **出口门**：5 域 × 32 种子保底校验 **100% 成功**，平均尝试 ≤8 次、雕刻 ≤3 次；主陆连通率 ≥90%；五域面积占比偏差 ≤±15%；生成耗时 ≤200 ms（192×192）；五条规则各至少一正一反例单测；G0–G3。
- **规模** L。**风险**：雕刻算法把地图改坏（切断裂谷/淹没邻域）→ 雕刻后必须重跑连通性校验，失败则回滚该次雕刻。

### P1.3 agent 个体 + Utility AI（流 B）

- **交付物**
  1. `human.h`（六维、血脉槽 `std::array<...,3>` **仅第 1 槽启用**、装备、伤病/虚弱、武器熟练度、背包）、`beast.h`（物种、阶位、突变词条、领地、兽群成员）、`attributes.h`（派生量：战力/负重/抗性）、`equipment.h`、`intent.h`。
  2. Utility AI 打分器：候选动作生成 → 打分 → 选择；**承诺期（防抖）、预约（防占坑）、超时熔断、临时黑名单**照旧 `sim_human.cpp` 的思路重写。
  3. 兽群与兽袭：按 `difficulty.beast_power_mul` 与"盛世招妖"`threat_attraction` 缩放；掠食兽潮生成；异兽领地行为。
- **出口门**：打分器确定性单测（同输入同输出）；承诺期内不换目标；预约冲突正确降级；熔断与黑名单触发路径覆盖；反抖动指标（同一族人 1 年内目标切换次数）记录基线；**1500 族人 + 300 兽 AI 决策 ≤0.4 ms/tick**（bench）；G0–G3。
- **规模** L。**冻结②**：`agent/` 公开头冻结（`tactics` 流 P2.1 依赖它）。

### P1.4 tribe 聚落经营（流 B）

- **交付物**：`tribe_types.h`（`Tribe`/`Settlement`/`Stock`/`LaborPolicy`/`BuildOrder`/`TileImprovement`/`DevFocus`/`GovernorMode`）、`settlement.h`、`policy.h`；库存与消耗、劳力政令 → 任务权重、建筑与地块改良、领土扩张（半径 1..4）、四主干 × 四时代科技研究、聚居煞气（人口 >80 飙升）、总督 AI（直辖/委任宏观指令）。
- **出口门**：10 年经济长跑无负库存爆表、粮产/消耗落在设计区间；`SetLaborPolicy` 改变任务权重可观测；建筑哈希基线（供 A5）；科技树前置校验；G0–G3。
- **规模** L。

### P1.5 heaven 聚灵 + 个体天罚（流 B）

- **交付物**
  1. `heaven_types.h` / `heaven_law.h`：`QiSurge`（预警 3 天 → 爆发 → 消退，3~5 半径，4 件天材）、`Tribulation`（三九/六九、7 天劫云、逐道落雷、抗雷公式）。
  2. 聚灵调度：每 30~45 天按"全图灵气总量 + 熵"加权随机，**候选点不偏向任何势力**；预警期广播 15 格内 Utility AI 参与争夺。
  3. 天罚判定：人族（任一六维 ≥80 / 血脉三阶门槛）、异兽（进化出新词条或阶位跃升）。
  4. 渡劫准备指令（换装/巫祝增益/避雷图腾/迁移渡劫台）；难度分支（安居/标准 = 道基受损；洪荒 = 陨落 + 雷击舍利）。
  5. **落雷伤害函数只接受 `EntityRef`**，接口层面拿不到建筑/地块句柄；结算前后对聚落建筑做哈希比对。
- **出口门**：**A5 单测通过**（渡劫目标站祭坛，1000 次随机落雷后所有建筑哈希与非目标单位状态不变）；聚灵 ≥1 次/年；100 年内天罚至少发生 1 次；伤害函数签名可编译期验证不可达建筑句柄；G0–G3。
- **规模** M。

### P1.6 扩张与多聚落（流 A）

- **交付物**：`vanguard.h`；`FormVanguard` / `MoveVanguard` / `Settle` 指令（人口 ≥15、木轮推车或独木舟、200 粮 100 木 50 石）；行军遭遇（按 Q5 走抽象结算）；分聚落资源调拨；AI 邻族走**同一套指令接口**。
- **出口门**：5 年分聚落比例首测（脚本化策略，先松后紧：≥60%/50%）；指令错误路径全测（资源不足/人口不足/路径不通/目标被占 → `expected` 错误码正确）；G0–G3。
- **规模** M。

### P1.7 sim 门面 + 指令总线（流 A，接口冻结点③）

- **交付物**：`world_sim.h`（`create(StartConfig)` / `step(n)` / `submit(Command)` / `events()` / `snapshot()` / `state_hash()`）、`commands.h`（`std::variant<SetLaborPolicy, QueueBuild, Improve, Research, SetFocus, FormVanguard, MoveVanguard, Settle, FormSquad, StartHunt, EnterDungeon, PrepareTribulation, ...>`）、`events.h`、`snapshot.h`；`sim/abstract_resolver`（Phase 1 战斗力公式结算，P2.8 被战棋核替换——接口先定好）。
- **说明**：`WorldSim::step()` 在 P1.2 起已有最小实现，本阶段是**正式化**而非首次集成（E1）。
- **出口门**：**A6 确定性**——同种子同指令序列，每 100 tick `state_hash` 一致（debug + release × 32 种子 × 3 难度）；`state_hash` 覆盖完备性（"注入扰动"：改任一字段 hash 必变）；快照往返一致（snapshot → 重建 → hash 相同）；G0–G4。
- **规模** M。**冻结③**：`sim/` 公开头冻结（`bind` 流依赖它）。

### P1.8 sim_cli + 首领机器人 + matrix（流 A）

- **交付物**
  1. `tests/sim_cli/` 重写：`run`（单局逐年摘要）、`matrix`（5 域 × 4 规模 × 3 难度 × 32 种子 = 1920 局，多线程）、`bench`（192×192 / 1500 族 / 300 兽，`--ms-per-tick`）、`idle`（摆烂对照组）、`battle`（预留）、`data_check`。
  2. 每域一套**保底解机器人**（只走公开指令接口）：沃野=农耕+木栅+河畔田+民兵清兽+先遣；山林=谷口筑寨+采石+边打边缩；大泽=渔猎+芦苇+舟运；灵脉=结界内爆科技+灵草；瘴渊=遗骸挖掘+温泉+速攻扩张。
  3. 报告：CSV + Markdown 输出到 `build/reports/`，**同时归档小体积摘要到 `doc/chieftain/reports/`**（`build/` 已被 `.gitignore`，验收证据必须入库）。
- **出口门**：1920 局可跑完并记录耗时；`run/idle/matrix/bench` 四模式退出码 0；报告生成；**A7 首测**（先按 ≤1.5 ms/tick 松门，P1.9 收紧到 1.0）；G0–G5。
- **规模** M。

### P1.9 平衡迭代 + A1–A9 全量验收（流 A）

- **动作**
  1. 加 CLI `key=value` 平衡参数覆盖（设计基线 Q10），便于扫参。
  2. 按下表迭代调参，直到全绿；每轮记录参数变更与指标到 `doc/chieftain/reports/`。
  3. 写 `doc/chieftain/balance_report.md`（含 5 域 × 4 规模 × 3 难度 的存活率热力图、分聚落率、聚灵/天罚频次、性能）。
  4. `/W4` 警告清零；跑一遍 `AGENT.md §5` 全量自检 + A9 grep。
- **出口门（= 设计基线 §5）**

  | 指标 | 阈值 | 本阶段动作 |
  | --- | --- | --- |
  | A1 | 1920 局前 30 天存活 **100%** | 硬指标 |
  | A2 | 5 年内 ≥1 分聚落：安居/标准 ≥80%、洪荒 ≥60% | 硬指标 |
  | A3 | idle 洪荒 × 瘴渊 1 年存活 ≤50% | 硬指标 |
  | A4 | 100 年 × 每域 8 种子：不灭绝、不触顶、聚灵 ≥1/年、天罚发生且建筑哈希 100% 不变 | 硬指标 |
  | A5 | 单测：只命中个体 | P1.5 已过，此处复跑 |
  | A6 | 确定性逐位一致（跨 debug/release） | 硬指标 |
  | A7 | Release ≤1.0 ms/tick | 收紧松门 |
  | A8 | `AGENT.md §5` 四条无输出、`/W4` 零警告、无 godot 头 | 硬指标 |
  | A9 | grep 无"启迪/天道权柄"入口 | 硬指标 |

- **冲突仲裁**：A1 与 A3 冲突时按设计基线优先级——**先保 A1**，再靠加大 30 天之后的压力满足 A3。
- **规模** L（时间盒：≤5 人日；连续两轮无改善则开 `open_questions.md` 讨论是否放宽 A3）。
- 打 tag `p1-accepted`。**Phase 2 解除 C 流阻塞，D 流仍等 P2.8。**

---

## 5. Phase 2 · 纯 C++23 战棋（P2.1–P2.8）

> 对应设计基线 §2.4 / §2.5 / §4（Phase 2 行）。`tactics` 只依赖 `base/data/agent`，**可脱离世界单独单测**。
> **启动条件**：P1.1 冻结 + P1.3 冻结（冻结②）→ 不必等 P1.9。这是本计划最大的并行收益。

### P2.1 tactics 内核骨架（流 C）

- **交付物**：`battle_types.h`（Hex 棋盘、`Terrain`、`Height 0-3`、元素状态 积水/燃烧/毒雾/岩浆、阻挡；`BattleUnit`；`BossPart`）、`battle_sim.h` 骨架、CTB 时间轴（`next_act += 1000 / speed(AGI)`，并列用稳定 tie-break）、4 AP、移动寻路（按地形耗 AP 的 Dijkstra）、可达范围集。
- **出口门**：CTB 顺序与并列 tie-break 确定性单测；移动 AP 消耗表；**寻路与可达范围在 5×5 小棋盘穷举对照**；同种子同序列 begin→end hash 一致；G0–G3。
- **规模** M。

### P2.2 结算核心（流 C）

- **交付物**：命中率（高低差 ±、背击/侧击倍率、射程分段、防御姿态）、伤害（护甲穿透、倍率、元素克制）、架势条 → 击破 → 眩晕、ZOC、借机攻击、嘲讽、待机/防御/撤离格判定；战斗独立 RNG 流（`rng::stream(Sys::Tactics, battle_seed)`）。
- **出口门**：公式**表驱动**单测（输入矩阵 → 预期值，覆盖边界）；ZOC/借机各一组；背击倍率；击破阈值；确定性；G0–G3。
- **规模** M。

### P2.3 武器 / 定位 / 战技 / 元素连锁（流 C）

- **交付物**：`weapon_defs.h` 30+ 武器（类别、tier、距离段、双手、双属性 scaling、3 个专属战技、属性需求、元素/夺能来源）、`skill_defs.h` 战技表与冷却、`derive_role()`、四定位机制（Tank：ZOC/借机/嘲讽；Melee：长柄 2 格/横扫/双持背刺；Ranged：高地射程 +2/弹药切换；Mage：元素地形连锁 水+雷=感电、草+火=焚原）、战斗中换武器 1 AP。
- **出口门**：数据 `static_assert`（scaling 归一、技能 ID 引用、属性需求可达、每武器恰好 3 战技）；`derive_role` 全组合测试；元素连锁单测；**四定位各一套标准战术脚本跑通**；G0–G3。
- **规模** L。

### P2.4 战场生成（流 C）

- **交付物**：`battle_setup.h`；围猎 = 从大地图交战点周围采样 biome/河流/聚落墙体 → 映射 hex；尺寸 13×11～21×17；副本 = 预设模板 + 随机房间、2~3 层嵌套、层间连通。
- **出口门**：32 种子 × 5 域：连通性 100%、出生区隔离、无卡死格、障碍率区间、生成耗时 ≤5 ms；副本层间连接性；G0–G3。
- **规模** M。

### P2.5 异兽战棋 AI + 大型单位 + 部位（流 C）

- **交付物**：`battle_ai.h`；威胁表（伤害 + 嘲讽 + 距离 + 弱点权重）；低智兽受嘲讽、高智兽（九尾等）优先脆皮；1–20 号兽的实现为**数据驱动 + 行为原语组合**（不做 20 份手写 AI）；体型 1/3/4/7 格占位与碰撞；`BossPart[]` 独立血条/技能/时间轴条目，部位破坏禁用对应技能（断翼 → 禁飞）。
- **出口门**：每种兽 vs 标准队伍的胜率落在设计区间并记录（先定义区间，再测）；部位破坏 → 技能禁用单测；7 格单位占位/穿行/推挤测试；G0–G3。
- **规模** L。

### P2.6 围猎与副本流程（流 C）

- **交付物**：多小队 + 可选友族 AI 单位同场；战后按贡献度分配战利品；4–6 人精英副本、背包格（干粮/灵膏/备用武器）、层间不完全回血；胜负判定（击杀/驱逐/全员撤离/倒地）→ 按难度回写大地图个体（安居/标准重伤、洪荒死亡+雷击舍利）。
- **出口门**：程序化指令驱动的端到端流程测试（开局 → 围猎 → 结算 → 回写）；贡献度分配数值正确；撤离与失败分支；难度回写分支；G0–G3。
- **规模** M。

### P2.7 掉落 / 锻造 / 尤里卡（流 C）

- **交付物**：`loot_defs.h` 掉落表（骨/角/鳞/羽/筋/血/核，受部位破坏与击杀方式影响）；百工坊锻造（需科技等级）；"兽纹"临时增益；首次击杀新物种 → 对应科技尤里卡 +50%。
- **出口门**：大样本掉落分布卡方检验通过；锻造前置科技校验；尤里卡只触发一次；G0–G3。
- **规模** S。

### P2.8 自动战斗 + 世界回写 + 复验（合流）

- **交付物**：`battle_ai` 驱动双方 AI vs AI，无渲染快速跑完，结果逐位确定；`abstract_resolver` 被战棋核替换（Q5：玩家相关战斗弹窗选"亲自指挥 / 自动战斗"）。
- **出口门**：自动战斗确定性（同种子同指令 → 战果逐位一致，debug/release 都一样）；**A1–A9 在战棋核下复跑全绿**（P1.9 的矩阵基线必须仍成立）；matrix 耗时记录（战棋核会显著变慢，需要记录新基线）；G0–G5。
- **规模** M。打 tag `p2-accepted`。

---

## 6. Phase 3 · GDExtension 桥接（P3.1–P3.3）

> 启动条件：P2.8 通过 + 冻结③（`sim/` 公开头）已生效。**重新启用 gdext 目标**（P0.2 关闭的那个）。

### P3.1 `WorldBridge`

- **交付物**：`core/include/bind/bind.h` 重写 + `core/src/bind/{register_types,world_bridge}.cpp`；`StartConfig` 参数映射、`step(n)`、`submit()` 指令转发（`expected` → Godot 错误/返回值）、**渲染缓冲用 PackedArray（SoA）**、事件拉取、快照。
- **出口门**：headless 365 天推进无异常；PackedArray 尺寸与 C++ 侧一致（断言）；gdext 双 target（debug/release）构建绿；`core/include/` 下除 `bind/` 外无 godot 头（G2）。
- **规模** M。

### P3.2 `BattleBridge`

- **交付物**：`core/src/bind/battle_bridge.cpp`；棋盘快照、时间轴、当前单位可达范围、技能预览（命中率/伤害预估）、指令（移动/攻击/技能/换武器/撤离）。
- **出口门**：headless 手动指挥打完一场完整战斗，双方数据不回滚；预览值与 `BattleSim` 内部结算一致（不允许两套公式）。
- **规模** M。

### P3.3 headless 冒烟 + 泄漏检查

- **交付物**：重写 `game/scripts/headless_smoke.gd`：开局 → 推进 365 天 → 触发围猎 → 自动 + 手动各打一场 → 回写 → 校验世界 hash；恢复 `scripts/test-headless.bat` 的两段 Godot 检查。
- **出口门**：`scripts/test-headless.bat` 退出码 0；日志无 `ERROR`/`ERR_`；Godot `--headless` 无对象泄漏报告；G0–G2。
- **规模** S。打 tag `p3-accepted`。

---

## 7. Phase 4 · Godot 4 表现（P4.0–P4.6）

> 启动条件：`p3-accepted`。**注意**：`assert/` 与 `doc/google-driver/` 在 `.gitignore` 中属于**本地资产**，全新工作区没有；`game/assets/` 产物入库但源素材不入库 → P4 必须容忍素材缺失（占位降级），否则无法在干净克隆上验证。

### P4.0 素材管线

- **交付物**：更新 `scripts/prepare_map_assets.py` / `prepare_role_assets.py`；新增 `game/assets/source_manifest.json`（记录每张图的来源文件 + 期望尺寸 + 哈希）；缺素材时生成占位图并打 WARN；图集/`.import` 生成流程固化。
- **出口门**：在一个**没有 `assert/`** 的干净副本上跑 `prepare_*` → 占位模式成功产出可运行 assets；在有 `assert/` 时产出真实 assets 且 manifest 哈希匹配。
- **规模** M。

### P4.1 主菜单 + 开局 UI

- **交付物**：`main_menu.tscn`、开局配置面板（域选择 / 4 档规模 / 人口滑块 / 难度 / 天命气运消费：首领词条 / 祖传遗物 / 伴生灵兽 / seed）。
- **出口门**：5 域 × 4 规模 × 3 难度均可开局并进入大地图；气运点校验（超支拒绝、随机域 +25 生效）；中文渲染正常。
- **规模** M。

### P4.2 大地图渲染

- **交付物**：`world.tscn` + `map_renderer.gd` / `entity_renderer.gd` 重写；MultiMesh 实体层、**复用 `map_ground_ink.gdshader` + `props_atlas`**、迷雾（`fog_of_war`）、领土边界、相机缩放/拖拽、选中框。
- **出口门**：192×192 地图帧率达标（1080p ≥60 fps 或既定目标）；水墨 Shader 与旧素材正确显示；迷雾与领土随时间更新无闪烁。
- **规模** L。

### P4.3 首领政令坞等 UI

- **交付物**：政令坞（劳力配比/建造/改良/科技/先遣队/点名精英编队）、科技树面板、炼器坊、异兽志（图鉴 + 掉落来源）、先遣队面板、聚落切换。
- **出口门**：每个面板都能下达**真实指令**并回显 `CommandAck` / 错误码；无瞬时分配（`_process` 内不 new/拼接字符串）。
- **规模** L。

### P4.4 天罚 / 聚灵表现 + 编年史

- **交付物**：聚灵五色祥云（预警 → 爆发 → 消退）、劫云与落雷特效、渡劫倒计时提示、编年史/事件播报面板。
- **出口门**：7 天预警期视觉可辨；落雷特效**不接触建筑与平民**（A5 的视觉一致性）；编年史可回看至少 100 年事件。
- **规模** M。

### P4.5 战棋场景 + HUD

- **交付物**：`tactics.tscn`、Hex 渲染与高亮、CTB 时间轴条、技能/物品栏、预览数值显示、撤离格提示、战斗结算面板。
- **出口门**：手动打完一场围猎无阻塞/无死 UI；时间轴推进与 `BattleBridge` 一致；键鼠操作全可控。
- **规模** L。

### P4.6 五域通关验收

- **交付物**：`doc/chieftain/playtest_report.md`（五域各一局的录屏/截图 + 检查表）。
- **出口门**：五域各一局，每局至少达成——首个分聚落建立 + 一次妖王围猎 + 一次副本；无阻断性 bug（P0/P1 级为 0）。打 tag `p4-accepted` / `v1.0-playable`。

---

## 8. Phase 5+ 边界（不拆分，仅列进入条件）

不纳入本执行计划。进入条件：`p4-accepted` + 设计基线明确写出血脉三槽/40 年量劫/太古灾厄/人族外交/CSV 热调的验收细则。

现在只需在数据结构上**预留字段**（`Human::bloodline_slots[3]`、`Tribulation` 已支持、`Tribe::relation`、日历纪元、`save_version`），不在 Phase 1–4 实现逻辑。

---

## 9. 依赖图与并行编排

### 9.1 依赖图

```text
P0.1 → P0.2 → P0.3
              └→ P0.4 → P1.1 ─┬──────────────────────────────────────────┐
                                │                                          │
                                ├─[流A] P1.2 world ────────────┐          │
                                ├─[流B] P1.3 agent ─┬─ P1.4 ──┴─ P1.6 ──┐ │
                                │                   └─ P1.5 ──────────────┤ │
                                │                                        └─┴→ P1.7 → P1.8 → P1.9 ══[P1门]
                                └─[流C] P2.1 → P2.2 → P2.3 → P2.4 → P2.5 → P2.6 → P2.7 ──┐
                                                                                        │
                                          P2.8 ← (P1.9 矩阵基线) ─────────────────────────┘
                                          P2.8 ══[P2门]══ → P3.1 → P3.2 → P3.3 ══[P3门]══
                                          → P4.0 → P4.1 → P4.2 → P4.3 ─┬→ P4.4 ─┐
                                                                       └→ P4.5 ─┴→ P4.6 ══[P4门]
```

### 9.2 并行流

| 流 | 内容 | 起始条件 | 写域（独占） |
| --- | --- | --- | --- |
| **主** | P0.x | 立即 | `SConstruct`、`tests/unit/`、`scripts/`、`core/{include,src}/world/`（P0.4） |
| **A** | P1.2 → P1.6 → P1.7 → P1.8 → P1.9 | P1.1 冻结 | `core/{include,src}/world/`、`core/{include,src}/sim/`、`tests/sim_cli/`、`doc/chieftain/reports/` |
| **B** | P1.3 → P1.4/P1.5 | P1.1 冻结 | `core/{include,src}/agent/`、`tribe/`、`heaven/` |
| **C** | P2.1 → P2.3 → P2.7（+P2.8 合流） | P1.1 + P1.3 冻结 | `core/{include,src}/tactics/`、`tests/unit/test_tactics_*` |
| **D** | P4.x | P3.3 | `game/**`、`scripts/prepare_*.py` |

### 9.3 关键路径

`P0 → P1.1 → P1.3 → P1.4 → P1.6 → P1.7 → P1.8 → P1.9 → P2.8 → P3.3 → P4.6`

### 9.4 三条并行收益点（必须用上）

1. **流 C 提前启动**：`tactics` 只依赖 `base/data/agent`。P1.3 冻结后即可开 P2.1–P2.3，与 P1.4–P1.9 重叠，可省约 8–10 人日。
2. **流 A 与流 B 天然正交**：`world` 与 `agent` 之间只通过 `WorldMap`（只读）+ `TilePos` 交互，可同时开工。
3. **P4.2 与 P4.5**：地图渲染与战棋场景脚本互不共写文件，可并行（但都要等 P4.3 的面板数据契约，所以面板契约要早于两个渲染任务定义）。

### 9.5 串行点（不可并行）

| 文件 | 原因 | 处理 |
| --- | --- | --- |
| `core/include/sim/commands.h` | 所有流都要加指令 | 只在 P1.6/P1.7 单点修改；其他流提"指令需求单"由 A 流代改 |
| `core/include/data/*` | 配置表是全系统单一真相 | 冻结后只增不改；平衡调参统一在 P1.9 单点进行 |
| `SConstruct` | 构建入口 | 仅 P0.2 / P3.1 两次改动，改动时冻结其他流提交 |
| `tests/sim_cli/main.cpp` | 单文件 CLI 入口 | P1.8 一次性重写；此前各流只加 `--xxx` 子命令并在各自 commit 内完成 |

---

## 10. 验收指标 → 阶段门映射

| 指标 | 首次可测 | 正式验收门 | 说明 |
| --- | --- | --- | --- |
| A1 存活 100% | P1.8（首轮数据） | **P1.9**，P2.8 复验 | 1920 局前 30 天 |
| A2 分聚落比例 | P1.6 | **P1.9** | 安居/标准 ≥80%、洪荒 ≥60% |
| A3 对照组 ≤50% | P1.8 | **P1.9** | idle 洪荒 × 瘴渊 |
| A4 100 年长跑 | — | **P1.9** | 含建筑哈希不变量 |
| A5 天罚只命中个体 | **P1.5** | P1.9 复跑 | 单测形式 |
| A6 确定性 | **P1.7** | P1.9 / **P2.8** | debug + release 双跑 |
| A7 性能 ≤1 ms/tick | P1.8（松门 1.5） | **P1.9** | P2.8 记录战棋核新基线 |
| A8 规范 | 每个子阶段 | **P1.9** | 连续检查 |
| A9 无启迪 | P1.1 起 grep | **P1.9** | 连续检查 |
| 战棋单测（移动/ZOC/高低差/连锁/部位/CTB） | P2.1–P2.5 | **P2.8** | 设计基线 Phase 2 验收行 |
| 每种异兽胜率区间 | P2.5 | **P2.8** | 先定义区间再测 |
| 自动战斗确定性 | P2.8 | **P2.8** | 逐位一致 |
| headless 冒烟 | — | **P3.3** | 开局→365 天→围猎→两种打法→回写 |

---

## 11. 任务板落地（ready-to-create）

> 用 `team_task_create` 建 31 条任务，粒度 = 子阶段。**不要**把单测/单文件拆成独立任务——细粒度由 owner 在子阶段内自管。

| 任务 subject | write_scopes | blocked_by |
| --- | --- | --- |
| P0.1 基线与环境固化 | `scripts/` | — |
| P0.2 构建骨架改造（core_lib/unit_tests/sim_cli） | `SConstruct`, `scripts/`, `tests/sim_cli/`, `core/src/sandbox/`, `core/include/sandbox/` | P0.1 |
| P0.3 极简单测框架 | `tests/unit/`, `scripts/test-native.bat` | P0.2 |
| P0.4 map→world 迁移 + 瓦片 golden | `core/include/world/`, `core/src/world/`, `tests/golden/` | P0.2, P0.3 |
| P1.1 base + data | `core/include/base/`, `core/include/data/`, `core/src/base/`, `core/src/data/` | P0.4 |
| P1.2 world 世界地图 + 保底校验 | `core/{include,src}/world/` | P1.1 |
| P1.3 agent 个体 + Utility AI | `core/{include,src}/agent/` | P1.1 |
| P1.4 tribe 聚落经营 | `core/{include,src}/tribe/` | P1.1, P1.3 |
| P1.5 heaven 聚灵 + 天罚 | `core/{include,src}/heaven/` | P1.2, P1.3 |
| P1.6 扩张与多聚落 | `core/{include,src}/tribe/`（vanguard）, `core/include/sim/commands.h` | P1.4 |
| P1.7 sim 门面 + 指令总线 | `core/{include,src}/sim/` | P1.2–P1.6 |
| P1.8 sim_cli + 首领机器人 + matrix | `tests/sim_cli/`, `doc/chieftain/reports/` | P1.7 |
| P1.9 平衡迭代 + A1–A9 验收 | `core/include/data/`, `doc/chieftain/` | P1.8 |
| P2.1 tactics 内核骨架 | `core/{include,src}/tactics/` | P1.1, P1.3 |
| P2.2 结算核心 | `core/{include,src}/tactics/` | P2.1 |
| P2.3 武器/定位/战技/元素 | `core/{include,src}/tactics/`, `core/include/data/weapon_defs.h` | P2.2 |
| P2.4 战场生成 | `core/{include,src}/tactics/` | P1.2, P2.3 |
| P2.5 异兽战棋 AI + 部位 | `core/{include,src}/tactics/`, `core/include/data/species_defs.h` | P2.4 |
| P2.6 围猎与副本流程 | `core/{include,src}/tactics/` | P2.5 |
| P2.7 掉落/锻造/尤里卡 | `core/include/data/loot_defs.h`, `core/src/tactics/` | P2.6 |
| P2.8 自动战斗 + 世界回写 + 复验 | `core/src/tactics/`, `core/src/sim/` | P1.9, P2.7 |
| P3.1 WorldBridge | `core/{include,src}/bind/`, `SConstruct` | P2.8 |
| P3.2 BattleBridge | `core/src/bind/` | P3.1 |
| P3.3 headless 冒烟 + 泄漏检查 | `game/scripts/`, `scripts/test-headless.bat` | P3.2 |
| P4.0 素材管线 | `scripts/prepare_*.py`, `game/assets/source_manifest.json` | P3.3 |
| P4.1 主菜单 + 开局 UI | `game/scenes/`, `game/scripts/ui/` | P4.0 |
| P4.2 大地图渲染 | `game/scripts/world/`, `game/shaders/` | P4.1 |
| P4.3 首领政令坞等 UI | `game/scenes/ui/`, `game/scripts/ui/` | P4.2 |
| P4.4 天罚/聚灵表现 + 编年史 | `game/scripts/ui/`, `game/shaders/` | P4.3 |
| P4.5 战棋场景 + HUD | `game/scenes/tactics.tscn`, `game/scripts/tactics/` | P4.3 |
| P4.6 五域通关验收 | `doc/chieftain/playtest_report.md` | P4.1–P4.5 |

---

## 12. 风险登记与回退

| ID | 风险 | 概率 | 影响 | 缓解 | 回退 |
| --- | --- | --- | --- | --- | --- |
| R01 | godot-cpp 4.5 与 C++23 在 `bind/` 冲突 | 中 | 阻断 P3 | `bind/` 只用 C++20 子集，全量 C++23 留在 core；冲突特性单独降级并注释 | 降级该特性，不回退标准（AGENT.md §1.1） |
| R02 | debug/release 确定性漂移（浮点/容器迭代序） | 高 | A6 失败 | hash 关键量用整型定点；逻辑遍历按 ID 排序；禁止 `unordered_map` 迭代进入逻辑；容器 `reserve` 预分配 | 把漂移路径改成定点/排序后复跑 |
| R03 | 1 ms/tick 性能不达标 | 中 | A7 失败 | SoA + 索引池 + 预分配；P1.3/P1.8 两次 bench 门尽早暴露 | 分帧更新（AI 每 4 tick 一次）需回填设计基线，不可静默改 |
| R04 | A1 与 A3 互相冲突 | 高 | 平衡卡死 | 设计基线已定优先级：**先保 A1** | 加大 30 天后压力；仍不行 → open_questions |
| R05 | map 迁移语义漂移 | 中 | 素材/Shader 不匹配 | 瓦片 golden hash + RNG 计数器断言 | 保持旧 `map` 目录直到 P0.4 门通过 |
| R06 | 本地资产缺失（`assert/` 被 ignore） | 高 | P4 无法在干净克隆验证 | P4.0 的 manifest + 占位降级 | 素材缺失时占位图仍可跑通流程 |
| R07 | 20 种异兽 AI 内容量爆炸 | 高 | P2.5 超期 | 数据驱动 + 行为原语组合（移动/冲锋/远程/召唤/领域/部位技能），禁止 20 份手写 | 先做 1–8 号，9–20 分两批 |
| R08 | 平衡迭代无底洞 | 中 | P1.9 拖期 | 时间盒 ≤5 人日 + CLI 参数扫参 | 连续两轮无改善 → 记录偏差并申请放宽 A3 |
| R09 | 阶段回退成本 | 低 | 返工 | 每子阶段 gate tag | `git revert` 到上一个 gate tag |
| R10 | 接口漂移破坏并行 | 中 | 流间冲突 | 三个冻结点 + 版本号；冻结后只增不改 | 破坏性改动排到阶段末，统一升级 |

---

## 13. 工作量粗估

> 假设：1 名熟悉本仓库的 C++ 工程师（可用 AI agent 辅助），不含等待评审。**不作为承诺**，仅用于排期。

| 阶段 | 子阶段数 | 粗估人日（串行） | 关键不确定性 |
| --- | --- | --- | --- |
| P0 基座 | 4 | 4–5 | SCons 静态库改造 |
| P1 模拟核 | 9 | 28–34 | P1.2 保底算法、P1.9 平衡 |
| P2 战棋 | 8 | 22–27 | P2.5 异兽 AI、P2.8 复验 |
| P3 桥接 | 3 | 5–7 | godot-cpp 兼容 |
| **MVP 小计（P0–P3）** | 24 | **59–73** | |
| P4 表现 | 7 | 12–16 | 美术管线、UI 工作量 |
| **全量小计** | 31 | **71–89** | |

**并行后日历日**（流 A/B/C 三线 + 后期 D 线）：MVP 约 **25–30 个日历日**；含 P4 约 **35–42 个日历日**。

**矩阵测试耗时单独预算**：1920 局 × 30 天 + 100 年长跑（每域 8 种子）在 Release 下应控制在 15 分钟内，否则 P1.9 的迭代效率会崩（`matrix --jobs=N` 必须多线程）。

---

## 14. 变更管理

### 14.1 设计缺口的处理

遇到设计基线没写清的细节（例如"部落威望"如何量化、副本层间回血比例）：
1. 记入 `doc/chieftain/open_questions.md`（问题 + 可选方案 + 阻塞的子阶段）。
2. 能绕过的先按最保守方案实现并在代码注释加 `TODO(Q-id)`。
3. 真正阻塞的，回填 `chieftain_plan.md` 后再继续——**不在执行文档里定设计**。

### 14.2 三个接口冻结点

| 冻结点 | 时点 | 冻结内容 | 之后规则 |
| --- | --- | --- | --- |
| **①** | P1.1 出口 | `core/include/base/*`、`core/include/data/*` | 只增字段/枚举值；改语义需同时改设计基线并 bump `data_version` |
| **②** | P1.3 出口 | `core/include/agent/*` | 同上；`tactics` 流据此并行开工 |
| **③** | P1.7 出口 | `core/include/sim/*` | 同上；`bind` 流据此开工 |

冻结记录写入 `doc/chieftain/interface_freeze.md`（时点 + 头文件清单 + 当时的 `state_hash` 基线）。

### 14.3 计划漂移

- 任一子阶段实际耗时超过估算 **2 倍** → 停手重拆该子阶段（拆成 2–3 个更小的），而不是顺延整个计划。
- 任何"设计基线变更"必须在 §15 状态表追加一行变更记录（日期 / 章节 / 原因）。

---

## 15. 执行状态表（每完成一个子阶段回填）

> **31/31 子阶段全部完成**（2026-12-01）。门禁：`pwsh -File scripts\gate.ps1` = 9/9，
> `gate.ps1 -Full` = **15/15**（含 A4 百年、A7 性能、headless 冒烟、五域通关）；native 单测 **257/257**。
> 设计/实现空白见 `open_questions.md`（Q01–Q39），平衡结论见 `balance_report.md`，可玩性验收见 `reports/p46_playthrough.md`。

| ID | 状态 | gate tag | 完成日期 | 指标快照 / 备注 |
| --- | --- | --- | --- | --- |
| P0.1 | ✅ 完成 | `p0.1-gate` | 2026-12-01 | `v0-mvp` tag + `feat/chieftain`；`check-env.ps1` 全绿 |
| P0.2 | ✅ 完成 | `p0.2-gate` | 2026-12-01 | `core_lib` + `sim_cli[_dbg]` + `unit_tests[_dbg]`；gdext 关闭；`/W4` 0 警告 |
| P0.3 | ✅ 完成 | `p0.3-gate` | 2026-12-01 | 4 条框架自检绿；故意失败 → exit 1 已验证 |
| P0.4 | ✅ 完成 | `p0.4-gate` | 2026-12-01 | 瓦片 golden **8/8** 逐位复现（debug + release）；`map`→`world` 完成 |
| P1.1 | ✅ 完成 | `p1.1-gate` | 2026-12-01 | base/ 7 头 + data/ 12 表；`data_check` 878 项；单测 51 条；冻结点① |
| P1.2 | ✅ 完成 | `p1.2-gate` | 2026-12-01 | 五域占比 0.200；5×32 种子保底 **100%**（1 候选 / 0.99 雕刻）；`world_dump` 可视化 |
| P1.3 | ✅ 完成 | `p1.3-gate` | 2026-12-01 | agent 模块 2938 行；38 单测；AI 0.37–0.50 ms/tick（1500+300）；冻结点② |
| P1.4 | ✅ 完成 | `p1.4-gate` | 2026-12-01 | tribe 模块 2414 行；26 单测；10 年经济不出现负库存；`building_hash` 基线 |
| P1.5 | ✅ 完成 | `p1.5-gate` | 2026-12-01 | heaven 912 行；15 单测；A5 只命中个体不变量 |
| P1.6 | ✅ 完成 | `p1.6-gate` | 2026-12-01 | vanguard 1381 行；11 单测；行军/遭遇/定居/调拨 |
| P1.7 | ✅ 完成 | `p1.7-gate` | 2026-12-01 | WorldSim 2251 行 + 14 单测；A6 跨 debug/release 逐位一致；冻结点③ |
| P1.8 | ✅ 完成 | `p1.8-gate` | 2026-12-01 | run/matrix/idle/bench + 五域机器人；**A1 全量 1920 局 100%**；A7 0.28 ms/tick |
| P1.9 | ✅ 完成 | `p1.9-gate` | 2026-12-01 | 平衡基线 v2：**A1 100% / A2 PASS / A3 8.3% vs 83.3% / A4 40/40 / A5 / A6 / A7 0.18 ms / A8 / A9** |
| P2.1 | ✅ 完成 | `p2.1-gate` | 2026-12-01 | Hex 棋盘 + CTB + Dijkstra 寻路（13 单测，与 Bellman-Ford 穷举一致） |
| P2.2 | ✅ 完成 | `p2.2-gate` | 2026-12-01 | 命中/伤害/架势/ZOC/借机/元素连锁（16 单测） |
| P2.3 | ✅ 完成 | `p2.3-gate` | 2026-12-01 | 四定位钩子 + 换装 1 AP + 技能栏跟随武器（含在 P2.2 的 16 条内） |
| P2.4 | ✅ 完成 | `p2.4-gate` | 2026-12-01 | battlefield 1457 行 + 12 单测；5 域×32 种子连通/无孤岛；3120 场压测 0 失败 |
| P2.5 | ✅ 完成 | `p2.5-gate` | 2026-12-01 | battle_ai/boss_part 1298 行 + 15 单测；威胁表/部位破坏禁技与断翼；`BattleUnit` 只增 11 行 |
| P2.6 | ✅ 完成 | `p2.6-gate` | 2026-12-01 | hunt_flow 1169 行 + 15 单测；围猎/贡献度/妖王部位/2~3 层副本；12v8 release 10 ms |
| P2.7 | ✅ 完成 | `p2.7-gate` | 2026-12-01 | forge_defs 12 配方 + 10 兽纹 + 24 尤里卡映射；loot_flow 443 行 + 14 单测 |
| P2.8 | ✅ 完成 | `p2.8-gate` | 2026-12-01 | battle_hook 702 行 + 12 单测；`--tactics` 下 A1/A2/A4 全绿；默认路径 A7 0.196 ms/tick |
| P3.1 | ✅ 完成 | `p3.1-gate` | 2026-12-01 | bind 模块 1047 行；`DahuangWorld` dll 583/550 KiB；headless 冒烟 `tick=30 humans=41` |
| P3.2 | ✅ 完成 | `p3.2-gate` | 2026-12-01 | battle_bridge 1918 行；手动指挥 30 回合打完；自动战/确定性/技能预览全过 |
| P3.3 | ✅ 完成 | `p3.3-gate` | 2026-12-01 | headless_smoke 266 行；test-headless 4 smoke + 泄漏闸门；build-all 默认 gdext |
| P4.0 | ✅ 完成 | `p4.0-gate` | 2026-12-01 | 素材管线 995 行 + 36 条 manifest（19 真实/17 占位）；幂等/--check/降级全过 |
| P4.1 | ✅ 完成 | `p4.1-gate` | 2026-12-01 | menu/world_shell 1217 行；5 域×4 规模冒烟 377 断言；气运账本与核心一致 |
| P4.2 | ✅ 完成 | `p4.2-gate` | 2026-12-01 | map_renderer 739 行 + 水墨 shader/迷雾/领土/相机；refresh 7.8 ms、**FPS 115** |
| P4.3 | ✅ 完成 | `p4.3-gate` | 2026-12-01 | 5 面板 2541 行 + bind 只增 `catalogs()`/`settlement_detail()`；真实指令回执 |
| P4.4 | ✅ 完成 | `p4.4-gate` | 2026-12-01 | fx_layer 786 行；劫云/祥云/落雷；A5 视觉不误伤；编年史三色播报；FPS 97.5 |
| P4.5 | ✅ 完成 | `p4.5-gate` | 2026-12-01 | tactics.tscn + hex_view 693 行 + 控制器 1318 行；手动 39 步打完；FPS 90.4 |
| P4.6 | ✅ 完成 | `p4.6-gate` | 2026-12-01 | 五域通关 5/5（136~358 天）、妖王 3/5、副本 4/5；gate -Full **15/15**；`p46_playthrough.md` |

### 15.1 阶段收口

| 阶段 | 子阶段 | 状态 | 关键证据 |
| --- | --- | --- | --- |
| Phase 0 基座 | P0.1–P0.4 | ✅ 4/4 | 构建/单测/golden/map→world 迁移 |
| Phase 1 模拟核 | P1.1–P1.9 | ✅ 9/9 | A1–A9 全绿（1920 局 / A2 / A3 / 百年 A4 / A7 0.18 ms） |
| Phase 2 战棋核 | P2.1–P2.8 | ✅ 8/8 | 战棋 3 层（棋盘/结算/定位）+ 战场生成 + AI + 流程 + 掉落 + 世界接线 |
| Phase 3 桥接 | P3.1–P3.3 | ✅ 3/3 | GDExtension 两桥 + headless 冒烟链 + 泄漏闸门 |
| Phase 4 表现 | P4.0–P4.6 | ✅ 7/7 | 素材/菜单/大地图/面板/特效/战棋场景/五域通关 |
## 附录 A · P0 第一批动作（可直接执行）

```powershell
# 1) 基线锚点
git tag v0-mvp main
git checkout -b feat/chieftain

# 2) 环境自检
pwsh -File scripts/check-env.ps1

# 3) 构建骨架（P0.2 完成后）
python -m SCons target=template_debug gdext=no cli=yes -j8
python -m SCons target=template_release gdext=no cli=yes -j8

# 4) 单测
.\build\bin\unit_tests.exe --filter=harness

# 5) 瓦片 golden 对照（P0.4 完成后）
.\build\bin\sim_cli.exe dump-tiles --seeds=8 --size=128 --check-golden
```

**P0 完成判定（一页检查表）**
- [ ] `v0-mvp` tag 存在，`feat/chieftain` 已建
- [ ] `scripts/check-env.ps1` 退出码 0
- [ ] `build-all.bat` 双 target 绿
- [ ] `core/src/sandbox/` 与 `core/src/map/` 均不存在
- [ ] `unit_tests.exe` 可跑且 `--filter` 生效
- [ ] `dump-tiles --check-golden` 8/8 通过
- [ ] `AGENT.md §5` 四条自检无输出
- [ ] `/W4` 警告基线已记录
