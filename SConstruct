#!/usr/bin/env python
"""SCons build entry for sandbox-sim.

Targets
-------
  core_lib      static library, all CORE_MODULES sources (no Godot headers)
  sim_cli       native balancing/validation CLI  -> build/bin/sim_cli[_dbg].exe
  unit_tests    native unit tests               -> build/bin/unit_tests[_dbg].exe
  gdext         GDExtension shared library      -> game/bin/libdahuang.windows.<target>.x86_64.dll
                (disabled by default until Phase 3; requires core/src/bind)

Usage
-----
  python -m SCons target=template_release -j8
  python -m SCons target=template_debug gdext=no -j8
"""
import os
import sys

EnsureSConsVersion(4, 0)
EnsurePythonVersion(3, 8)

target = ARGUMENTS.get("target", "template_debug")
build_gdext = ARGUMENTS.get("gdext", "no").lower() in ("1", "true", "yes")
build_cli = ARGUMENTS.get("cli", "yes").lower() in ("1", "true", "yes")

is_release = target == "template_release"
variant_suffix = "" if is_release else "_dbg"

# ---------------------------------------------------------------------------
# Once a module is added here it MUST live in core/include/<module>/ +
# core/src/<module>/ and must not include Godot headers.
# ---------------------------------------------------------------------------
CORE_MODULES = [
	"world",   # P0.4: migrated from the legacy map module (golden hashes pinned)
	"agent",   # P1.3: individuals + utility AI + beast ecology
	"tribe",   # P1.4/P1.6: settlements, labor policy, research, vanguards
	"heaven",  # P1.5: qi surges + individual tribulations
	"tactics", # P2.1-P2.3: hex battle core
	"sim",     # P1.7: world facade, commands, events, snapshots
]


def configure_cpp23(env, release):
	"""Clone-safe C++23 flags per AGENT.md §1.1."""
	cxxflags = list(env.get("CXXFLAGS", []))
	cxxflags = [
		f for f in cxxflags
		if f not in ("/std:c++17", "-std=c++17", "/std:c++20", "-std=c++20", "/std:c++20")
	]
	if env.get("is_msvc", False) or sys.platform == "win32":
		cxxflags += ["/std:c++latest", "/Zc:__cplusplus", "/permissive-", "/utf-8", "/W4"]
		if "/EHsc" in cxxflags:
			cxxflags.remove("/EHsc")
		env.Replace(CXXFLAGS=cxxflags)
		env.AppendUnique(CPPDEFINES=[("_HAS_EXCEPTIONS", 0), ("_CRT_SECURE_NO_WARNINGS", 1)])
		if release:
			env.AppendUnique(CCFLAGS=["/O2"])
		else:
			env.AppendUnique(CCFLAGS=["/Od", "/Z7"])
	else:
		cxxflags += ["-std=c++23", "-fno-exceptions", "-Wall", "-Wextra"]
		env.Replace(CXXFLAGS=cxxflags)


# ---------------------------------------------------------------------------
# 1. Pure C++23 environment (native CLI + unit tests, no godot-cpp)
# ---------------------------------------------------------------------------
sim_env = Environment(tools=["default"])
if sys.platform == "win32":
	sim_env["is_msvc"] = True
configure_cpp23(sim_env, is_release)
sim_env.AppendUnique(CPPPATH=[Dir("core/include")])


def module_objects(env, tag, shared=False):
	"""Compile every .cpp of every CORE_MODULE into per-target object dirs."""
	objs = []
	for module in CORE_MODULES:
		sources = env.Glob(f"core/src/{module}/*.cpp")
		if not sources:
			print(f"[SConstruct] WARNING: module '{module}' has no sources under core/src/{module}/")
		for src in sources:
			obj_target = f"#/build/obj/{module}_{tag}/{src.name[:-4]}"
			if shared:
				objs.append(env.SharedObject(target=obj_target, source=src))
			else:
				objs.append(env.Object(target=obj_target, source=src))
	return objs


print(f"[SConstruct] target={target} gdext={'yes' if build_gdext else 'no'} modules={','.join(CORE_MODULES)}")

core_lib = sim_env.StaticLibrary(
	target=f"#/build/lib/core_lib_{target}",
	source=module_objects(sim_env, target),
)
Default(core_lib)

# ---------------------------------------------------------------------------
# 2. Native unit tests -> build/bin/unit_tests[_dbg].exe
# ---------------------------------------------------------------------------
unit_sources = sorted(sim_env.Glob("tests/unit/*.cpp"), key=lambda node: str(node))
unit_objs = [
	sim_env.Object(
		target=f"#/build/obj/unit_tests_{target}/{os.path.splitext(os.path.basename(str(src)))[0]}",
		source=src,
	)
	for src in unit_sources
]
unit_tests = sim_env.Program(
	target=f"#/build/bin/unit_tests{variant_suffix}",
	source=[*unit_objs, core_lib],
)
Default(unit_tests)

# ---------------------------------------------------------------------------
# 3. Native CLI -> build/bin/sim_cli[_dbg].exe
# ---------------------------------------------------------------------------
if build_cli:
	cli_sources = sorted(sim_env.Glob("tests/sim_cli/*.cpp"), key=lambda node: str(node))
	cli_objs = [
		sim_env.Object(
			target=f"#/build/obj/sim_cli_{target}/{os.path.splitext(os.path.basename(str(src)))[0]}",
			source=src,
		)
		for src in cli_sources
	]
	sim_cli = sim_env.Program(
		target=f"#/build/bin/sim_cli{variant_suffix}",
		source=[*cli_objs, core_lib],
	)
	Default(sim_cli)

# ---------------------------------------------------------------------------
# 4. GDExtension shared library (Phase 3+, disabled by default)
# ---------------------------------------------------------------------------
if build_gdext:
	if not os.path.isdir("core/src/bind"):
		print("[SConstruct] bind module absent -> GDExtension target skipped (expected until P3.1)")
	else:
		prebuilt_lib = os.path.join(
			"godot-cpp", "bin", f"libgodot-cpp.windows.{target}.x86_64.lib"
		)
		if os.path.isfile(prebuilt_lib):
			ARGUMENTS["build_library"] = "no"
		godot_env = SConscript("godot-cpp/SConstruct")
		ext_env = godot_env.Clone()
		configure_cpp23(ext_env, is_release)
		ext_env.AppendUnique(CPPPATH=[Dir("core/include")])
		core_ext_objs = module_objects(ext_env, "ext_" + target, shared=True)
		bind_objs = module_objects(ext_env, target, shared=True)
		dll_name = f"game/bin/libdahuang.windows.{target}.x86_64.dll"
		gdext_lib = ext_env.SharedLibrary(
			target=File(dll_name),
			source=[bind_objs, core_ext_objs],
		)
		ext_env.NoCache(gdext_lib)
		Default(gdext_lib)
