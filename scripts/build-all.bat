@echo off
rem build-all.bat - Build every native + GDExtension target for both variants.
rem
rem Native (gdext=no):
rem   template_debug   -> build/bin/sim_cli_dbg.exe, unit_tests_dbg.exe, core_lib static (debug)
rem   template_release -> build/bin/sim_cli.exe,     unit_tests.exe,     core_lib static (release)
rem
rem GDExtension (gdext=yes, default build target since P3.3):
rem   template_debug   -> game/bin/libdahuang.windows.template_debug.x86_64.dll
rem   template_release -> game/bin/libdahuang.windows.template_release.x86_64.dll
rem
rem Any failing step exits with a non-zero code.
setlocal
cd /d "%~dp0\.."

echo === Building template_debug (native) ===
python -m SCons target=template_debug gdext=no -j8
if errorlevel 1 exit /b 1

echo === Building template_release (native) ===
python -m SCons target=template_release gdext=no -j8
if errorlevel 1 exit /b 1

echo === Building template_debug (GDExtension) ===
python -m SCons target=template_debug gdext=yes -j8
if errorlevel 1 exit /b 1

echo === Building template_release (GDExtension) ===
python -m SCons target=template_release gdext=yes -j8
if errorlevel 1 exit /b 1

echo [PASS] build-all.bat completed successfully.
exit /b 0
