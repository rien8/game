@echo off
setlocal
cd /d "%~dp0\.."

echo === Building template_debug ===
python -m SCons target=template_debug -j8
if errorlevel 1 exit /b 1

echo === Building template_release ===
python -m SCons target=template_release -j8
if errorlevel 1 exit /b 1

echo [PASS] build-all.bat completed successfully.
exit /b 0
