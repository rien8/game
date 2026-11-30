#pragma once

// P3.2 BattleBridge 占位（P3.1 交付，仅冻结命名与入口位置，不含任何实现）。
//
// P3.1 只交付世界桥 DahuangWorld；战斗桥需要 tactics::BattleSim 的棋盘 /
// 时间轴 / 可达范围 / 技能预览接口，按 execution_phases 排在 P3.2。
// 这里只前置声明类名，P3.2 接续时不需要再动 SConstruct / 入口符号 / 目录约定：
//   1. 新增 core/src/bind/battle_bridge.cpp（SConstruct 的 bind glob 自动收编）；
//   2. 在 core/src/bind/dahuang.cpp 的 initialize_dahuang_module() 里取消注册注释；
//   3. 把本文件扩成 class BattleBridge : public godot::RefCounted 的完整声明。
//
// 禁止在 P3.1 实现战斗桥（写权限边界见 P3.1 任务书）。

namespace dahuang {

// P3.2: class BattleBridge : public godot::RefCounted { ... };
class BattleBridge;

} // namespace dahuang
