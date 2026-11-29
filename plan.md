这份设计方案专为AI 编程 Agent（如 Cursor / Claude Code 等）编写，结构清晰、边界明确，可直接作为项目的 `DESIGN.md` 或初始 Prompt 使用。默认采用 **2D 俯视角** 以降低 MVP 实现门槛。

---

# 《大荒天道》（暂定名）MVP 设计与架构方案

## 1. 项目概述

* **类型**：系统模拟沙盒 / 上帝视角（天道视角）文明演化游戏。
* **背景**：《山海经》洪荒世界，短寿且靠传承迭代的人族与长生强大的异兽共存。
* **核心体验**：玩家作为“天道”，通过消耗有限的“天道本源”间接干预世界（改地脉、降天雷、赐灵感），观察人族在多代繁衍中的血脉变异、技艺传承与信仰演化，并抵御周期性的“煞气/灾异”侵蚀。
* **技术栈**：
* **模拟核心**：纯 C++23（无任何引擎依赖，面向数据设计，支持高倍速运算）。
* **桥接层**：Godot 4 GDExtension (`godot-cpp`)。
* **渲染与交互**：Godot 4 + GDScript（2D 俯视角）。



---

## 2. 系统架构与解耦规范

项目严格划分为三层，**严禁在纯 C++ 模拟层中引入 Godot 头文件**：

```text
[ Godot 渲染与 UI 层 (GDScript) ]
       │  (调用 tick / 释放权柄 / 读取渲染缓冲与日志)
       ▼
[ GDExtension 桥接层 (C++: WorldBridge : Node) ]
       │  (持有 WorldSim 实例，做数据格式转换)
       ▼
[ 纯 C++ 模拟核心 (Pure C++: WorldSim) ]

```

### 目录结构建议

```text
project/
├── cpp_core/               # 纯 C++ 模拟核 (CMake 可独立编译测试)
│   ├── types.h             # 核心数据结构 (Tile, Human, Beast, Tribe, EventLog)
│   ├── world_sim.h / .cpp  # 模拟主循环与规则系统
├── gdextension/            # Godot 桥接层
│   ├── world_bridge.h/.cpp # 暴露给 GDScript 的 Node
│   └── register_types.cpp
└── godot_project/          # Godot 4 工程
    ├── scenes/main.tscn
    └── scripts/            # 相机控制、MultiMesh 渲染、UI 与史书日志

```

---

## 3. 核心数据结构（C++ 模拟层）

采用紧凑数组（`std::vector`）存储，避免复杂继承树，保证 50 倍速下数千实体的性能。

```cpp
// 地图网格 (一维数组: index = y * width + x，MVP 建议 128x128)
struct Tile {
    uint8_t terrain;    // 0:荒原, 1:山林, 2:水域, 3:灵脉
    float qi;           // 灵气值 (0~100)，滋生食物与灵植
    float blight;       // 煞气值 (0~100)，过高引发灾异/伤害人族
    float food;         // 食物储量 (0~100)
};

// 人族个体 (短寿、多代迭代、血脉遗传)
struct Human {
    uint32_t id;
    uint32_t tribe_id;
    float x, y;
    float hunger;       // 0~100，归零死亡
    uint16_t age;       // 当前年龄 (按 Tick 增长)
    uint16_t max_age;   // 寿命上限
    uint16_t generation;// 第几代
    uint32_t traits;    // 位掩码特质: 0x01耐瘴, 0x02神力, 0x04长寿, 0x08御火
    uint8_t state;      // 0:游荡, 1:觅食, 2:逃跑, 3:祭祀
    bool alive;
};

// 异兽个体 (长寿、领地、食物链)
struct Beast {
    uint32_t id;
    uint8_t species;    // 0:食草异兽(如鹿蜀), 1:掠食凶兽(如穷奇)
    float x, y;
    float hp;
    float hunger;
    uint16_t age;
    bool alive;
};

// 部族 (承载跨代记忆、技艺与信仰)
struct Tribe {
    uint32_t id;
    uint32_t tech_mask; // 技艺掩码: 0x01钻木取火, 0x02狩猎, 0x04抗瘴草药
    uint32_t totem_id;  // 崇拜的图腾/天道事件类型
    float faith;        // 产出的香火，转化为玩家的天道本源
};

// 史书日志 (供 Godot 拼接《大荒纪事》)
struct EventLog {
    uint32_t year;
    uint8_t type;       // 0:部族建立, 1:技艺觉醒, 2:代际更替, 3:天道神迹, 4:兽潮/灾异
    uint32_t subject_id;
    uint32_t param;
};

```

---

## 4. 核心模拟规则（最小自洽闭环）

每次 `WorldSim::step()` 推进一个固定时间步（例如 1 天），按顺序执行以下 4 个子系统：

1. **环境循环（灵气与煞气）**
* 灵气高的格子自动恢复 `food`；煞气高的格子抑制食物生长并向周围缓慢扩散。
* 无人干预时，灵气和煞气向基准值缓慢衰减（负反馈，防止数值爆炸）。


2. **人族多代迭代**
* **生存**：饥饿度随时间下降，优先向周边 `food > 10` 的格子移动进食。
* **繁衍与变异**：成年且饱腹的人族有概率繁衍后代（`generation = parent.generation + 1`）。后代继承父母的 `traits`，并有小概率根据当前环境触发变异（例如在 `blight > 40` 的格子出生，有概率获得 `0x01 耐瘴` 特质）。
* **衰老与传承**：达到 `max_age` 死亡；部族内成员存活并经历特定事件（如遭遇天雷、击杀异兽）时，解锁对应 `tech_mask` 或改变 `totem_id`。


3. **异兽生态**
* 食草异兽寻找高 `food` 格子进食并缓慢繁衍；掠食凶兽追踪附近的食草异兽或人族。
* 异兽寿命远高于人族（人族 10 倍以上），形成“多代人对抗同一头老妖”的跨代叙事。


4. **天道权柄（玩家交互）**
* 玩家拥有全局资源 `heaven_essence`（由各部族 `faith` 持续产出）。
* MVP 实现 3 个权柄：
* **聚灵**：消耗本源，大幅提升目标区域 `qi`，催生食物与灵脉。
* **天雷**：消耗本源，劈击目标区域，消灭凶兽或清除 `blight`；附近人族目睹后增加 `faith` 并可能将“雷”设为图腾。
* **启迪**：消耗本源，直接为目标部族解锁一项 `tech_mask` 或强化下一代特质概率。





---

## 5. GDExtension 桥接接口契约 (`WorldBridge`)

`WorldBridge` 向 GDScript 暴露以下核心方法：

| 方法签名 | 说明 |
| --- | --- |
| `init_world(width: int, height: int, seed: int)` | 初始化地图、初始部族与初始异兽 |
| `tick(steps: int)` | 推进 `steps` 步模拟（支持 1x / 10x / 50x 倍速） |
| `cast_power(power_id: int, tile_x: int, tile_y: int) -> bool` | 释放天道权柄，返回是否成功（本源是否足够） |
| `get_map_overlay_bytes() -> PackedByteArray` | 返回 `width * height * 4` (RGBA) 字节流，用于实时更新灵气/煞气/食物热力图纹理 |
| `get_entity_render_data() -> PackedFloat32Array` | 打包所有存活人族与异兽的 `[x, y, type, color_id]`，直接喂给 `MultiMeshInstance2D` |
| `pop_event_logs() -> Array` | 取出本帧产生的新 `EventLog` 数组并清空队列，供 UI 渲染《大荒纪事》 |
| `get_world_stats() -> Dictionary` | 返回当前年份、总人口、最高代数、异兽数、天道本源 |

---

## 6. Godot 渲染与 UI 规范

* **地形与环境**：底层用 `TileMapLayer` 绘制静态地形；上层叠加一个 `Sprite2D`，每帧或每隔几帧用 `get_map_overlay_bytes()` 更新 `ImageTexture` 显示灵气/煞气分布。
* **实体渲染**：使用 `MultiMeshInstance2D` 批量绘制所有存活的人族（如不同颜色的圆点/小人）与异兽（如较大方块/异兽图标），严禁为每个实体实例化独立 `Node2D`。
* **基础 UI**：
* 顶部栏：年份、总人口、最高代数、天道本源、倍速切换按钮（暂停 / 1x / 10x / 50x）。
* 底部栏：3 个天道权柄按钮（聚灵 / 天雷 / 启迪）。
* 右侧栏：可滚动的《大荒纪事》文本日志窗口。



---

## 7. 分阶段实现里程碑（供 Agent 逐步执行）

* **Phase 1：纯 C++ 模拟核与命令行验证**
* 实现 `types.h` 与 `world_sim.cpp`。
* 编写简单的 `main.cpp` 测试程序：在终端运行 1000 年，打印人口、最高代数和日志，验证生态不会瞬间灭绝或无限溢出。


* **Phase 2：GDExtension 桥接跑通**
* 配置 `godot-cpp` 与 SCons/CMake 构建脚本。
* 实现 `WorldBridge` 并在 Godot 空场景中成功调用 `init_world` 和 `tick`。


* **Phase 3：2D 可视化与倍速控制**
* 在 Godot 中接入 `ImageTexture` 地图层与 `MultiMeshInstance2D` 实体层。
* 实现相机拖拽/缩放及 1x / 10x / 50x 倍速控制。


* **Phase 4：天道权柄与《大荒纪事》UI**
* 接入鼠标点击地图释放 3 个权柄的交互逻辑。
* 将 `EventLog` 映射为古风模板文本显示在右侧日志栏，完成 MVP 闭环。

