#!/usr/bin/env python
import os
import sys

EnsureSConsVersion(4, 0)
EnsurePythonVersion(3, 8)

target = ARGUMENTS.get("target", "template_debug")
build_gdext = ARGUMENTS.get("gdext", "yes").lower() in ("1", "true", "yes")
build_cli = ARGUMENTS.get("cli", "yes").lower() in ("1", "true", "yes")

# ---------------------------------------------------------------------------
# 1. 检测 godot-cpp 预编译静态库，若存在则跳过 godot-cpp 全量重编
# ---------------------------------------------------------------------------
prebuilt_lib = os.path.join(
	"godot-cpp",
	"bin",
	f"libgodot-cpp.windows.{target}.x86_64.lib",
)
has_prebuilt_godot_cpp = os.path.isfile(prebuilt_lib)

if build_gdext:
	if has_prebuilt_godot_cpp:
		ARGUMENTS["build_library"] = "no"
	godot_env = SConscript("godot-cpp/SConstruct")
	ext_env = godot_env.Clone()
else:
	ext_env = Environment(tools=["default"])

# ---------------------------------------------------------------------------
# 2. 克隆环境并按 AGENT.md §1.1 升级至 C++23（保留 _HAS_EXCEPTIONS=0 与 ABI 一致）
# ---------------------------------------------------------------------------
def configure_cpp23(env, is_release):
	cxxflags = list(env.get("CXXFLAGS", []))
	cxxflags = [f for f in cxxflags if f not in ("/std:c++17", "-std=c++17", "/std:c++20", "-std=c++20")]
	if env.get("is_msvc", False) or sys.platform == "win32":
		cxxflags += ["/std:c++latest", "/Zc:__cplusplus", "/permissive-", "/utf-8", "/W4"]
		if "/EHsc" in cxxflags:
			cxxflags.remove("/EHsc")
		env.Replace(CXXFLAGS=cxxflags)
		env.AppendUnique(CPPDEFINES=[("_HAS_EXCEPTIONS", 0)])
		if is_release:
			env.AppendUnique(CCFLAGS=["/O2"])
		else:
			env.AppendUnique(CCFLAGS=["/Od", "/Zi", "/FS"])
	else:
		cxxflags += ["-std=c++23", "-fno-exceptions", "-Wall", "-Wextra"]
		env.Replace(CXXFLAGS=cxxflags)

is_release = (target == "template_release")

# 纯 C++23 模拟核环境（用于原生 CLI，严禁引入 godot-cpp 头）
sim_env = Environment(tools=["default"])
if sys.platform == "win32":
	sim_env["is_msvc"] = True
configure_cpp23(sim_env, is_release)
sim_env.AppendUnique(CPPPATH=[Dir("core/sandbox/include")])

sandbox_objs = SConscript("core/sandbox/SConscript", exports={"sim_env": sim_env, "obj_tag": "cli_" + target})

# ---------------------------------------------------------------------------
# 3. 原生 CLI 生态验证程序 (build/bin/sim_cli.exe)
# ---------------------------------------------------------------------------
if build_cli:
	cli_obj = sim_env.Object(target="#/build/obj/sim_cli_" + target + "/main", source=File("tests/sim_cli/main.cpp"))
	cli_exe = sim_env.Program(target="#/build/bin/sim_cli", source=[cli_obj, sandbox_objs])
	Default(cli_exe)

# ---------------------------------------------------------------------------
# 4. GDExtension 动态库 (game/bin/libdahuang.windows.<target>.x86_64.dll)
# ---------------------------------------------------------------------------
if build_gdext and os.path.isdir("core/bind/src"):
	configure_cpp23(ext_env, is_release)
	ext_env.AppendUnique(CPPPATH=[Dir("core/sandbox/include"), Dir("core/bind/include")])

	# 用与 godot-cpp 相同 CRT/编译选项构建 sandbox 静态对象供 DLL 链接
	sandbox_ext_env = ext_env.Clone()
	sandbox_ext_objs = SConscript("core/sandbox/SConscript", exports={"sim_env": sandbox_ext_env, "obj_tag": "ext_" + target})

	bind_objs = SConscript("core/bind/SConscript", exports={"ext_env": ext_env})
	if bind_objs:
		dll_name = f"game/bin/libdahuang.windows.{target}.x86_64.dll"
		gdext_lib = ext_env.SharedLibrary(target=File(dll_name), source=[bind_objs, sandbox_ext_objs])
		ext_env.NoCache(gdext_lib)
		Default(gdext_lib)
