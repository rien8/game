@echo off
setlocal
cd /d "%~dp0\.."

echo === Running Pure C++ 1000-Year Ecosystem Validation (sim_cli) ===
if not exist "build\bin\sim_cli.exe" (
    echo [ERROR] build\bin\sim_cli.exe not found. Run scripts\build-all.bat first.
    exit /b 1
)
.\build\bin\sim_cli.exe
if errorlevel 1 exit /b 1

echo === Importing Godot Project (Registering GDExtension) ===
.\godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game --import --quit
if errorlevel 1 exit /b 1

echo === Running Godot 4.7.2 Headless GDExtension Smoke Test ===
.\godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game -s res://scripts/headless_smoke.gd
if errorlevel 1 exit /b 1

echo [PASS] test-headless.bat completed successfully.
exit /b 0
