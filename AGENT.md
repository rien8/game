# AGENT.md — C++ 编码规范

本文件是本仓库 C++ 代码的**强制规范**，对人和 AI agent 同样有效。

- 适用范围： `examples/sandbox-sim/core/`（沙盒规则层 + GDExtension 绑定层）的原生单元测试、构建与工具脚本里的 C++ 片段。
- 优先级：本规范 > 个人偏好。与 Godot / godot-cpp 的硬性要求冲突时，
  先保证**可编译、ABI 正确**，并在代码注释里写明为什么破例。
- 存量代码不强制回改，但**不得拿存量写法当新代码的范例**。

---

## 0. 四条铁律

| 编号 | 规则 | 一句话 |
| --- | --- | --- |
| **R1** | 语言标准 **C++23**，并**激进使用新特性** | 能用标准库表达清楚的，不要手写 |
| **R2** | **不使用异常** | 不 `throw`、不 `try/catch`、不调用会抛的入口 |
| **R3** | **不用 `std::pair` / `std::tuple` 作返回值** | 用字段有名字的聚合类型 |
| **R4** | 违反 R1–R3 的 C++ 代码不予合并 | code review 第一眼先看这三条 |

---

## 1. R1 · C++23，激进使用新特性

### 1.1 编译标准

新代码一律按 C++23 编译：

| 工具链 | 选项 |
| --- | --- |
| MSVC（VS 18 / 14.51） | `/std:c++latest /Zc:__cplusplus /permissive- /utf-8` |
| GCC 13+ | `-std=c++23` |
| Clang 17+ | `-std=c++23` |

- MSVC 没有稳定的 `/std:c++23`（只有 `/std:c++23preview`），一律用 `/std:c++latest`；`/Zc:__cplusplus` 必须加，
  否则 `__cplusplus` 永远报 `199711L`，特性判断全错。
- SCons 里**先 `env.Clone()` 再追加选项**，不要把 godot-cpp 自身拖进全量重编。
- 绑定库是 **godot-cpp 4.5**，和引擎版本不一样（引擎 4.7.2；godot-cpp 官方只发布到 4.5 稳定分支，
  见 `README.md` §2）。它的构建默认 `/std:c++17`（`godot-cpp/tools/common_compiler_flags.py`），
  头文件在 C++23 模式下通常没问题；一旦某个新特性与它冲突，**降级那一个特性**，不要为此回退整个标准。

### 1.2 鼓励使用的特性

不是清单打卡，是「默认这么写」：

- **概念与约束**：`concept` / `requires` 替代 SFINAE 和 `enable_if`；接口用概念表达前置条件。
- **ranges**：`std::ranges` 算法、`views::filter/transform/enumerate/zip/chunk`、
  `ranges::to<T>()`；遍历容器不要再手写下标循环。
- **`std::expected`**：可预期失败的唯一推荐返回类型（见 §3）。
- **`std::optional` / `std::span` / `std::string_view`**：视图传参，不拷贝、不拥有。
- **`constexpr` / `consteval`**：能在编译期算的就不放到运行期；配置表优先 `consteval`。
- **指定初始化器**：聚合体一律 `Foo{.hp = 10, .speed = 3.0f}`，禁止位置初始化。
- **结构化绑定**：只在局部解构**非本仓库返回值**的库类型（如 map 的 entry）时使用。
- **`[[nodiscard]]` / `[[maybe_unused]]` / `[[assume]]`（谨慎）**：返回值语义要显式。
- **`std::bit_cast` / `std::to_underlying` / `std::byteswap` / `std::unreachable`**：替代 `memcpy` 和魔法转换。
- **推导 this（deducing this）**：需要按值/引用/const 重载同一逻辑时用它，别再写四份。
- **多维下标 `a[i, j]`** 与 **`std::mdspan`**：矩阵、网格、地图数据优先。
- **`std::print` / `std::println` / `std::format`**：日志与格式化，替代 `printf` 和字符串拼接。
- **`std::move_only_function` / `std::generator` / `std::stacktrace`**：按需使用，别为用而用。

### 1.3 「激进」的边界

- 新特性要**让代码更短、更安全或更快**，不是炫技。为模板而模板、为 ranges 而 ranges 一律打回。
- 热路径（每 tick 执行的战斗核心）先看生成的代码和分配次数；
  ranges 管道在热路径上要确认没有额外分配，必要时退回手写循环并注释原因。
- 用特性测试宏守护可选项，保证换编译器还能编：

  ```cpp
  #include <version>
  #if __cpp_lib_expected >= 202202L
  #include <expected>
  #endif
  ```

- 不要引入第三方库来「用上新特性」；标准库和 godot-cpp 够了。

---

## 2. R2 · 不使用异常

### 2.1 硬性禁止

- 不写 `throw`、`try`、`catch`、`throw()` 动态异常说明；不写「捕获后忽略」的兜底。
- 不调用以抛异常为常规错误通道的标准库入口（见 §2.3 替换表）。
- 不跨 GDExtension ABI 边界传播异常（严格说是 UB）；C++ 侧异常也不许漏进 Godot 回调。
- 析构函数、`noexcept` 函数、信号/回调里更不许抛；这些位置默认 `noexcept`。

### 2.2 错误模型

| 场景 | 做法 |
| --- | --- |
| 可预期失败（解析、查找、资源缺失、非法输入） | `std::expected<T, E>`，`E` 用 `enum class` 错误码 |
| 可能没有值，且不需要原因 | `std::optional<T>` |
| 不可恢复（不变量被破坏、越界、OOM） | `assert` / `std::abort` / 引擎 `ERR_FAIL_*`；接受进程终止，不做「恢复」 |
| Godot 边界（导出方法、`_ready`、`_process`） | `ERR_FAIL_COND*` / `ERR_FAIL_NULL*` + `push_error`，返回默认值 |
| 纯查询、不会失败 | 直接返回值，`[[nodiscard]]` |

约定：

- 自己定义 `enum class Error { ... }`，不要用字符串当错误码；必要时配 `std::string_view to_string(Error)`。
- 失败信息只记一次：底层返回 `expected`，上层决定是 `push_error` 还是静默降级。
- **不要用返回 `bool` + 出参**表达失败；那是 `expected` 的活儿。

### 2.3 常见替换表

| 不要用（会抛） | 改用 |
| --- | --- |
| `std::stoi` / `std::stol` / `std::stod` | `std::from_chars`（配 `std::expected`） |
| `std::vector::at` | `operator[]` + 前置 `assert`，或先查 `size()` |
| `std::filesystem::*` 的抛异常重载 | 带 `std::error_code&` 的重载 |
| `std::regex` | 避免；确需匹配就手写或引轻量解析，不用 `std::regex` |
| `new` / `new[]` | `std::make_unique` / `std::make_shared` / 值语义 |
| `std::map::at` / `std::unordered_map::at` | `find()` + `expected` |

- 内存不足视为致命错误：允许 STL 在 OOM 时走 `terminate`/`abort`，不写恢复逻辑。
- 构建层是否加 `_HAS_EXCEPTIONS=0` 要**全仓验证后**再定（godot-cpp 与 STL 的行为要一起看）；
  代码层必须先做到「零抛零捕」，不能靠编译开关兜底。

---

## 3. R3 · 禁止 `std::pair` / `std::tuple` 作返回值

### 3.1 规则

函数的返回类型**不得**是：

- `std::pair<A, B>`
- `std::tuple<...>`
- 以及它们的包装：`std::optional<std::pair<...>>`、`std::expected<std::tuple<...>, E>` 等。

也不要用 `auto [a, b] = own_function();` 解构自家函数的返回值——
那只是把「字段没名字」换了个地方藏。

### 3.2 正确写法

```cpp
// ✅ 字段有名字，调用点自解释，加字段不破坏调用方
struct Hit_result {
    int damage = 0;
    bool critical = false;
    Vec2 knockback{};
};

[[nodiscard]] Hit_result apply_hit(const Actor& attacker, Actor& target, const Skill& skill);

// ✅ 可能失败时包一层
struct Ray_hit {
    Actor_id target{};
    float distance = 0.0f;
};

[[nodiscard]] std::expected<Ray_hit, Error> raycast(Vec2 from, Vec2 to) noexcept;

// ✅ 多个同类值用容器，不用 tuple
[[nodiscard]] std::array<Actor_id, 3> nearest_enemies(Vec2 origin, float radius) noexcept;
```

选型：

- 多个语义不同的值 → **命名的聚合 `struct`**（字段带默认值，配指定初始化器）。
- 可能失败 → `std::expected<struct, Error>`；不需要原因 → `std::optional<struct>`。
- 多个同类值 → `std::array` / `std::vector` / `std::span`（调用方不拥有时用 `span`）。

### 3.3 唯一例外

与标准库/容器交互的**内部细节**允许出现 `pair`/`tuple`：
`std::map` 的 `value_type`、`views::zip` 的元素、模板元编程的中间类型。
条件是：不跨越模块边界、不出现在公开 API 的返回类型里、不进入业务结构体字段。
拿不准就包一层命名类型。

---

## 4. 配套约定

### 4.1 命名与格式

- 类型 `PascalCase`；函数、变量、命名空间 `snake_case`；常量与宏 `UPPER_SNAKE_CASE`。
- 延续 godot-cpp 风格：**tab 缩进**、左花括号不换行、`p_` 前缀用于绑定层参数
  （`set_speed(double p_speed)`），核心层可不用 `p_`。
- 头文件新代码用 `#pragma once`；存量 include guard 不动。
- 命名空间：核心逻辑放 `namespace core`（或该模块自己的命名空间）；绑定层放 `namespace godot`。
- 源文件 `snake_case.cpp` / `.hpp`，一个文件一个主要类型。

### 4.2 接口与所有权

- 参数：小对象传值，大对象 `const&`，只读视图用 `std::span` / `std::string_view`。
- 返回值：值语义优先；不返回裸指针表示所有权；不长期持有指向 `std::vector` 元素的指针（扩容即失效）。
- 所有返回值函数加 `[[nodiscard]]`；不抛的函数标 `noexcept`。
- 所有权用值、`std::unique_ptr` 表达。
- 不使用`std::shared_ptr`。
- 成员函数能 `const` 就 `const`；能不修改参数就不接非 const 引用。
- 不写「万能」`auto` 返回类型掩盖接口；公开 API 写明确类型（或概念约束的模板）。

### 4.3 头文件与依赖

- 头文件尽量自足：用到完整类型就 include（`Ref<InputEvent>`、`Ref<Font>` 踩过 C2027/C2139）。
- include 顺序：自身头文件 → 标准库 → godot-cpp → 本项目其它头文件；各组内字母序。
- 核心库**不许 include godot 头**（保证原生测试不用链 godot-cpp）。
- 能前置声明就前置声明，减少编译耦合。

### 4.4 模块目录与公开头

`core/` 下的所有原生模块统一收口为 `core/include/<module>/` 与 `core/src/<module>/` 两层物理隔离结构（新模块必须照此建目录）：

```text
core/
├── include/               # 唯一公开头文件根目录（只存 .h 文件）
│   ├── map/               # 例：PCG 地图模块对外接口与类型定义
│   │   ├── map_types.h
│   │   └── map_world.h
│   ├── sandbox/           # 模拟核心对外头
│   │   └── sandbox.h
│   └── bind/              # GDExtension 绑定层对外头
│       └── bind.h
└── src/                   # 内部实现根目录（私有 .h + 全部 .cpp）
    ├── map/               # 地图模块私有 .h 与 .cpp 实现
    ├── sandbox/           # 模拟核心私有 .h 与 .cpp 实现
    └── bind/              # 绑定层 .cpp 实现
```

- **`core/include/<module>/` 只存 `.h` 文件**：仅放置对外暴露的类型定义、常量与纯函数/类声明；严禁存放 `.cpp` 文件、函数实现、静态表或匿名命名空间。
- **`core/src/<module>/` 存放不对外暴露的 `.h` 与全部 `.cpp`**：内部私有头文件放在 `core/src/<module>/` 下，**所有 `.cpp` 源文件必须位于 `core/src/` 中**；依赖方向只允许 `src → include`，`core/include/` 不得 `#include` 任何 `src/` 下的文件。
- 唯一的例外是 godot 边界层（`core/include/bind/` 与 `core/src/bind/`）：允许引入 godot / gdextension 头，因为这一层本来就要跨引擎 ABI；其余核心规则模块（`map`、`sandbox` 等）严禁引入 godot 头，保证原生测试不用链 godot-cpp。
- 公开头只依赖其它模块的公开头 / 纯数据头；实现细节留在 `core/src/`，改实现不破坏调用方。
- 新模块 / 新源文件必须同步更新 `SConstruct` 的 `CPPPATH`（统一指向 `core/include`）与源文件匹配；产物一律进 `build/`，不写源码树。

### 4.5 Godot 边界

- 中文一律 `godot::String::utf8("中文")`；MSVC 加 `/utf-8`，否则乱码。
- 导出方法的参数校验用 `ERR_FAIL_*`，错误信息走 `push_error`，不要 `throw`。
- `_process` / `_physics_process` 里不做分配和字符串拼接；热路径走预分配缓冲。

---

## 5. 提交前自检

在改动目录执行（`rg` 不可用就用编辑器全局搜索）：

```powershell
rg -n "\bthrow\b|\btry\b|\bcatch\b" core tests 2>$null
rg -n "std::(pair|tuple)\s*<"      core tests 2>$null
rg -n '#include\s+.*src/'          core/include 2>$null
Get-ChildItem -Recurse -File core/include -Filter *.cpp
```

四条都应无输出（§3.3 的例外要有注释说明）。然后：

```powershell
scripts\build-all.bat              :: 两个 target 都要过
scripts\test-headless.bat          :: 退出码 0
```

新增核心库时，原生单测也要跑；性能敏感改动附一次 `0.02 ms/tick` 量级的对比数据。

---

## 6. 参考
- `README.md` §5 — GDExtension 入口、`.gdextension` 配置、中文与不完整类型的坑
- `core/combat/SConscript` — `/utf-8` 与 `env.Clone()` 的写法
- `SConstruct` + `core/combat/SConscript` — 统一构建入口与 `build/` 产物布局
