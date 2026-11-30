#pragma once

// GDExtension 绑定层私有工具头（core/src/bind/ 内部使用，不对外公开）。
//
// 目录约定（SPEC §1.3 / execution_phases P3.1）：
//   * core/src/bind/ 是全仓库唯一允许 #include <godot_cpp/...> 的目录；
//   * CORE_MODULES（world/agent/tribe/heaven/tactics/sim）绝不 include 本目录，
//     保证纯核 native 构建（unit_tests / sim_cli）不链 godot-cpp；
//   * 本头只放「参数解包 / 类型换算 / 错误文本」小工具，业务逻辑在 world_bridge.cpp。
//
// 异常约定（AGENT.md R2 的边界例外）：核心库内部仍然 _HAS_EXCEPTIONS=0 且零抛零捕；
// 只有本目录的编译单元以 /EHsc 编译，用 try/catch 把任何异常挡在 GDExtension ABI 内，
// 绝不让异常穿回 Godot。

#include <cmath>
#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>

#include "base/error.h"
#include "sim/commands.h"

namespace dahuang::bind {

// 桥接层版本（core_version() 自检用；与 core::data::DATA_VERSION 分开演进）。
inline constexpr std::string_view BRIDGE_VERSION = "P3.1";

// 把 C++ string_view 转成 Godot String（UTF-8 安全：显式长度，不依赖 '\0'）。
[[nodiscard]] inline godot::String to_godot_string(std::string_view p_text) {
	if (p_text.empty()) {
		return godot::String();
	}
	return godot::String::utf8(p_text.data(), static_cast<int64_t>(p_text.size()));
}

// 形如 "create: GenerationFailed" 的 last_error 文本（只用于人类可读诊断，
// 程序判定一律走返回值 / CmdError 负码）。
template <typename ErrorCode>
[[nodiscard]] inline godot::String error_text(std::string_view p_context, ErrorCode p_error) {
	godot::String text = to_godot_string(p_context);
	text += godot::String::utf8(": ");
	text += to_godot_string(to_string(p_error));
	return text;
}

// --- 参数解包 ---------------------------------------------------------------
//
// 约定：GDScript 侧参数走字典键名；缺失 / 类型不符一律返回 false，由调用方
// 映射成 CmdError::InvalidArgument 的负码（见 DahuangWorld::submit_command）。

[[nodiscard]] inline bool variant_is_number(const godot::Variant &p_value) {
	const godot::Variant::Type type = p_value.get_type();
	return type == godot::Variant::INT || type == godot::Variant::FLOAT ||
		   type == godot::Variant::BOOL;
}

[[nodiscard]] inline bool variant_to_int64(const godot::Variant &p_value, int64_t &r_value) {
	switch (p_value.get_type()) {
		case godot::Variant::INT:
			r_value = static_cast<int64_t>(p_value);
			return true;
		case godot::Variant::BOOL:
			r_value = static_cast<int64_t>(p_value) != 0 ? 1 : 0;
			return true;
		case godot::Variant::FLOAT: {
			const double number = static_cast<double>(p_value);
			if (!std::isfinite(number) || number < -9.0e15 || number > 9.0e15) {
				return false;
			}
			r_value = static_cast<int64_t>(number);
			return true;
		}
		default:
			return false;
	}
}

[[nodiscard]] inline bool read_int(
	const godot::Dictionary &p_params,
	const char *p_key,
	int64_t &r_value
) {
	if (!p_params.has(p_key)) {
		return false;
	}
	return variant_to_int64(p_params[p_key], r_value);
}

[[nodiscard]] inline bool read_int_or(
	const godot::Dictionary &p_params,
	const char *p_key,
	int64_t p_default,
	int64_t &r_value
) {
	if (!p_params.has(p_key)) {
		r_value = p_default;
		return true;
	}
	return variant_to_int64(p_params[p_key], r_value);
}

// 非零 uint32 实体 id（0 = INVALID，不算合法参数）。
[[nodiscard]] inline bool read_id(const godot::Dictionary &p_params, const char *p_key, uint32_t &r_id) {
	int64_t value = 0;
	if (!read_int(p_params, p_key, value)) {
		return false;
	}
	if (value <= 0 || value > 0xFFFFFFFFll) {
		return false;
	}
	r_id = static_cast<uint32_t>(value);
	return true;
}

// 有界枚举下标（[0, p_count)），不合法时返回 false，绝不让越界值进入核心。
[[nodiscard]] inline bool read_enum(
	const godot::Dictionary &p_params,
	const char *p_key,
	int64_t p_count,
	int64_t &r_value
) {
	int64_t value = 0;
	if (!read_int(p_params, p_key, value)) {
		return false;
	}
	if (value < 0 || value >= p_count) {
		return false;
	}
	r_value = value;
	return true;
}

// 读取 int32 数组：接受 PackedInt32Array（P4 推荐）或普通 Array[int]（调试方便）。
[[nodiscard]] inline bool read_int_array(
	const godot::Dictionary &p_params,
	const char *p_key,
	std::vector<int32_t> &r_values
) {
	if (!p_params.has(p_key)) {
		return false;
	}
	const godot::Variant value = p_params[p_key];
	const godot::Variant::Type type = value.get_type();

	if (type == godot::Variant::PACKED_INT32_ARRAY) {
		const godot::PackedInt32Array packed = value;
		const int64_t count = packed.size();
		r_values.resize(static_cast<std::size_t>(count));
		for (int64_t index = 0; index < count; ++index) {
			r_values[static_cast<std::size_t>(index)] = packed[index];
		}
		return true;
	}
	if (type == godot::Variant::ARRAY) {
		const godot::Array array = value;
		const int64_t count = array.size();
		r_values.clear();
		r_values.reserve(static_cast<std::size_t>(count));
		for (int64_t index = 0; index < count; ++index) {
			int64_t element = 0;
			if (!variant_to_int64(array[index], element)) {
				r_values.clear();
				return false;
			}
			if (element < -0x80000000ll || element > 0x7FFFFFFFll) {
				r_values.clear();
				return false;
			}
			r_values.push_back(static_cast<int32_t>(element));
		}
		return true;
	}
	return false;
}

} // namespace dahuang::bind
