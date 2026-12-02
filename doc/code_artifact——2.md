# 《大荒天道》渐进式游戏引导系统 — Antigravity 执行指令

请为《大荒天道》设计并落地一套**“分阶段渐进引导 + 事件触发（Just-in-Time）+ 轻量化部族要务清单”**的新手引导系统，严格遵循项目既有的三层解耦架构与水墨轻奢视觉规范。

---

## 一、 核心硬性约束

1. **三层解耦严守**：
   - `cpp_core/`（纯 C++23）**严禁**包含任何引导文案、UI 状态或教程步骤逻辑，仅提供极简的“新手保底开局”参数、里程碑事件发射与状态快照查询。
   - 全部引导状态机、步骤配置、高亮表现与存档进度均落在 `godot_project/` 中，做到数据驱动（修改 `tutorial_steps.json` 无需重编 C++）。
2. **防卡死（状态优先于事件）**：
   - 每个线性引导步骤进入时，必须先通过状态快照检查“玩家是否已经提前完成该目标”（例如在引导弹出前就已选好发展方向或装好武器）；若已满足，立刻触发盖章完成并跳至下一步，绝不允许流程卡死。
3. **不锁死全屏与自动暂停保护**：
   - 尽量使用局部鎏金呼吸高亮框，**不强锁全屏黑幕**；仅在弹出重要机制说明卡（如首次进入战棋、首次天罚预警）时自动暂停大世界时钟，关闭弹窗后恢复玩家原本的倍速。
4. **水墨轻奢 UI 复用**：
   - 复用 `godot_project/assets/ui/` 下既有素材（如 `panel_nine_slice_ink.png`、`deco_gold_divider.png`、`deco_cinnabar_seal.png`、`btn_ink_normal.png`、`btn_ink_active.png`）与配色规范（玄墨黑 `#121417`、鎏金香槟 `#D4B475`、宣纸白 `#F0EBE1`、翠玉青 `#4EA88F`、印泥朱 `#C84B31`）。

---

## 二、 `cpp_core/` 与 `gdextension/` 最小化改动清单

### 1. `cpp_core/` 模拟核改动
- **新手保底开局开关**：
  - 在 `WorldSim::init_world(..., bool tutorial_safe_start = false)` 中新增布尔参数。
  - 当 `tutorial_safe_start == true` 时，保证两件事（避免纯随机导致引导卡死）：
    1. 开局第 1~2 分钟内，在玩家主聚落视野边缘稳定刷出 1 头低威胁度《山海经》异兽（如幼年/落单凶兽）作为“首猎目标”。
    2. 全图第 1 次 AI 天道“随机聚灵”事件，必定落在距离主聚落步行可达的近距离区域，而非地图另一端。
- **里程碑事件发射**：
  - 在 `EventLog` 事件枚举中补充或复用以下里程碑类型（供 Godot 触发 Just-in-Time 引导）：
    - `MILESTONE_FIRST_SPIRIT_GATHER`（首次触发野外随机聚灵，附带坐标）
    - `MILESTONE_FIRST_TRIBULATION_WARN`（首次触发个体/异兽天罚雷劫预警，附带坐标与目标类型）
    - `MILESTONE_FIRST_BATTLE_WIN`（首次战棋围猎胜利）
    - `MILESTONE_FIRST_SUB_TRIBE_BUILT`（首次由先遣者建成新聚落）

### 2. `gdextension/` 桥接层（`WorldBridge`）接口扩展
向 GDScript 暴露以下接口（保持 Godot 原生类型）：
- 更新 `init_world(...)` 签名，透传 `tutorial_safe_start: bool`。
- 新增 `get_tutorial_state_snapshot() -> Dictionary`：返回用于防卡死判定的只读状态字典：
  ```gdscript
  {
      "has_selected_focus": bool,       # 是否已选择部族优先发展方向
      "equipped_weapon_roles": int,     # 当前已装备武器的不同定位数量（或已装备人数）
      "battles_won": int,               # 已获胜的战棋战斗次数
      "has_crafted_or_imprinted": bool, # 是否已完成至少一次锻造武器或血脉/兽纹铭刻
      "sub_tribe_count": int,           # 分聚落数量
      "has_surplus_for_vanguard": bool  # 资源与人口是否已满足派遣先遣者条件
  }
  ```
- 复用现有 `pop_event_logs() -> Array` 透传上述 `MILESTONE_*` 事件。
- （可选）新增 `grant_tutorial_reward(food: float, wood: float)`：每完成一条主线要务时给予少量起步物资奖励。

---

## 三、 `godot_project/` 引导状态机设计（`TutorialManager.gd`）

请创建 Autoload 单例 `scripts/tutorial/tutorial_manager.gd`，采用 **双轨制状态机**：

1. **主线要务轨道（Linear Track）**：
   - 按顺序推进开局核心教学步（镜头倍速 → 确立发展方向 → 战前配装 → 首战战棋 → 战后夺能锻造/铭刻），展示在屏幕右侧/左上可折叠的「部族要务」小清单中。
2. **事件触发轨道（Just-in-Time Track）**：
   - 与主线并行，监听 `WorldBridge.pop_event_logs()` 或资源快照；当世界首次发生「随机聚灵」「先遣者解锁」「个体天罚预警」时，弹出单条轻量水墨说明卡（并定位镜头/高亮提示），每个 JIT 事件在单个存档中仅触发一次。
3. **关键能力**：
   - `start_tutorial(skip: bool)`：从开局定制页接收是否勾选「跳过新手引导（老首领模式）」。
   - `pause_for_tip()` / `resume_after_tip()`：记录弹窗前的游戏倍速（`saved_speed`），弹窗时切为 `0`（暂停），关闭后恢复 `saved_speed`。
   - `serialize_progress() -> Dictionary` / `load_progress(data: Dictionary)`：将当前主线 `current_step_id`、已完成的 `completed_steps` 与已看过的 `seen_jit_ids` 纳入游戏存档，防止读档重复弹窗。
   - **UI 节点解耦注册**：各 UI 面板在 `_ready()` 中调用 `TutorialManager.register_target("btn_focus_panel", self)` 注册高亮锚点，避免 `TutorialManager` 写死脆弱的节点绝对路径。

---

## 四、 数据驱动配置表（`godot_project/data/tutorial_steps.json`）

请创建以下完整配置表并由 `TutorialManager` 加载解析：

```json
{
  "mainline_steps": [
    {
      "step_id": "step_01_camera_speed",
      "phase": 1,
      "title": "巡视大荒与节律",
      "objective": "拖拽或缩放地图观察聚落，并尝试切换一次时间倍速",
      "tip_text": "身为部族首领，可随时暂停谋划，或开启高倍速推进岁月流转。",
      "ui_target_key": "speed_controls",
      "pause_world": false,
      "complete_type": "ui_signal",
      "complete_key": "camera_and_speed_used",
      "reward": { "food": 15, "wood": 15 }
    },
    {
      "step_id": "step_02_tribe_focus",
      "phase": 1,
      "title": "确立部族方略",
      "objective": "打开首领决策面板，为部落选定一项优先发展方向",
      "tip_text": "首领只需定下大方向（农耕、狩猎、工匠或巫祝），族人便会依循本能自主劳作运转。",
      "ui_target_key": "btn_chieftain_focus",
      "pause_world": false,
      "complete_type": "state_snapshot",
      "complete_key": "has_selected_focus",
      "reward": { "food": 20, "wood": 20 }
    },
    {
      "step_id": "step_03_weapon_roles",
      "phase": 2,
      "title": "授兵定职",
      "objective": "在战前编队中为族人装备不同武器（盾/弓/近战/巫杖）",
      "tip_text": "洪荒人族本无固定职业：持盾者为坦，执弓者为远程，握杖者施巫法。依族人属性与血脉灵活配装。",
      "ui_target_key": "panel_squad_equip",
      "pause_world": true,
      "complete_type": "state_snapshot",
      "complete_key": "equipped_weapon_roles >= 2",
      "reward": { "food": 15, "wood": 25 }
    },
    {
      "step_id": "step_04_first_hunt",
      "phase": 2,
      "title": "初试围猎",
      "objective": "派遣小队迎击聚落外围现身的山海异兽，并在战棋中取胜",
      "tip_text": "战棋博弈重在站位：前排持盾卡位拉仇恨，后排远程与巫法集火输出，切忌孤军深入。",
      "ui_target_key": "world_first_beast_marker",
      "pause_world": true,
      "complete_type": "state_snapshot",
      "complete_key": "battles_won >= 1",
      "reward": { "food": 30, "wood": 20 }
    },
    {
      "step_id": "step_05_harvest_power",
      "phase": 2,
      "title": "弑兽夺能",
      "objective": "使用战利品锻造一件装备，或为族人铭刻血脉/兽纹",
      "tip_text": "人族乃空器之躯，猎杀山海异兽所得兽血骨角，正是部落跨越天堑、代代变强的根基。",
      "ui_target_key": "btn_forge_or_imprint",
      "pause_world": false,
      "complete_type": "state_snapshot",
      "complete_key": "has_crafted_or_imprinted",
      "reward": { "food": 25, "wood": 25 }
    }
  ],
  "jit_tips": [
    {
      "jit_id": "jit_spirit_gather",
      "trigger_event": "MILESTONE_FIRST_SPIRIT_GATHER",
      "title": "天道异象 · 野外聚灵",
      "body": "荒野某处忽生聚灵异象，清气涌动、灵植与异兽随之汇聚。可派精锐小队前往争夺机缘，或规划后续拓荒路线。",
      "focus_camera_on_event": true,
      "pause_world": true
    },
    {
      "jit_id": "jit_vanguard_unlock",
      "trigger_event": "STATE_SURPLUS_FOR_VANGUARD",
      "title": "部族扩张 · 派遣先遣者",
      "body": "部落粮草与人丁渐丰，现可组建「先遣者」小队奔赴荒野良地建立分聚落，形成多城协同之势。",
      "ui_target_key": "btn_dispatch_vanguard",
      "pause_world": false
    },
    {
      "jit_id": "jit_tribulation_warn",
      "trigger_event": "MILESTONE_FIRST_TRIBULATION_WARN",
      "title": "苍穹示警 · 个体天罚",
      "body": "有强者突破桎梏或异兽进化出新能，引动天罚雷劫！\n【安心提示】天雷仅精准锁定渡劫个体，绝不会劈毁聚落建筑。请做好护法准备，或趁异兽渡劫重创之际围猎夺宝。",
      "focus_camera_on_event": true,
      "pause_world": true
    }
  ]
}
```

---

## 五、 水墨轻奢引导 UI 组件清单（`godot_project/scenes/ui/tutorial/`）

1. **开局定制页隐性引导（改动现有开局场景）**：
   - 在五大出生域卡片上补充：**新手推荐度标签**（如「沃野平原：新手推荐」「荒原瘴渊：高难挑战」）、**先天环境血脉说明** 与 **一句话早期破局提示**。
   - 新增复选框：`[ ] 跳过新手引导（老首领模式）`。
2. **`tutorial_checklist.tscn`（「部族要务」悬浮清单）**：
   - 位于屏幕左上或右侧可折叠区域，底板使用 `panel_nine_slice_ink.png` + `deco_gold_divider.png`。
   - 每次只展示当前 1 条主线要务标题、简短目标与小额物资奖励；点击条目可自动高亮目标按钮或将镜头移向目标点。
   - 完成瞬间，在条目右侧播放 `deco_cinnabar_seal.png`（朱砂印章）从 `scale 1.8 -> 1.0` + 淡入的 0.25s 盖章 Tween 动效，停留 1.2s 后平滑切换下一条。
3. **`tutorial_highlight.tscn`（非阻塞鎏金高亮框）**：
   - `mouse_filter = MOUSE_FILTER_IGNORE`（确保不阻挡玩家点击被高亮按钮）。
   - 自动追踪已注册控件的 `get_global_rect()`，绘制 `#D4B475` 香槟金 2px 呼吸描边与轻量指示箭头。
4. **`tutorial_tip_modal.tscn`（Just-in-Time 水墨事件说明卡）**：
   - 仅在 `pause_world = true` 的关键节点弹出，居中悬浮，包含标题、正文、「前往查看 / 知晓」按钮；关闭后自动调用 `resume_after_tip()` 恢复原倍速。
5. **专有名词悬浮辞典（Tooltip 辅助）**：
   - 提供轻量词条映射表（涵盖：聚灵、煞气、天罚、空器之躯、先遣者、弑兽夺能），在引导文案及核心面板中支持鼠标悬停显示一句话白话释义。

---

## 六、 分阶段执行与验收标准

请按以下顺序推进，并在每个阶段完成后汇报验证结果：

- **Step 1（核心与桥接）**：完成 `cpp_core/` 的 `tutorial_safe_start` 与 `MILESTONE_*` 事件，以及 `WorldBridge` 的 `get_tutorial_state_snapshot()`；重新编译并通过命令行测试验证 `tutorial_safe_start = true` 时前 2 分钟必刷低阶异兽且首次聚灵距离可控。
- **Step 2（状态机与配置）**：创建 `tutorial_steps.json` 与 `TutorialManager.gd`，实现双轨状态机、自动暂停/恢复倍速、存档序列化及防卡死提前完成检测。
- **Step 3（水墨 UI 与联调）**：搭建 `tutorial_checklist`、`tutorial_highlight`、`tutorial_tip_modal` 与开局页推荐标签/跳过开关，跑通以下 3 条验收用例：
  1. **标准新手流**：勾选默认开局 → 完整跑通 Step 01~05（含盖朱砂印章动效与自动暂停恢复）→ 触发至少 1 次 JIT 弹窗。
  2. **防卡死用例**：在 Step 02 尚未弹出前提前选好发展方向或装好武器，验证进入对应步骤时能自动检测快照并平滑跳过，不卡死。
  3. **跳过与读档用例**：勾选「跳过新手引导」进入游戏无任何主线提示；存档再读档后已触发过的 JIT 提示不再重复弹出。

> **开发兼容备注**：如果某些界面节点（如战前配装或锻造按钮）目前尚未实现，请先为 `TutorialManager` 留出标准注册钩子与调试快捷键（如按 `F8` 模拟完成当前步），确保引导框架可以先独立跑通验收。