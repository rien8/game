#pragma once

// DahuangWorld —— 《大荒天道》世界桥（GDExtension 对 GDScript 的唯一世界门面）。
//
// P3.1 交付契约（P3.3 / P4 按此写 GDScript，方法名与参数名不可改）：
//   create(seed, domain, scale, difficulty) -> bool
//   create_with_setup(seed, domain, scale, difficulty, population, fate_spend_kinds) -> bool
//                                // Q36：可选人口 + 天命气运消费项；population <= 0 = 档位上界
//   step(days) -> int            // 1 tick = 1 天；返回实际推进天数
//   tick() / state_hash() -> int
//   stats() / snapshot() -> Dictionary
//   events() -> Array[Dictionary]  // 本 tick 事件
//   last_error() -> String
//   submit_command(kind, params) -> int   // 0 = accepted，负 = CmdError 原值取负
//   DahuangWorld.core_version() -> String
//
// 本类继承 godot::RefCounted（不是 Node）：P3.3/P4 用 ClassDB.instantiate("DahuangWorld")
// 或 DahuangWorld.new() 持有即可，不需要挂进场景树。
//
// 线程 / 异常 / 所有权约束：
//   * 只在 Godot 主线程调用（不做多线程）；
//   * 全部公开方法内部走 guarded()，异常绝不穿回 Godot（见 AGENT.md R2 的边界例外）；
//   * 世界实例只在 create() 时构造一次（std::unique_ptr<WorldSim>），其余方法只读 / 推进。

#include <cstdint>
#include <exception>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include "sim/events.h"
#include "sim/start_config.h"
#include "sim/world_sim.h"

namespace dahuang {

class DahuangWorld : public godot::RefCounted {
	GDCLASS(DahuangWorld, godot::RefCounted)

public:
	DahuangWorld() = default;
	~DahuangWorld() override = default;

	// 建世界：seed 任意（含 0/负数，按位转 uint64）；domain < 0 = 随机出生域；
	// 失败时 last_error() 给出 core::Error 字符串并返回 false。
	bool create(int64_t p_seed, int64_t p_domain, int64_t p_scale, int64_t p_difficulty);

	// Q36：带开局定制的建世界（只增重载，create() 行为不变，等价于
	// population = -1 + 空消费数组）。
	//   population      : <= 0 用该规模档的上界；否则 clamp 到 [pop_min, pop_max]；
	//   fate_spend_kinds: 天命消费项类别表（core::data::FatePurchase 的枚举值，
	//                     每项取该类别下第一条 FATE_OPTION_DEFS 选项）；
	//                     空数组 = 无消费；长度上限 core::sim::MAX_FATE_SPENDS。
	// 气运账本由核心 validate_start_config 统一扣除（见 sim/start_config.h），
	// 失败返回 false + last_error()。
	bool create_with_setup(
		int64_t p_seed,
		int64_t p_domain,
		int64_t p_scale,
		int64_t p_difficulty,
		int64_t p_population,
		godot::PackedInt32Array p_fate_spend_kinds
	);

	// 推进 N 天（1 tick = 1 天）。返回实际推进天数；未建世界 / N<=0 返回 0。
	int64_t step(int64_t p_days);

	// --- 只读 ---
	[[nodiscard]] int64_t tick() const;
	[[nodiscard]] int64_t state_hash() const; // 64 位 hash 以有符号 int64 传出
	[[nodiscard]] godot::Dictionary stats() const;
	[[nodiscard]] godot::Dictionary snapshot() const;
	[[nodiscard]] godot::Array events() const; // 本 tick 事件的深拷贝
	[[nodiscard]] godot::String last_error() const;

	// 指令：kind = core::sim::Command variant 下标（0..12，含 Submit 名表见 .cpp）。
	// 返回 0 = accepted；负值 = -static_cast<int>(CmdError)（缺失/非法参数 = -1）。
	int64_t submit_command(int64_t p_kind, godot::Dictionary p_params);

	// 版本 / 自检：桥接层版本 + 核心数据版本，供 P3.3 smoke 与 HUD 诊断使用。
	[[nodiscard]] static godot::String core_version();

protected:
	static void _bind_methods();

private:
	// 异常隔离壳：bind 层任何 std::exception / 未知异常都在这里被吃掉，
	// 写入 last_error 后返回 p_failure，绝不让异常穿回 Godot。
	template <typename Result, typename Callable>
	[[nodiscard]] Result guarded(Result p_failure, Callable &&p_callable) const {
		try {
			return p_callable();
		} catch (const std::exception &p_exception) {
			m_last_error = godot::String::utf8(p_exception.what());
			return p_failure;
		} catch (...) {
			m_last_error = godot::String::utf8("unknown exception escaped the bridge");
			return p_failure;
		}
	}

	void clear_error() const { m_last_error = godot::String(); }
	void set_error(godot::String p_message) const { m_last_error = std::move(p_message); }

	// create() / create_with_setup() 共用：把已校验的 StartConfig 交给核心并持有实例。
	// 调用方负责先清空旧世界（m_world/m_events）并把参数校验做完；
	// p_operation 只用于失败时的 last_error 前缀（"create" / "create_with_setup"）。
	bool create_world(core::sim::StartConfig p_config, std::string_view p_operation);

	// 唯一持有的模拟核实例（零拷贝原则：整局世界只在 create 时构造一次）。
	std::unique_ptr<core::sim::WorldSim> m_world{};
	// 本 tick 事件的深拷贝。WorldSim 的事件日志每 tick 清空，events() 不能返回其 span，
	// 因此 step() 后立刻把 span 里的记录复制到本 vector（Event 是平凡值类型，
	// text_key 目前恒为空 span，深拷贝安全）。
	std::vector<core::sim::Event> m_events{};
	mutable godot::String m_last_error{};
};

} // namespace dahuang
