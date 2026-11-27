@echo off
setlocal
cd /d "%~dp0\.."

echo === Importing Godot Project (Registering GDExtension) ===
.\godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game --import --quit
if errorlevel 1 exit /b 1

echo === Running Godot 4.7.2 Headless GDExtension Smoke Test ===
.\godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game -s res://scripts/headless_smoke.gd
if errorlevel 1 exit /b 1

echo [PASS] test-headless.bat completed successfully.
exit /b 0
