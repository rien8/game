# P4.6 五域通关验收报告（端到端可玩性）

- 日期：2026-12-01 07:52:06
- 引擎：Godot 4.7.2-stable (official)（headless）
- 核心 / 桥接版本：dahuang-bridge/P3.1 core/data_v1
- 脚本：`game/scripts/playthrough_smoke.gd`（`extends SceneTree`，headless）
- 开局口径：`create_with_setup(seed, domain, 1, 1, 15, [])`（小型氏族 / 标准难度 / 人口 15）
- 时长上限：1825 天；达到 2 座玩家聚落即停。

## 1. 世界运营：五域分聚落

| 域 | seed | 分聚落天数 | 玩家聚落 | 人口 | 首都粮 | 科技 | 入队建筑 | 科研启动 | 先遣队(组建/定居) | 结果 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 沃野平原 | 1020 | 139 | 2 | 17 | 524 | 3 | 6 | 4 | 1/1 | PASS |
| 苍莽山林 | 1151 | 358 | 2 | 15 | 136 | 4 | 6 | 5 | 1/1 | PASS |
| 天堑大泽 | 1282 | 277 | 2 | 17 | 128 | 4 | 6 | 5 | 1/1 | PASS |
| 先天灵脉 | 1413 | 136 | 2 | 17 | 574 | 3 | 6 | 4 | 1/1 | PASS |
| 荒原瘴渊 | 1544 | 178 | 2 | 15 | 113 | 3 | 6 | 4 | 1/1 | PASS |

- 汇总：5/5 域在 1825 天内达到 >= 2 座玩家聚落。
- 策略口径：只调 `submit_command` 的 13 条首领指令（SetLaborPolicy/SetFocus/SetResearch/
  QueueBuild/FormVanguard/SettleVanguard/MoveVanguard）；目标是首都 8 格内的可通行陆地。

## 2. 妖王围猎（configure_enemies 指定穷奇）

| 域 | seed | configure_enemies | 敌方数 | 敌方物种 | is_boss | finished | winner | turns | actions | 结果 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 沃野平原 | 1020 | OK | 1 | 14 穷奇 | true | true | 0 | 46 | 46 | WIN |
| 苍莽山林 | 1151 | OK | 1 | 14 穷奇 | true | true | 0 | 30 | 30 | WIN |
| 天堑大泽 | 1282 | OK | 1 | 14 穷奇 | true | true | 0 | 40 | 40 | WIN |
| 先天灵脉 | 1413 | OK | 1 | 14 穷奇 | true | false | -1 | 3000 | 3000 | LOSS/未结束 |
| 荒原瘴渊 | 1544 | OK | 1 | 14 穷奇 | true | false | -1 | 3000 | 3000 | LOSS/未结束 |

- 妖王胜场：3/5（`DahuangBattle.create(seed, Hunt=0, Large=2, domain)` + `auto_battle(3000)`）。

## 3. 副本战斗

| 域 | seed | finished | winner | turns | actions | 结果 |
| --- | --- | --- | --- | --- | --- | --- |
| 沃野平原 | 1020 | true | 0 | 42 | 42 | WIN |
| 苍莽山林 | 1151 | true | 0 | 26 | 26 | WIN |
| 天堑大泽 | 1282 | true | 0 | 23 | 23 | WIN |
| 先天灵脉 | 1413 | true | 0 | 34 | 34 | WIN |
| 荒原瘴渊 | 1544 | false | -1 | 3000 | 3000 | LOSS/未结束 |

- 副本胜场：4/5（`create(seed, Dungeon=1, Medium=1, domain)`）。

## 4. 结论

- 五域分聚落：5/5 PASS
- 妖王围猎胜场：3/5（断言 >= 3/5）PASS
- 副本胜场：4/5（断言 >= 3/5）PASS
- 命令面：全部世界操作用 `DahuangWorld.submit_command` 的 13 条首领指令完成，
  未出现任何「启迪 / 天道权柄」入口（A9 口径）。

## 5. 已知边界（不伪造结论）

1. **沙盒战斗不回写世界（Q35）**：妖王围猎 / 副本走 `DahuangBattle` 独立沙盒，
   与 P2.8 世界内自动结算（`sim::resolve_tactical_battle`）是平行路径；本报告的战斗结果
   只证明战斗核在五域任何战场上都能完整跑完一局，不回写世界资源 / 人口 / 战果。
2. **Q38 锻造指令缺失**：`submit_command` 仍为 13 条，核心没有 `ForgeItem` kind；
   P4.3 炼器坊维持「12 配方条件预览 + 可否锻造判定」，本阶段未评估新增 kind 13
   （会改 `core/include/sim/**` 冻结头，不在 P4.6 改动边界内）。
3. **A2 口径不含火种流亡者**：`Scale::EmberExiles`（3~5 人）无法跨过先遣队 15 人门槛，
   本验收固定「小型氏族 / 人口 15」，与 P1.9 的 A2 分聚落统计口径一致（Q27）。
4. **个体沙盒战的僵持**：`auto_battle(3000)` 在个别 seed/域可能到达动作上限仍未分胜负
   （winner = -1），本报告按「未胜利」如实记录；世界内围猎由 P2.8 的回合上限判负，不受影响。
5. **先遣队行军兜底**：若先遣队被水/地形卡住超过 20 天，策略用 `MoveVanguard`
   把目标改成当前格使其抵达后立即定居（仍是 13 条公开指令之内，不碰内部状态）。
