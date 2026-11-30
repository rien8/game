@echo off
rem test-native.bat - Run pure C++ native unit tests (no Godot required).
setlocal
cd /d "%~dp0\.."

if not exist "build\bin\unit_tests.exe" (
	echo [ERROR] build\bin\unit_tests.exe not found. Run scripts\build-all.bat first.
	exit /b 1
)

echo === Running native unit tests ===
.\build\bin\unit_tests.exe %*
if errorlevel 1 (
	echo [FAIL] unit_tests.exe returned a non-zero exit code.
	exit /b 1
)

echo [PASS] test-native.bat completed successfully.
exit /b 0
