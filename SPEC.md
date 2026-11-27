# 《大荒天道》（暂定名）MVP 详细技术与数值规格说明书（SPEC.md）

> **文档定位**：本文档是基于项目原始构想（`plan.md`）与仓库强制编码规范（`AGENT.md`）生成的**唯一权威工程实现规格书（Single Source of Truth）**。AI 编程 Agent 与开发者可不经二次猜测，直接依据本文档的目录契约、C++23 公开头定义、数学公式、状态机、Shader 协议与验收脚本逐阶段完成 MVP 开发。

---

## 1. 项目概述与核心设计决策汇总

### 1.1 核心体验定义
- **游戏类型**：2D 俯视角系统模拟沙盒 / 天道视角（上帝视角）洪荒文明演化游戏。
- **世界母题**：《山海经》莽荒大地。朝生暮死但能依靠婚配繁衍、血脉变异与薪火技艺代代迭进的**人族**，与寿元漫长、盘踞山泽甚至晋升为传世大妖的**异兽**共存共争。
- **天道定位**：玩家扮演高悬九天的“天道”，无法直接微操任何个体，只能消耗人族香火供奉凝聚的**天道本源（`heaven_essence`）**施展双刃剑式的权柄（聚灵、天雷、启迪），在慢节奏微观观察与高倍速百年推演之间切换，见证氏族兴衰、跨代讨伐老妖与大荒纪事的自动书写。

### 1.2 已锁定关键设计基准表

| 决策维度 | 最终锁定规格 |
| --- | --- |
| **工程与语言标准** | 严格遵循 `AGENT.md`：**C++23**（MSVC `/std:c++latest /Zc:__cplusplus /permissive- /utf-8`）、**零异常**（兼容 `godot-cpp` 默认 `_HAS_EXCEPTIONS=0`）、**禁 `std::pair`/`std::tuple` 作返回值**、使用 `std::expected` 表达可预期失败。 |
| **构建与引擎环境** | SCons 统一构建（复用 `godot-cpp/bin/` 下已预编译好的静态库，禁止重编 `godot-cpp`）；运行引擎为仓库内置 `godot/Godot_v4.7.2-stable_win64.exe`。 |
| **时间尺度与流速** | `1 Tick = 1 天`，`1 年 = 360 Ticks`（`24 节气 × 15 天`）。**`1x` 正常观察速度为 `10 Ticks/秒`（即 `36 秒 = 1 年`）**，人族 16 岁成年约合现实 `9.6 分钟`，60 岁寿终约合现实 `36 分钟`；渲染层做帧间位置线性插值确保 60/144 FPS 丝滑移动；个体年龄字段升为 `uint32_t` 防止数百年异兽溢出。 |
| **地形与危机机制** | `128 × 128` 网格；**水域不可通行**充当天然地理屏障；开局边缘荒原生成 `2~3` 处常态微弱**瘴气裂隙**（驱动边缘人族自然演化「耐瘴」），并每 `35~45` 年触发一次**周期大劫**（「煞潮喷发」或「凶兽兽潮」）。 |
| **聚落与繁衍遗传** | 部族拥有固定**图腾聚落坐标**（供祭祀聚集与权柄定位），人口超阈值时分流青年开拓新部族，孤寡残部自动并入邻族；**严格男女异性配对繁殖**，按概率重组双亲血脉特质并叠加环境定向变异。 |
| **战斗与跨代老妖** | 为 `Human` 补齐 `hp` 与 `战斗/围猎` 状态；落单遇凶兽逃跑，聚众或掌握「狩猎」可结阵围猎；存活满百年或屠戮生灵达标的掠食凶兽晋升为带专属古风名号的**千年老妖**（如“赤水穷奇”），支撑多代人讨伐同一头老妖的叙事。 |
| **天道权柄与终局** | **双刃剑神迹**：天雷内圈无差别毁伤（可误伤人族）但外圈震慑增信并有概率引天火悟「钻木取火」；聚灵催生食物与灵脉但也会吸引异兽觅食；启迪解锁部族技艺或赐福新生儿变异。**人族全灭时弹出《天道纪终》面板，玩家可任选「继续观演荒古异兽生态」或「重辟大荒（重开）」**。 |
| **视觉与交互边界** | **占位色块 + 预留完整外部 SpriteSheet 贴图槽位（4朝向 × 行走/动作帧 GPU 着色器协议）**；提供**个体/老妖/部族点击洞察详情与镜头跟随面板**及**多模式热力图切换**；零堆分配 ID 词库拼接全实体古风姓名；MVP **不做存档/读档**，仅支持种子初始化与重开。 |

---

## 2. 系统架构、目录结构与构建规范

### 2.1 三层严格解耦架构

```text
┌─────────────────────────────────────────────────────────────────────────┐
│ Godot 4.7.2 表现与交互层 (GDScript + GDShader, game/)                    │
│ - 浮点时间累加器驱动 tick(steps) 与帧间插值因子 alpha                     │
│ - TileMapLayer 静态地形 + ImageTexture 多模式热力图                      │
│ - MultiMeshInstance2D 批量实体渲染（占位几何 / 外部 SpriteSheet 双模）    │
│ - 权柄释放预览、点击洞察跟随面板、《大荒纪事》日志、《天道纪终》结算弹窗  │
└───────────────────────────────────┬─────────────────────────────────────┘
                                    │ GDExtension ABI (预分配 Packed*Array / Dictionary)
                                    ▼
┌─────────────────────────────────────────────────────────────────────────┐
│ GDExtension 桥接层 (C++23: namespace godot::WorldBridge, core/bind/)    │
│ - 唯一允许包含 godot-cpp 头文件的原生模块                                │
│ - 持有 core::WorldSim 值实例，负责参数校验 (ERR_FAIL_*)、插值打包与词库翻译│
└───────────────────────────────────┬─────────────────────────────────────┘
                                    │ 纯 C++23 值调用 (std::expected / std::span)
                                    ▼
┌─────────────────────────────────────────────────────────────────────────┐
│ 纯 C++23 模拟核心 (Pure C++23: namespace core, core/sandbox/)           │
│ - 严禁包含任何 Godot / OS 平台头文件，可独立编译原生 CLI 测试             │
│ - 紧凑连续 std::vector + 平面网格索引 (Flat Spatial Grid)，零异常零堆碎片 │
└─────────────────────────────────────────────────────────────────────────┘
```

### 2.2 仓库精确目录结构

所有新增模块严格遵循 `AGENT.md` §4.4 的 `include/` + `src/` 分层规范，所有编译中间文件（`.obj`）与原生测试可执行文件一律输出至 `build/`，严禁污染源码树：

```text
e:/work/sandbox-sim/
├── AGENT.md                         # C++23 强制编码规范（不可违背）
├── plan.md                          # 原始概念草案（保留备查）
├── SPEC.md                          # 本详细规格说明书
├── SConstruct                       # 根构建入口（构建 GDExtension DLL 与原生 sim_cli）
├── godot/                           # 已有：Godot 4.7.2 可执行文件（GUI 与 console 版）
├── godot-cpp/                       # 已有：godot-cpp 4.5 源码与 bin/ 下预编译静态库
├── build/                           # 构建产物与中间文件目录（入 .gitignore）
│   ├── obj/                         # SCons VariantDir 编译中间产物
│   └── bin/
│       └── sim_cli.exe              # Phase 1 原生命令行生态验证与基准测试程序
├── scripts/
│   ├── build-all.bat                # 一键编译 debug/release DLL + sim_cli.exe
│   └── test-headless.bat            # 运行 sim_cli 验证 + Godot --headless 冒烟测试
├── core/
│   ├── sandbox/                     # 纯 C++23 模拟核心模块（严禁引入 godot 头）
│   │   ├── SConscript
│   │   ├── include/
│   │   │   └── sandbox.h            # 唯一对外公开头（聚合以下公开子头或直接内联定义）
│   │   └── src/
│   │       ├── rng.h                # 内部确定性 PRNG (SplitMix64 + Xoshiro256**)
│   │       ├── spatial_grid.h       # 内部 128x128 零分配链表空间索引
│   │       ├── names_table.h        # 内部 constexpr 古风氏族/人名/妖号词库
│   │       ├── map_gen.cpp          # 噪声地形、连通陆地保证与瘴渊生成
│   │       ├── sim_env.cpp          # 灵气/煞气扩散、食物生长与周期大劫
│   │       ├── sim_human.cpp        # 人族状态机、异性婚配、特质变异与部族分合
│   │       ├── sim_beast.cpp        # 异兽生态、围猎战斗结算与老妖晋升
│   │       ├── sim_power.cpp        # 三大天道权柄结算
│   │       └── world_sim.cpp        # 主循环编排与查询接口实现
│   └── bind/                        # GDExtension 绑定模块（允许引入 godot-cpp 头）
│       ├── SConscript
│       ├── include/
│       │   └── bind.h               # WorldBridge 类声明
│       └── src/
│           ├── world_bridge.cpp     # 缓冲打包、帧间插值、古风日志拼装与实体拾取
│           └── register_types.cpp   # GDExtension 入口符号 dahuang_library_init
├── tests/
│   └── sim_cli/
│       └── main.cpp                 # 1000 年（360,000 Ticks）不变量断言与耗时统计
└── game/                            # Godot 4.7.2 游戏工程根目录
    ├── project.godot
    ├── bin/
    │   ├── dahuang.gdextension      # GDExtension 配置文件
    │   └── *.dll                    # SCons 输出的 debug / release 动态库
    ├── assets/
    │   └── sprites/                 # 预留外部美术贴图目录（附 README 说明图集尺寸规范）
    ├── shaders/
    │   ├── entity_multimesh.gdshader# 占位色块 / 外部 SpriteSheet 四向动画双模着色器
    │   └── map_overlay.gdshader     # 热力图平滑半透明混合着色器
    ├── scenes/
    │   └── main.tscn                # 主场景
    └── scripts/
        ├── main_controller.gd       # 时间累加器、倍速控制、权柄输入路由与终局检测
        ├── camera_rig.gd            # 拖拽平移、滚轮缩放、边界钳制与目标锁定跟随
        ├── map_renderer.gd          # TileMapLayer 地形绘制与热力图纹理刷新
        ├── entity_renderer.gd       # 人族/异兽/图腾 MultiMesh 更新与外部贴图槽位管理
        ├── hud_controller.gd        # 顶栏统计、底栏权柄、热力图切换与天道纪终弹窗
        ├── inspector_panel.gd       # 点击个体/老妖/部族实时洞察面板
        └── chronicle_panel.gd       # 右侧《大荒纪事》古风卷轴与点击跳转坐标
```

### 2.3 SCons 构建与 `godot-cpp` 预编译复用规范

1. **禁止重编 `godot-cpp`**：
   `godot-cpp/bin/` 下已存在预编译好的 `libgodot-cpp.windows.template_debug.x86_64.lib` 与 `libgodot-cpp.windows.template_release.x86_64.lib`（默认带 `_HAS_EXCEPTIONS=0` 编译）。根 `SConstruct` 调用 `godot-cpp/SConstruct` 前必须检测目标 `.lib` 是否存在，若已存在则向 `ARGUMENTS` / `env` 注入 `build_library=False`，使 `godot-cpp` 仅导出头文件路径与库链接项，跳过 500+ 源文件扫描与重编。
2. **克隆环境升级 C++23（`AGENT.md` §1.1）**：
   拿到 `godot_env` 后，必须调用 `ext_env = godot_env.Clone()`，将 `CXXFLAGS` 中的 `/std:c++17` 替换为：
   ```python
   # MSVC 编译选项（VS 18 Community）
   CXXFLAGS = ["/std:c++latest", "/Zc:__cplusplus", "/permissive-", "/utf-8", "/W4"]
   ```
   注意保留 `godot_env` 继承的 `_HAS_EXCEPTIONS=0` 以确保与 `libgodot-cpp` 的 STL ABI 完全一致。在 `_HAS_EXCEPTIONS=0` 下，`sim_cli` 的终端输出优先使用 `std::fwrite` / `cstdio` 或配合 `std::to_chars`，避免触发个别 MSVC STL `<format>` 分支下的异常宏告警。
3. **双构建目标**：
   - `scons target=template_debug` → 生成 `game/bin/libdahuang.windows.template_debug.x86_64.dll` 及 `build/bin/sim_cli.exe`（Godot 编辑器与 debug 导出共用 `template_debug`）。
   - `scons target=template_release` → 生成 `game/bin/libdahuang.windows.template_release.x86_64.dll` 及优化版 `build/bin/sim_cli.exe`（用于 `0.02 ms/tick` 性能基准验证）。
4. **`game/bin/dahuang.gdextension` 契约**：
   ```ini
   [configuration]
   entry_symbol = "dahuang_library_init"
   compatibility_minimum = "4.5"
   reloadable = true

   [libraries]
   windows.debug.x86_64 = "res://bin/libdahuang.windows.template_debug.x86_64.dll"
   windows.release.x86_64 = "res://bin/libdahuang.windows.template_release.x86_64.dll"
   ```

---

## 3. 时间尺度、空间坐标与帧间插值模型

### 3.1 时间与倍速体系

| 参数项 | 精确设定 | 说明 |
| --- | --- | --- |
| **基本步长** | `1 Tick = 1 天` | `WorldSim::step()` 每次调用推进 1 天 |
| **历法换算** | `1 节气 = 15 Ticks`，`1 年 = 24 节气 = 360 Ticks` | 年份 `year = tick_count / 360 + 1`（元年为第 1 年），节气索引 `solar_term = (tick_count % 360) / 15` |
| **0x（暂停）** | `0 Ticks / 秒` | 可自由平移缩放地图、点击洞察任意生灵、释放天道权柄 |
| **1x（观微）** | **`10 Ticks / 秒`（`0.10s / Tick`）** | **`36 秒 = 1 年`**；人族 16 岁成年需 `9.6 分钟`，60 岁寿终需 `36 分钟`，供玩家从容细察个体觅食、求偶、祭祀与猎兽 |
| **10x（岁月）** | **`100 Ticks / 秒`** | **`3.6 秒 = 1 年`**；一代人更替约 `1 分钟`，适合观察聚落扩张与新部族分家 |
| **50x（沧桑）** | **`500 Ticks / 秒`** | **约 `1.39 年 / 秒`（`0.72 秒 / 年`）**；适合快速推演百年血脉演化、周期大劫与跨代讨伐老妖 |

**渲染帧与逻辑步解耦算法（`main_controller.gd`）**：
- 维护浮点累加器 `sim_accumulator: float = 0.0`，每帧 `_process(delta)`：
  - 若处于暂停：`alpha = last_alpha`，不调用 `tick()`。
  - 若处于运行：`sim_accumulator += delta * ticks_per_second`。计算本帧应执行步数 `steps = int(floor(sim_accumulator))`。
  - **防卡死帧上限**：单帧最多执行 `min(steps, 60)` 步；若超出则丢弃多余 `sim_accumulator` 余量，防止低端机偶发卡顿时产生死亡螺旋。
  - 若 `steps > 0`，调用 `world_bridge.tick(steps)`，并令 `sim_accumulator -= steps`。
  - 计算帧间插值因子 `alpha = clampf(sim_accumulator, 0.0, 1.0)`，传入 `world_bridge.get_entity_render_data(alpha)`。

### 3.2 空间网格与连续坐标规范

- **网格尺寸**：MVP 默认 `width = 128, height = 128`（共 `16,384` 个 `Tile`），一维下标 `idx = y * width + x`。
- **像素映射**：Godot 2D 世界中固定 `TILE_PIXEL_SIZE = 16.0` px，整张地图尺寸为 `2048 × 2048` px。实体浮点坐标 `(x, y)` 单位为 **Tile**（范围 `[0.0f, 128.0f)`），转换为像素坐标即 `(x * 16.0f, y * 16.0f)`，所在格子坐标为 `(int(x), int(y))`。
- **丝滑帧间插值**：
  - 每次 `WorldSim::step()` 开始移动实体前，先执行 `prev_x = x; prev_y = y;`。
  - 新生成的实体（出生、初始化、分家）初始化时令 `prev_x = x; prev_y = y;`。
  - 当单帧执行 `steps == 1`（例如 `1x` 模式绝大部分帧为 0 或 1 步）时，`WorldBridge` 输出 `render_x = prev_x + (x - prev_x) * alpha`；当 `steps > 1`（`10x` / `50x` 高倍速同帧多步推进）时，`prev_x` 保存的是本帧最后一步前的坐标，同样线性平滑过渡，画面在任意刷新率下均无跳帧感。

---

## 4. 核心数据结构与 C++23 公开头契约

`core/sandbox/include/sandbox.h` 是模拟核唯一公开入口，**严禁引入任何 Godot 头文件**。代码风格严格执行 `AGENT.md`（**Tab 缩进、左花括号同行、`PascalCase` 类型、`snake_case` 函数与字段、`UPPER_SNAKE_CASE` 常量、全返回值 `[[nodiscard]]`、全不抛函数 `noexcept`、零 `pair`/`tuple` 返回**）：

```cpp
#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace core {

// ============================================================================
// 1. 基础枚举与位掩码常量
// ============================================================================

inline constexpr uint32_t TICKS_PER_SOLAR_TERM = 15;
inline constexpr uint32_t SOLAR_TERMS_PER_YEAR = 24;
inline constexpr uint32_t TICKS_PER_YEAR = TICKS_PER_SOLAR_TERM * SOLAR_TERMS_PER_YEAR; // 360

enum class Error : uint8_t {
	InvalidDimensions = 0,
	OutOfBounds,
	UnknownPower,
	InsufficientEssence,
	PowerOnCooldown,
	NoTargetTribe,
	InvalidTargetTerrain,
};

[[nodiscard]] std::string_view to_string(Error error) noexcept;

enum class Terrain : uint8_t {
	Wasteland = 0,  // 荒原：通行快，基础灵气低
	Forest = 1,     // 山林：通行略慢，富产食物
	Water = 2,      // 水域：不可通行天然屏障
	SpiritVein = 3, // 灵脉：极高灵气与食物上限，排斥煞气
};

enum class Sex : uint8_t {
	Male = 0,
	Female = 1,
};

enum class HumanState : uint8_t {
	Wander = 0,  // 游荡 / 求偶靠拢
	Forage = 1,  // 寻食采摘
	Flee = 2,    // 遇险逃跑
	Worship = 3, // 绕图腾祭祀
	Combat = 4,  // 结阵围猎异兽
};

enum class BeastSpecies : uint8_t {
	Herbivore = 0, // 食草异兽（鹿蜀、羬羊等）
	Predator = 1,  // 掠食凶兽（穷奇、狰、蛊雕等）
};

enum class BeastState : uint8_t {
	Patrol = 0, // 领地巡游
	Graze = 1,  // 觅食（食草兽吃草 / 凶兽猎食）
	Hunt = 2,   // 追击猎物或响应兽潮
	Flee = 3,   // 重伤退避（火焰威慑或濒死）
};

enum class Facing : uint8_t {
	Down = 0,
	Left = 1,
	Right = 2,
	Up = 3,
};

// 人族血脉特质位掩码 (Human::traits)
namespace TraitMask {
	inline constexpr uint32_t NONE = 0u;
	inline constexpr uint32_t BLIGHT_RESIST = 1u << 0; // 0x01 耐瘴：大幅减免煞气伤害
	inline constexpr uint32_t DIVINE_MIGHT = 1u << 1;  // 0x02 神力：提升生命上限与围猎伤害
	inline constexpr uint32_t LONGEVITY = 1u << 2;     // 0x04 长寿：寿命上限提升约 50%
	inline constexpr uint32_t FIRE_MASTERY = 1u << 3;  // 0x08 御火：攻击附带灼烧并震慑凶兽
}

// 部族传承技艺位掩码 (Tribe::tech_mask)
namespace TechMask {
	inline constexpr uint32_t NONE = 0u;
	inline constexpr uint32_t FIRECRAFT = 1u << 0;   // 0x01 钻木取火：降低饥饿消耗、提高进食效率与火攻加成
	inline constexpr uint32_t HUNTING = 1u << 1;     // 0x02 狩猎：允许族人主动集结围猎凶兽并获兽肉饱腹
	inline constexpr uint32_t HERBOLOGY = 1u << 2;   // 0x04 抗瘴草药：全族减免煞气伤害并加快生命恢复
	inline constexpr uint32_t ALL = FIRECRAFT | HUNTING | HERBOLOGY;
}

// 图腾崇拜类型 (Tribe::totem_id)
enum class TotemType : uint8_t {
	Ancestor = 0,    // 祖灵（默认初始图腾）
	Thunder = 1,     // 雷霆（目睹天雷神迹改奉，小幅提升移速与战意）
	SpiritSpring = 2,// 灵泉（沐浴聚灵神迹改奉，提升香火产出）
	BeastSlayer = 3, // 戮妖（讨伐千年老妖改奉，提升对异兽伤害）
};

// 天道权柄类型
enum class PowerId : uint8_t {
	GatherQi = 0,      // 聚灵
	HeavenThunder = 1, // 天雷
	Enlighten = 2,     // 启迪
};

// 《大荒纪事》事件类型
enum class EventType : uint8_t {
	TribeFounded = 0,   // 部族建立（初始立族或人口繁盛分家开拓）
	TechAwakened = 1,   // 技艺觉醒（自发顿悟或天道启迪）
	GenMilestone = 2,   // 代际更替里程碑（某氏族繁衍至第 5/10/20/30... 代）
	DivineMiracle = 3,  // 天道神迹降临（聚灵成脉、天雷诛邪、天机启迪）
	Calamity = 4,       // 兽潮或煞潮大劫爆发
	AncientYaoBorn = 5, // 凶兽晋升名号老妖
	AncientYaoKill = 6, // 名号老妖屠戮聚落惨案
	AncientYaoSlain = 7,// 人族跨代讨伐诛杀老妖
	TribeMerged = 8,    // 孤寡残部并入邻近氏族
	TribeExtinct = 9,   // 氏族覆灭绝嗣
	HumanityExtinct = 10,// 大荒人族全灭（触发天道纪终）
};

enum class OverlayMode : uint8_t {
	Combined = 0, // 综合视图（青绿灵气 + 暗紫煞气 + 金黄富食点）
	Qi = 1,       // 纯灵气热力图
	Blight = 2,   // 纯煞气热力图
	Food = 3,     // 纯食物储量热力图
};

enum class EntityKind : uint8_t {
	None = 0,
	Human = 1,
	Beast = 2,
	TribeTotem = 3,
};

// ============================================================================
// 2. 全局平衡配置表（constexpr 值类型，支持单测定制注入）
// ============================================================================

struct SimConfig {
	uint32_t default_width = 128;
	uint32_t default_height = 128;
	uint32_t max_humans = 1000;
	uint32_t max_herbivores = 120;
	uint32_t max_predators = 28;
	uint32_t max_ancient_yao = 5;

	// 初始世界投放
	uint32_t initial_tribes = 3;
	uint32_t initial_humans_per_tribe = 14; // 7 男 + 7 女
	uint32_t initial_herbivores = 36;
	uint32_t initial_predators = 8;
	uint32_t initial_blight_rifts = 3;
	float initial_essence = 100.0f;
	float max_essence = 300.0f;

	// 环境参数
	float food_growth_per_qi = 0.0008f;
	float food_blight_penalty = 0.0012f;
	float blight_diffusion_rate = 0.045f;
	float blight_natural_decay = 0.035f;
	float rift_blight_output = 0.65f;
	uint32_t calamity_min_years = 35;
	uint32_t calamity_max_years = 45;

	// 人族参数
	uint32_t human_adult_years = 16;
	uint32_t human_fertile_max_years = 45;
	uint32_t human_min_lifespan_years = 52;
	uint32_t human_max_lifespan_years = 68;
	uint32_t human_repro_cooldown_years = 4;
	float human_base_speed = 0.22f;          // 每 Tick 移动格数（1x 10Ticks/s 下为 2.2 格/秒）
	float human_hunger_decay = 0.45f;        // 每 Tick 饥饿损耗
	float human_blight_damage_threshold = 25.0f;
	uint32_t tribe_split_population = 48;

	// 天道权柄参数（消耗 / 半径 / 冷却 Tick 数）
	float power_gather_qi_cost = 30.0f;
	float power_gather_qi_radius = 6.0f;
	uint32_t power_gather_qi_cd_ticks = 30;  // 1x 下 3 秒

	float power_thunder_cost = 45.0f;
	float power_thunder_outer_radius = 5.0f;
	float power_thunder_inner_radius = 1.8f;
	uint32_t power_thunder_cd_ticks = 50;    // 1x 下 5 秒

	float power_enlighten_cost = 60.0f;
	float power_enlighten_radius = 8.0f;
	uint32_t power_enlighten_cd_ticks = 80;  // 1x 下 8 秒
};

// ============================================================================
// 3. 核心紧凑实体与网格数据结构（POD 聚合体，零虚函数、零堆指针）
// ============================================================================

struct Tile {
	Terrain terrain = Terrain::Wasteland;
	bool is_blight_rift = false;       // 是否为常态瘴气裂隙
	uint16_t rift_suppressed_ticks = 0;// 被天雷镇压剩余 Tick 数
	float qi = 20.0f;                  // 灵气 (0~100)
	float blight = 0.0f;               // 煞气 (0~100)
	float food = 20.0f;                // 食物储量 (0~100)
};

struct Human {
	uint32_t id = 0;
	uint32_t tribe_id = 0;
	float x = 0.0f;
	float y = 0.0f;
	float prev_x = 0.0f;
	float prev_y = 0.0f;
	float target_x = 0.0f;
	float target_y = 0.0f;
	float hp = 100.0f;                 // 生命值 (0~max_hp)
	float max_hp = 100.0f;             // 基础 100，神力特质为 145
	float hunger = 85.0f;              // 饱腹度 (0~100)，归零饿死
	uint32_t age = 0;                  // 当前年龄（单位：Tick）
	uint32_t max_age = 21600;          // 寿命上限（单位：Tick）
	uint16_t repro_cooldown = 0;       // 繁衍冷却剩余 Tick
	uint16_t action_timer = 0;         // 状态持续/攻击间隔计时
	uint16_t generation = 1;           // 代数（始祖为第 1 代）
	uint16_t given_name_id = 0;        // 名字词库索引（配合氏族与性别拼装姓名）
	uint32_t traits = TraitMask::NONE; // 血脉特质位掩码
	uint32_t target_entity_id = 0;     // 围猎/求偶目标 ID
	Sex sex = Sex::Male;
	HumanState state = HumanState::Wander;
	Facing facing = Facing::Down;
	bool alive = true;
};

struct Beast {
	uint32_t id = 0;
	float x = 0.0f;
	float y = 0.0f;
	float prev_x = 0.0f;
	float prev_y = 0.0f;
	float home_x = 0.0f;
	float home_y = 0.0f;
	float hp = 120.0f;
	float max_hp = 120.0f;
	float hunger = 80.0f;
	uint32_t age = 0;                  // 当前年龄（单位：Tick）
	uint32_t max_age = 180000;         // 寿命上限（食草 200~300年，凶兽 500~900年）
	uint16_t repro_cooldown = 0;
	uint16_t attack_cooldown = 0;
	uint16_t kills = 0;                // 累计吞噬人族数量（驱动老妖晋升与惨案记录）
	uint16_t recent_kills_in_raid = 0; // 单次袭村累计击杀
	uint16_t yao_prefix_id = 0;        // 老妖地名/凶煞前缀索引（如“赤水”“苍山”）
	uint8_t species_name_id = 0;       // 异兽种名索引（鹿蜀/羬羊 或 穷奇/狰/蛊雕）
	BeastSpecies species = BeastSpecies::Herbivore;
	BeastState state = BeastState::Patrol;
	Facing facing = Facing::Down;
	bool is_ancient_yao = false;       // 是否已晋升为传世名号老妖
	bool raid_active = false;          // 是否处于周期兽潮狂暴迁徙中
	bool alive = true;
};

struct Tribe {
	uint32_t id = 0;
	uint16_t surname_id = 0;           // 氏族名索引（如“有巢”“燧人”“东山”）
	uint16_t color_id = 0;             // 氏族代表色索引 (0~15)
	float camp_x = 0.0f;               // 图腾聚落中心 X
	float camp_y = 0.0f;               // 图腾聚落中心 Y
	uint32_t tech_mask = TechMask::NONE;
	TotemType totem = TotemType::Ancestor;
	float faith = 0.0f;                // 累积香火缓冲
	uint16_t blessed_births_left = 0;  // 「启迪」赐福剩余高变异新生儿名额
	uint16_t beast_kills = 0;          // 累计击杀异兽数（满 3 头自发领悟「狩猎」）
	uint16_t blight_survivor_births = 0;// 瘴区累计诞下存活婴儿数（满 5 人领悟「抗瘴草药」）
	uint16_t highest_gen_logged = 1;   // 已记录代际里程碑的最高代数
	uint16_t member_count = 0;
	uint16_t male_count = 0;
	uint16_t female_count = 0;
	uint16_t lonely_ticks = 0;         // 单性别或极少人口持续 Tick 数（超限触发并族）
	bool alive = true;
};

struct EventLog {
	uint64_t tick = 0;
	uint32_t year = 1;
	EventType type = EventType::TribeFounded;
	uint32_t subject_id = 0;           // 主体 ID（部族 ID 或老妖 ID）
	uint32_t secondary_id = 0;         // 客体 ID（并入目标部族 ID、讨伐老妖 ID 等）
	uint32_t param_a = 0;              // 附加参数 A（技艺位、代数、权柄类型、伤亡人数等）
	uint32_t param_b = 0;              // 附加参数 B（备用数值）
	uint16_t tile_x = 0;               // 事发瓦片坐标 X（供 UI 点击跳转镜头）
	uint16_t tile_y = 0;               // 事发瓦片坐标 Y
};

// ============================================================================
// 4. 命名查询与操作结果结构体（严格遵循 R3：禁止使用 pair / tuple）
// ============================================================================

struct WorldStats {
	uint64_t total_ticks = 0;
	uint32_t year = 1;
	uint32_t solar_term = 0;           // 0~23 二十四节气索引
	uint32_t alive_humans = 0;
	uint32_t alive_tribes = 0;
	uint32_t max_generation = 0;
	uint32_t alive_herbivores = 0;
	uint32_t alive_predators = 0;
	uint32_t alive_ancient_yao = 0;
	uint32_t total_tribes_founded = 0;
	uint32_t ancient_yao_slain_count = 0;
	float heaven_essence = 0.0f;
	float max_essence = 300.0f;
	uint32_t power_cd_gather_qi = 0;
	uint32_t power_cd_thunder = 0;
	uint32_t power_cd_enlighten = 0;
	uint32_t next_calamity_year = 0;
	bool humanity_ever_existed = false;
	bool extinction_triggered = false; // 人族首次归零时置 true
};

struct CastOutcome {
	PowerId power = PowerId::GatherQi;
	float essence_spent = 0.0f;
	uint32_t affected_humans = 0;
	uint32_t affected_beasts = 0;
	uint32_t target_tribe_id = 0;
	uint32_t unlocked_tech = 0;
	bool spirit_vein_created = false;
};

struct PickedTarget {
	EntityKind kind = EntityKind::None;
	uint32_t id = 0;
	float distance = 0.0f;
};

// ============================================================================
// 5. WorldSim 模拟主类接口
// ============================================================================

class WorldSim {
public:
	WorldSim() noexcept = default;

	[[nodiscard]] std::expected<void, Error> init_world(
		uint32_t width,
		uint32_t height,
		uint64_t seed,
		const SimConfig& config = SimConfig{}
	) noexcept;

	void step(uint32_t steps = 1) noexcept;

	[[nodiscard]] std::expected<CastOutcome, Error> cast_power(
		PowerId power,
		int32_t tile_x,
		int32_t tile_y
	) noexcept;

	// 只读数据访问接口（零拷贝视图）
	[[nodiscard]] uint32_t width() const noexcept { return m_width; }
	[[nodiscard]] uint32_t height() const noexcept { return m_height; }
	[[nodiscard]] uint64_t seed() const noexcept { return m_seed; }
	[[nodiscard]] WorldStats stats() const noexcept;

	[[nodiscard]] std::span<const Tile> tiles() const noexcept { return m_tiles; }
	[[nodiscard]] std::span<const Human> humans() const noexcept { return m_humans; }
	[[nodiscard]] std::span<const Beast> beasts() const noexcept { return m_beasts; }
	[[nodiscard]] std::span<const Tribe> tribes() const noexcept { return m_tribes; }

	[[nodiscard]] std::optional<Human> find_human(uint32_t id) const noexcept;
	[[nodiscard]] std::optional<Beast> find_beast(uint32_t id) const noexcept;
	[[nodiscard]] std::optional<Tribe> find_tribe(uint32_t id) const noexcept;

	[[nodiscard]] PickedTarget pick_nearest(float world_x, float world_y, float max_radius) const noexcept;

	// 取出并清空增量事件队列
	[[nodiscard]] std::vector<EventLog> pop_event_logs() noexcept;

	// 古风词库静态查询辅助（纯 string_view 零分配）
	[[nodiscard]] static std::string_view tribe_surname(uint16_t surname_id) noexcept;
	[[nodiscard]] static std::string_view human_given_name(Sex sex, uint16_t name_id) noexcept;
	[[nodiscard]] static std::string_view yao_prefix(uint16_t prefix_id) noexcept;
	[[nodiscard]] static std::string_view beast_species_name(BeastSpecies species, uint8_t name_id) noexcept;
	[[nodiscard]] static std::string_view solar_term_name(uint32_t term_index) noexcept;

private:
	uint32_t m_width = 0;
	uint32_t m_height = 0;
	uint64_t m_seed = 0;
	uint64_t m_rng_state[4]{};
	uint64_t m_tick_count = 0;
	SimConfig m_cfg{};

	float m_heaven_essence = 100.0f;
	uint32_t m_cd_gather_qi = 0;
	uint32_t m_cd_thunder = 0;
	uint32_t m_cd_enlighten = 0;
	uint64_t m_next_calamity_tick = 0;
	uint32_t m_calamity_count = 0;
	uint32_t m_next_human_id = 1;
	uint32_t m_next_beast_id = 1;
	uint32_t m_next_tribe_id = 1;
	uint32_t m_ancient_yao_slain_count = 0;
	bool m_humanity_ever_existed = false;
	bool m_extinction_logged = false;

	std::vector<Tile> m_tiles;
	std::vector<Human> m_humans;
	std::vector<Beast> m_beasts;
	std::vector<Tribe> m_tribes;
	std::vector<EventLog> m_event_logs;

	// 内部平面网格索引缓冲（避免每帧堆分配）
	std::vector<int32_t> m_human_grid_head;
	std::vector<int32_t> m_human_grid_next;
	std::vector<int32_t> m_beast_grid_head;
	std::vector<int32_t> m_beast_grid_next;
	std::vector<float> m_blight_scratch;
};

} // namespace core
```

### 4.1 槽位复用与内存管理约定
- 为避免 `m_humans` 与 `m_beasts` 在运行数百年后无限膨胀，每经过 `360 Ticks`（每年年终）做一次死亡槽位紧缩或使用空闲槽位复用，**但 `id` 单调递增永不复用旧 ID**（确保洞察面板锁定的已故实体不会突然变成另一个新生儿，且 `find_human(id)` 可通过二分查找按 `id` 升序排列的存活数组在 `O(log N)` 内定位）。
- **零堆分配古风词库（`core/sandbox/src/names_table.h`）**：
  - **氏族名（32 个）**：`有巢、燧人、伏羲、神农、轩辕、烈山、东山、北冥、青丘、赤水、苍梧、昆仑、涂山、有虞、空桑、穷桑、丹水、黑水、白鹿、云梦、大庭、柏皇、中央、栗陆、骊连、赫胥、尊卢、混沌、昊英、朱襄、葛天、阴康`（显示时自动加“氏”，如“东山氏”）。
  - **男名（32 个）**：`石、木、山、川、虎、猛、羿、夸、炎、岳、风、雷、云、泽、苍、玄、砾、岩、松、柏、锋、烈、拓、荒、野、猎、弓、盾、炬、垣、鸿、磐`。
  - **女名（32 个）**：`禾、溪、月、灵、瑶、桑、兰、芷、雪、霞、露、萤、竹、薇、荷、柳、羽、音、星、岚、湘、沁、苏、葵、苓、菁、萝、蔓、霓、虹、玉、珠`。（人族全名格式：`{氏族}·{名}`，如 `东山·石`、`青丘·禾`）。
  - **老妖前缀（24 个）**：`赤水、黑山、苍梧、北冥、幽谷、血泽、断崖、寒渊、焚林、瘴海、白骨、雷泽、狂风、阴山、大泽、玄冥、蚀月、吞日、裂地、覆海、枯木、腐泉、鬼哭、荒冢`。
  - **异兽种名**：食草兽 `[鹿蜀, 羬羊, 麮, 狡]`；掠食凶兽 `[穷奇, 狰, 蛊雕, 饕餮]`。（老妖全称格式：`{前缀}{种名}`，如 `赤水穷奇`、`黑山狰`）。

---

## 5. 核心模拟规则与精确数学公式

每次 `WorldSim::step(1)` 按严格固定顺序依次执行以下 **5 个阶段**：
1. 备份上一帧坐标（`prev_x = x; prev_y = y;`）、冷却递减与平面空间网格重建（`O(N)`）。
2. **环境循环与周期大劫（`step_environment`）**。
3. **人族生存、状态机、异性婚配与部族分合（`step_humans_and_tribes`）**。
4. **异兽生态、围猎战斗与老妖晋升（`step_beasts`）**。
5. **香火转化本源、年终紧缩与人族灭绝判定（`step_economy_and_checks`）**。

---

### 5.0 世界初始化算法（`init_world`）

1. **确定性 PRNG**：使用 `seed` 经 `SplitMix64` 初始化 `Xoshiro256**` 状态数组 `m_rng_state[4]`，确保相同种子在任何机器上的地形、出生、变异与兽潮完全一致。
2. **双层噪声地形生成**：
   - 计算归一化 3 阶分形值噪声：海拔 `elev(x, y) ∈ [0, 1]`（基础频率 `1/32`）与灵韵 `aura(x, y) ∈ [0, 1]`（基础频率 `1/20`），并对地图四周边缘 4 格施加轻度下降梯度形成环水或山缘边界。
   - 地形分类规则：
     - 若 `elev < 0.28f` → `Terrain::Water`（水域，约占 16%~20%），`qi = 15, food = 0`。
     - 否则若 `aura > 0.86f && elev > 0.45f` → `Terrain::SpiritVein`（灵脉，约占 2%），`qi = 92, food = 90`。
     - 否则若 `elev > 0.56f || aura > 0.58f` → `Terrain::Forest`（山林，约占 38%），`qi = 55, food = 65`。
     - 否则 → `Terrain::Wasteland`（荒原，约占 42%），`qi = 20, food = 22`。
   - **主大陆连通性保障**：对非水域格子做一次 BFS 连通分量标记，找出最大陆地连通块 `main_land`。若 `main_land` 面积 `< 总格数 * 0.60`，自动抬高阈值桥接狭窄水道；若全图 `SpiritVein` 少于 5 格，在 `main_land` 内随机挑高 `aura` 陆地补足 5 处灵脉。所有初始部族、异兽与瘴渊**仅允许生成在 `main_land` 连通块上**，杜绝孤岛死局。
3. **瘴气裂隙布置**：在 `main_land` 边缘距离中心 `> 42` 格的 `Wasteland` 上挑选 3 处彼此间距 `≥ 35` 格的格子设为 `is_blight_rift = true, blight = 75.0f`。
4. **初始部族与异兽投放**：
   - 在距离所有瘴气裂隙 `≥ 32` 格、周边 `5×5` 陆地占比 `≥ 80%` 且平均 `food ≥ 40` 的位置挑选 3 处聚落中心（彼此间距 `≥ 32` 格），创建 3 个初始 `Tribe`，每个部族在图腾周围半径 `2.5` 格内生成 `7 男 + 7 女`（共 14 人，年龄随机 `16 ~ 26` 岁，第 1 代）。
   - 在 `main_land` 随机陆地投放 36 头食草异兽；在距离任一初始聚落 `≥ 24` 格的陆地投放 8 头掠食凶兽。
   - 设定首次周期大劫时间：`m_next_calamity_tick = rand_range(35, 45) * TICKS_PER_YEAR`。

---

### 5.1 子系统一：环境循环与周期大劫（`step_environment`）

各格子地形的基准参数表（`consteval` 查表）：

| 地形 (`Terrain`) | 基准灵气 $Q_{\text{base}}$ | 食物上限 $F_{\max}$ | 移动速度倍率 $M_{\text{spd}}$ | 可通行性 |
| --- | --- | --- | --- | --- |
| `Wasteland`（荒原） | `18.0` | `32.0` | `1.00` | 可通行 |
| `Forest`（山林） | `55.0` | `82.0` | `0.80` | 可通行 |
| `Water`（水域） | `15.0` | `0.0` | `0.00` | **不可通行** |
| `SpiritVein`（灵脉） | `90.0` | `100.0` | `1.00` | 可通行 |

1. **灵气回归与煞气压制**：
   每个非水域格子每 Tick 更新灵气：
   $$Q_{t+1} = \text{clamp}\Big(Q_t + 0.02 \cdot (Q_{\text{base}} - Q_t) - 0.004 \cdot \max(0, B_t - 40),\; 0,\; 100\Big)$$
2. **煞气渗出、扩散与衰减**（为性能计，全图扩散可每 `5 Ticks` 批量结算一次并将系数乘 5，效果等价且耗时减至 1/5）：
   - 若 `tile.is_blight_rift` 且 `rift_suppressed_ticks == 0`：每 Tick 注入 `+0.65` 煞气（上限 100）。
   - 设四邻格中 `B_{\text{nbr}} > B_t + 8.0` 的最大邻格煞气差为 $\Delta B_{\max} = \max(0, \max_{\text{nbr}} B_{\text{nbr}} - B_t)$，地形阻尼系数 $\eta$（普通陆地 `1.0`，水域 `0.3`，灵脉 `0.25`）：
     $$B_{t+1} = \text{clamp}\Big(B_t + 0.012 \cdot \eta \cdot \Delta B_{\max} - 0.035 - (0.08 \text{ if SpiritVein}),\; 0,\; 100\Big)$$
     由此保证：无源头的孤立煞气团会自然消散，瘴渊周边维持半径 `8~12` 格的梯度瘴区（外围 `blight ∈ [25, 55]` 恰适合边缘人族诱发「耐瘴」变异而不致瞬间毙命），而灵脉具有天然净土屏障作用。
3. **食物再生与枯萎**：
   对非水域格：
   $$F_{t+1} = \text{clamp}\Big(F_t + 0.0008 \cdot Q_t \cdot \Big(1 - \frac{F_t}{F_{\max}}\Big) - 0.0012 \cdot \max(0, B_t - 20),\; 0,\; F_{\max}\Big)$$
4. **周期大劫触发（每 `35 ~ 45` 年一次）**：
   当 `m_tick_count >= m_next_calamity_tick` 时，`m_calamity_count++`，重置下次间隔 `rand_range(35, 45) * 360`，按 `50% / 50%` 触发其一：
   - **灾异 A · 煞潮喷发**：随机选择一处未被镇压的瘴气裂隙（若全部被镇压则选一处偏远荒原），对其半径 `R = 9.0` 格内陆地按距离衰减注入煞气 $\Delta B = 90 \cdot (1 - d / 9.0)$，记录 `EventLog{.type = EventType::Calamity, .param_a = 0}`。
   - **灾异 B · 凶兽兽潮**：若当前存活掠食凶兽 `< max_predators`，在 `main_land` 边缘荒原生成 `min(2 + m_calamity_count / 3, 5)` 头成年掠食凶兽，并将场上最近 `3` 头凶兽置为 `raid_active = true`，令其巡游目标指向最近存活部族的图腾坐标，记录 `EventLog{.type = EventType::Calamity, .param_a = 1}`。

---

### 5.2 子系统二：人族生存、状态机、异性婚配与部族演化（`step_humans_and_tribes`）

#### 1. 个体生理结算（每 Tick）
- **年龄与寿终**：`age += 1`；若 `age >= max_age`，自然老死（`alive = false`）。
- **饥饿代谢**：
  - 基础消耗 `decay = 0.45f`；若所属部族已解锁 `TechMask::FIRECRAFT`（钻木取火），降为 `0.34f`（熟食耐饥）。
  - `hunger = max(0.0f, hunger - decay)`；若 `hunger <= 0.0f`，每 Tick 扣减 `hp -= 1.2f`。
- **煞气侵蚀与生命恢复**：
  - 所在格 `B = tile.blight`。若 `B > 25.0f`：
    - 原始伤害 `raw_dmg = 0.018f * (B - 25.0f)`。
    - 减伤乘数：拥有 `TraitMask::BLIGHT_RESIST`（耐瘴）乘 `0.35f`；部族拥有 `TechMask::HERBOLOGY`（抗瘴草药）再乘 `0.45f`（双加持下仅受 `15.75%` 伤害，可在重度瘴区生存）。
    - `hp -= raw_dmg * resist_mult`。
  - 若 `B <= 25.0f && hunger >= 55.0f`：每 Tick 恢复生命 `hp = min(max_hp, hp + (has_herbology ? 0.35f : 0.15f))`。
  - 若 `hp <= 0.0f`：死亡（`alive = false`）。

#### 2. 人族五态行为状态机（按严格优先级评估）

1. **`Flee`（逃跑，最高优先级）**：
   - **触发条件**：半径 `6.5` 格内存在存活掠食凶兽，且**不满足**下述结阵围猎条件（例如未成年、濒死 `hp < 35`、或本族未掌握「狩猎」且周围 6 格内成年同族少于 4 人）。
   - **行为**：沿背离最近凶兽向量与朝向本族图腾向量的合成方向以 `1.25x` 移速奔逃。
2. **`Combat`（结阵围猎，次高优先级）**：
   - **触发条件**：个体成年（`age >= 16 * 360`）、`hp >= 35`、`hunger >= 25`，且满足以下任一：
     - 所属部族已解锁 `TechMask::HUNTING`，且半径 `9.0` 格内发现掠食凶兽（或 `hunger < 60` 时半径 `7.0` 格内发现食草异兽）；
     - 虽未解锁「狩猎」，但凶兽侵入本族图腾半径 `7.0` 格内且周边有 `≥ 4` 名健康成年族人自发保卫家园。
   - **行为**：向目标异兽移动；距离 `≤ 1.3` 格且 `action_timer == 0` 时发动攻击（冷却 `12 Ticks`）：
     $$\text{Dmg}_{\text{human}} = 8.0 \times (1.6 \text{ if 神力}) \times (1.25 \text{ if 戮妖图腾}) + (5.0 \text{ if 御火}) + (3.0 \text{ if 钻木取火})$$
     若本击带有火焰（`御火` 或 `钻木取火`），对非老妖普通凶兽累计恐吓值，使其在 `hp < 35%` 时溃逃。若异兽在本击死亡：半径 `6` 格内参战族人立即恢复 `+45` 饱腹度，`tribe.beast_kills++`（若 `beast_kills >= 3` 且未掌握 `HUNTING`，立即自发觉醒 `TechMask::HUNTING` 并记 `EventLog::TechAwakened`！）。
3. **`Forage`（觅食）**：
   - **触发条件**：`hunger < 65.0f`（或处于持续进食直至 `hunger >= 88.0f`）。
   - **行为**：若当前格 `food >= 6.0f`，停留采集：单 Tick 消耗格子 `food` 最多 `4.0f`，恢复 `hunger += eaten * (has_firecraft ? 6.2f : 4.8f)`。否则在半径 `10` 格内采样评估得分最高的可通行格子 `score = food - 0.5 * blight - 0.8 * dist` 前往觅食。
4. **`Worship`（绕图腾祭祀）**：
   - **触发条件**：成年、`hunger >= 68.0f`、`hp >= 70.0f`、聚落安全，当个体距本族图腾 `≤ 5.0` 格时有概率进入持续 `60 Ticks` 的绕柱祈祷。
   - **行为**：围绕 `(camp_x, camp_y)` 半径 `1.5 ~ 3.0` 格缓慢环行，每 Tick 为部族贡献香火 `+0.0035f * (1.3f if 灵泉图腾)`；若在雷雨余威或火种旁祭祀且族中有 `御火` 者，极小概率（`0.0004 / Tick`）顿悟 `TechMask::FIRECRAFT`。
5. **`Wander`（游荡与异性靠拢）**：
   - **行为**：若成年、饱腹（`hunger >= 65`）、`repro_cooldown == 0`（具备婚配条件），向本族图腾周围半径 `3.5` 格内随机点漫步（自然促成族内适龄单身男女相遇）；否则在图腾半径 `12` 格内随机漫游。

**水域碰撞滑动规则**：任何移动 `(dx, dy)` 先检测目标格 `(int(nx), int(ny))` 是否越界或为 `Terrain::Water`；若受阻，依次尝试仅移动 X 分量 `(nx, y)` 或仅移动 Y 分量 `(x, ny)`；同时根据实际位移向量更新 `facing`（`|dx| >= |dy|` 取左右，否则取上下）。

#### 3. 严格男女异性婚配与血脉遗传变异
当一名**成年女性**（`Sex::Female`，`16岁 <= age <= 45岁`，`hunger >= 65`，`hp >= 50`，`repro_cooldown == 0`）且当前世界存活总人口 `< max_humans` 时，每 `10 Ticks` 在半径 `2.5` 格内检索满足同等生理条件的同部族（或 `3.0` 格内友好邻族）**成年男性（`Sex::Male`）**：
1. **配对成功结算**：
   - 双方同时进入生育冷却：`repro_cooldown = 4 * TICKS_PER_YEAR`（4 年），各自消耗 `hunger -= 18.0f`。
   - 新生儿在母亲坐标诞生：`age = 0`，`generation = max(father.generation, mother.generation) + 1`。
   - **性别决定与小样本防绝嗣修正**：若本族当前 `male_count < 3 && female_count >= 3`，新生儿为男性的概率上调至 `75%`；反之若 `female_count < 3 && male_count >= 3`，为女性的概率上调至 `75%`；其余正常情况严格 `50% / 50%`。
2. **血脉特质继承与环境定向变异**：
   对 4 项特质位 $k \in \{\text{耐瘴}, \text{神力}, \text{长寿}, \text{御火}\}$ 独立检定：
   - **双亲遗传率**：若父母双方均携带 $k$，继承概率 `85%`；若仅一方携带 $k$，继承概率 `45%`。
   - **环境定向变异率**（若未从父母继承 $k$，按出生点环境额外检定变异；若 `tribe.blessed_births_left > 0` 则变异率乘 **4.0 倍**并扣减 1 次赐福名额）：
     - `0x01 耐瘴`：出生格 `blight >= 28.0f` 时变异率 `12%`（常态 `1%`）；且出生格 `blight >= 25.0f` 时令 `tribe.blight_survivor_births++`（满 5 名自动觉醒 `TechMask::HERBOLOGY`！）。
     - `0x02 神力`：父母任一方曾参与围猎或周边 `12` 格有凶兽时变异率 `8%`（常态 `1.5%`）。
     - `0x04 长寿`：出生格 `qi >= 75.0f`（如灵脉/聚灵区）时变异率 `10%`（常态 `1%`）。若获得 `长寿`，`max_age` 设为 `rand_range(82, 105) * 360`，否则为 `rand_range(52, 68) * 360`。
     - `0x08 御火`：部族奉 `Thunder` 图腾或已解锁 `钻木取火` 时变异率 `8%`（常态 `1%`）。
3. **代际里程碑事件**：若 `child.generation >= tribe.highest_gen_logged + 5`（每跨越 5 代：第 5、10、15、20... 代），更新 `highest_gen_logged` 并写入 `EventLog::GenMilestone`。

#### 4. 部族分家开拓与孤寡残部并族
每 `60 Ticks`（每 4 个节气）对所有存活 `Tribe` 做一次社会结构演进检查：
- **人口繁盛分家建族**：
  - 条件：`tribe.member_count >= 48`，存活总氏族数 `< 16`，且族内至少有 `6` 名成年健康男性与 `6` 名成年健康女性。
  - 执行：在 `main_land` 上采样搜索距离所有现有存活部族图腾 `>= 22` 格、距瘴渊 `>= 18` 格且周边 `food + qi` 评分最高的可通行陆地 `(new_cx, new_cy)`。若找到，创立新 `Tribe`（分配新氏族名与新颜色，**完整继承母族 `tech_mask` 与 `totem`**），抽调 `6 男 + 6 女` 青年改隶新部族并将目标设为新图腾坐标，写入 `EventLog::TribeFounded`。
- **孤寡残部并族与覆灭**：
  - 若 `tribe.member_count == 0`：标记 `tribe.alive = false`，写入 `EventLog::TribeExtinct`。
  - 若 `tribe.member_count <= 3` 或 `(tribe.male_count == 0 || tribe.female_count == 0)`：累加 `lonely_ticks += 60`；当 `lonely_ticks >= 2 * 360`（持续 2 年失去繁衍可能）时，搜索 `38` 格内人数最多的其他存活部族——若存在则将残余成员全部并入该邻族（写入 `EventLog::TribeMerged`），避免严格异性繁殖下残余单性别小部落无意义空转。

---

### 5.3 子系统三：异兽生态与「千年老妖」跨代叙事（`step_beasts`）

| 异兽类型 | 初始 `max_hp` | 移动速度 / Tick | 寿命区间（年） | 攻击力 / 间隔 | 生态行为特征 |
| --- | --- | --- | --- | --- | --- |
| **食草异兽**（鹿蜀等） | `70.0` | `0.20` | `200 ~ 300` | 无主动攻击 | 强烈趋向高 `qi` 与高 `food` 格进食（**会被玩家的「聚灵」吸引聚集**）；遇凶兽或围猎人族四散奔逃；饱腹且低密度时每 `18` 年缓慢繁衍 |
| **掠食凶兽**（穷奇等） | `140.0` | `0.25` | `500 ~ 900` | `22.0` / `15 Ticks` | 领地半径 `20` 格巡游；饥饿 `< 75` 时优先猎杀半径 `10` 格内食草兽或落单人族；每杀 1 人恢复 `+35` 饱腹并在原地残留 `+6.0` 煞气；低密度时每 `45` 年极缓慢繁衍 |
| **传世老妖**（晋升态） | **`460.0`** | `0.27` | `800 ~ 1200` | **`38.0`** / `14 Ticks` | 免疫火焰恐吓溃逃；脱战时每 Tick 自愈 `+0.08 HP`；拥有专属古风名号（如“赤水穷奇”），单凭几名普通凡人绝难撼动 |

- **晋升名号老妖触发条件**：
  当一头普通掠食凶兽满足 `(kills >= 6 || age >= 100 * TICKS_PER_YEAR)` 且当前世界存活老妖数 `< max_ancient_yao (5)` 时：
  - `is_ancient_yao = true`，`max_hp = 460.0f`，`hp = 460.0f`，`max_age = max(max_age, 1000 * TICKS_PER_YEAR)`。
  - 根据所在区域地形/方位确定性分配 `yao_prefix_id`，写入 `EventLog::AncientYaoBorn`！
- **跨代仇杀与讨伐史诗结算**：
  - 每当一头老妖累计新屠杀人族满 `8` 人（`kills % 8 == 0`），写入一条 `EventLog::AncientYaoKill`（《大荒纪事》记载老妖袭破某氏族惨案）。
  - 当一头 `is_ancient_yao` 被人族围猎击杀（或被天雷与人族合力诛灭，最后一击由人族造成）时：
    1. 写入最高级别史诗事件 `EventLog::AncientYaoSlain`（记载讨伐氏族、老妖名号与历时岁数）。
    2. 讨伐部族立即获得 `+80.0f` 香火（折算大量天道本源），全族立即解锁 `TechMask::HUNTING`，并将部族图腾升格为 **`TotemType::BeastSlayer`（戮妖图腾）**！

---

### 5.4 子系统四：三大天道权柄与香火经济（`cast_power`）

#### 1. 香火产出天道本源公式
每个存活部族每 Tick 将累积香火转化为玩家全局 `heaven_essence`：
- 基础供奉：每名存活成年族人每 Tick 产生 `+0.00035f` 香火；处于 `Worship` 祭祀状态的族人额外产生 `+0.0035f` 香火。
- 每 Tick 将 `tribe.faith` 按 `10%` 速率汇入 `m_heaven_essence`（受 `max_essence = 300.0f` 上限钳制）。在初始约 42 名人族规模下，`1x`（10 Ticks/秒）每秒约稳定产出 `0.6 ~ 1.0` 点天道本源，节奏张弛有度。

#### 2. 三大权柄精确结算表

调用 `cast_power(power, tile_x, tile_y)` 时，依次校验坐标合法性 → 冷却是否为 0（否则返回 `Error::PowerOnCooldown`） → 本源是否充足（否则返回 `Error::InsufficientEssence`） → 目标有效性（如 `启迪` 找不到部族返回 `Error::NoTargetTribe`，**前置校验失败绝不扣除本源也不进冷却**）：

| 权柄 (`PowerId`) | 本源消耗 | 作用半径 | 冷却时间 | 核心正面效果 | 双刃剑代价 / 衍生生态连锁 |
| --- | --- | --- | --- | --- | --- |
| **聚灵** (`GatherQi`) | `30.0` | `R = 6.0` 格 | `30 Ticks` (`1x` 下 3s) | 半径内陆地按距离衰减增加 $\Delta Q = +55 \cdot (1 - d/6)$、$\Delta F = +45 \cdot (1 - d/6)$，清除 $\Delta B = -20$；**若中心格为荒原或山林且 $Q$ 升至 $\ge 92$，永久化生为 `Terrain::SpiritVein`（灵脉）**；范围内人族所属部族增加香火并有 `30%` 概率改奉 `灵泉` 图腾。 | 高灵气与丰沛食物会提高半径 `18` 格内食草异兽的觅食迁徙权重，而食草兽群聚集又会间接引来掠食凶兽窥伺。 |
| **天雷** (`HeavenThunder`) | `45.0` | 外圈 `R = 5.0` 格<br>内圈 `r = 1.8` 格 | `50 Ticks` (`1x` 下 5s) | 瞬间净化半径 `5.0` 格内煞气 $\Delta B = -85$；若中心命中 `is_blight_rift`，将其镇压 `20 年（7200 Ticks）` 停止冒煞；对内圈 `r <= 1.8` 格异兽造成 **`190.0` 点雷霆伤害**（秒杀普通凶兽、重创老妖），外圈异兽受 `65.0` 伤害并惊逃；外圈 `1.8 < d <= 5.0` 存活人族目睹神威，部族立获 `+25` 香火、改奉 `雷霆` 图腾，**且若未掌握「钻木取火」有 `35%` 概率引天火顿悟该技艺（已掌握则赐予部族 +3 名高概率「御火」新生儿名额）**。 | **天威无情**：内圈 `r <= 1.8` 格中心落点对人族同样造成 **`85.0` 点无差别雷击伤害**（老弱残血直接劈死），严禁无脑往人堆正中心乱劈！ |
| **启迪** (`Enlighten`) | `60.0` | 搜索半径 `R = 8.0` 格 | `80 Ticks` (`1x` 下 8s) | 锁定 `(tile_x, tile_y)` 半径 `8` 格内最近的部族（优先匹配图腾柱，其次匹配最近族人所属部族）：若该部族尚有未解锁的 `tech_mask`，随机点亮一项未知技艺并记 `EventLog::TechAwakened`；若三项技艺已大成，则赋予该部族 `blessed_births_left += 10`（未来 10 名新生儿 **4 倍血脉变异率**）并为在场族人回满状态。 | 高本源消耗与较长冷却，需在点化弱小新部族与强化核心氏族血脉之间做资源抉择。 |

#### 3. 人族全灭判定与继续观演支持
- 一旦初始化时曾生成过人族（`m_humanity_ever_existed = true`），当某 Tick 存活人族数量首次跌至 `0` 且 `!m_extinction_logged` 时：
  - 设置 `m_extinction_logged = true`，推入一条 `EventLog{.type = EventType::HumanityExtinct}`。
  - **模拟核心绝不强制停机**：若玩家在 UI 弹窗中选择 **「继续观演」**，`WorldSim::step()` 照常运转环境灵煞消长、周期大劫与荒古异兽繁衍猎食，玩家亦可用残余天道本源继续降雷或聚灵改造山海地貌；若选择 **「重辟大荒」**，调用 `init_world(128, 128, new_seed)` 开启新纪元。

---

## 6. GDExtension 桥接层契约（`core/bind` — `WorldBridge`）

`WorldBridge` 继承自 `godot::Node`，在 `register_types.cpp` 中通过 `GDREGISTER_CLASS(godot::WorldBridge)` 注册。所有导出给 GDScript 的方法严禁抛异常，非法参数统一使用 `ERR_FAIL_COND_V_MSG` 拦截。

### 6.1 `WorldBridge` 暴露给 GDScript 的完整方法签名

| GDScript 方法签名 | 说明与数据格式规范 |
| --- | --- |
| `init_world(width: int, height: int, seed: int) -> bool` | 初始化指定尺寸与种子的世界（`seed == 0` 时内部用时间戳混洗生成非零种子），预分配所有渲染导出缓冲，返回是否成功。 |
| `tick(steps: int) -> void` | 推进 `steps` 步模拟（`steps <= 0` 直接返回）。 |
| `cast_power(power_id: int, tile_x: int, tile_y: int) -> bool` | 释放权柄（`0:聚灵, 1:天雷, 2:启迪`）。成功返回 `true`；失败时将中文原因存入 `m_last_error` 并返回 `false`（严格兼容 `plan.md` 签名）。 |
| `get_last_cast_error() -> String` | 返回最近一次 `cast_power` 失败的可读中文提示（如 `"天道本源不足（需 45 点）"`、`"权柄冷却中"`、`"方圆八格内无部族可启迪"`）。 |
| `get_map_terrain_bytes() -> PackedByteArray` | 返回长度 `width * height` 的字节流：`byte = uint8(terrain) \| (is_blight_rift ? 0x80 : 0x00)`。初始化时及每次释放「聚灵」可能改变地形后由 GDScript 拉取刷新静态地形层。 |
| `get_map_overlay_bytes(mode: int = 0) -> PackedByteArray` | 返回复用缓冲的 `width * height * 4`（`FORMAT_RGBA8`）字节流，支持 `0:综合, 1:灵气, 2:煞气, 3:食物` 四种可视化模式（见 §6.2 色彩映射）。 |
| `get_entity_render_data(alpha: float = 1.0) -> PackedFloat32Array` | 打包所有存活人族与异兽渲染数据，**每实体固定 10 个 `float`**（见 §6.3 紧凑布局），直接驱动双层或单层 `MultiMeshInstance2D` 与 SpriteSheet 着色器。 |
| `get_tribe_render_data() -> PackedFloat32Array` | 打包所有存活部族图腾柱数据，**每部族固定 6 个 `float`**：`[camp_x, camp_y, color_id, totem_type, member_count, faith]`。 |
| `pop_event_logs() -> Array` | 取出自上次调用以来新增的全部 `EventLog`，每项转换为包含 `{ "year": int, "type": int, "level": int, "tile_x": int, "tile_y": int, "text": String }` 的 `Dictionary`（中文字符串统一由 `String::utf8(...)` 构造）。 |
| `get_world_stats() -> Dictionary` | 返回顶栏与终局面板所需的全部统计键值（见下表）。 |
| `pick_entity_at(world_x: float, world_y: float, radius: float = 1.5) -> Dictionary` | 传入 Tile 单位世界坐标 `(world_x, world_y)`，返回 `{ "kind": int, "id": int }`（`0:无, 1:人族, 2:异兽, 3:部族图腾`）。 |
| `get_entity_detail(kind: int, id: int) -> Dictionary` | 查询指定实体的实时完整中文属性面板字典（即使目标刚刚死亡，若提供缓存或返回 `{"alive": false}`，供洞察面板优雅显示寿终/战死状态）。 |

### 6.2 `get_map_overlay_bytes(mode)` RGBA8 映射规范

为保证底层 `TileMapLayer` 地貌清晰可见，Overlay 纹理采用半透明色彩编码（C++ 侧直接写入预分配 `PackedByteArray`）：
- **`mode == 0`（综合视图）**：
  - `R = clamp(blight * 2.2, 0, 255)`（煞气紫红分量）
  - `G = clamp(qi * 1.8 + food * 0.6, 0, 255)`（灵气翠青分量）
  - `B = clamp(qi * 1.5 + blight * 1.8, 0, 255)`
  - `A = clamp(max(blight * 1.7, max(qi - 35.0, 0.0) * 1.3), 0, 175)`（普通荒原几乎全透明，仅高灵气区泛青翠微光、高煞气区笼罩暗紫瘴雾！）
- **`mode == 1`（纯灵气）**：青蓝色渐变 `(30, 220, 200, clamp(qi * 2.1, 0, 200))`。
- **`mode == 2`（纯煞气）**：暗紫红警示渐变 `(210, 35, 160, clamp(blight * 2.3, 0, 220))`。
- **`mode == 3`（纯食物）**：金绿色丰饶渐变 `(150, 225, 50, clamp(food * 2.1, 0, 200))`。

### 6.3 `get_entity_render_data(alpha)` 每实体 10-Float 协议

每个存活实体（先遍历存活人族，再遍历存活异兽，或在字段中区分 `render_group`）输出固定 **10 个 `float`**：

| 偏移 | 字段名 | 含义与取值 |
| --- | --- | --- |
| `[0]` | `interp_x` | 帧间插值后的世界坐标 X（单位：Tile，`lerp(prev_x, x, alpha)`） |
| `[1]` | `interp_y` | 帧间插值后的世界坐标 Y（单位：Tile，`lerp(prev_y, y, alpha)`） |
| `[2]` | `scale` | 体型缩放倍率：未成年人族 `0.72`、普通成年人族 `1.0`（神力 `1.18`）、食草异兽 `1.15`、掠食凶兽 `1.35`、**千年老妖 `2.0`** |
| `[3]` | `entity_type` | `0.0`: 男性人族，`1.0`: 女性人族，`2.0`: 食草异兽，`3.0`: 掠食凶兽，`4.0`: 千年老妖 |
| `[4]` | `color_r` | 占位主色 R（人族取所属部族 16 色调色板 R；食草兽取浅鹿褐；凶兽取赤红；老妖取深紫黑） |
| `[5]` | `color_g` | 占位主色 G |
| `[6]` | `color_b` | 占位主色 B |
| `[7]` | `facing` | 朝向：`0.0` 下、`1.0` 左、`2.0` 右、`3.0` 上 |
| `[8]` | `anim_state` | 动作状态行：`0.0` 待机、`1.0` 移动（游荡/觅食/逃跑）、`2.0` 战斗攻击、`3.0` 祭祀祈祷 |
| `[9]` | `visual_flags` | 位压缩视觉特效浮点标记：`bit0`: 携带御火微光、`bit1`: 耐瘴护体、`bit2`: 老妖煞气光环、`bit3`: 当前正被洞察面板选中高亮（或由 GDScript 单独画选中框） |

---

## 7. Godot 4.7.2 渲染、预留 SpriteSheet 接口与 UI 规范

### 7.1 主场景节点树（`game/scenes/main.tscn`）

```text
Main (Node2D, main_controller.gd)
├── WorldBridge (WorldBridge GDExtension Node)
├── WorldViewport (Node2D)
│   ├── TerrainTileMap (TileMapLayer, map_renderer.gd)
│   ├── HeatmapOverlay (Sprite2D, Material: map_overlay.gdshader, Z=1)
│   ├── TotemMultiMesh (MultiMeshInstance2D, Z=2)
│   ├── HumanMultiMesh (MultiMeshInstance2D, Material: entity_multimesh.gdshader, Z=3)
│   ├── BeastMultiMesh (MultiMeshInstance2D, Material: entity_multimesh.gdshader, Z=4)
│   ├── SelectionCursor (Node2D, Z=5: 绘制选中个体跟随光圈与权柄双层 AoE 预览环)
│   └── Camera2D (camera_rig.gd)
└── UILayer (CanvasLayer)
    ├── TopBar (PanelContainer: 纪年/节气、人口、部族、最高代数、异兽/老妖数、天道本源条、倍速按钮组、热力图切换组)
    ├── BottomPowerBar (PanelContainer: 聚灵[Q] / 天雷[W] / 启迪[E] 按钮 + 消耗/冷却遮罩 + 右键取消提示)
    ├── InspectorPanel (PanelContainer, 左侧停靠, inspector_panel.gd: 默认隐藏，点击实体展开详情与「锁定跟随」开关)
    ├── ChroniclePanel (PanelContainer, 右侧停靠, chronicle_panel.gd: 《大荒纪事》富文本滚动列表 + 类别筛选)
    ├── ToastLabel (Label: 屏幕中上方权柄错误/神迹飘字提示)
    └── ExtinctionModal (PanelContainer: 默认隐藏，人族归零弹出《天道纪终》纪元总结 + 「继续观演」/「重辟大荒」双按钮)
```

### 7.2 预留外部美术贴图槽位与双模 Shader 规范（重点）

`entity_renderer.gd` 在编辑器检视器中显式暴露外部美术资源槽位与图集网格参数：

```gdscript
@export_group("External SpriteSheet Slots (Optional)")
@export var human_spritesheet: Texture2D = null
@export var beast_spritesheet: Texture2D = null
@export var totem_spritesheet: Texture2D = null

@export_group("SpriteSheet Grid Contract")
@export var sheet_cols_frames: int = 4      # 每行动画帧数（4帧循环行走/动作）
@export var sheet_rows_per_variant: int = 4 # 每个角色变体占 4 行（0:下, 1:左, 2:右, 3:上）
@export var anim_fps: float = 6.0           # 行走帧播放帧率
```

**图集排布标准约定（供后续替换正式美术贴图）**：
- **人族图集 (`human_spritesheet`)**：横向 `4` 列（行走/动作帧 `0..3`，待机固定取第 `0` 列），纵向 `8` 行（前 `4` 行为男族人 `[下, 左, 右, 上]`，后 `4` 行为女族人 `[下, 左, 右, 上]`），单帧建议 `16×16` 或 `32×32` px，白色衣饰局部可通过 `COLOR` 叠染所属氏族代表色。
- **异兽图集 (`beast_spritesheet`)**：横向 `4` 列，纵向 `12` 行（`0..3` 行食草异兽四朝向、`4..7` 行掠食凶兽四朝向、`8..11` 行千年老妖四朝向）。

**`game/shaders/entity_multimesh.gdshader` 双模自适应逻辑**：
- `MultiMesh` 初始化时设置：`transform_format = TRANSFORM_2D`、`use_colors = true`、`use_custom_data = true`、基础 `QuadMesh(size = Vector2(16, 16))`。
- `INSTANCE_CUSTOM` 传入 `Color(facing / 4.0, anim_state / 4.0, variant_offset, visual_flags)`。
- Shader 统一包含 `uniform bool use_external_texture = false;`（由 `entity_renderer.gd` 检测 `spritesheet != null` 自动开关）：
  1. **占位色块模式（`use_external_texture == false`，MVP 开箱即用）**：
     - 人族渲染为带深色描边的圆润棋子（男性微方肩、女性圆润轮廓），边缘按 `facing` 绘制一枚清晰的高亮朝向小尖角；祭祀状态泛金色呼吸圈，战斗状态高频闪白。
     - 食草异兽渲染为柔和菱形色块；掠食凶兽渲染为带尖角的赤红六边形；**千年老妖渲染为巨型深紫黑核心配暗红脉冲外环**，一眼即可在百兽中辨识。
  2. **外部贴图模式（`use_external_texture == true`）**：
     - 顶点着色器根据 `TIME * anim_fps`（待机时帧号锁 0）计算当前列 `frame_col`，结合 `facing` 与 `variant_offset` 计算行 `frame_row`，直接重映射 `UV` 到对应子图格采样 `TEXTURE`，零 CPU 切图开销！

### 7.3 交互细节与《大荒纪事》古风模板表

1. **相机与鼠标交互优先级**：
   - 滚轮以鼠标指针为中心平滑缩放（`zoom ∈ [0.35, 3.5]`）；中键拖拽或 `WASD`/方向键平移相机（手动拖拽相机时自动解除「锁定跟随」）。
   - **当激活某项天道权柄时**：鼠标跟随绘制世界坐标作用圆环（选择「天雷」时，同时绘制 `R=5.0` 金色感召外圈与 `r=1.8` 红色毁伤内圈警示）；左键点击地图释放权柄，右键取消当前权柄选择。
   - **当未激活任何权柄时**：左键点击地图调用 `pick_entity_at()`。若命中人族、异兽或图腾柱，左侧展开 **「天道洞察」面板** 并高亮该目标：
     - **人族详情**：姓名（如 `东山·石`）、性别、所属氏族与图腾、代数（`第 7 代`）、年龄/寿元（`24 岁 / 63 岁`）、生命条、饱腹条、当前行为状态、携带血脉特质徽章（耐瘴/神力/长寿/御火）、「锁定镜头跟随」按钮。
     - **异兽/老妖详情**：真名或老妖名号（如 `【千年大妖】赤水穷奇`）、种群、岁数（`342 岁`）、生命条、饱腹条、累计吞噬人族数、当前状态、「锁定镜头跟随」按钮。
     - **部族详情**：氏族名（`东山氏`）、立族图腾、现存人口（男/女比例）、已觉醒技艺列表、香火产出速率、剩余天道赐福名额。
2. **《大荒纪事》古风事件模板表（`WorldBridge` 拼装）**：

| `EventType` | 古风纪事文本模板示例（点击条目可将镜头平滑移至 `(tile_x, tile_y)`） | 重要度颜色 |
| --- | --- | --- |
| `TribeFounded` | `【大荒 {year} 年】{氏族}立图腾于 ({x},{y})，聚族而居，薪火初燃。`（分家：`自母族分脉开拓新土`） | 青翠色 |
| `TechAwakened` | `【大荒 {year} 年】{氏族}先民观天地万物，顿悟技艺【{技艺名}】，生机大振！` | 明金色 |
| `GenMilestone` | `【大荒 {year} 年】{氏族}生生不息，血脉已传至第 {param_a} 代。` | 素白色 |
| `DivineMiracle` | `【大荒 {year} 年】天道垂怜，降【{权柄名}】于 ({x},{y})，万灵震怖稽首。` | 紫金色 |
| `Calamity` | `【大荒 {year} 年】天地失序，({x},{y}) 忽发【{煞潮喷发 / 凶兽狂潮}】，大荒生灵涂炭！` | 暗紫色 |
| `AncientYaoBorn` | `【大荒 {year} 年】凶兽沐血百年，于 ({x},{y}) 蜕变为大妖【{老妖名号}】，凶威盖世！` | 猩红色 |
| `AncientYaoKill` | `【大荒 {year} 年】大妖【{老妖名号}】肆虐山泽，累计已吞噬人族 {param_a} 口！` | 赤橙色 |
| `AncientYaoSlain` | `【大荒 {year} 年】壮哉！{氏族}勇士浴血合围，终诛灭百年大妖【{老妖名号}】，立戮妖图腾！` | 辉煌金 |
| `TribeMerged` | `【大荒 {year} 年】{原氏族}丁口凋零，举族汇入邻近之{目标氏族}，共御荒古。` | 浅灰色 |
| `TribeExtinct` | `【大荒 {year} 年】{氏族}最后一人殒命，图腾倾颓，氏族自此绝迹于大荒。` | 灰暗红 |
| `HumanityExtinct` | `【大荒 {year} 年】人族薪火尽灭，唯余山海万兽与漫漫岁月空自流转……` | 深绛红 |

---

## 8. 分阶段实现里程碑与自动化验收标准

Agent 开发时必须严格按以下 4 个阶段推进，前一阶段通过全部自动化验收后方可进入下一阶段：

### Phase 1：纯 C++23 模拟核与 1000 年命令行生态验证
- **交付物**：`core/sandbox/` 全部源码、`tests/sim_cli/main.cpp`、支持编译 `build/bin/sim_cli.exe` 的 `SConstruct` / `SConscript`。
- **自动化验收标准**：
  1. `sim_cli.exe` 在**无玩家干预**下对 3 组固定种子（如 `seed = 42, 2026, 9527`）各连续推演 **1000 年（`360,000 Ticks`）**，每隔 100 年打印一行统计摘要。
  2. **生态稳态不变量断言（Exit Code 0）**：
     - 3 组种子中至少有 2 组在 1000 年后 `alive_humans` 处于 `[40, 1000]` 合理承载区间（既不瞬间全灭，也不突破上限溢出）；
     - 1000 年后 `max_generation >= 25`（证明严格男女婚配与跨代繁衍链条长期畅通）；
     - 1000 年内至少自然发生过 `1` 次特质变异、`1` 次技艺觉醒、`1` 次周期大劫与 `1` 头老妖晋升；
     - 无任何 `NaN` / `Inf` 坐标或越界格子访问，无任何人类或陆生异兽停留在 `Terrain::Water` 格上。
  3. **性能红线**：Release 构建（`/O2`）下，360,000 步平均单步耗时 **`<= 0.025 ms/tick`**（即 1000 年总耗时 `< 9 秒`，满足 `50x` 下 60 FPS 预算）。

### Phase 2：GDExtension 桥接编译与无头引擎冒烟测试
- **交付物**：`core/bind/`（`WorldBridge` 与 `register_types.cpp`）、`game/project.godot`、`game/bin/dahuang.gdextension`、`scripts/build-all.bat`、`scripts/test-headless.bat`。
- **自动化验收标准**：
  1. 运行 `scripts\build-all.bat`：`template_debug` 与 `template_release` 两个 DLL 目标及 `sim_cli.exe` 全部零错误编译通过，且**未触发 `godot-cpp` 全量重编**。
  2. 运行 `scripts\test-headless.bat`（调用 `godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game --quit-after 5` 运行测试脚本）：
     - 成功实例化 `WorldBridge`，调用 `init_world(128, 128, 42)`；
     - 调用 `tick(360)` 推进 1 年；
     - 校验 `get_map_terrain_bytes().size() == 16384`、`get_map_overlay_bytes(0).size() == 65536`、`get_entity_render_data(0.5).size() % 10 == 0`；
     - 调用一次 `cast_power(0, 64, 64)` 与 `get_world_stats()`，断言返回数据完整且进程以退出码 `0` 干净退出（无引擎泄漏告警或崩溃）。

### Phase 3：2D 地形/热力图渲染、帧间插值 MultiMesh 与慢节奏镜头控制
- **交付物**：`map_renderer.gd`、`entity_renderer.gd`、`entity_multimesh.gdshader`、`map_overlay.gdshader`、`camera_rig.gd`、顶栏倍速与热力图切换 UI。
- **验收标准**：
  1. 静态地形四色清晰区分（水域深蓝、荒原沙黄、山林苍绿、灵脉青玉，瘴气裂隙带紫黑裂纹标记）；支持一键切换 `综合 / 灵气 / 煞气 / 食物 / 关闭` 五种热力图模式。
  2. 严禁为个体创建独立 `Node2D`；全部人族、异兽、图腾通过 `MultiMeshInstance2D` 批量绘制。
  3. 在 `1x`（`36 秒/年`）慢速下，镜头放大观察时个体移动平滑连续无 10Hz 卡顿感，朝向指示准确，老妖巨型光环醒目；切换 `10x` / `50x` 帧率稳定。
  4. 检视器中 `human_spritesheet` / `beast_spritesheet` 槽位留空时正常显示占位图形，赋值符合 `4×8` / `4×12` 规格的测试图集纹理时自动切换四向行走帧渲染。

### Phase 4：三大权柄交互、个体洞察跟随面板、《大荒纪事》与终局闭环
- **交付物**：`main_controller.gd`、`hud_controller.gd`、`inspector_panel.gd`、`chronicle_panel.gd`、天道纪终弹窗与完整提交前自检。
- **验收标准**：
  1. 底部三权柄支持快捷键 `Q/W/E` 与鼠标世界 AoE 预览环（天雷显示内外双圈警示），释放后实时生效并飘字反馈（失败时显示 `get_last_cast_error()` 原因）。
  2. 左键点击任意人族、异兽/老妖或图腾柱，左侧弹出实时刷新的「天道洞察」详情面板，开启「锁定跟随」后镜头平滑追踪该个体生活轨迹。
  3. 右侧《大荒纪事》实时追加古风事件日志，点击任意纪事条目镜头平滑移动至事发坐标。
  4. 当模拟或测试指令使人族人口归零时，弹出《天道纪终》纪元统计面板，点击「继续观演」可继续观察无主荒古异兽世界，点击「重辟大荒」可用新种子完整重置世界。
  5. **提交前强制规范自检（`AGENT.md` §5）全部通过**：
     ```powershell
     rg -n "\bthrow\b|\btry\b|\bcatch\b" core tests 2>$null
     rg -n "std::(pair|tuple)\s*<"      core tests 2>$null
     rg -n '#include\s+.*src/'          core/*/include 2>$null
     scripts\build-all.bat
     scripts\test-headless.bat
     ```
