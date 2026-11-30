@echo off
setlocal
cd /d "%~dp0\.."

echo === Building template_debug ===
rem 纯 C++ CLI 只产出 release 版本，避免 debug/release 覆盖同一个 build/bin/sim_cli.exe
python -m SCons target=template_debug cli=no -j8
if errorlevel 1 exit /b 1

echo === Building template_release ===
python -m SCons target=template_release -j8
if errorlevel 1 exit /b 1

echo [PASS] build-all.bat completed successfully.
exit /b 0
