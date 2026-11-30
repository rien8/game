@echo off
rem test-headless.bat - Full native + headless validation gate.
rem
rem P0.2..P2.x: native unit tests only. The Godot GDExtension smoke test is
rem re-enabled in P3.3 once WorldBridge/BattleBridge exist again.
setlocal
cd /d "%~dp0\.."

echo === Native unit tests ===
call scripts\test-native.bat
if errorlevel 1 exit /b 1

rem --- Re-enabled in P3.3 -------------------------------------------------
rem echo === Importing Godot project ===
rem .\godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game --import --quit
rem if errorlevel 1 exit /b 1
rem echo === Running headless GDExtension smoke test ===
rem .\godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game -s res://scripts/headless_smoke.gd
rem if errorlevel 1 exit /b 1
rem ------------------------------------------------------------------------

echo [PASS] test-headless.bat completed successfully.
exit /b 0
