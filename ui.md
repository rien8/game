# 《大荒天道》MVP 设计与工程架构总纲 (DESIGN.md)

> **文档用途**：本项目设计总纲与 AI 编程 Agent（如 Google Antigravity）执行规范。所有代码生成、目录组织、接口定义与 UI 搭建均须严格遵循本文件约束。

---

## 1. 项目概述

* **项目名称**：《大荒天道》（暂定名）
* **游戏类型**：系统模拟沙盒 / 上帝视角（天道视角）文明演化游戏
* **世界观背景**：以《山海经》洪荒世界为蓝本，短寿但依靠血脉与技艺代代传承的**人族**，与长生强大的**异兽**共存于同一片灵气与煞气交织的天地。
* **核心体验**：玩家作为受限于“天道本源”的幕后推手，通过间接干预（聚灵、天雷、启迪）影响世界生态，在高倍速演化中观察人族跨代际的**血脉变异、技艺传承与图腾信仰形成**，并抵御煞气与灾异的侵蚀。
* **技术栈**：
  * **模拟核心**：纯 C++23（无任何引擎依赖，面向数据设计，支持 50x 高倍速运算）
  * **桥接层**：Godot 4 GDExtension (`godot-cpp`)
  * **渲染与 UI 层**：Godot 4 + GDScript（2D 俯视角）

---

## 2. 系统架构与硬性解耦约束

项目严格划分为三层，**严禁在纯 C++ 模拟层 (`cpp_core/`) 中引入任何 Godot 头文件或依赖**：

```text
[ Godot 渲染与 UI 层 (GDScript) ]
       │  (调用 tick / 释放权柄 / 读取渲染缓冲、日志与状态)
       ▼
[ GDExtension 桥接层 (C++: WorldBridge : public Node) ]
       │  (持有 WorldSim 实例，负责类型转换与接口暴露)
       ▼
[ 纯 C++23 模拟核心 (Pure C++: WorldSim) ]
```

### 目录结构规范

```text
dahuang_tiandao/
├── DESIGN.md                       # 本设计总纲
├── cpp_core/                       # 纯 C++23 模拟核 (可独立编译运行 CLI 测试)
│   ├── CMakeLists.txt
│   ├── types.h                     # 核心数据结构 (Tile, Human, Beast, Tribe, EventLog)
│   ├── world_sim.h / world_sim.cpp # 模拟主循环与规则子系统
│   └── main.cpp                    # Phase 1 独立命令行验证入口 (模拟 1000 年)
├── gdextension/                    # Godot 4 GDExtension 桥接层
│   ├── SConstruct / CMakeLists.txt
│   ├── world_bridge.h / .cpp       # 暴露给 GDScript 的 WorldBridge 节点
│   └── register_types.h / .cpp
└── godot_project/                  # Godot 4 工程根目录
    ├── project.godot
    ├── bin/                        # 编译产出的动态链接库 (.dll / .so / .dylib) 与 .gdextension
    ├── assets/
    │   └── ui/                     # 已准备好的 9 张水墨轻奢透明 PNG 素材
    ├── scenes/
    │   ├── main.tscn               # 主世界场景 (地图、热力图、MultiMesh、相机)
    │   └── hud.tscn                # 水墨轻奢 HUD 界面场景
    └── scripts/
        ├── world_renderer.gd       # MultiMesh 与热力图刷新、输入交互
        ├── camera_controller.gd    # 2D 相机拖拽与滚轮缩放
        └── hud_controller.gd       # 状态栏、倍速控制、《大荒纪事》、部族查看卡、权柄释放
```

---

## 3. 核心数据结构（纯 C++23 模拟层）

采用紧凑连续内存数组（`std::vector`）进行面向数据设计（DOD），避免深层面向对象继承，确保 50 倍速下数千实体的缓存命中率与帧率稳定。

```cpp
#pragma once
#include <cstdint>

// 1. 地图网格 (一维数组存储: index = y * width + x，MVP 默认 128x128)
struct Tile {
    uint8_t terrain;     // 0:荒原, 1:山林, 2:水域, 3:灵脉
    float qi;            // 灵气值 (0.0 ~ 100.0)，滋生食物与灵植
    float blight;        // 煞气值 (0.0 ~ 100.0)，过高抑制食物并伤害人族
    float food;          // 灵草/野果储量 (0.0 ~ 100.0)
};

// 2. 人族个体 (短寿、高繁衍、血脉遗传与变异)
struct Human {
    uint32_t id;
    uint32_t tribe_id;
    float x, y;
    float hunger;        // 0.0 ~ 100.0，归零死亡
    uint16_t age;        // 当前年龄 (按 Tick 增长)
    uint16_t max_age;    // 寿命上限
    uint16_t generation; // 当前代数 (父母代数 + 1)
    uint32_t traits;     // 位掩码特质: 0x01耐瘴, 0x02神力, 0x04长寿, 0x08御火
    uint8_t state;       // 0:游荡, 1:觅食, 2:逃跑, 3:祭祀
    bool alive;
};

// 3. 异兽个体 (长寿、领地、食物链)
struct Beast {
    uint32_t id;
    uint8_t species;     // 0:食草异兽(如鹿蜀), 1:掠食凶兽(如穷奇)
    float x, y;
    float hp;
    float hunger;
    uint16_t age;
    bool alive;
};

// 4. 部族 (承载跨代记忆、技艺与图腾信仰)
struct Tribe {
    uint32_t id;
    uint32_t tech_mask;  // 技艺掩码: 0x01钻木取火, 0x02狩猎, 0x04抗瘴草药, 0x08筑城
    uint32_t totem_id;   // 崇拜的图腾/天道神迹 (0:无, 1:雷神, 2:灵脉, 3:九尾狐)
    float faith;         // 累计/当前产出的香火，持续转化为天道本源
    uint16_t max_gen;    // 该部族达到的最高代数
    uint32_t population; // 当前存活人口缓存
};

// 5. 史书日志 (供 Godot 渲染《大荒纪事》)
struct EventLog {
    uint32_t year;
    uint8_t type;        // 0:部族建立, 1:技艺觉醒, 2:代际更替, 3:天道神迹, 4:兽潮/灾异, 5:新纪元
    uint32_t subject_id; // 关联的部族或个体 ID
    uint32_t param;      // 附加参数 (如具体技艺掩码、代数、图腾 ID)
    bool is_major;       // 是否为重大事件 (UI 侧触发朱砂印章高亮)
};
```

---

## 4. 核心模拟规则（最小自洽闭环）

每次调用 `WorldSim::step()` 推进 1 个固定时间步（例如 1 天，360 步 = 1 年），按顺序执行以下 4 个子系统：

### 4.1 环境循环（灵气与煞气 + 负反馈阻尼）
* **灵气滋生**：`qi` 高的格子自动恢复 `food`；`terrain == 3`（灵脉）自带较高灵气回复速率。
* **煞气侵蚀**：`blight` 高的格子抑制 `food` 生长，并缓慢向相邻 4 格扩散；当 `blight > 50` 时对未携带 `0x01 耐瘴` 特质的人族造成健康/饥饿惩罚。
* **自然衰减（负反馈）**：无人干预时，异常偏高或偏低的 `qi` 与 `blight` 均会向地形基准值缓慢回归，防止生态彻底死锁或数值溢出。

### 4.2 人族多代迭代
* **生存与觅食**：`hunger` 随时间下降；当饥饿低于阈值时，搜索周边 `food > 10` 的格子移动进食。
* **繁衍与环境变异**：成年且饱腹的人族在周边人口未超载时有概率繁衍后代：
  * `child.generation = parent.generation + 1`。
  * 遗传父母的 `traits`，并根据出生格子的环境产生小概率变异（如在 `blight > 40` 处出生有概率获得 `0x01 耐瘴`；经历雷劫存活有概率获得 `0x02 神力` 或 `0x08 御火`）。
* **衰老与技艺传承**：达到 `max_age` 后自然死亡。部族成员经历特定生存事件（如击杀凶兽、目睹天雷、熬过瘴气）时，有概率为所属 `Tribe` 解锁对应 `tech_mask` 或变更 `totem_id`，并写入 `EventLog`。

### 4.3 异兽生态链
* **寿命差设计**：异兽寿命为人族的 10 倍以上，形成“数代人族持续对抗同一头长生老妖”的跨代戏剧感。
* **行为驱动**：
  * 食草异兽（`species == 0`）：寻找高 `food` 区域进食并缓慢繁衍。
  * 掠食凶兽（`species == 1`）：追踪附近的食草异兽或人族；击杀目标恢复 `hunger`。

### 4.4 天道权柄（玩家杠杆）
全局资源为 `heaven_essence`（天道本源），由各存活部族的 `faith` 持续产出。MVP 实现 3 个权柄：
1. **聚灵 (`power_id = 0`)**：消耗本源，大幅提升目标半径内格子的 `qi` 并催生 `food`。
2. **天雷 (`power_id = 1`)**：消耗本源，对目标区域降下神雷，重创/消灭凶兽并大幅清除 `blight`；附近目睹的人族增加所属部族 `faith`，并有概率将 `totem_id` 确立为“雷神”。
3. **启迪 (`power_id = 2`)**：消耗本源，对目标区域所属部族赐下灵感，直接解锁一项未习得的 `tech_mask` 或短期内大幅提升后代正面特质变异率。

---

## 5. GDExtension 桥接接口契约 (`WorldBridge`)

`WorldBridge` 继承自 `godot::Node`，向 GDScript 暴露以下方法：

| 方法签名 | 返回值 / 说明 |
| :--- | :--- |
| `init_world(width: int, height: int, seed: int)` | 初始化地图网格、初始部族（约 20~30 人）与初始异兽族群 |
| `tick(steps: int)` | 推进 `steps` 步模拟（支持暂停 `0`、正常 `1`、加速 `10` / `50`） |
| `cast_power(power_id: int, tile_x: int, tile_y: int) -> bool` | 在目标格子释放天道权柄；若本源足够则执行并返回 `true`，否则返回 `false` |
| `get_map_overlay_bytes() -> PackedByteArray` | 返回 `width * height * 4` (RGBA8) 字节流，用于实时更新灵气/煞气/食物热力图纹理 |
| `get_entity_render_data() -> PackedFloat32Array` | 打包所有存活实体的 `[x, y, entity_type, color_or_tribe_id]`，直接驱动 `MultiMeshInstance2D` |
| `pop_event_logs() -> Array` | 取出本帧新增的 `EventLog` 字典数组并清空 C++ 端队列，供《大荒纪事》渲染 |
| `get_world_stats() -> Dictionary` | 返回 `{year, population, max_generation, beast_count, heaven_essence}` |
| `query_tribe_at(tile_x: int, tile_y: int) -> Dictionary` | 查询目标格子附近最近人族所属的部族快照（`tribe_id, population, max_gen, faith, tech_mask, totem_id, common_traits`），供部族查看卡展示 |

---

## 6. Godot 4 渲染层规范

* **地形底图**：使用 `TileMapLayer` 绘制基础静态地形（荒原、山林、水域、灵脉）。
* **动态环境热力层**：在地形上方叠加一个 `Sprite2D`，使用 `get_map_overlay_bytes()` 更新 `Image` 与 `ImageTexture`，展示翠玉色灵气脉络与暗红/灰紫煞气扩散（支持通过顶部栏开关显隐）。
* **高性能实体渲染**：
  * **严禁**为每个小人或异兽实例化独立 `Node2D`。
  * 必须使用 `MultiMeshInstance2D`（人族与异兽可分别使用 1 个 MultiMesh），每帧读取 `get_entity_render_data()` 批量更新实例 Transform 与 Color，确保 1~2 个 Draw Call 渲染数千单位。
* **相机与交互**：支持鼠标中键/右键拖拽平移、滚轮缩放；左键单击在常规态下调用 `query_tribe_at()` 打开部族查看卡，在选中权柄态下调用 `cast_power()` 释放天道干预。

---

## 7. 「水墨轻奢」UI 视觉规范与素材映射

整体 UI 采用**“玄墨留白 + 鎏金细线 + 翠玉/朱砂点缀”**的新中式轻奢风格，画面大面积留白给沙盘演化，UI 轻量化贴边悬浮。

### 7.1 色彩体系 (Color Palette)

| 色彩角色 | 命名 | Hex 色值 | 透明度 / 材质建议 | 适用场景 |
| :--- | :--- | :--- | :--- | :--- |
| **主底色** | 玄墨黑 (Obsidian Ink) | `#121417` | 82% ~ 88% | 顶部状态栏、右侧日志窗、部族查看卡底板 |
| **次底色** | 黛青灰 (Misty Slate) | `#1E2328` | 90% | 卡片内层分区、常态按钮底色 |
| **轻奢描边** | 鎏金香槟 (Brushed Gold) | `#D4B475` | 1px 细线 / 渐变 | 面板外框、分割线、权柄外环、选中高亮 |
| **主文字** | 宣纸白 (Xuan Paper) | `#F0EBE1` | 100% | 核心数值、标题、《大荒纪事》正文 |
| **次文字** | 烟岚灰 (Smoke Gray) | `#9BA0A6` | 100% | 辅助标签、年份时间戳、次要说明 |
| **功能色-灵** | 翠玉青 (Jade Spirit) | `#4EA88F` | 微发光 | 灵气值、正面血脉特质标签、聚灵权柄 |
| **功能色-煞** | 印泥朱 (Cinnabar Red) | `#C84B31` | 印章点缀 | 煞气预警、重大灾异/纪元事件印章、负面状态 |

### 7.2 字体与排版规范
* **标题 / 年号 / 权柄名**：推荐使用宋体或清雅细楷（如 *Noto Serif SC / 思源宋体*），适当增加字间距。
* **数值 / 日志正文**：推荐使用清晰无衬线体（如 *Noto Sans SC / 思源黑体*），年份、人口、本源等高频跳动数字尽量保持等宽对齐，避免 50x 倍速下数字抖动。

### 7.3 已就绪 UI 素材清单 (`godot_project/assets/ui/`)
以下 9 张独立透明 PNG 素材已放置在 `godot_project/assets/ui/` 目录，UI 搭建时必须直接引用：

| 文件名 | 对应 UI 控件 | Godot 节点与配置建议 |
| :--- | :--- | :--- |
| `icon_power_gather_qi.png` | 权柄：聚灵 | `TextureButton` (底部居中权柄栏) |
| `icon_power_thunder.png` | 权柄：天雷 | `TextureButton` (底部居中权柄栏) |
| `icon_power_enlighten.png` | 权柄：启迪 | `TextureButton` (底部居中权柄栏) |
| `panel_nine_slice_ink.png` | 通用玄墨鎏金面板 | `StyleBoxTexture` / `NinePatchRect`（四边 `Texture Margins` 设为图像宽高的约 12%~15%，保证四角云纹无损拉伸） |
| `bar_top_hud.png` | 顶部状态栏底条 | `NinePatchRect` 或 `StyleBoxTexture`（锚点 `Top Wide`） |
| `btn_ink_normal.png` | 通用按钮（常态） | `Button` 的 `Normal` 样式 (`StyleBoxTexture`)，用于倍速按钮与功能开关 |
| `btn_ink_active.png` | 通用按钮（高亮/选中） | `Button` 的 `Hover` / `Pressed` 样式 (`StyleBoxTexture`) |
| `deco_gold_divider.png` | 鎏金菱形水平分割线 | `TextureRect`（`Keep Aspect Centered`），用于日志标题下方及部族卡片分区 |
| `deco_cinnabar_seal.png` | 朱砂印章徽章 | `TextureRect`，仅在《大荒纪事》中 `is_major == true` 的条目旁显示，配合 0.2s `Tween` 淡入缩放动效 |

### 7.4 HUD 场景树结构 (`scenes/hud.tscn`)

```text
HUD (CanvasLayer)
├── TopBar (PanelContainer)                 # 锚点: Top Wide, 高度 52px, 背景使用 bar_top_hud.png
│   └── HBoxContainer
│       ├── StatsGroup (HBoxContainer)      # 年份 | 总人口 | 最高代数 | 天道本源
│       ├── Spacer (Control, Expand)
│       ├── HeatmapToggle (Button)          # 灵气/煞气热力图开关
│       └── SpeedControls (HBoxContainer)   # 暂停 / 1x / 10x / 50x (使用 btn_ink_normal / active)
├── ChroniclePanel (PanelContainer)         # 锚点: Right, 宽度 300px, 背景使用 panel_nine_slice_ink.png
│   └── VBoxContainer
│       ├── TitleLabel (Label)              # "大荒纪事"
│       ├── Divider (TextureRect)           # deco_gold_divider.png
│       └── LogScroll (ScrollContainer)
│           └── LogList (VBoxContainer)     # 动态生成日志条目 (重大事件前置 deco_cinnabar_seal.png)
├── TribeInspector (PanelContainer)         # 锚点: Left, 默认隐藏，点击部族时显示, 背景 panel_nine_slice_ink.png
│   └── VBoxContainer
│       ├── Header (图腾名 + 部族名 + 关闭按钮)
│       ├── Divider1 (TextureRect)          # deco_gold_divider.png
│       ├── CoreStats (人口 / 最高代数 / 香火产出)
│       ├── Divider2 (TextureRect)          # deco_gold_divider.png
│       ├── TraitsFlow (HFlowContainer)     # 翠玉青(#4EA88F) 胶囊标签展示血脉特质
│       └── TechFlow (HFlowContainer)       # 鎏金描边标签展示已习得技艺
└── PowerDock (HBoxContainer)               # 锚点: Bottom Center, 距底边 24px
    ├── BtnGatherQi (TextureButton)         # icon_power_gather_qi.png + 本源消耗标签
    ├── BtnThunder (TextureButton)          # icon_power_thunder.png + 本源消耗标签
    └── BtnEnlighten (TextureButton)        # icon_power_enlighten.png + 本源消耗标签
```

### 7.5 《大荒纪事》古风模板映射示例
GDScript 收到 `pop_event_logs()` 后，按 `type` 拼接文本：
* `type 0`（部族建立）：`大荒{year}年，先民聚于荒野，立「{tribe_name}」氏。`
* `type 1`（技艺觉醒）：`大荒{year}年，{tribe_name}氏历劫有所悟，习得「{tech_name}」。`（`is_major = true`）
* `type 2`（代际更替）：`大荒{year}年，{tribe_name}氏血脉绵延，已传至第 {param} 代。`
* `type 3`（天道神迹）：`大荒{year}年，天降神迹于{tribe_name}，众生敬畏，香火大盛。`（`is_major = true`）
* `type 4`（兽潮/灾异）：`大荒{year}年，煞气弥漫，凶兽迫近聚落边界。`（`is_major = true`）

---

## 8. 分阶段实现里程碑（Agent 执行路线）

请严格按以下四个阶段顺序推进，每完成一阶段须通过验证后再进入下一阶段：

* **Phase 1：纯 C++23 模拟核与命令行数值验证**
  * 完成 `cpp_core/` 下的 `types.h`、`world_sim.h/.cpp` 与 `main.cpp`。
  * 编译并运行终端测试：连续模拟 1000 年，打印年份、人口曲线、最高代数、血脉特质分布及事件日志。
  * **验收标准**：无内存越界或崩溃；生态在负反馈下能自然存续多代，不会在前几十年瞬间团灭或无限指数爆炸。
* **Phase 2：GDExtension 桥接层跑通**
  * 配置匹配本机 Godot 4 版本的 `godot-cpp` 与构建脚本。
  * 实现 `WorldBridge` 并编译出动态库，在 Godot 空场景中成功调用 `init_world()` 与 `tick()` 并打印 `get_world_stats()`。
* **Phase 3：2D 沙盘渲染与高倍速控制**
  * 搭建 `main.tscn`，接入 `TileMapLayer`、`ImageTexture` 灵气/煞气热力图与 `MultiMeshInstance2D` 批量实体渲染。
  * 实现相机拖拽缩放及 暂停 / 1x / 10x / 50x 倍速切换，确保 50x 流畅不卡顿。
* **Phase 4：水墨轻奢 UI 与天道交互闭环**
  * 搭建 `hud.tscn`，全面挂载 `assets/ui/` 下的 9 张水墨轻奢素材。
  * 打通底部 3 项天道权柄的地图点击释放、左侧部族查看卡查询，以及右侧《大荒纪事》实时滚动与朱砂印章动效，完成 MVP 闭环。