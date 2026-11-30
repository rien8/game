@echo off
rem test-headless.bat - Full native + GDExtension headless validation gate (P3.3).
rem
rem Sequence:
rem   1. native unit tests                     (scripts\test-native.bat)
rem   2. GDExtension template_debug dll        (build on demand: SCons gdext=yes)
rem   3. Godot asset import                     (--headless --path game --import --quit,
rem                                              retried once; slow machines may take minutes)
rem   4. GDScript smoke chain                  bridge_smoke / battle_bridge_smoke /
rem                                             menu_smoke / headless_smoke (any non-zero = fail)
rem   5. leak check                            grep headless_smoke --verbose output for
rem                                             ObjectDB / ORPHANED markers -> fail on hit
rem
rem Exit 0 only when every step passes.
setlocal
cd /d "%~dp0\.."

set "GODOT=.\godot\Godot_v4.7.2-stable_win64_console.exe"
set "GDEXT_DLL=game\bin\libdahuang.windows.template_debug.x86_64.dll"
set "LOG_DIR=build\headless_logs"
set "SMOKE_LOG=%LOG_DIR%\headless_smoke.log"

echo === Native unit tests ===
call scripts\test-native.bat
if errorlevel 1 exit /b 1

if not exist "%GODOT%" (
	echo [FAIL] Godot console executable not found: %GODOT%
	exit /b 1
)

echo === GDExtension (template_debug) ===
if not exist "%GDEXT_DLL%" (
	echo GDExtension dll missing, building it on demand...
	python -m SCons target=template_debug gdext=yes -j8
	if errorlevel 1 (
		echo [FAIL] GDExtension build failed.
		exit /b 1
	)
) else (
	echo Found %GDEXT_DLL%
)

if not exist "%LOG_DIR%" mkdir "%LOG_DIR%"

echo === Importing Godot project (headless) ===
call :import_project
if errorlevel 1 (
	echo [WARN] first import attempt failed, retrying once...
	call :import_project
	if errorlevel 1 (
		echo [FAIL] Godot project import failed.
		exit /b 1
	)
)

echo === Smoke: bridge_smoke.gd ===
call :run_smoke "res://scripts/bridge_smoke.gd"
if errorlevel 1 exit /b 1

echo === Smoke: battle_bridge_smoke.gd ===
call :run_smoke "res://scripts/battle_bridge_smoke.gd"
if errorlevel 1 exit /b 1

echo === Smoke: menu_smoke.gd ===
call :run_smoke "res://scripts/menu_smoke.gd"
if errorlevel 1 exit /b 1

echo === Smoke: headless_smoke.gd (--verbose for exit-time leak diagnostics) ===
"%GODOT%" --headless --path game -s res://scripts/headless_smoke.gd --verbose > "%SMOKE_LOG%" 2>&1
set "SMOKE_EXIT=%errorlevel%"
type "%SMOKE_LOG%"
if not "%SMOKE_EXIT%"=="0" (
	echo [FAIL] headless_smoke.gd exited with code %SMOKE_EXIT%
	exit /b 1
)

echo === Verifying headless_smoke markers ===
call :require_marker WORLD_365_OK
if errorlevel 1 exit /b 1
call :require_marker BRIDGE_SETUP_OK
if errorlevel 1 exit /b 1
call :require_marker BATTLE_OK
if errorlevel 1 exit /b 1
call :require_marker DETERMINISM_OK
if errorlevel 1 exit /b 1
call :require_marker LEAK_CHECK_OK
if errorlevel 1 exit /b 1
call :require_marker HEADLESS_SMOKE_OK
if errorlevel 1 exit /b 1

echo === Leak check (ObjectDB / ORPHANED) ===
call :check_leaks
if errorlevel 1 exit /b 1

echo [PASS] test-headless.bat completed successfully.
exit /b 0


rem ---------------------------------------------------------------------------
:import_project
echo Running: "%GODOT%" --headless --path game --import --quit
"%GODOT%" --headless --path game --import --quit
if errorlevel 1 exit /b 1
echo Import OK.
exit /b 0


rem ---------------------------------------------------------------------------
:run_smoke
echo Running: "%GODOT%" --headless --path game -s %~1
"%GODOT%" --headless --path game -s %~1
if errorlevel 1 (
	echo [FAIL] smoke script %~1 exited with a non-zero code.
	exit /b 1
)
exit /b 0


rem ---------------------------------------------------------------------------
:require_marker
findstr /C:"%~1" "%SMOKE_LOG%" >nul
if errorlevel 1 (
	echo [FAIL] headless_smoke.gd output is missing marker %~1
	exit /b 1
)
echo   found %~1
exit /b 0


rem ---------------------------------------------------------------------------
rem Godot 4.7 reports leaks as "N ObjectDB instance(s) was/were leaked at exit" plus
rem "Leaked instance"/"Orphan StringName". Keep the older wording too so the gate
rem still catches leaks if the engine message changes back.
:check_leaks
findstr /C:"ObjectDB instances leaked" /C:"ObjectDB instance" /C:"ORPHANED" /C:"Orphan StringName" /C:"Leaked instance" "%SMOKE_LOG%" >nul
if not errorlevel 1 (
	echo [FAIL] ObjectDB / ORPHANED leak markers found in "%SMOKE_LOG%":
	findstr /C:"ObjectDB instances leaked" /C:"ObjectDB instance" /C:"ORPHANED" /C:"Orphan StringName" /C:"Leaked instance" "%SMOKE_LOG%"
	exit /b 1
)
echo No leak markers found.
exit /b 0
