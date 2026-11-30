@echo off
rem build-all.bat - Build every native target for both variants.
rem   template_debug   -> build/bin/sim_cli_dbg.exe, unit_tests_dbg.exe, core_lib static (debug)
rem   template_release -> build/bin/sim_cli.exe,     unit_tests.exe,     core_lib static (release)
rem The GDExtension target stays disabled until Phase 3 (pass gdext=yes to opt in).
setlocal
cd /d "%~dp0\.."

echo === Building template_debug (native) ===
python -m SCons target=template_debug gdext=no -j8
if errorlevel 1 exit /b 1

echo === Building template_release (native) ===
python -m SCons target=template_release gdext=no -j8
if errorlevel 1 exit /b 1

echo [PASS] build-all.bat completed successfully.
exit /b 0
