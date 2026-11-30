// GDExtension 入口：dahuang_library_init（game/bin/dahuang.gdextension 的 entry_symbol）。
//
// 注册约定（P3.1）：
//   * 类名固定为 DahuangWorld（core/src/bind/world_bridge.h），在 SCENE 初始化级别注册，
//     editor 与 runtime 均可实例化；
//   * 只在本文件实现唯一 extern "C" 入口，P3.2 的 BattleBridge 复用同一入口，
//     不需要改 .gdextension。
//
// 本文件只做「模块初始化 / 类注册」，不含任何世界逻辑。

#include <gdextension_interface.h>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>

#include "battle_bridge.h"
#include "world_bridge.h"

namespace dahuang {
namespace {

void initialize_dahuang_module(godot::ModuleInitializationLevel p_level) {
	if (p_level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	// 世界桥：editor + runtime 都可用（register_class，而非 register_runtime_class）。
	godot::ClassDB::register_class<DahuangWorld>();
	// 战斗桥（P3.2）：同样 editor + runtime 可用；类名固定 DahuangBattle。
	godot::ClassDB::register_class<DahuangBattle>();
}

void uninitialize_dahuang_module(godot::ModuleInitializationLevel p_level) {
	if (p_level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	// 类随库卸载由 Godot 统一回收；这里没有需要手工释放的全局资源。
}

} // namespace
} // namespace dahuang

extern "C" {

GDExtensionBool GDE_EXPORT dahuang_library_init(
	GDExtensionInterfaceGetProcAddress p_get_proc_address,
	GDExtensionClassLibraryPtr p_library,
	GDExtensionInitialization *r_initialization
) {
	godot::GDExtensionBinding::InitObject init_obj(
		p_get_proc_address,
		p_library,
		r_initialization
	);
	init_obj.register_initializer(dahuang::initialize_dahuang_module);
	init_obj.register_terminator(dahuang::uninitialize_dahuang_module);
	init_obj.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
	return init_obj.init();
}

} // extern "C"
